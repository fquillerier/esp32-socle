#pragma once
// Démarrage de tout le socle en une fois, dans le bon ordre, et sa boucle.
//
//   void setup() { socle::demarrer(IDENTITE, "1.0.0", WEBUI_GZ, sizeof(WEBUI_GZ)); ...appareil... }
//   void loop()  { socle::boucle(); }
//
// L'appareil ajoute ses étapes à la boucle après demarrer() : socle::etape("radio", [] { ... });
// Règles d'une étape : un petit morceau de travail puis rendre la main ; jamais d'attente (delay, réponse du réseau) ;
// ce qui dure passe par noyau().enFond() ou avance d'un pas à chaque tour ; fichiers lus et écrits par blocs. Une étape
// de plus de 0,5 s est notée au journal ; au-delà du chien de garde (30 s pour un tour), le module redémarre.
//
// Ajoute GET /api/module (état du module pour l'en-tête et Plus) et POST /api/titre?t= (nom affiché).

#include <stddef.h>
#include <stdint.h>

#include <functional>

#include "noyau.h"

namespace socle {

void demarrer(const Identite& id, const char* versionMin, const uint8_t* appGz, size_t appTaille);
void boucle();
// Passe en mode production ou en sort (noyau().production()) : le module redémarre. `qui` : pour le journal.
void activerProduction(bool actif, const char* qui);
// Ajoute une étape à la boucle (nom : texte constant) ; periodeMs = 0 : à chaque tour.
void etape(const char* nom, std::function<void()> travail, uint32_t periodeMs = 0);
// Nom affiché en haut de l'application (réglable ; par défaut Identite::titre).
const char* titre();

}  // namespace socle
