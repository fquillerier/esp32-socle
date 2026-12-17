#pragma once

// Météo extérieure, comme le spa : c'est le navigateur qui lit la température chez Open-Meteo (sans clé ni
// compte) et l'affiche sur l'accueil. Le module ne garde que le lieu choisi, pour que tous les téléphones
// partagent le même réglage : aucune requête, aucune tâche, rien dans l'historique ni dans Home Assistant.
//
// Réglages (socle) : me_actif, me_ville, me_lat, me_lon. Le téléphone cherche la ville (géocodage Open-Meteo)
// et envoie nom et coordonnées.
// API : GET /api/meteo, POST /api/meteo?actif=&ville=&lat=&lon=.
// MQTT : l'ancien capteur « Température extérieure » (avant 0.21) est retiré de Home Assistant à la connexion.

#include <Arduino.h>

#include <string>

namespace socle {

class Meteo {
  public:
    void demarrer();
    std::string jsonEtat() const;

  private:
    void routes();
    void lireReglages();
    bool actif_ = false;
    String ville_, lat_, lon_;
};

Meteo& meteo();

}  // namespace socle
