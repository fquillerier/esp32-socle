#pragma once
// Journal de dépannage, affiché dans l'application (Plus › Dépannage › Journal) et exporté.
//
// Types de ligne communs : S système (démarrage, Wi-Fi, mise à jour), E erreur, W action depuis l'application,
// M note tapée par l'utilisateur. Chaque appareil peut ajouter les siens (le spa : R, T, P ; les radiateurs...).
//
// Survie aux redémarrages (le noyau s'en charge) : le tampon vit dans une mémoire que le redémarrage n'efface
// pas, et les lignes récentes sont aussi copiées en mémoire flash, pour survivre à une coupure de courant.
// Cette partie-ci est du code pur (testé sur PC) : elle ne connaît ni l'heure ni la flash.

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>

namespace socle {

static const size_t JOURNAL_LIGNES = 120;  // ~17 Ko ; 200 avant 0.18 (place rendue au reste)
static const size_t JOURNAL_LONGUEUR = 120;
static const size_t JOURNAL_LIGNES_PRODUCTION = 40;  // mode production : le reste du tampon est rendu à la mémoire
static const uint32_t JOURNAL_MAGIE = 0x4A4C4F47UL;  // "JLOG" : tampon entier
static const uint32_t JOURNAL_MAGIE_PRODUCTION = 0x4A4C4F50UL;  // "JLOP" : seules les 40 premières cases servent

struct LigneJournal {
    uint32_t seq;    // numéro de la ligne (0 : vide)
    uint32_t ms;     // millis() dans son démarrage
    uint32_t epoch;  // heure Unix, 0 si l'heure n'était pas encore connue
    uint16_t demarrage;
    char type;
    char texte[JOURNAL_LONGUEUR];
};

// La mémoire du journal : fournie par le noyau (mémoire non effacée au redémarrage), ou ordinaire en test.
struct MemoireJournal {
    uint32_t magie;
    uint32_t seq;  // numéro de la ligne la plus récente
    LigneJournal lignes[JOURNAL_LIGNES];
};

class Journal {
  public:
    // Reprend le contenu de `m` s'il est valide (redémarrage), sinon l'efface. `production` : n'utilise que les 40
    // premières cases. D'un mode à l'autre, les lignes les plus récentes sont reprises.
    void attacher(MemoireJournal* m, bool production = false);
    void numeroDemarrage(uint16_t n) { demarrage_ = n; }
    uint16_t numeroDemarrage() const { return demarrage_; }

    // Ajoute une ligne (texte tronqué proprement en UTF-8). Renvoie son numéro.
    uint32_t ajouter(char type, const char* texte, uint32_t epoch, uint32_t ms);
    uint32_t dernier() const { return m_ ? m_->seq : 0; }
    // La ligne de numéro `seq`, ou nullptr si elle n'est plus dans le tampon.
    const LigneJournal* ligne(uint32_t seq) const;

    // JSON des lignes plus récentes que `depuis` (au plus `max`, les plus récentes) :
    // [{"n":12,"t":"S","e":1734190000,"ms":1234,"d":3,"x":"texte"},...]
    std::string json(uint32_t depuis, size_t max) const;
    // Même JSON, morceau par morceau (une ligne à la fois) : le journal entier ferait ~35 Ko d'un seul bloc,
    // introuvable quand la mémoire est morcelée (journal vide, voire plantage).
    // `verrou(true)` / `verrou(false)` (facultatif) encadre chaque lecture du tampon : le noyau y prend le verrou du
    // journal, que les autres tâches prennent pour écrire. L'envoi se fait hors du verrou.
    void ecrireJson(uint32_t depuis, size_t max, const std::function<void(const std::string&)>& sortie,
                    const std::function<void(bool)>& verrou = nullptr) const;

    // Copie des `n` lignes les plus récentes (pour la flash) et restauration après une coupure de courant.
    size_t copier(LigneJournal* sortie, size_t n) const;
    void restaurer(const LigneJournal* lignes, size_t n);

  private:
    void vider();
    LigneJournal& place(uint32_t seq) const { return m_->lignes[seq % cap_]; }

    MemoireJournal* m_ = nullptr;
    size_t cap_ = JOURNAL_LIGNES;  // cases utilisées
    uint16_t demarrage_ = 0;
};

// Copie `src` dans `dst` (taille `cap`) sans couper un caractère UTF-8.
void copieUtf8(char* dst, size_t cap, const char* src);

}  // namespace socle
