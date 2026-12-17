#pragma once
// Mise à jour du firmware (reprise du spa, étendue).
//
// En ligne, depuis les versions publiées sur GitHub (Identite::depot) :
//  - automatique (réglable) : le module lit toutes les 6 h le manifeste de la dernière version
//    (releases/latest/download/manifest.json) et installe une version plus récente de sa variante ;
//  - à la demande depuis l'application, y compris une version antérieure (liste lue par le téléphone sur l'API
//    GitHub) : POST /api/maj/installer?ver=[&force=1] ; le module lit alors le manifeste de cette version.
//  Le module télécharge lui-même le fichier, vérifie son empreinte SHA-256, l'écrit dans l'autre moitié de la
//  flash et ne bascule qu'ensuite : en cas d'échec il garde la version en cours. L'adresse doit être celle d'une
//  version publiée du dépôt de l'appareil.
// Manuelle : envoi d'un fichier .bin depuis l'application (POST /update), protégé par le mot de passe.
//
// Variantes : "complet" ou "leger" (Identite::legere). Le manifeste publié par la CI :
//   {"version":"1.2.0","complet":{"url":"...","sha256":"..."},"leger":{"url":"...","sha256":"..."}}
//
// API : GET /api/maj (état, progression, auto, dernière version vue), POST /api/maj/verifier,
//       POST /api/maj/auto?on=0|1, POST /api/maj/installer, POST /update.

#include <Arduino.h>

#include <string>

namespace socle {

class Maj {
  public:
    // `versionMin` : plus ancienne version qui sait encore se mettre à jour en ligne (en dessous : refusée).
    void demarrer(const char* versionMin);
    void boucle();
    std::string jsonEtat() const;
    // "" si le téléchargement démarre, sinon la raison.
    std::string installer(const String& url, const String& sha, const String& ver, bool force, const char* qui);
    void verifier() {
        verifierMs_ = 0;
        aVerifier_ = true;
    }
    bool enCours() const { return tache_ != nullptr; }

  private:
    static void executer(void* arg);
    static void telecharger(Maj& m);
    static void tacheVerif(void* arg);
    void echec(const String& pourquoi);
    void lireManifeste();
    void decider();
    void routes();

    const char* versionMin_ = "0.0.0";
    void* tache_ = nullptr;
    volatile int pct_ = -1;
    char etat_[240] = "";  // "", "telechargement", "erreur: ...", "fait"
    String url_, sha_, ver_, sig_;
    bool auto_ = true;
    bool aVerifier_ = true;
    uint32_t verifierMs_ = 0;
    String derniere_, derniereUrl_, derniereSha_, erreurVerif_;
    // Version demandée juste avant un redémarrage (mémoire trop morcelée) : installée dès la vérification qui suit.
    String apresDemarrage_;
    bool redemarre_ = false;  // déjà redémarré pour installer : pas une seconde fois (pas de boucle)
    uint32_t verifieA_ = 0;
    bool envoiOk_ = false;
    volatile bool verifEnCours_ = false, verifFaite_ = false;
};

Maj& maj();

}  // namespace socle
