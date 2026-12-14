#pragma once
// Catalogue des textes affichés par le module (messages d'erreur de l'API, journal, Home Assistant).
//
// Français seulement pour l'instant ; l'anglais s'ajoutera en remplissant la colonne `en` du catalogue, sans
// toucher au code qui utilise les textes. Une entrée sans traduction retombe sur le français.
// Les textes de l'application web ont leur propre catalogue, côté page (même principe).
//
// Chaque appareil peut ajouter son catalogue : socle::textes().ajouter(MON_CATALOGUE, nombre).

#include <stddef.h>

namespace socle {

enum class Langue : unsigned char { FR = 0, EN = 1 };

struct Texte {
    const char* cle;
    const char* fr;
    const char* en;  // nullptr : pas encore traduit
};

class Textes {
  public:
    static const size_t MAX_CATALOGUES = 4;
    // Ajoute un catalogue (le socle ajoute le sien au démarrage). Faux si plus de place.
    bool ajouter(const Texte* catalogue, size_t n);
    void langue(Langue l) { langue_ = l; }
    Langue langue() const { return langue_; }
    // Le texte de la clé dans la langue choisie ; la clé elle-même si elle est inconnue (visible, donc corrigeable).
    const char* t(const char* cle) const;

  private:
    struct Cat {
        const Texte* t;
        size_t n;
    };
    Cat cats_[MAX_CATALOGUES]{};
    size_t ncats_ = 0;
    Langue langue_ = Langue::FR;
};

Textes& textes();
// Raccourci : socle::t("wifi.echec")
inline const char* t(const char* cle) { return textes().t(cle); }

}  // namespace socle
