#pragma once
// Noyau du socle : identité de l'appareil, journal, heure, réglages, tâches planifiées, redémarrage propre,
// chien de garde. Chaque appareil appelle socle::noyau().demarrer(...) dans setup() et boucle() dans loop().

#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>

#include <functional>
#include <vector>

#include "journal.h"

namespace socle {

// Ce que fait le module en ce moment (connexion chiffrée, requête web…), gardé avec la mémoire libre dans une
// zone qui survit à un plantage : le journal le donne au démarrage suivant. Texte court, copié.
void activite(const char* texte);
// Étape en cours de la boucle principale (automate.h), dans la même zone : après un chien de garde, le journal dit
// laquelle ne rendait pas la main. Texte vide : entre deux tours.
void etapeEnCours(const char* nom);
// Garde la trace du démarrage précédent avant que celui-ci n'écrive la sienne : tout premier appel de demarrer().
void conserverTrace();

struct Identite {
    const char* nom;         // nom réseau : "lvi" donne http://lvi.local
    const char* titre;       // titre affiché par défaut dans l'application
    const char* version;     // version du firmware, "1.0.0"
    const char* depot;       // dépôt GitHub des versions, "fquillerier/lvi-radiateurs"
    const char* pointAcces;  // point d'accès de première configuration, "LVI-Radiateurs"
    // Clé publique (PEM, ECDSA P-256) des versions publiées : la mise à jour en ligne refuse tout fichier qui
    // n'est pas signé par la CI de l'appareil. nullptr : signature non exigée (seulement l'empreinte SHA-256).
    const char* clePublique;
    // 0.25.0 : nom réseau de la page s'il diffère de `nom` (qui reste celui des sujets MQTT, de Home Assistant et
    // de la sauvegarde). Ex. le spa : nom "jacuzzi", nomReseau "spa" donne http://spa.local ; l'ancien
    // http://jacuzzi.local répond encore. nullptr : `nom`.
    const char* nomReseau;
    // 0.37.0 : l'appareil sait tourner sans ses pages (noyau().production()) ; l'application propose alors ce mode.
    bool modeProduction;
    const char* hote() const { return nomReseau && *nomReseau ? nomReseau : nom; }
};

// Fuseau horaire de la France (heure d'été européenne).
#define SOCLE_FUSEAU "CET-1CEST,M3.5.0,M10.5.0/3"

class Noyau {
  public:
    using Tache = std::function<void()>;

    void demarrer(const Identite& id);
    void boucle();
    // Réarme le chien de garde : à la fin d'un tour complet de la boucle (socle.cpp), et pendant la réception d'un
    // fichier de mise à jour tant qu'elle avance (web.cpp), et une fois après la connexion au démarrage (reseau.cpp).
    // Nulle part ailleurs.
    void vivant();
    const Identite& identite() const { return id_; }

    // Journal (voir journal.h pour les types de ligne). printf : journal('S', "Wi-Fi : %s", ssid).
    void journal(char type, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
    Journal& journalBrut() { return journal_; }
    // Verrou du journal (pour le lire depuis une autre tâche que celle qui écrit) : voir Journal::ecrireJson.
    void verrouJournal(bool prendre);

    // Heure Unix (0 tant qu'elle n'est pas connue : elle vient d'Internet) et heure locale.
    uint32_t epoch() const;
    bool heureLocale(uint32_t epoch, struct tm& sortie) const;

    uint16_t numeroDemarrage() const { return demarrage_; }
    const char* raisonDemarrage() const { return raison_; }
    uint32_t secondesDepuisDemarrage() const { return millis() / 1000; }

    // Tâches : `chaque` répète, `apres` ne s'exécute qu'une fois. Renvoient un numéro pour `annuler`.
    int chaque(uint32_t ms, Tache t);
    int apres(uint32_t ms, Tache t);
    void annuler(int id);

    // Réglages de l'appareil (mémoire flash NVS, espace "app"). Le socle range les siens dans "socle".
    Preferences& reglages() { return app_; }
    Preferences& reglagesSocle() { return socle_; }

    // Redémarrage propre : les tâches `avantRedemarrage` (historique, journal...) s'exécutent d'abord.
    void avantRedemarrage(Tache t);
    void redemarrer(const char* raison, uint32_t delaiMs = 800);
    bool redemarrageDemande() const { return redemarrageA_ != 0; }

    // Mode production : l'appareil, sans ses pages ni ce qui sert au dépannage, piloté par Home Assistant. Le journal
    // ne garde que les erreurs et les alertes. production() : ce démarrage-ci ; productionReglee() : le réglage, pris
    // en compte au démarrage suivant (voir activerProduction, socle.h).
    bool production() const { return production_; }
    bool productionReglee() const { return productionReglee_; }
    void reglerProduction(bool actif);
    // Tampon fixe des réponses web (6 Ko, 1 Ko en mode production).
    char* tamponWeb(size_t& taille);

    // Tâche de fond commune (6 Ko, 3 en mode production, créée une fois) : petits travaux lents hors de la boucle
    // (contrôle du serveur web, lecture du manifeste), l'un après l'autre. Faux si la file (4 travaux) est pleine ou la
    // tâche impossible à créer.
    bool enFond(void (*travail)());

  private:
    struct Planifiee {
        int id;
        uint32_t periode;  // 0 : une seule fois
        uint32_t prochaine;
        Tache t;
    };
    static const size_t MAX_TACHES = 24;
    static const size_t MAX_AVANT = 6;

    void sauverJournal();
    void restaurerJournal();
    bool lireProduction(esp_reset_reason_t r);  // vrai si un plantage vient d'y mettre fin
    void rendreMemoire();

    Identite id_{};
    Journal journal_;
    Preferences app_, socle_;
    uint16_t demarrage_ = 0;
    const char* raison_ = "";
    Planifiee taches_[MAX_TACHES]{};
    size_t ntaches_ = 0;
    int prochainId_ = 1;
    Tache avant_[MAX_AVANT];
    size_t navant_ = 0;
    uint32_t redemarrageA_ = 0;
    uint32_t journalSauve_ = 0, journalSauveMs_ = 0;
    bool erreurRecente_ = false;
    bool production_ = false, productionReglee_ = false;
    bool alertesSeules_ = false;  // mode production : le journal ne garde plus que les lignes E et W
    bool surveille_ = false;      // boucle inscrite au chien de garde (au premier tour)
};

Noyau& noyau();

}  // namespace socle
