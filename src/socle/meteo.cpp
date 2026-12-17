#include "meteo.h"

#include "json.h"
#include "mqtt.h"
#include "noyau.h"
#include "web.h"

namespace socle {

Meteo& meteo() {
    static Meteo m;
    return m;
}

void Meteo::lireReglages() {
    Preferences& p = noyau().reglagesSocle();
    actif_ = p.getBool("me_actif", false);
    ville_ = p.getString("me_ville", "");
    lat_ = p.getString("me_lat", "");
    lon_ = p.getString("me_lon", "");
}

void Meteo::demarrer() {
    noyau().reglagesSocle().remove("me_mqtt");  // réglage d'avant 0.21
    lireReglages();
    routes();
    // Capteur « Température extérieure » des versions d'avant 0.21 : configuration et valeur retenues effacées,
    // Home Assistant retire l'entité.
    mqtt().quandConnecte([] {
        Mqtt& q = mqtt();
        q.decouverte("sensor", "meteo_temperature", "");
        q.publier(q.sujet("meteo/temperature"), "", true);
    });
}

std::string Meteo::jsonEtat() const {
    return std::string("{\"actif\":") + jsonBool(actif_) + ",\"ville\":" + jsonTexte(ville_.c_str()) +
           ",\"lat\":" + jsonTexte(lat_.c_str()) + ",\"lon\":" + jsonTexte(lon_.c_str()) + "}";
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
        p.putString("me_ville", ville);
        p.putString("me_lat", lat);
        p.putString("me_lon", lon);
        lireReglages();
        noyau().journal('W', "Météo %s", actif_ ? ville_.c_str() : "désactivée");
        w.ok();
    });
}

}  // namespace socle
