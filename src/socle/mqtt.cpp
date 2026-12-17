#include "mqtt.h"

#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "https.h"
#include "json.h"
#include "noyau.h"
#include "reseau.h"
#include "web.h"

namespace socle {

static Mqtt g_mqtt;
Mqtt& mqtt() { return g_mqtt; }

static const size_t FILE_MAX = 64;
static const uint32_t REESSAI_MS = 15000UL;

struct Message {
    std::string sujet, texte;
    bool retenu;
};
struct Abonnement {
    std::string sujet;
    Mqtt::Reception rappel;
};

static std::mutex g_verrou;
static std::deque<Message> g_sortie, g_entree;
static std::vector<Abonnement> g_abonnements;
static uint32_t g_perdus = 0;  // messages refusés, file pleine (sous g_verrou)

std::string Mqtt::sujet(const char* suite) const { return std::string(noyau().identite().nom) + "/" + suite; }

std::string Mqtt::jsonAppareil(const char* modele) const {
    const Identite& id = noyau().identite();
    return "{\"ids\":[" + jsonTexte(id.nom) + "],\"name\":" + jsonTexte(id.titre) +
           ",\"mf\":\"fquillerier\",\"mdl\":" + jsonTexte(modele) + ",\"sw\":" + jsonTexte(id.version) +
           ",\"cu\":" + jsonTexte(("http://" + reseau().ip()).c_str()) + "}";
}

void Mqtt::decouverte(const char* composant, const std::string& objet, const std::string& config) {
    publier(std::string(prefixe_.c_str()) + "/" + composant + "/" + noyau().identite().nom + "/" + objet + "/config",
            config, true);
}

bool Mqtt::publier(const std::string& s, const std::string& m, bool retenu) {
    if (!actif_) return false;
    std::lock_guard<std::mutex> l(g_verrou);
    if (g_sortie.size() >= FILE_MAX) {
        g_perdus++;  // signalé au journal par boucle() (jamais en silence)
        return false;
    }
    g_sortie.push_back({s, m, retenu});
    return true;
}

void Mqtt::abonner(const std::string& s, Reception rappel) {
    std::lock_guard<std::mutex> l(g_verrou);
    g_abonnements.push_back({s, rappel});
    resabonner_ = true;  // la tâche refait les abonnements
}

void Mqtt::lireReglages() {
    Preferences& p = noyau().reglagesSocle();
    hote_ = p.getString("mq_hote", "");
    port_ = p.getUShort("mq_port", 8883);
    util_ = p.getString("mq_util", "");
    mdp_ = p.getString("mq_mdp", "");
    tls_ = p.getBool("mq_tls", true);
    prefixe_ = p.getString("mq_prefixe", "homeassistant");
    actif_ = p.getBool("mq_actif", false) && hote_.length() > 0;
}

void Mqtt::demarrer() {
    erreur_.reserve(128);  // réécrite à chaque échec : même emplacement (voir maj.cpp)
    lireReglages();
    routes();
    demarrerTache();
}

// La tâche (8 Ko de pile, plus le tampon de 2 Ko) n'existe que si Home Assistant est configuré ; créée au réglage.
void Mqtt::demarrerTache() {
    if (tache_ || !actif_) return;
    if (xTaskCreatePinnedToCore(tache, "mqtt", 8192, nullptr, 1, &tache_, 0) != pdPASS) {
        tache_ = nullptr;
        noyau().journal('E', "MQTT : tâche impossible à démarrer");
    }
}

static void recu(char* sujet, uint8_t* donnees, unsigned int n) {
    std::lock_guard<std::mutex> l(g_verrou);
    if (g_entree.size() < FILE_MAX) g_entree.push_back({sujet, std::string((const char*)donnees, n), false});
}

// La tâche MQTT : seule à toucher la connexion.
void Mqtt::tache(void*) {
    Mqtt& m = g_mqtt;
    WiFiClient simple;
    WiFiClientSecure chiffre;
    chiffre.setInsecure();  // serveur maison : chiffrement sans vérification du certificat (comme le spa)
    PubSubClient client;
    client.setBufferSize(2048);  // les configurations de découverte dépassent les 256 octets par défaut
    client.setCallback(recu);
    uint32_t essaiMs = 0;
    // Connexion chiffrée : le jeton des connexions chiffrées est gardé pendant TOUTE la session (elle occupe ~40 Ko
    // tant qu'elle est ouverte), pas seulement pendant la poignée de main. Avant 0.20, une vérification de mise à
    // jour pouvait ouvrir une 2e connexion chiffrée à côté de la session MQTT : mémoire épuisée.
    std::unique_ptr<JetonTls> session;
    auto fermer = [&]() {
        if (client.connected()) client.disconnect();
        chiffre.stop();
        m.connecte_ = false;
        session.reset();  // rend le jeton
    };
    for (;;) {
        if (m.relire_) {
            m.relire_ = false;
            fermer();
            essaiMs = 0;
        }
        if (!m.actif_ || !reseau().connecte()) {
            fermer();
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        // Une autre connexion chiffrée attend (mise à jour, manifeste) : la session se ferme et rend le jeton ; elle
        // se rouvrira après REESSAI_MS, en attendant son tour.
        if (session && JetonTls::demande()) {
            fermer();
            essaiMs = millis();
            noyau().journal('S', "MQTT : connexion fermée le temps d'une autre connexion chiffrée");
            continue;
        }
        if (!client.connected()) {
            if (m.connecte_ || session) fermer();
            if (essaiMs && millis() - essaiMs < REESSAI_MS) {
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            essaiMs = millis();
            // Copie des réglages : l'application peut les changer pendant ce temps.
            static String hote, util, mdp;
            uint16_t port;
            bool tls;
            {
                std::lock_guard<std::mutex> l(g_verrou);
                hote = m.hote_;
                util = m.util_;
                mdp = m.mdp_;
                port = m.port_;
                tls = m.tls_;
            }
            if (tls)
                client.setClient(chiffre);
            else
                client.setClient(simple);
            client.setServer(hote.c_str(), port);
            std::string dispo = m.sujetDisponibilite();
            if (tls) {
                session.reset(new (std::nothrow) JetonTls(30000));
                if (!session || !session->ok()) {
                    session.reset();
                    m.erreur_ = "connexion chiffrée occupée (mise à jour en cours ?), nouvel essai plus tard";
                    continue;
                }
                if (ESP.getMaxAllocHeap() < BLOC_TLS) {
                    session.reset();
                    m.erreur_ = "mémoire trop morcelée pour la connexion chiffrée";
                    continue;
                }
            }
            bool ok = client.connect(noyau().identite().nom, util.length() ? util.c_str() : nullptr,
                                     mdp.length() ? mdp.c_str() : nullptr, dispo.c_str(), 1, true, "offline");
            if (!ok) {
                int etat = client.state();
                fermer();
                m.erreur_ = "connexion refusée ou serveur injoignable (code " + String(etat) + ")";
                continue;
            }
            m.erreur_ = "";
            client.publish(dispo.c_str(), "online", true);
            m.reconnecte_ = true;
            m.resabonner_ = true;
            m.connecte_ = true;
            noyau().journal('S', "MQTT connecté à %s:%u%s", hote.c_str(), port, tls ? " (chiffré)" : "");
        }
        if (m.resabonner_) {
            m.resabonner_ = false;
            std::vector<std::string> sujets;
            {
                std::lock_guard<std::mutex> l(g_verrou);
                for (auto& a : g_abonnements) sujets.push_back(a.sujet);
            }
            for (auto& s : sujets) client.subscribe(s.c_str());
        }
        client.loop();
        for (int i = 0; i < 8; i++) {  // quelques messages par tour
            Message msg;
            {
                std::lock_guard<std::mutex> l(g_verrou);
                if (g_sortie.empty()) break;
                msg = g_sortie.front();
                g_sortie.pop_front();
            }
            client.publish(msg.sujet.c_str(), (const uint8_t*)msg.texte.data(), msg.texte.size(), msg.retenu);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void Mqtt::boucle() {
    static uint32_t perdusMs = 0;
    if (millis() - perdusMs >= 60000UL) {
        perdusMs = millis();
        uint32_t n;
        {
            std::lock_guard<std::mutex> l(g_verrou);
            n = g_perdus;
            g_perdus = 0;
        }
        if (n) noyau().journal('E', "MQTT : %lu message(s) perdu(s), file d'envoi pleine", (unsigned long)n);
    }
    if (reconnecte_ && connecte_) {
        reconnecte_ = false;
        for (auto& f : quandConnecte_) f();
    }
    for (int i = 0; i < 8; i++) {
        Message msg;
        std::vector<Reception> rappels;
        {
            std::lock_guard<std::mutex> l(g_verrou);
            if (g_entree.empty()) break;
            msg = g_entree.front();
            g_entree.pop_front();
            for (auto& a : g_abonnements)
                if (a.sujet == msg.sujet) rappels.push_back(a.rappel);
        }
        for (auto& r : rappels) r(msg.sujet, msg.texte);
    }
}

std::string Mqtt::jsonEtat() const {
    return "{\"actif\":" + std::string(jsonBool(actif_)) + ",\"connecte\":" + jsonBool(connecte_) +
           ",\"hote\":" + jsonTexte(hote_.c_str()) + ",\"port\":" + std::to_string(port_) +
           ",\"util\":" + jsonTexte(util_.c_str()) + ",\"aMdp\":" + jsonBool(mdp_.length() > 0) +
           ",\"tls\":" + jsonBool(tls_) + ",\"prefixe\":" + jsonTexte(prefixe_.c_str()) +
           ",\"sujet\":" + jsonTexte(noyau().identite().nom) + ",\"erreur\":" + jsonTexte(erreur_.c_str()) + "}";
}

void Mqtt::routes() {
    Web& w = web();
    w.route("/api/mqtt", HTTP_GET, [this, &w] { w.json(jsonEtat()); });
    w.route("/api/mqtt", HTTP_POST, [this, &w] {
        String hote = w.arg("hote"), util = w.arg("util"), mdp = w.arg("mdp"), pre = w.arg("prefixe");
        long port = w.a("port") ? w.arg("port").toInt() : port_;
        if (hote.length() > 63 || util.length() > 32 || mdp.length() > 64 || port < 1 || port > 65535)
            return w.erreur("adresse, utilisateur, mot de passe ou port invalide");
        Preferences& p = noyau().reglagesSocle();
        p.putBool("mq_actif", w.arg("actif") == "1");
        p.putString("mq_hote", hote);
        p.putUShort("mq_port", (uint16_t)port);
        p.putString("mq_util", util);
        if (mdp.length()) p.putString("mq_mdp", mdp);
        p.putBool("mq_tls", w.arg("tls") != "0");
        if (pre.length()) p.putString("mq_prefixe", pre);
        {
            std::lock_guard<std::mutex> l(g_verrou);
            lireReglages();
        }
        relire_ = true;
        demarrerTache();
        noyau().journal('W', "Home Assistant (MQTT) %s", actif_ ? "réglé" : "désactivé");
        w.ok();
    });
}

}  // namespace socle
