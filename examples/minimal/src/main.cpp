// Exemple minimal d'appareil sur le socle : réseau, serveur web, une route à lui.
#include <Socle.h>

static const socle::Identite ID = {"exemple", "Exemple", "0.1.0", "fquillerier/esp32-socle", "Exemple-Setup", false};

void setup() {
    socle::noyau().demarrer(ID);
    socle::web().route("/api/etat", HTTP_GET, [] {
        socle::web().json("{\"version\":\"0.1.0\",\"wifi\":" + socle::reseau().jsonEtat() + "}");
    });
    socle::maj().demarrer("0.1.0");
    socle::mqtt().quandConnecte([] {
        socle::mqtt().decouverte("sensor", "rssi",
                                 "{\"name\":\"Signal Wi-Fi\",\"uniq_id\":\"exemple_rssi\",\"stat_t\":\"exemple/rssi\","
                                 "\"unit_of_meas\":\"dBm\",\"dev\":" +
                                     socle::mqtt().jsonAppareil("Exemple") + "}");
    });
    socle::mqtt().demarrer();
    socle::reseau().demarrer();
}

void loop() {
    socle::noyau().boucle();
    socle::reseau().boucle();
    socle::web().boucle();
    socle::maj().boucle();
    socle::mqtt().boucle();
}
