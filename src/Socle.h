#pragma once
// esp32-socle : socle commun des modules ESP32 (spa, radiateurs, ...).
// Briques : noyau (identité, journal, heure, réglages, tâches), textes, réseau Wi-Fi, serveur web, mise à jour ; à
// venir : MQTT / Home Assistant, historique, interface.

#include "socle/automate.h"
#include "socle/ha.h"
#include "socle/historique.h"
#include "socle/historique_flash.h"
#include "socle/journal.h"
#include "socle/json.h"
#include "socle/maj.h"
#include "socle/memoire.h"
#include "socle/meteo.h"
#include "socle/mqtt.h"
#include "socle/noyau.h"
#include "socle/reseau.h"
#include "socle/sauvegarde.h"
#include "socle/socle.h"
#include "socle/surveillance.h"
#include "socle/textes.h"
#include "socle/version.h"
#include "socle/web.h"
