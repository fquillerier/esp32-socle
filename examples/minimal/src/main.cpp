// Exemple minimal d'appareil sur le socle.
#include <Socle.h>

static const socle::Identite ID = {"exemple", "Exemple", "0.1.0", "fquillerier/esp32-socle", "Exemple-Setup", false};

void setup() {
    socle::noyau().demarrer(ID);
    socle::noyau().chaque(60000, [] { socle::noyau().journal('S', "toujours là (%lu s)", millis() / 1000); });
}

void loop() { socle::noyau().boucle(); }
