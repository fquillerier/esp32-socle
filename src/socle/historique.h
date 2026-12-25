#pragma once
// Historique : fichier circulaire d'enregistrements de taille fixe (repris du spa, rendu générique).
//
// Chaque appareil choisit son enregistrement (le spa : température de l'eau, chauffe, mode ; les radiateurs :
// une pièce, sa température, sa consigne, sa chauffe). Le premier champ est toujours l'heure Unix (uint32_t).
// Quand le fichier est plein, le plus récent remplace le plus ancien. Les enregistrements attendent en mémoire
// et sont écrits par paquets (toutes les 30 min et avant un redémarrage prévu) pour ménager la flash : une
// coupure de courant perd au plus les 30 dernières minutes.
//
// Écriture qui échoue (0.23, leçon des radiateurs 2.0.1) : rien n'avance, ni la position ni le nombre, et les
// enregistrements restent en attente pour l'écriture suivante. Au plus EN_ATTENTE_MAX attendent : au-delà, le plus
// ancien est perdu (compté par perdus()), jamais de mémoire en plus.
//
// Le stockage est abstrait (fichier LittleFS sur l'ESP32, mémoire pour les tests sur PC).

#include <stddef.h>
#include <stdint.h>

#include <functional>

namespace socle {

// Octets à remplacer dans le fichier, à partir de `position`.
struct Morceau {
    size_t position;
    const void* donnees;
    size_t n;
};

class Stockage {
  public:
    virtual ~Stockage() {}
    virtual bool lire(size_t position, void* donnees, size_t n) = 0;
    virtual bool ecrire(size_t position, const void* donnees, size_t n) = 0;
    virtual bool vider(size_t tailleTotale) = 0;  // remet à zéro et réserve la place (format changé, abîmé)
    // Remplace les `n` morceaux (positions croissantes, sans recouvrement) d'un fichier de `tailleTotale` octets :
    // tous, ou aucun en cas d'échec.
    virtual bool remplacer(const Morceau* m, size_t n, size_t tailleTotale) = 0;
};

class Historique {
  public:
    static const size_t EN_ATTENTE_MAX = 64;
    static const size_t TAILLE_MAX = 32;  // octets par enregistrement

    // `version` : à changer quand le format de l'enregistrement change (l'ancien fichier est alors effacé).
    bool ouvrir(Stockage* s, size_t tailleEnreg, uint32_t capacite, uint16_t version);
    // Ajoute un enregistrement (mis en attente). Écrit d'office si la file d'attente est pleine.
    void ajouter(const void* enreg);
    // Écrit les enregistrements en attente. Faux si l'écriture a échoué (ils restent alors en attente).
    bool ecrire();
    size_t enAttente() const { return nAttente_; }
    // Enregistrements perdus parce que la file d'attente était pleine et l'écriture impossible.
    uint32_t perdus() const { return perdus_; }
    // Taille du fichier pour `capacite` enregistrements de `tailleEnreg` octets.
    static size_t tailleFichier(size_t tailleEnreg, uint32_t capacite);
    uint32_t nombre() const { return nombre_ + (uint32_t)nAttente_; }
    // Parcourt, du plus ancien au plus récent, ceux dont l'heure est >= depuis (en attente compris).
    void parcourir(uint32_t depuis, const std::function<void(const uint8_t* enreg)>& f);

  private:
    struct Entete {
        uint32_t magie;
        uint16_t version, taille;
        uint32_t capacite, tete, nombre;
    };

    Stockage* s_ = nullptr;
    size_t taille_ = 0;
    uint32_t cap_ = 0, tete_ = 0, nombre_ = 0;  // tete : prochaine place à écrire
    uint16_t version_ = 0;
    uint8_t attente_[EN_ATTENTE_MAX * TAILLE_MAX];  // à la suite, tous les taille_ octets
    size_t nAttente_ = 0;
    uint32_t perdus_ = 0;
};

}  // namespace socle
