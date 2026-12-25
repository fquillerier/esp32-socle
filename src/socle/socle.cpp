#include "socle.h"

#include <WiFi.h>

#include "automate.h"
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
    // Public : l'accueil en lecture seule en a besoin (titre, mot de passe défini, session, lieu de la météo).
    w.route(
        "/api/module", HTTP_GET,
        [&w] {
            const Identite& i = noyau().identite();
            // Mémoire : celle des données courantes. Les mesures de ESP.* comptent en plus environ 41 Ko réservés au
            // code.
            std::string j = "{\"nom\":" + jsonTexte(i.nom) + ",\"titre\":" + jsonTexte(g_titre.c_str()) +
                            ",\"version\":" + jsonTexte(i.version) + ",\"variante\":" + jsonTexte("complet") +
                            ",\"point_acces\":" + jsonTexte(i.pointAcces) +
                            ",\"uptime\":" + std::to_string(noyau().secondesDepuisDemarrage()) +
                            ",\"raison\":" + jsonTexte(noyau().raisonDemarrage()) +
                            ",\"demarrages\":" + std::to_string(noyau().numeroDemarrage()) +
                            ",\"tas\":" + std::to_string(heap_caps_get_free_size(MALLOC_CAP_DEFAULT)) +
                            ",\"tas_min\":" + std::to_string(heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT)) +
                            ",\"tas_total\":" + std::to_string(heap_caps_get_total_size(MALLOC_CAP_DEFAULT)) +
                            ",\"bloc\":" + std::to_string(heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT)) +
                            ",\"auth\":" + jsonBool(w.motDePasseDefini()) + ",\"connecte\":" + jsonBool(w.connecte()) +
                            ",\"sessions\":" + std::to_string(w.sessions()) +
                            ",\"wifi\":{\"ssid\":" + jsonTexte(reseau().ssid().c_str()) +
                            ",\"rssi\":" + std::to_string(reseau().rssi()) +
                            ",\"qualite\":" + jsonTexte(Reseau::qualite(reseau().rssi())) +
                            "},\"mqtt\":{\"actif\":" + jsonBool(mqtt().actif()) +
                            ",\"connecte\":" + jsonBool(mqtt().connecte()) + ",\"echange\":" + mqtt().jsonEchange() +
                            "},\"production\":" + (i.modeProduction ? jsonBool(noyau().productionReglee()) : "null") +
                            ",\"maj\":" + maj().jsonEtat() + ",\"meteo\":" + meteo().jsonEtat() + "}";
            w.json(j);
        },
        false);
    // Mode production : seuls restent le réseau, MQTT, la mise à jour et le journal. Pris en compte au redémarrage.
    if (noyau().identite().modeProduction)
        w.route("/api/production", HTTP_POST, [&w] {
            bool actif = w.arg("actif") == "1";
            if (actif && !mqtt().connecte()) return w.erreur("Home Assistant doit être connecté");
            activerProduction(actif, "Application");
            w.ok();
        });
    if (!noyau().production()) {
        w.route("/api/titre", HTTP_POST, [&w] {
            String t = w.arg("t");
            t.trim();
            if (!t.length() || t.length() > 31) return w.erreur("nom de 1 à 31 caractères");
            g_titre = t;
            noyau().reglagesSocle().putString("titre", t);
            w.ok();
        });
        // Durée des étapes de la boucle (dépannage).
        w.route("/api/boucle", HTTP_GET, [&w] {
            Automate& a = automate();
            std::string j = "{\"tours\":" + std::to_string(a.tours()) + ",\"etapes\":[";
            for (size_t i = 0; i < a.nombre(); i++) {
                const Automate::Etape& e = a.etape(i);
                j += (i ? ",{\"nom\":" : "{\"nom\":") + jsonTexte(e.nom) + ",\"max_ms\":" + std::to_string(e.maxMs) +
                     ",\"lentes\":" + std::to_string(e.lentes) + "}";
            }
            w.json(j + "]}");
        });
    }
    maj().demarrer(versionMin);
    if (!maj().enInstallation()) {
        mqtt().demarrer();
        meteo().demarrer();
        if (!noyau().production()) sauvegarde().demarrer();
    }
    reseau().demarrer();

    Automate& a = automate();
    a.quandEtape(etapeEnCours);
    a.quandLente([](const Automate::Etape& e, uint32_t ms, const char* detail) {
        noyau().journal('W', "Boucle : étape « %s » longue, %lu,%lu s%s%s", e.nom, (unsigned long)(ms / 1000),
                        (unsigned long)(ms % 1000 / 100), detail[0] ? " · " : "", detail);
    });
    a.ajouter("tâches planifiées", [] { noyau().boucle(); });
    a.ajouter("réseau", [] { reseau().boucle(); });
    a.ajouter("page web", [] { web().boucle(); });
    a.ajouter("mise à jour", [] { maj().boucle(); });
    a.ajouter("MQTT", [] { mqtt().boucle(); });
    a.ajouter("surveillance", [] { surveillance().boucle(); });
}

void activerProduction(bool actif, const char* qui) {
    if (actif == noyau().productionReglee()) return;
    noyau().reglerProduction(actif);
    noyau().journal('W', "%s : mode production %s, redémarrage", qui, actif ? "activé" : "quitté");
    noyau().redemarrer(actif ? "mode production activé" : "mode production quitté", 1500);
}

void etape(const char* nom, std::function<void()> travail, uint32_t periodeMs) {
    if (!automate().ajouter(nom, travail, periodeMs)) noyau().journal('E', "trop d'étapes dans la boucle (%s)", nom);
}

void boucle() {
    automate().tour();
    noyau().vivant();  // un tour complet, et lui seul, réarme le chien de garde
}

}  // namespace socle
