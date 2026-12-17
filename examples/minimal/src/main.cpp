// Exemple minimal d'appareil sur le socle : tout le socle, une route et un relevé à lui.
#include <Socle.h>

#include "webui.h"  // généré : python3 outils/assembler.py ... --entete examples/minimal/src/webui.h

static const socle::Identite ID = {"exemple", "Exemple", "0.1.0", "fquillerier/esp32-socle", "Exemple-Setup", nullptr};

struct Releve {
    uint32_t t;
    int16_t rssi;
    int16_t ext;  // température extérieure en 0,1 °C (météo du socle), INT16_MIN si inconnue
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
    socle::historiqueFlash(g_hist, g_fichier, sizeof(Releve), 4096, 2);
    socle::noyau().chaque(300000, [] {
        Releve r{socle::noyau().epoch(), (int16_t)socle::reseau().rssi(),
                 socle::meteo().disponible() ? (int16_t)lroundf(socle::meteo().temperature() * 10) : INT16_MIN};
        if (r.t) g_hist.ajouter(&r);
        socle::mqtt().publier("exemple/rssi", std::to_string(r.rssi));
    });
}

void loop() { socle::boucle(); }
