#include "meteo.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "json.h"
#include "mqtt.h"
#include "noyau.h"
#include "web.h"

namespace socle {

static const uint32_t PERIODE = 30UL * 60 * 1000, REESSAI = 5UL * 60 * 1000, PREMIER = 20000;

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
    lireReglages();
    prochain_ = PREMIER;
    routes();
    mqtt().quandConnecte([this] { declarerMqtt(); });
}

bool Meteo::disponible() const { return aReleve_ && millis() - releveMs_ < 2UL * 3600 * 1000; }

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

// Relevé dans une tâche à part : une requête lente ne retarde jamais la boucle de l'appareil (radio).
void Meteo::tache(void*) {
    Meteo& me = meteo();
    WiFiClientSecure client;
    client.setInsecure();  // donnée publique, non sensible
    client.setTimeout(10);
    HTTPClient http;
    http.setTimeout(10000);
    String err;
    if (!http.begin(client, me.url_)) {
        err = "adresse impossible à ouvrir";
    } else {
        int code = http.GET();
        if (code != 200) {
            err = code < 0 ? String("Open-Meteo injoignable") : "Open-Meteo a répondu " + String(code);
        } else {
            MeteoActuelle m;
            if (lireOpenMeteo(http.getString().c_str(), m)) {
                me.m_ = m;
                me.releveA_ = noyau().epoch();
                me.releveMs_ = millis();
                me.aReleve_ = true;
                me.nouveau_ = true;
            } else {
                err = "réponse illisible";
            }
        }
        http.end();
    }
    if (err.length() && err != me.erreur_) noyau().journal('E', "Météo : %s", err.c_str());
    snprintf(me.erreur_, sizeof(me.erreur_), "%s", err.c_str());
    me.prochain_ = millis() + (err.length() ? REESSAI : PERIODE);
    me.enCours_ = false;
    vTaskDelete(nullptr);
}

void Meteo::boucle() {
    if (nouveau_) {
        nouveau_ = false;
        if (mqtt_ && mqtt().connecte())
            mqtt().publier(mqtt().sujet("meteo/temperature"), jsonNombre1(m_.temperature), true);
    }
    if (!active() || enCours_ || WiFi.status() != WL_CONNECTED) return;
    if (prochain_ && (int32_t)(millis() - prochain_) < 0) return;
    enCours_ = true;
    url_ =
        "https://api.open-meteo.com/v1/forecast?current=temperature_2m,weather_code,is_day&timezone=auto"
        "&latitude=" +
        lat_ + "&longitude=" + lon_;
    if (xTaskCreatePinnedToCore(tache, "meteo", 8192, nullptr, 1, nullptr, 0) != pdPASS) {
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
    w.route("/api/meteo/actualiser", HTTP_POST, [this, &w] {
        actualiser();
        w.ok();
    });
}

}  // namespace socle
