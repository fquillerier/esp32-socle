#include "historique.h"

#include <string.h>

namespace socle {

static const uint32_t MAGIE = 0x32545348UL;  // "HST2"

bool Historique::ouvrir(Stockage* s, size_t tailleEnreg, uint32_t capacite, uint16_t version) {
    s_ = s;
    taille_ = tailleEnreg;
    cap_ = capacite;
    version_ = version;
    nAttente_ = 0;
    if (!s_ || taille_ < 4 || taille_ > TAILLE_MAX || !cap_) return false;
    Entete e{};
    bool ok = s_->lire(0, &e, sizeof(e)) && e.magie == MAGIE && e.version == version_ && e.taille == taille_ &&
              e.capacite == cap_ && e.tete < cap_ && e.nombre <= cap_;
    if (ok) {
        tete_ = e.tete;
        nombre_ = e.nombre;
        return true;
    }
    tete_ = nombre_ = 0;  // nouveau, abîmé ou format changé : on repart de zéro
    s_->vider(sizeof(Entete) + (size_t)cap_ * taille_);
    return ecrireEntete();
}

bool Historique::ecrireEntete() {
    Entete e{MAGIE, version_, (uint16_t)taille_, cap_, tete_, nombre_};
    return s_->ecrire(0, &e, sizeof(e));
}

void Historique::ajouter(const void* enreg) {
    if (!s_) return;
    if (nAttente_ >= EN_ATTENTE_MAX) ecrire();
    memcpy(attente_[nAttente_++], enreg, taille_);
}

bool Historique::ecrire() {
    if (!s_ || !nAttente_) return true;
    bool ok = true;
    for (size_t i = 0; i < nAttente_; i++) {
        ok &= s_->ecrire(sizeof(Entete) + (size_t)tete_ * taille_, attente_[i], taille_);
        tete_ = (tete_ + 1) % cap_;
        if (nombre_ < cap_) nombre_++;
    }
    nAttente_ = 0;
    return ecrireEntete() && ok;
}

void Historique::parcourir(uint32_t depuis, const std::function<void(const uint8_t*)>& f) {
    if (!s_) return;
    uint8_t e[TAILLE_MAX];
    uint32_t debut = (tete_ + cap_ - nombre_) % cap_;
    for (uint32_t k = 0; k < nombre_; k++) {
        if (!s_->lire(sizeof(Entete) + (size_t)((debut + k) % cap_) * taille_, e, taille_)) continue;
        uint32_t t;
        memcpy(&t, e, 4);
        if (t >= depuis) f(e);
    }
    for (size_t i = 0; i < nAttente_; i++) {
        uint32_t t;
        memcpy(&t, attente_[i], 4);
        if (t >= depuis) f(attente_[i]);
    }
}

}  // namespace socle
