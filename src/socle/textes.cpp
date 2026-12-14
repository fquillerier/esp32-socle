#include "textes.h"

#include <string.h>

namespace socle {

// Textes du socle.
static const Texte TEXTES_SOCLE[] = {
    {"demarrage", "Démarrage", nullptr},
    {"err.json", "requête invalide", nullptr},
    {"err.auth", "mot de passe requis", nullptr},
    {"err.mdp_longueur", "mot de passe de 8 à 32 caractères", nullptr},
    {"err.indisponible", "impossible pour le moment", nullptr},
    {"wifi.recherche", "recherche des réseaux", nullptr},
    {"wifi.connexion", "connexion à", nullptr},
    {"wifi.echec", "échec de la connexion, retour sur", nullptr},
    {"wifi.oublie", "réseau oublié, point d'accès ouvert", nullptr},
    {"maj.telechargement", "téléchargement de la mise à jour", nullptr},
    {"maj.empreinte", "empreinte SHA-256 incorrecte, mise à jour annulée", nullptr},
    {"maj.ok", "mise à jour installée, redémarrage", nullptr},
    {"redemarrage", "redémarrage", nullptr},
};

static Textes g_textes;

Textes& textes() {
    static bool init = false;
    if (!init) {
        init = true;
        g_textes.ajouter(TEXTES_SOCLE, sizeof(TEXTES_SOCLE) / sizeof(TEXTES_SOCLE[0]));
    }
    return g_textes;
}

bool Textes::ajouter(const Texte* catalogue, size_t n) {
    if (ncats_ >= MAX_CATALOGUES || !catalogue) return false;
    cats_[ncats_++] = {catalogue, n};
    return true;
}

const char* Textes::t(const char* cle) const {
    if (!cle) return "";
    // Le dernier catalogue ajouté l'emporte : un appareil peut reformuler un texte du socle.
    for (size_t c = ncats_; c-- > 0;)
        for (size_t i = 0; i < cats_[c].n; i++)
            if (strcmp(cats_[c].t[i].cle, cle) == 0) {
                const Texte& x = cats_[c].t[i];
                return langue_ == Langue::EN && x.en ? x.en : x.fr;
            }
    return cle;
}

}  // namespace socle
