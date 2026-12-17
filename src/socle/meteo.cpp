#include "meteo.h"

#include <WiFi.h>

#include "https.h"
#include "json.h"
#include "mqtt.h"
#include "noyau.h"
#include "web.h"

namespace socle {

// Toutes les 2 h (0.20, au lieu de 30 min) : la température extérieure ne sert qu'à l'affichage, à l'historique et à
// Home Assistant, pas à la régulation ; 4 fois moins de connexions réseau (DNS, TCP, HTTP) dans la tâche de fond.
static const uint32_t PERIODE = 2UL * 3600 * 1000, REESSAI = 5UL * 60 * 1000, PREMIER = 20000;

Meteo& meteo() {
    static Meteo m;
    return m;
}

void Meteo::lireReglages() {
    Preferences& p = noyau().reglagesSocle();
    actif_ = p.getBool("me_actif", false);
    mqtt_ = p.getBool("me_mqtt", true);
    ville_ = p.getString("me_ville", "");
    lat_ = p.getString("me_lat", "");
    lon_ = p.getString("me_lon", "");
}

void Meteo::demarrer() {
    url_.reserve(256);  // reconstruite à chaque relevé : même emplacement (voir maj.cpp)
    lireReglages();
    prochain_ = PREMIER;
    routes();
    mqtt().quandConnecte([this] { declarerMqtt(); });
}

void Meteo::demander() {
    if (!noyau().econome() || enCours_) return;
    if (demandeMs_ && millis() - demandeMs_ < 15UL * 60 * 1000) return;
    demandeMs_ = millis();
    demande_ = true;
    prochain_ = 0;
}

// Valable 5 h : deux relevés de 2 h peuvent manquer (avec leurs nouveaux essais) avant que la valeur disparaisse.
bool Meteo::disponible() const { return aReleve_ && millis() - releveMs_ < 5UL * 3600 * 1000; }

void Meteo::declarerMqtt() {
    Mqtt& q = mqtt();
    std::string id = std::string(noyau().identite().nom) + "_meteo_temperature";
    if (!active() || !mqtt_) {
        q.decouverte("sensor", "meteo_temperature", "");  // configuration vide : Home Assistant retire l'entité
        return;
    }
    q.decouverte("sensor", "meteo_temperature",
                 "{\"name\":\"Température extérieure\",\"uniq_id\":" + jsonTexte(id) + ",\"stat_t\":" +
                     jsonTexte(q.sujet("meteo/temperature")) + ",\"avty_t\":" + jsonTexte(q.sujetDisponibilite()) +
                     ",\"dev_cla\":\"temperature\",\"stat_cla\":\"measurement\",\"unit_of_meas\":\"°C\",\"dev\":" +
                     q.jsonAppareil(noyau().identite().titre) + "}");
    if (disponible()) q.publier(q.sujet("meteo/temperature"), jsonNombre1(m_.temperature), true);
}

// Relevé dans la tâche de fond commune du socle (une requête lente ne retarde jamais la boucle de l'appareil).
// HTTP simple (Open-Meteo accepte les deux ; la météo n'a rien de confidentiel) : quelques Ko au lieu des ~45 Ko
// d'une connexion chiffrée.
void Meteo::releve() {
    Meteo& me = meteo();
    String err;
    std::string doc;
    if (lireHttps(me.url_, doc, err, "Open-Meteo")) {
        MeteoActuelle m;
        if (lireOpenMeteo(doc, m)) {
            me.m_ = m;
            me.releveA_ = noyau().epoch();
            me.releveMs_ = millis();
            me.aReleve_ = true;
            me.nouveau_ = true;
        } else {
            err = "Open-Meteo : réponse illisible";
        }
    }
    // Même erreur qu'au relevé précédent (hors chiffres de mémoire) : pas de nouvelle ligne dans le journal.
    auto sansMemoire = [](const String& s) {
        int p = s.indexOf(" (mémoire");
        return p < 0 ? s : s.substring(0, p);
    };
    if (err.length() && sansMemoire(err) != sansMemoire(String(me.erreur_)))
        noyau().journal('E', "Météo, %s", err.c_str());
    snprintf(me.erreur_, sizeof(me.erreur_), "%s", err.c_str());
    me.prochain_ = millis() + (err.length() ? REESSAI : PERIODE);
    me.demande_ = false;
    me.enCours_ = false;
}

void Meteo::boucle() {
    if (nouveau_) {
        nouveau_ = false;
        if (mqtt_ && mqtt().connecte())
            mqtt().publier(mqtt().sujet("meteo/temperature"), jsonNombre1(m_.temperature), true);
    }
    if (!active() || enCours_ || WiFi.status() != WL_CONNECTED) return;
    if (noyau().econome() && !demande_) return;  // économe : seulement sur demande de l'accueil
    if (prochain_ && (int32_t)(millis() - prochain_) < 0) return;
    enCours_ = true;
    url_ =
        "http://api.open-meteo.com/v1/forecast?current=temperature_2m,weather_code,is_day&timezone=auto"
        "&latitude=" +
        lat_ + "&longitude=" + lon_;
    if (!noyau().enFond(releve)) {
        enCours_ = false;
        prochain_ = millis() + REESSAI;
    }
}

std::string Meteo::jsonEtat() const {
    bool d = disponible();
    return std::string("{\"actif\":") + jsonBool(actif_) + ",\"ville\":" + jsonTexte(ville_.c_str()) +
           ",\"lat\":" + jsonTexte(lat_.c_str()) + ",\"lon\":" + jsonTexte(lon_.c_str()) +
           ",\"mqtt\":" + jsonBool(mqtt_) + ",\"t\":" + jsonNombreOuNull(d, m_.temperature) +
           ",\"code\":" + std::to_string(d ? m_.code : -1) + ",\"jour\":" + jsonBool(m_.jour) +
           ",\"libelle\":" + jsonTexte(d ? libelleMeteo(m_.code) : "") + ",\"a\":" + std::to_string(releveA_) +
           ",\"erreur\":" + jsonTexte(erreur_) + "}";
}

static bool coordonnee(const String& s, float lim) {
    if (!s.length() || s.length() > 12) return false;
    char* e;
    float v = strtof(s.c_str(), &e);
    return *e == 0 && v >= -lim && v <= lim;
}

void Meteo::routes() {
    Web& w = web();
    w.route("/api/meteo", HTTP_GET, [this, &w] { w.json(jsonEtat()); });
    w.route("/api/meteo", HTTP_POST, [this, &w] {
        String ville = w.arg("ville"), lat = w.arg("lat"), lon = w.arg("lon");
        bool actif = w.arg("actif") == "1";
        if (ville.length() > 63) return w.erreur("nom de ville trop long");
        if ((lat.length() || lon.length() || actif) && !(coordonnee(lat, 90) && coordonnee(lon, 180)))
            return w.erreur("ville à choisir");
        Preferences& p = noyau().reglagesSocle();
        p.putBool("me_actif", actif);
        p.putBool("me_mqtt", w.arg("mqtt") != "0");
        p.putString("me_ville", ville);
        p.putString("me_lat", lat);
        p.putString("me_lon", lon);
        bool change = lat != lat_ || lon != lon_;
        lireReglages();
        if (change) aReleve_ = false;
        prochain_ = 0;
        if (mqtt().connecte()) declarerMqtt();
        noyau().journal('W', "Météo %s", actif_ ? ville_.c_str() : "désactivée");
        w.ok();
    });
    // Publique : l'accueil (même en lecture seule) demande un relevé en mode économe.
    w.route(
        "/api/meteo/accueil", HTTP_GET,
        [this, &w] {
            demander();
            w.ok();
        },
        false);
    w.route("/api/meteo/actualiser", HTTP_POST, [this, &w] {
        actualiser();
        w.ok();
    });
}

}  // namespace socle
