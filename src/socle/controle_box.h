#pragma once
#include <stdint.h>
// Que faire quand la box ne répond pas au ping ? Un ping perdu ne prouve pas une coupure : on réessaie vite, on
// relance d'abord le Wi-Fi, et on ne redémarre le module qu'après une demi-heure sans une seule réponse.
// Code pur, testé sur PC.

namespace socle {

class ControleBox {
  public:
    static const uint32_t REESSAI_MS = 120000UL;   // après un échec, contrôle toutes les 2 min
    static const uint8_t RELANCER_WIFI_APRES = 3;  // environ 4 min après le premier échec
    static const uint8_t REDEMARRER_APRES = 16;    // environ 30 min après le premier échec

    enum Action : uint8_t { RIEN, RELANCER_WIFI, REDEMARRER };

    // Résultat d'un contrôle. Rien n'est compté tant que la box n'a pas répondu une première fois.
    Action noter(bool repond) {
        if (repond) {
            arme_ = true;
            echecs_ = 0;
            return RIEN;
        }
        if (!arme_) return RIEN;
        echecs_++;
        if (echecs_ >= REDEMARRER_APRES) return REDEMARRER;
        return echecs_ == RELANCER_WIFI_APRES ? RELANCER_WIFI : RIEN;
    }
    bool arme() const { return arme_; }
    uint8_t echecs() const { return echecs_; }

  private:
    bool arme_ = false;
    uint8_t echecs_ = 0;
};

}  // namespace socle
