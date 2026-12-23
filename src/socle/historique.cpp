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
    s_->vider(tailleFichier(taille_, cap_));
    return ecrireEntete();
}

bool Historique::ecrireEntete() {
    Entete e{MAGIE, version_, (uint16_t)taille_, cap_, tete_, nombre_};
    return s_->ecrire(0, &e, sizeof(e));
}

size_t Historique::tailleFichier(size_t tailleEnreg, uint32_t capacite) {
    return sizeof(Entete) + (size_t)capacite * tailleEnreg;
}

void Historique::ajouter(const void* enreg) {
    if (!s_) return;
    if (nAttente_ >= EN_ATTENTE_MAX && !ecrire()) {
        // Écriture impossible et file pleine : le plus ancien laisse sa place (jamais de mémoire en plus).
        memmove(attente_[0], attente_[1], (EN_ATTENTE_MAX - 1) * TAILLE_MAX);
        nAttente_ = EN_ATTENTE_MAX - 1;
        perdus_++;
    }
    memcpy(attente_[nAttente_++], enreg, taille_);
}

bool Historique::ecrire() {
    if (!s_ || !nAttente_) return true;
    // Les enregistrements vont aux places qui suivent la tête ; la tête et le nombre n'avancent qu'une fois tout écrit,
    // en-tête compris. Un échec laisse le fichier lisible tel qu'avant et les enregistrements en attente.
    uint32_t tete = tete_, nombre = nombre_;
    for (size_t i = 0; i < nAttente_; i++) {
        if (!s_->ecrire(sizeof(Entete) + (size_t)tete * taille_, attente_[i], taille_)) return false;
        tete = (tete + 1) % cap_;
        if (nombre < cap_) nombre++;
    }
    Entete e{MAGIE, version_, (uint16_t)taille_, cap_, tete, nombre};
    if (!s_->ecrire(0, &e, sizeof(e))) return false;
    tete_ = tete;
    nombre_ = nombre;
    nAttente_ = 0;
    return true;
}

void Historique::parcourir(uint32_t depuis, const std::function<void(const uint8_t*)>& f) {
    if (!s_) return;
    // 0.28.1 : lecture par paquets. Chaque lire() rouvre le fichier (environ 20 ms sur le spa) : un par relevé bloquait
    // le module 2 à 7 s pour 300 relevés.
    uint8_t e[512];
    const uint32_t parPaquet = sizeof(e) / taille_;
    uint32_t debut = (tete_ + cap_ - nombre_) % cap_;
    for (uint32_t k = 0; k < nombre_;) {
        uint32_t place = (debut + k) % cap_;
        uint32_t n = nombre_ - k < parPaquet ? nombre_ - k : parPaquet;
        if (n > cap_ - place) n = cap_ - place;  // fin du fichier : la suite est au début
        k += n;
        if (!s_->lire(sizeof(Entete) + (size_t)place * taille_, e, n * taille_)) continue;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t t;
            memcpy(&t, e + i * taille_, 4);
            if (t >= depuis) f(e + i * taille_);
        }
    }
    for (size_t i = 0; i < nAttente_; i++) {
        uint32_t t;
        memcpy(&t, attente_[i], 4);
        if (t >= depuis) f(attente_[i]);
    }
}

}  // namespace socle
