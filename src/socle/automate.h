#pragma once
// La boucle principale vue comme un automate : une liste d'étapes nommées, exécutées l'une après l'autre. Une étape
// fait un petit morceau de travail et rend la main ; ce qui prend du temps avance d'un pas à chaque tour.
// L'automate chronomètre chaque étape et signale celles qui sont trop longues. Le chien de garde n'est réarmé qu'à la
// fin d'un tour complet (socle.cpp) : une étape qui ne rend pas la main redémarre le module, et la trace gardée en
// mémoire RTC dit laquelle (surveillance.cpp). Code pur, testé sur PC.

#include <stddef.h>
#include <stdint.h>

#include <functional>

namespace socle {

class Automate {
  public:
    static const size_t MAX_ETAPES = 12;
    static const uint32_t LENTE_MS = 500;             // au-delà, l'étape est comptée comme lente
    static const uint32_t SILENCE_MS = 10 * 60000UL;  // au plus une ligne au journal par étape dans ce délai…
    // … sauf si elle a duré nettement plus (moitié en plus) que la dernière notée.

    using Travail = std::function<void()>;
    using Horloge = uint32_t (*)();
    struct Etape {
        const char* nom;  // texte constant
        Travail travail;
        uint32_t periode;  // 0 : à chaque tour
        uint32_t prochaine;
        uint32_t maxMs;       // la plus longue depuis le dernier bilan
        uint32_t lentes;      // nombre d'étapes lentes depuis le démarrage
        uint32_t noteeMs;     // dernière ligne au journal : heure…
        uint32_t noteeDuree;  // … et durée (0 : jamais notée)
    };

    explicit Automate(Horloge h) : horloge_(h) {}

    bool ajouter(const char* nom, Travail t, uint32_t periodeMs = 0) {
        if (n_ >= MAX_ETAPES || !t) return false;
        etapes_[n_++] = {nom, t, periodeMs, horloge_(), 0, 0, 0, 0};
        return true;
    }

    // Appelés avant chaque étape (son nom) et après une étape lente à signaler (étape, durée, précision).
    void quandEtape(void (*f)(const char* nom)) { avant_ = f; }
    void quandLente(void (*f)(const Etape& e, uint32_t ms, const char* detail)) { lente_ = f; }

    // Précision donnée par l'étape en cours (adresse demandée, écriture de l'historique…) pour le journal.
    void detail(const char* texte) {
        size_t k = 0;
        for (; texte && texte[k] && k + 1 < sizeof(detail_); k++) detail_[k] = texte[k];
        detail_[k] = 0;
    }

    void tour() {
        for (size_t i = 0; i < n_; i++) {
            Etape& e = etapes_[i];
            uint32_t debut = horloge_();
            if (e.periode) {
                if ((int32_t)(debut - e.prochaine) < 0) continue;
                e.prochaine = debut + e.periode;
            }
            detail_[0] = 0;
            if (avant_) avant_(e.nom);
            e.travail();
            uint32_t fin = horloge_(), ms = fin - debut;
            if (ms > e.maxMs) e.maxMs = ms;
            if (ms < LENTE_MS) continue;
            e.lentes++;
            if (e.noteeDuree && fin - e.noteeMs < SILENCE_MS && ms <= e.noteeDuree + e.noteeDuree / 2) continue;
            e.noteeMs = fin;
            e.noteeDuree = ms;
            if (lente_) lente_(e, ms, detail_);
        }
        if (avant_) avant_("");
        tours_++;
    }

    size_t nombre() const { return n_; }
    const Etape& etape(size_t i) const { return etapes_[i]; }
    uint32_t tours() const { return tours_; }
    // Étape la plus longue depuis le dernier bilan (nullptr : aucune étape).
    const Etape* plusLongue() const {
        const Etape* p = nullptr;
        for (size_t i = 0; i < n_; i++)
            if (!p || etapes_[i].maxMs > p->maxMs) p = &etapes_[i];
        return p;
    }
    void nouveauBilan() {
        for (size_t i = 0; i < n_; i++) etapes_[i].maxMs = 0;
    }

  private:
    Horloge horloge_;
    Etape etapes_[MAX_ETAPES] = {};
    size_t n_ = 0;
    uint32_t tours_ = 0;
    char detail_[40] = "";
    void (*avant_)(const char*) = nullptr;
    void (*lente_)(const Etape&, uint32_t, const char*) = nullptr;
};

// L'automate de la boucle principale (noyau.cpp).
Automate& automate();

}  // namespace socle
