#include "mqtt.h"

#include <PubSubClient.h>
#include <WiFi.h>
#include <esp_system.h>

#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "https.h"
#include "json.h"
#include "memoire.h"
#include "mqtt_ws.h"
#include "noyau.h"
#include "reseau.h"
#include "tls_leger.h"
#include "web.h"

namespace socle {

static Mqtt g_mqtt;
Mqtt& mqtt() { return g_mqtt; }

static const size_t FILE_MAX = 64;
static const uint32_t REESSAI_MS = 15000UL;
// Après la connexion au réseau, l'heure met quelques secondes à arriver : l'attendre sans avertir. Passé ce délai, le
// module essaie quand même et l'avertissement « heure inconnue » est écrit.
static const uint32_t ATTENTE_HEURE_MS = 120000UL;
static const uint16_t PORT_WEB =
    443;  // chiffré sur ce port : le serveur est derrière un tunnel, MQTT passe en WebSocket

// Le chauffage (ou le spa) passe avant Home Assistant : la connexion attend, ou se coupe, quand la mémoire manque.
static const uint32_t MEMOIRE_OUVRIR = 40 * 1024, MEMOIRE_COUPER = 12 * 1024;
static const uint32_t PAUSE_MEMOIRE_MS = 300000UL;    // 5 min
static const uint32_t PAUSE_PLANTAGE_MS = 3600000UL;  // 1 h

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
static uint32_t g_perdus = 0;  // messages refusés (file pleine) ou non envoyés (sous g_verrou)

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

bool Mqtt::fileVide() const {
    std::lock_guard<std::mutex> l(g_verrou);
    return g_sortie.empty();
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

// La tâche (10 Ko de pile, 8 en mode production, plus le tampon de 2 Ko) n'existe que si Home Assistant est configuré ;
// créée au réglage.
void Mqtt::demarrerTache() {
    if (tache_ || !actif_) return;
    if (xTaskCreatePinnedToCore(tache, "mqtt", noyau().production() ? 8192 : 10240, nullptr, 1, &tache_, 0) != pdPASS) {
        tache_ = nullptr;
        noyau().journal('E', "MQTT : tâche impossible à démarrer");
    }
}

static void recu(char* sujet, uint8_t* donnees, unsigned int n) {
    std::lock_guard<std::mutex> l(g_verrou);
    if (g_entree.size() < FILE_MAX) g_entree.push_back({sujet, std::string((const char*)donnees, n), false});
}

struct OutilsWs {
    static uint32_t ms() { return millis(); }
    static void pause() { vTaskDelay(pdMS_TO_TICKS(10)); }
    static uint32_t alea() { return esp_random(); }
};

// Le client réseau vu par PubSubClient quand MQTT passe par un tunnel : la connexion chiffrée, puis le WebSocket.
class ClientTunnel : public Client {
  public:
    ClientTunnel() : ws_(lien_) {}

    int connect(const char* hote, uint16_t port) override {
        code_ = 0;
        tasChiffre = 0;
        if (!lien_.connect(hote, port, noyau().epoch())) return 0;
        tasChiffre = memoireLibre();
        code_ = ws_.ouvrir(hote);
        if (code_ == 101) return 1;
        lien_.stop();
        return 0;
    }
    int connect(IPAddress, uint16_t) override { return 0; }  // un tunnel se joint par son nom
    size_t write(uint8_t c) override { return ws_.ecrire(&c, 1); }
    size_t write(const uint8_t* p, size_t n) override { return ws_.ecrire(p, n); }
    // PubSubClient attend la réponse du serveur en boucle, jusqu'à 15 s : sans cette pause, il occupait tout le cœur 0.
    int available() override {
        int n = ws_.disponible();
        if (!n) vTaskDelay(1);
        return n;
    }
    int read() override { return ws_.lire(); }
    int read(uint8_t* p, size_t n) override {
        size_t k = 0;
        for (int c; k < n && (c = ws_.lire()) >= 0; k++) p[k] = (uint8_t)c;
        return k ? (int)k : -1;
    }
    int peek() override { return ws_.disponible() > 0 ? lien_.peek() : -1; }
    void flush() override {}
    void stop() override { lien_.stop(); }
    uint8_t connected() override { return lien_.connected(); }
    operator bool() override { return connected(); }

    // Ce qui a bloqué ; vide si le tunnel s'est ouvert (c'est alors MQTT qui refuse).
    String erreur() const {
        if (lien_.erreur().length()) return lien_.erreur();
        if (code_ == 101) return "";
        if (code_ == 0) return "le tunnel ne répond pas";
        if (code_ == 403) return "connexion refusée par le tunnel (403) : protection anti-robots ou accès restreint";
        if (code_ >= 500) return "tunnel joint, mais pas le serveur MQTT derrière lui (" + String(code_) + ")";
        return "le tunnel n'ouvre pas de liaison MQTT (" + String(code_) + ")";
    }

    // Ce qui a coupé une liaison établie. `etat` : celui de PubSubClient.
    String motifCoupure(int etat) const {
        if (etat == MQTT_CONNECTION_TIMEOUT) return "le serveur ne répond plus";
        if (ws_.fermeture()) return "fermée par le tunnel (code " + String(ws_.fermeture()) + ")";
        if (lien_.erreur().length()) return lien_.erreur();
        return "connexion interrompue";
    }

    uint32_t tasChiffre = 0;  // mémoire libre, connexion chiffrée ouverte ; 0 si elle ne s'est pas ouverte

  private:
    int code_ = 0;  // réponse du serveur à l'ouverture du WebSocket
    TlsLeger lien_;
    FluxWs<TlsLeger, OutilsWs> ws_;
};

static bool apresPlantage() {
    esp_reset_reason_t r = esp_reset_reason();
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

// Échec affiché sur la page, et écrit au journal quand il change (pas à chaque essai).
void Mqtt::echec(const String& e) {
    if (e == erreur_) return;
    erreur_ = e;
    noyau().journal('W', "Home Assistant : %s", e.c_str());
}

// La tâche MQTT : seule à toucher la connexion.
void Mqtt::tache(void*) {
    Mqtt& m = g_mqtt;
    WiFiClient simple;
    ClientChiffre chiffre;
    chiffre.setInsecure();  // serveur maison : chiffrement sans vérification du certificat (comme le spa)
    std::unique_ptr<ClientTunnel> tunnel;  // seulement si le serveur est derrière un tunnel
    PubSubClient client;
    client.setBufferSize(2048);  // les configurations de découverte dépassent les 256 octets par défaut
    client.setCallback(recu);
    uint32_t essaiMs = 0, attenteMs = REESSAI_MS;  // dernier essai, et attente avant le suivant
    uint32_t horsReseauMs = millis();              // dernier passage sans réseau (ou liaison désactivée)
    // Connexion chiffrée : le jeton des connexions chiffrées est gardé pendant TOUTE la session (elle occupe ~40 Ko
    // tant qu'elle est ouverte, ~15 Ko par le tunnel), pas seulement pendant la poignée de main. Avant 0.20, une
    // vérification de mise à jour pouvait ouvrir une 2e connexion chiffrée à côté de la session MQTT : mémoire épuisée.
    std::unique_ptr<JetonTls> session;
    auto fermer = [&]() {
        if (client.connected()) client.disconnect();
        chiffre.stop();
        if (tunnel) tunnel->stop();
        m.connecte_ = false;
        session.reset();  // rend le jeton
    };
    auto pause = [&](uint32_t duree, const String& raison) {
        fermer();
        essaiMs = millis();
        attenteMs = duree;
        m.echec(raison);
    };
    auto coupure = [&](const String& motif) {
        noyau().journal('W', "Home Assistant : liaison coupée, %s", motif.c_str());
    };
    // Mémoire libre avant l'essai, une fois chiffré, et maintenant.
    auto mesures = [&](uint32_t avant) {
        noyau().journal('S', "MQTT : mémoire %u, chiffré %u, puis %u Ko (minimum %u, bloc %u), pile libre %u octets",
                        avant / 1024, tunnel ? tunnel->tasChiffre / 1024 : 0, memoireLibre() / 1024,
                        memoireMin() / 1024, memoireBloc() / 1024, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    };
    if (apresPlantage() && !m.relire_)
        pause(PAUSE_PLANTAGE_MS, "en pause 1 h après un plantage ; « Enregistrer » reprend tout de suite");
    for (;;) {
        if (m.relire_) {
            m.relire_ = false;
            fermer();
            essaiMs = 0;
        }
        if (!m.actif_ || !reseau().connecte()) {
            if (m.connecte_ && m.actif_) coupure("Wi-Fi perdu");
            fermer();
            horsReseauMs = millis();
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        // Une autre connexion chiffrée attend (mise à jour, manifeste) : la session se ferme et rend le jeton ; elle
        // se rouvrira après REESSAI_MS, en attendant son tour.
        if (session && JetonTls::demande()) {
            fermer();
            essaiMs = millis();
            attenteMs = REESSAI_MS;
            noyau().journal('S', "MQTT : connexion fermée le temps d'une autre connexion chiffrée");
            continue;
        }
        uint32_t libre = memoireLibre();
        if (m.connecte_ && libre < MEMOIRE_COUPER) {
            pause(PAUSE_MEMOIRE_MS, "coupé 5 min, mémoire basse (" + String(libre / 1024) + " Ko)");
            continue;
        }
        if (!client.connected()) {
            if (m.connecte_)
                coupure(tunnel ? tunnel->motifCoupure(client.state())
                               : "liaison fermée (code " + String(client.state()) + ")");
            if (m.connecte_ || session) fermer();
            if (essaiMs && millis() - essaiMs < attenteMs) {
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            // Seul le tunnel vérifie un certificat, donc a besoin de l'heure.
            if (m.tls_ && m.port_ == PORT_WEB && !noyau().epoch() && millis() - horsReseauMs < ATTENTE_HEURE_MS) {
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            essaiMs = millis();
            attenteMs = REESSAI_MS;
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
            if (!tls || port != PORT_WEB) {
                client.setClient(tls ? (Client&)chiffre : (Client&)simple);
                tunnel.reset();
            } else {
                if (!tunnel) tunnel.reset(new (std::nothrow) ClientTunnel());
                if (!tunnel) {
                    m.echec("mémoire insuffisante pour la liaison par le tunnel");
                    continue;
                }
                client.setClient(*tunnel);
            }
            client.setServer(hote.c_str(), port);
            std::string dispo = m.sujetDisponibilite();
            if (libre < MEMOIRE_OUVRIR) {
                m.echec("en attente, pas assez de mémoire libre");
                continue;
            }
            if (tls) {
                session.reset(new (std::nothrow) JetonTls(30000));
                if (!session || !session->ok()) {
                    session.reset();
                    m.echec("connexion chiffrée occupée (mise à jour en cours ?), nouvel essai plus tard");
                    continue;
                }
                if (memoireBloc() < (tunnel ? TlsLeger::taille() + 2048 : BLOC_TLS)) {
                    session.reset();
                    m.echec("mémoire trop morcelée pour la connexion chiffrée");
                    continue;
                }
            }
            bool ok = client.connect(noyau().identite().nom, util.length() ? util.c_str() : nullptr,
                                     mdp.length() ? mdp.c_str() : nullptr, dispo.c_str(), 1, true, "offline");
            if (!ok) {
                int etat = client.state();
                String avant = m.erreur_;
                String detail = tunnel ? tunnel->erreur() : String();
                fermer();
                m.echec(detail.length() ? detail
                                        : "connexion refusée ou serveur injoignable (code " + String(etat) + ")");
                if (avant != m.erreur_) mesures(libre);
                continue;
            }
            m.erreur_ = "";
            client.publish(dispo.c_str(), "online", true);
            m.reconnecte_ = true;
            m.resabonner_ = true;
            m.connecte_ = true;
            m.echangeMs_ = millis();
            noyau().journal('S', "MQTT connecté à %s:%u%s", hote.c_str(), port,
                            tunnel ? " (par le tunnel, certificat vérifié)"
                            : tls  ? " (chiffré)"
                                   : "");
            mesures(libre);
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
            if (!client.publish(msg.sujet.c_str(), (const uint8_t*)msg.texte.data(), msg.texte.size(), msg.retenu)) {
                std::lock_guard<std::mutex> l(g_verrou);
                g_perdus++;
            } else
                m.echangeMs_ = millis();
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
        if (n) noyau().journal('E', "MQTT : %lu message(s) perdu(s)", (unsigned long)n);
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

std::string Mqtt::jsonEchange() const {
    uint32_t a = echangeMs_;
    return a ? std::to_string((millis() - a) / 1000) : "null";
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
        reglages_++;
        relire_ = true;
        demarrerTache();
        noyau().journal('W', "Home Assistant (MQTT) %s", actif_ ? "réglé" : "désactivé");
        // Sans Home Assistant, plus rien ne commanderait l'appareil.
        if (!actif_ && noyau().productionReglee()) {
            noyau().reglerProduction(false);
            noyau().redemarrer("mode production quitté");
        }
        w.ok();
    });
}

}  // namespace socle
