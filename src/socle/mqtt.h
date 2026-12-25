#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
// MQTT et Home Assistant (découverte automatique), chiffré (TLS, port 8883) ou non.
//
// Réglé dans l'application (Plus › Home Assistant), jamais dans le code. La connexion tourne dans sa propre
// tâche : un serveur injoignable (attente de plusieurs secondes) ne bloque jamais la boucle de l'appareil.
// Trois liaisons, selon les réglages : simple ou chiffrée (serveur sur le même réseau, certificat non vérifié), ou,
// chiffrée sur le port 443, par un tunnel web (Cloudflare) : MQTT dans un WebSocket, certificat vérifié.
// L'appareil publie et reçoit par files d'attente ; les commandes reçues lui sont remises dans sa boucle.
//
// Sujets : <nom>/status ("online" / "offline", message de dernière volonté), les états de l'appareil sous
// <nom>/..., la découverte sous <prefixe>/<composant>/<nom>/<objet>/config (prefixe : "homeassistant").
// API : GET /api/mqtt, POST /api/mqtt?actif=&hote=&port=&util=&mdp=&tls=&prefixe= (mdp vide : inchangé).

#include <Arduino.h>

#include <functional>
#include <string>
#include <vector>

namespace socle {

class Mqtt {
  public:
    using Reception = std::function<void(const std::string& sujet, const std::string& message)>;

    void demarrer();
    void boucle();  // remet les messages reçus et appelle quandConnecte (dans la boucle de l'appareil)

    bool actif() const { return actif_; }
    bool connecte() const { return connecte_; }
    // Sujet sous le nom de l'appareil : sujet("piece/0") donne "lvi/piece/0".
    std::string sujet(const char* suite) const;
    std::string sujetDisponibilite() const { return sujet("status"); }
    // Bloc "dev" de la découverte (identifiant, nom, fabricant, modèle, version).
    std::string jsonAppareil(const char* modele) const;
    // Publie la configuration d'une entité ; `config` vide l'efface dans Home Assistant.
    void decouverte(const char* composant, const std::string& objet, const std::string& config);

    // Publication (mise en file, envoyée par la tâche MQTT). Faux si la file est pleine.
    bool publier(const std::string& sujet, const std::string& message, bool retenu = false);
    // Vrai quand tout est envoyé : à attendre entre deux séries de messages, pour ne pas les empiler en mémoire.
    bool fileVide() const;
    // Abonnement (refait à chaque reconnexion) ; `rappel` est appelé dans la boucle de l'appareil.
    void abonner(const std::string& sujet, Reception rappel);
    // Appelées dans la boucle à chaque (re)connexion : le moment de publier la découverte et les états.
    // Plusieurs possibles (l'appareil, la météo du socle…).
    void quandConnecte(std::function<void()> f) { quandConnecte_.push_back(f); }

    // Change à chaque enregistrement des réglages : le serveur n'est peut-être plus le même.
    uint32_t reglages() const { return reglages_; }

    std::string jsonEtat() const;
    std::string jsonEchange() const;  // secondes depuis le dernier message envoyé, null : aucun depuis le démarrage

  private:
    static void tache(void* arg);
    void echec(const String& e);
    void lireReglages();
    void routes();

    bool actif_ = false, tls_ = true;
    TaskHandle_t tache_ = nullptr;
    void demarrerTache();
    String hote_, util_, mdp_, prefixe_ = "homeassistant";
    uint16_t port_ = 8883;
    volatile bool connecte_ = false, reconnecte_ = false, relire_ = false, resabonner_ = false;
    String erreur_;
    volatile uint32_t echangeMs_ = 0;  // dernier message envoyé (millis), 0 : aucun
    uint32_t reglages_ = 0;
    std::vector<std::function<void()>> quandConnecte_;
};

Mqtt& mqtt();

}  // namespace socle
