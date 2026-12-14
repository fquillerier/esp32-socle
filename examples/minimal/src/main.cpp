// Exemple minimal d'appareil sur le socle : tout le socle, une route et un relevé à lui.
#include <Socle.h>

#include "webui.h"  // généré : python3 outils/assembler.py ... --entete examples/minimal/src/webui.h

static const socle::Identite ID = {"exemple", "Exemple", "0.1.0", "fquillerier/esp32-socle", "Exemple-Setup", false};

struct Releve {
    uint32_t t;
    int16_t rssi;
    uint16_t libre;
};
static socle::Historique g_hist;
static socle::StockageFichier g_fichier("/hist.bin");

void setup() {
    socle::web().route("/api/etat", HTTP_GET, [] {
        socle::web().json("{\"wifi\":{\"rssi\":" + std::to_string(socle::reseau().rssi()) + "}}");
    });
    socle::mqtt().quandConnecte([] {
        socle::mqtt().decouverte("sensor", "rssi",
                                 "{\"name\":\"Signal Wi-Fi\",\"uniq_id\":\"exemple_rssi\",\"stat_t\":\"exemple/rssi\","
                                 "\"unit_of_meas\":\"dBm\",\"dev\":" +
                                     socle::mqtt().jsonAppareil("Exemple") + "}");
    });
    socle::demarrer(ID, "0.1.0", WEBUI_GZ, sizeof(WEBUI_GZ));
    socle::historiqueFlash(g_hist, g_fichier, sizeof(Releve), 4096, 1);
    socle::noyau().chaque(300000, [] {
        Releve r{socle::noyau().epoch(), (int16_t)socle::reseau().rssi(), 0};
        if (r.t) g_hist.ajouter(&r);
        socle::mqtt().publier("exemple/rssi", std::to_string(r.rssi));
    });
}

void loop() { socle::boucle(); }
