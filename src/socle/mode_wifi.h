#pragma once
#include <stdint.h>
// Mode Wi-Fi face à la box : normal (802.11n) ou simplifié (802.11g, sans trames groupées). Avec certaines box, des
// paquets se perdent en mode normal malgré un signal fort : le module passe alors en mode simplifié.
// Code pur, testé sur PC.

namespace socle {

// Pertes mesurées par les contrôles de la box depuis la connexion en cours.
class QualiteLiaison {
  public:
    static const uint8_t FENETRE = 4;     // derniers contrôles regardés
    static const uint8_t PERTES_MIN = 3;  // pings perdus sur ces contrôles, dans au moins deux d'entre eux

    void vider() { n_ = 0; }
    // Vrai : les pertes durent. Un contrôle sans aucune réponse est une coupure, pas des pertes : ignoré ici.
    bool noter(uint8_t recus, uint8_t envoyes) {
        if (!recus) return false;
        perdus_[n_ % FENETRE] = recus < envoyes ? envoyes - recus : 0;
        n_ = n_ < 2 * FENETRE - 1 ? n_ + 1 : FENETRE;
        uint8_t touches = 0;
        for (uint8_t i = 0; i < nombre(); i++) touches += perdus_[i] > 0;
        return touches >= 2 && perdus() >= PERTES_MIN;
    }
    uint8_t nombre() const { return n_ < FENETRE ? n_ : FENETRE; }
    uint8_t perdus() const {
        uint8_t p = 0;
        for (uint8_t i = 0; i < nombre(); i++) p += perdus_[i];
        return p;
    }
    // Contrôles rapprochés tant que la connexion n'est pas jugée.
    bool aJuger() const { return n_ < FENETRE; }

  private:
    uint8_t perdus_[FENETRE] = {};
    uint8_t n_ = 0;
};

// Changement de mode : couper, attendre un instant, se reconnecter ; retour au mode d'avant si la box refuse.
class Bascule {
  public:
    static const uint32_t PAUSE_MS = 200;
    static const uint32_t DELAI_MS = 20000UL;

    enum Action : uint8_t { RIEN, CONNECTER, REUSSI, REFUSE };

    void lancer(uint32_t maintenant) {
        etat_ = COUPURE;
        depuis_ = maintenant;
    }
    Action tour(bool connecte, uint32_t maintenant) {
        if (etat_ == COUPURE && maintenant - depuis_ >= PAUSE_MS) {
            etat_ = CONNEXION;
            depuis_ = maintenant;
            return CONNECTER;
        }
        if (etat_ != CONNEXION) return RIEN;
        if (!connecte && maintenant - depuis_ < DELAI_MS) return RIEN;
        etat_ = REPOS;
        return connecte ? REUSSI : REFUSE;
    }
    bool enCours() const { return etat_ != REPOS; }

  private:
    enum Etat : uint8_t { REPOS, COUPURE, CONNEXION };
    Etat etat_ = REPOS;
    uint32_t depuis_ = 0;
};

}  // namespace socle
