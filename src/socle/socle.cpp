#include "socle.h"

#include <WiFi.h>

#include "https.h"
#include "json.h"
#include "maj.h"
#include "meteo.h"
#include "mqtt.h"
#include "reseau.h"
#include "sauvegarde.h"
#include "surveillance.h"
#include "web.h"

namespace socle {

static String g_titre;

const char* titre() { return g_titre.c_str(); }

void demarrer(const Identite& id, const char* versionMin, const uint8_t* appGz, size_t appTaille) {
    noyau().demarrer(id);
    g_titre = noyau().reglagesSocle().getString("titre", id.titre);
    Web& w = web();
    w.application(appGz, appTaille);
    // Public : l'accueil en lecture seule en a besoin (titre, mot de passe défini, session, météo).
    w.route(
        "/api/module", HTTP_GET,
        [&w] {
            const Identite& i = noyau().identite();
            std::string j =
                "{\"nom\":" + jsonTexte(i.nom) + ",\"titre\":" + jsonTexte(g_titre.c_str()) +
                ",\"version\":" + jsonTexte(i.version) + ",\"variante\":" + jsonTexte(i.legere ? "leger" : "complet") +
                ",\"point_acces\":" + jsonTexte(i.pointAcces) +
                ",\"uptime\":" + std::to_string(noyau().secondesDepuisDemarrage()) +
                ",\"raison\":" + jsonTexte(noyau().raisonDemarrage()) +
                ",\"demarrages\":" + std::to_string(noyau().numeroDemarrage()) +
                ",\"tas\":" + std::to_string(ESP.getFreeHeap()) +
                ",\"tas_min\":" + std::to_string(ESP.getMinFreeHeap()) +
                ",\"tas_total\":" + std::to_string(ESP.getHeapSize()) +
                ",\"bloc\":" + std::to_string(ESP.getMaxAllocHeap()) + ",\"reserve\":" + jsonBool(reserveTlsPrise()) +
                ",\"auth\":" + jsonBool(w.motDePasseDefini()) + ",\"connecte\":" + jsonBool(w.connecte()) +
                ",\"sessions\":" + std::to_string(w.sessions()) +
                ",\"wifi\":{\"ssid\":" + jsonTexte(reseau().ssid().c_str()) +
                ",\"rssi\":" + std::to_string(reseau().rssi()) + "},\"mqtt\":{\"actif\":" + jsonBool(mqtt().actif()) +
                ",\"connecte\":" + jsonBool(mqtt().connecte()) + "},\"maj\":" + maj().jsonEtat() +
                ",\"econome\":" + jsonBool(noyau().econome()) + ",\"meteo\":" + meteo().jsonEtat() + "}";
            w.json(j);
        },
        false);
    w.route("/api/econome", HTTP_POST, [&w] {
        noyau().definirEconome(w.arg("on") == "1");
        w.ok();
    });
    w.route("/api/titre", HTTP_POST, [&w] {
        String t = w.arg("t");
        t.trim();
        if (!t.length() || t.length() > 31) return w.erreur("nom de 1 à 31 caractères");
        g_titre = t;
        noyau().reglagesSocle().putString("titre", t);
        w.ok();
    });
    prendreReserveTls();  // tôt : la mémoire est encore d'un seul tenant
    maj().demarrer(versionMin);
    mqtt().demarrer();
    meteo().demarrer();
    sauvegarde().demarrer();
    reseau().demarrer();
}

void boucle() {
    noyau().boucle();
    reseau().boucle();
    web().boucle();
    maj().boucle();
    mqtt().boucle();
    meteo().boucle();
    surveillance().boucle();
}

}  // namespace socle
