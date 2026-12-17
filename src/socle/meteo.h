#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
// Météo extérieure : le module lit lui-même la température chez Open-Meteo (lecture sortante HTTPS, sans clé
// ni compte, aucune ouverture vers l'extérieur), toutes les 30 min, pour l'afficher, la garder dans l'historique
// de l'appareil et l'envoyer à Home Assistant.
//
// Réglages (socle) : me_actif, me_ville, me_lat, me_lon, me_mqtt. Le téléphone cherche la ville (géocodage
// Open-Meteo) et envoie nom et coordonnées.
// API : GET /api/meteo, POST /api/meteo?actif=&ville=&lat=&lon=&mqtt=, POST /api/meteo/actualiser.
// MQTT : capteur « Température extérieure », sujet <nom>/meteo/temperature (retenu).

#include <Arduino.h>

#include <string>

#include "meteo_lecture.h"

namespace socle {

class Meteo {
  public:
    void demarrer();
    void boucle();
    bool active() const { return actif_ && lat_.length(); }
    // Vrai si une température de moins de 2 h est connue.
    bool disponible() const;
    float temperature() const { return m_.temperature; }
    int code() const { return m_.code; }
    bool jour() const { return m_.jour; }
    uint32_t releveA() const { return releveA_; }  // epoch du dernier relevé réussi
    std::string jsonEtat() const;
    void actualiser() { prochain_ = 0; }
    // Mode économe : relevé demandé par l'ouverture de l'accueil, au plus un toutes les 15 min.
    void demander();

  private:
    void routes();
    void lireReglages();
    void declarerMqtt();
    static void tache(void*);
    static void releve();
    TaskHandle_t tache_ = nullptr;  // créée une fois, réveillée à chaque relevé
    bool actif_ = false, mqtt_ = true;
    String ville_, lat_, lon_;
    MeteoActuelle m_;
    uint32_t releveA_ = 0, releveMs_ = 0, prochain_ = 0;
    volatile bool enCours_ = false, nouveau_ = false, demande_ = false;
    uint32_t demandeMs_ = 0;
    bool aReleve_ = false;
    char erreur_[200] = "";
    String url_;  // préparée avant la tâche (les réglages peuvent changer pendant)
};

Meteo& meteo();

}  // namespace socle
