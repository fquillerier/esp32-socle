#pragma once
// Mise à jour du firmware (reprise du spa, étendue).
//
// En ligne, depuis les versions publiées sur GitHub (Identite::depot), SEULEMENT À LA DEMANDE (0.20, comme le spa) :
// le module n'ouvre jamais seul de connexion chiffrée (~45 Ko). La liste des versions est lue par le téléphone
// (API GitHub). Avant 0.20, la vérification au démarrage puis chaque jour et l'installation automatique
// coïncidaient avec tous les plantages du 17/12.
//  - depuis l'application, y compris une version antérieure : POST /api/maj/installer?ver=[&force=1] ;
//  - depuis Home Assistant : installerDerniere() (la dernière version publiée) ;
//  - toujours en « mode installation » (0.36) : le module redémarre avec le seul nécessaire (Wi-Fi, page, journal),
//  puis,
//    20 s après, lit le manifeste de la version et l'installe. Ni MQTT, ni météo, ni appareil : voir enInstallation().
//    Échec, plantage, coupure ou plus de 10 min : retour à la marche normale, « Installation échouée » et sa cause
//    affichées, sans nouvel essai.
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
    // "" si le module va redémarrer pour installer, sinon la raison.
    std::string installer(const String& ver, bool force, const char* qui);
    // Home Assistant : redémarre, puis installe la dernière version publiée si elle est plus récente.
    void installerDerniere(const char* qui);
    // Mode installation : l'appareil ne doit pas démarrer (ses réglages et ses mesures restent en flash). À lire après
    // socle::demarrer().
    bool enInstallation() const { return installation_; }

  private:
    static void executer(void* arg);
    static void telecharger(Maj& m);
    static void tacheVerif(void* arg);
    std::string preparer(const String& ver, const char* qui);
    void lancer(const String& ver);
    void noterEchec(const String& pourquoi);
    void echec(const String& pourquoi);
    void lireManifeste();
    void decider();
    void routes();

    const char* versionMin_ = "0.0.0";
    volatile int pct_ = -1;
    char etat_[240] = "";  // "", "telechargement", "erreur: ...", "fait"
    String url_, sha_, ver_, sig_;
    String derniere_, erreurVerif_;
    String apresDemarrage_;  // version demandée juste avant le redémarrage
    bool installation_ = false;
    bool fini_ = false;  // délai du mode installation dépassé : redémarrage en route
    uint32_t verifieA_ = 0;
    bool envoiOk_ = false;
    volatile bool verifFaite_ = false;
};

Maj& maj();

}  // namespace socle
