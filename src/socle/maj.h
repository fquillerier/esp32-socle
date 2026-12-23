#pragma once
// Mise à jour du firmware (reprise du spa, étendue).
//
// En ligne, depuis les versions publiées sur GitHub (Identite::depot), SEULEMENT À LA DEMANDE (0.20, comme le spa) :
// le module n'ouvre jamais seul de connexion chiffrée (~45 Ko). La liste des versions est lue par le téléphone
// (API GitHub). Avant 0.20, la vérification au démarrage puis chaque jour et l'installation automatique
// coïncidaient avec tous les plantages du 17/12.
//  - depuis l'application, y compris une version antérieure : POST /api/maj/installer?ver=[&force=1] ;
//  - depuis Home Assistant : installerDerniere() (la dernière version publiée) ;
//  - toujours sur une mémoire neuve : le module redémarre, puis, 20 s après, lit le manifeste de la version et
//    l'installe.
//  Le module télécharge lui-même le fichier, vérifie son empreinte SHA-256, l'écrit dans l'autre moitié de la
//  flash et ne bascule qu'ensuite : en cas d'échec il garde la version en cours. L'adresse doit être celle d'une
//  version publiée du dépôt de l'appareil.
// Manuelle : envoi d'un fichier .bin depuis l'application (POST /update), protégé par le mot de passe.
//
// Une seule variante, "complet" (la version légère a disparu en 0.20). Le manifeste publié par la CI :
//   {"version":"1.2.0","complet":{"url":"...","sha256":"...","sig":"..."}}
//
// API : GET /api/maj (état, progression, dernière version vue), POST /api/maj/installer, POST /update.
//       La recherche de version se fait dans le navigateur ; le module ne lit le manifeste que pour
//       installerDerniere().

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
    // Home Assistant : redémarre, puis installe la dernière version publiée si elle est plus récente.
    void installerDerniere(const char* qui);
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
    bool aVerifier_ = false;  // vérification demandée (jamais automatique)
    String derniere_, derniereUrl_, derniereSha_, erreurVerif_;
    // Version demandée juste avant un redémarrage (mémoire trop morcelée) : installée dès la vérification qui suit.
    String apresDemarrage_;
    bool direct_ = false;       // installation en cours lancée sans redémarrage préalable
    bool echecDirect_ = false;  // une installation sans redémarrage a échoué : la suivante redémarre d'abord
    bool redemarre_ = false;    // déjà redémarré pour installer : pas une seconde fois (pas de boucle)
    uint32_t verifieA_ = 0;
    bool envoiOk_ = false;
    volatile bool verifEnCours_ = false, verifFaite_ = false;
};

Maj& maj();

}  // namespace socle
