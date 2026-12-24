#pragma once
#include <stdint.h>
// Sur une box en WPA2/WPA3 mixte, l'ESP32 choisit toujours le WPA3 et ses trames de gestion protégées (PMF).
// Une fois connecté ainsi, on refait la connexion en WPA2 ; si la box la refuse, retour au choix automatique,
// sans nouvel essai avant un redémarrage ou un changement de réseau. Sans effet sur un réseau WPA2 simple.
// Code pur, testé sur PC.

namespace socle {

class EssaiWpa2 {
  public:
    static const uint32_t PAUSE_MS = 200;      // entre la coupure et la nouvelle connexion
    static const uint32_t DELAI_MS = 20000UL;  // au-delà, la box a refusé

    enum Action : uint8_t { RIEN, COUPER, CONNECTER, REUSSI, ABANDONNER };

    // À chaque tour. `protegee` : la connexion en cours utilise les trames protégées. `libre` : ni portail, ni
    // changement de réseau en cours.
    Action tour(bool connecte, bool protegee, bool libre, uint32_t maintenant) {
        switch (etat_) {
            case ATTENTE:
                if (!connecte || !protegee || !libre) return RIEN;
                etat_ = COUPURE;
                depuis_ = maintenant;
                return COUPER;
            case COUPURE:
                if (maintenant - depuis_ < PAUSE_MS) return RIEN;
                etat_ = CONNEXION;
                depuis_ = maintenant;
                return CONNECTER;
            case CONNEXION:
                if (connecte) {
                    etat_ = protegee ? REFUSE : ATTENTE;  // une reconnexion plus tard peut revenir en WPA3
                    return protegee ? ABANDONNER : REUSSI;
                }
                if (maintenant - depuis_ < DELAI_MS) return RIEN;
                etat_ = REFUSE;
                return ABANDONNER;
            default:
                return RIEN;
        }
    }
    bool enCours() const { return etat_ == COUPURE || etat_ == CONNEXION; }
    void nouveauReseau() { etat_ = ATTENTE; }

  private:
    enum Etat : uint8_t { ATTENTE, COUPURE, CONNEXION, REFUSE };
    Etat etat_ = ATTENTE;
    uint32_t depuis_ = 0;
};

}  // namespace socle
