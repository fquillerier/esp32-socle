#pragma once
// Réseau Wi-Fi du socle (repris du spa).
//
// - Premier démarrage, ou réseau introuvable : point d'accès de configuration (nom : Identite::pointAcces), pour
//   choisir le réseau depuis un téléphone. Aucun mot de passe Wi-Fi dans le code. Contrairement au spa, le
//   portail ne bloque pas le programme : l'appareil continue de fonctionner (la radio des radiateurs, par
//   exemple) et le module réessaie seul son réseau.
// - Nom réseau Identite::nom (.local) ; quand plusieurs bornes ont le même nom, la plus forte est choisie.
// - API : GET /api/wifi (connexion, dernière recherche, dernier changement), POST /api/wifi/scan,
//   POST /api/wifi/connect?ssid=&pass= (en cas d'échec en 25 s, retour sur l'ancien réseau),
//   POST /api/wifi/oublier (efface le réseau et redémarre sur le point d'accès).

#include <Arduino.h>

#include <functional>
#include <string>

#include "essai_wpa2.h"
#include "mode_wifi.h"

namespace socle {

class Reseau {
  public:
    void demarrer();
    void boucle();

    bool connecte() const;
    int rssi() const;
    String ssid() const;
    String ip() const;
    // Qualité du signal en mots : excellent, bon, moyen, faible, très faible.
    static const char* qualite(int rssi);
    std::string jsonEtat() const;
    // Mode simplifié (802.11g) : demandé par la surveillance quand les pertes durent, gardé pour ce réseau. Faux si
    // le module y est déjà ou si la box l'a refusé.
    bool simplifier();
    bool simple() const { return simple_; }
    // Appelée à chaque (re)connexion.
    void quandConnecte(std::function<void()> f) { quandConnecte_ = f; }

  private:
    struct Point {
        String ssid, bssid;
        int8_t rssi;
        uint8_t canal;
        bool ouvert;
    };
    static const int MAX_POINTS = 30;
    void fin(bool ok, const String& message);
    void portail(bool ouvrir);
    void lancerMdns(uint32_t maintenant);
    bool passerEnWpa2(bool connecte, uint32_t maintenant);
    bool changerMode(bool connecte, uint32_t maintenant);
    void reglerMode(bool simple);
    void routes();

    Point points_[MAX_POINTS];
    int npoints_ = 0;
    bool recherche_ = false;
    uint32_t rechercheA_ = 0;  // heure Unix de la dernière recherche
    uint32_t rechercheMs_ = 0;
    bool rechercheEchec_ = false;
    // Changement de réseau : 0 rien, 1 en attente, 2 connexion au nouveau, 3 retour à l'ancien
    uint8_t travail_ = 0;
    uint32_t travailMs_ = 0;
    String nouveauSsid_, nouveauMdp_, ancienSsid_, ancienMdp_;
    String dernier_;
    bool dernierOk_ = true;
    uint32_t dernierA_ = 0;
    bool etaitConnecte_ = false;
    EssaiWpa2 wpa2_;
    Bascule bascule_;
    bool simple_ = false, simpleRefuse_ = false;
    String reseauSimple_;  // réseau à joindre en mode simplifié (enregistré)
    bool mdnsOk_ = false, mdnsEchec_ = false;
    uint32_t mdnsMs_ = 0;
    bool portailOuvert_ = false;
    uint32_t portailMs_ = 0, essaiMs_ = 0;
    std::function<void()> quandConnecte_;
};

Reseau& reseau();

}  // namespace socle
