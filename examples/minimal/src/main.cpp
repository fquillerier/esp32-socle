// Exemple minimal d'appareil sur le socle : tout le socle, une route et un relevé à lui.
#include <Socle.h>

#include "webui.h"  // généré : python3 outils/assembler.py ... --entete examples/minimal/src/webui.h

static const socle::Identite ID = {"exemple", "Exemple", "0.1.0", "fquillerier/esp32-socle", "Exemple-Setup", nullptr, true};

struct Releve {
    uint32_t t;
    int16_t rssi;
};
static socle::Historique g_hist;
static socle::HaModule g_ha("", true);
static socle::StockageFichier g_fichier("/hist.bin");

void setup() {
    socle::web().route("/api/etat", HTTP_GET, [] {
        socle::web().json("{\"wifi\":{\"rssi\":" + std::to_string(socle::reseau().rssi()) + "}}");
    });
    // Historique des dernières 24 h pour la courbe commune : {"maintenant":minute,"s":[[minute,rssi],…]}
    socle::web().route(
        "/api/historique", HTTP_GET,
        [] {
            uint32_t maintenant = socle::noyau().epoch() / 60;
            socle::web().fluxJson([maintenant](socle::Web::Flux& j) {
                j.f("{\"maintenant\":%lu,\"s\":[", (unsigned long)maintenant);
                bool premier = true;
                g_hist.parcourir(maintenant > 1440 ? (maintenant - 1440) * 60 : 0, [&](const uint8_t* e) {
                    Releve r;
                    memcpy(&r, e, sizeof(r));
                    j.f("%s[%lu,%d]", premier ? "" : ",", (unsigned long)(r.t / 60), r.rssi);
                    premier = false;
                });
                j += "]}";
            });
        },
        false);
    g_ha.abonner();
    socle::mqtt().quandConnecte([] {
        g_ha.decouverte(socle::mqtt().jsonAppareil("Exemple"));
        g_ha.etats("Exemple");
        socle::mqtt().decouverte("sensor", "rssi",
                                 "{\"name\":\"Signal Wi-Fi\",\"uniq_id\":\"exemple_rssi\",\"stat_t\":\"exemple/rssi\","
                                 "\"unit_of_meas\":\"dBm\",\"dev\":" +
                                     socle::mqtt().jsonAppareil("Exemple") + "}");
    });
    socle::demarrer(ID, "0.1.0", WEBUI_GZ, sizeof(WEBUI_GZ));
    if (socle::maj().enInstallation()) return;  // mise à jour en cours : toute la mémoire pour elle
    socle::historiqueFlash(g_hist, g_fichier, sizeof(Releve), 4096, 2);
    socle::noyau().chaque(300000, [] {
        Releve r{socle::noyau().epoch(), (int16_t)socle::reseau().rssi()};
        if (r.t) g_hist.ajouter(&r);
        socle::mqtt().publier("exemple/rssi", std::to_string(r.rssi));
    });
    socle::etape(
        "alertes",
        [] {
            if (socle::mqtt().connecte()) g_ha.alertes();
        },
        1000);
}

void loop() { socle::boucle(); }
