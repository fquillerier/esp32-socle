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
    Entete neuve{MAGIE, version_, (uint16_t)taille_, cap_, 0, 0};
    return s_->ecrire(0, &neuve, sizeof(neuve));
}

size_t Historique::tailleFichier(size_t tailleEnreg, uint32_t capacite) {
    return sizeof(Entete) + (size_t)capacite * tailleEnreg;
}

void Historique::ajouter(const void* enreg) {
    if (!s_) return;
    if (nAttente_ >= EN_ATTENTE_MAX && !ecrire()) {
        // Écriture impossible et file pleine : le plus ancien laisse sa place (jamais de mémoire en plus).
        memmove(attente_, attente_ + taille_, (EN_ATTENTE_MAX - 1) * taille_);
        nAttente_ = EN_ATTENTE_MAX - 1;
        perdus_++;
    }
    memcpy(attente_ + nAttente_++ * taille_, enreg, taille_);
}

bool Historique::ecrire() {
    if (!s_ || !nAttente_) return true;
    // En-tête et enregistrements en un seul passage : LittleFS recopie le fichier à chaque écriture, et une écriture
    // par relevé bloquait le spa 1,5 s toutes les 30 min. Un échec laisse le fichier tel qu'avant et tout reste en
    // attente.
    const uint32_t n = nAttente_ < cap_ ? (uint32_t)nAttente_ : cap_;  // plus que la capacité : les plus récents
    const uint8_t* source = attente_ + (nAttente_ - n) * taille_;
    const uint32_t fin = n < cap_ - tete_ ? n : cap_ - tete_;  // jusqu'au bout du fichier, la suite au début
    const uint32_t tete = (tete_ + n) % cap_, nombre = nombre_ + n < cap_ ? nombre_ + n : cap_;
    const Entete e{MAGIE, version_, (uint16_t)taille_, cap_, tete, nombre};
    Morceau m[3] = {{0, &e, sizeof(e)}};
    size_t nm = 1;
    if (n > fin) m[nm++] = {sizeof(Entete), source + fin * taille_, (n - fin) * taille_};
    m[nm++] = {sizeof(Entete) + (size_t)tete_ * taille_, source, fin * taille_};
    if (!s_->remplacer(m, nm, tailleFichier(taille_, cap_))) return false;
    tete_ = tete;
    nombre_ = nombre;
    nAttente_ = 0;
    return true;
}

void Historique::parcourir(uint32_t depuis, const std::function<void(const uint8_t*)>& f) {
    if (!s_) return;
    // 0.28.2 : lecture par paquets. Chaque lire() rouvre le fichier (environ 20 ms sur le spa) : un par relevé bloquait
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
        memcpy(&t, attente_ + i * taille_, 4);
        if (t >= depuis) f(attente_ + i * taille_);
    }
}

}  // namespace socle
