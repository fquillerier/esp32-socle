#pragma once
// Démarrage de tout le socle en une fois, dans le bon ordre, et sa boucle.
//
//   void setup() { socle::demarrer(IDENTITE, "1.0.0", WEBUI_GZ, sizeof(WEBUI_GZ)); ...appareil... }
//   void loop()  { socle::boucle(); ...appareil... }
//
// Ajoute GET /api/module (état du module pour l'en-tête et Plus) et POST /api/titre?t= (nom affiché).

#include <stddef.h>
#include <stdint.h>

#include "noyau.h"

namespace socle {

void demarrer(const Identite& id, const char* versionMin, const uint8_t* appGz, size_t appTaille);
void boucle();
// Nom affiché en haut de l'application (réglable ; par défaut Identite::titre).
const char* titre();

}  // namespace socle
