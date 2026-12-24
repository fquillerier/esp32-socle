#pragma once
#include <stdint.h>
// Reprise d'un téléchargement coupé : à refaire tant qu'il avance, abandon s'il n'avance plus.
// Code pur, testé sur PC.

namespace socle {

class Reprise {
  public:
    static const uint8_t SANS_PROGRES = 5;  // coupures de suite sans un octet de plus
    static const uint8_t TOTAL = 30;

    // Après une coupure à `fait` octets : vrai s'il faut reprendre.
    bool encore(int fait) {
        if (fait > fait_) {
            fait_ = fait;
            deSuite_ = 0;
        }
        deSuite_++;
        total_++;
        return deSuite_ <= SANS_PROGRES && total_ <= TOTAL;
    }
    uint8_t total() const { return total_; }

  private:
    int fait_ = 0;
    uint8_t deSuite_ = 0, total_ = 0;
};

}  // namespace socle
