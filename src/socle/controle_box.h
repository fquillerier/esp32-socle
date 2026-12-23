#pragma once
#include <stdint.h>
// Que faire selon les pings de la box ? Un ping perdu ne prouve pas une coupure : on réessaie vite, on relance
// d'abord le Wi-Fi (aussi quand la majorité des pings se perd : le 23/12, le module était injoignable alors que la
// box lui répondait encore par moments), et on ne redémarre qu'après une demi-heure sans une seule réponse.
// Code pur, testé sur PC.

namespace socle {

class ControleBox {
  public:
    static const uint8_t PINGS = 5;                // par contrôle
    static const uint8_t REPONSES_MIN = 3;         // en dessous : liaison mauvaise
    static const uint32_t REESSAI_MS = 120000UL;   // après un mauvais contrôle, un autre toutes les 2 min
    static const uint8_t RELANCER_WIFI_APRES = 3;  // mauvais contrôles de suite, environ 4 min
    static const uint32_t ENTRE_RELANCES_MS =
        30 * 60000UL;                            // une box qui ignore les pings ne coupe pas le Wi-Fi en boucle
    static const uint8_t REDEMARRER_APRES = 16;  // contrôles de suite sans aucune réponse, environ 30 min

    enum Action : uint8_t { RIEN, RELANCER_WIFI, REDEMARRER };

    // Nombre de réponses d'un contrôle. Rien n'est compté tant que la box n'a pas répondu une première fois.
    Action noter(uint8_t recus, uint32_t maintenant) {
        if (recus) arme_ = true;
        if (!arme_) return RIEN;
        sansReponse_ = recus ? 0 : sansReponse_ + 1;
        if (recus >= REPONSES_MIN) {
            mauvais_ = 0;
            return RIEN;
        }
        if (mauvais_ < 255) mauvais_++;
        if (sansReponse_ >= REDEMARRER_APRES) return REDEMARRER;
        if (mauvais_ < RELANCER_WIFI_APRES || (relance_ && maintenant - relanceMs_ < ENTRE_RELANCES_MS)) return RIEN;
        relance_ = true;
        relanceMs_ = maintenant;
        return RELANCER_WIFI;
    }
    bool arme() const { return arme_; }
    uint8_t mauvais() const { return mauvais_; }

  private:
    bool arme_ = false, relance_ = false;
    uint8_t sansReponse_ = 0, mauvais_ = 0;
    uint32_t relanceMs_ = 0;
};

}  // namespace socle
