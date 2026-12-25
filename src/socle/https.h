#pragma once
// Lecture d'une petite ressource HTTPS (manifeste de mise à jour), avec un diagnostic précis en cas
// d'échec : nom introuvable (DNS), connexion ou chiffrement refusé (avec l'erreur de mbedtls), délai dépassé,
// code HTTP, et la mémoire disponible au moment de l'essai. Connexion chiffrée sans vérification du
// certificat : les données sont publiques, et les fichiers de mise à jour sont vérifiés par leur empreinte.

#include <Arduino.h>
#include <WiFiClientSecure.h>

#include <string>

namespace socle {

// Une seule connexion chiffrée à la fois dans tout le module (manifeste, téléchargement d'une version, session
// MQTT chiffrée entière, pas seulement sa poignée de main) : deux connexions chiffrées simultanées (~45 Ko
// chacune) épuisaient la mémoire.
class JetonTls {
  public:
    // `actif` faux : rien n'est pris (connexion non chiffrée), ok() reste faux.
    explicit JetonTls(uint32_t attenteMs, bool actif = true);
    ~JetonTls();
    bool ok() const { return ok_; }
    // Vrai si une requête attend le jeton : la connexion MQTT chiffrée, qui le garde toute sa session (~40 Ko de
    // mémoire tant qu'elle est ouverte), se ferme alors pour le rendre, puis se rouvre plus tard.
    static bool demande();

  private:
    bool ok_;
};

// Plus petit bloc libre qui permet une connexion chiffrée (en dessous, l'essai échoue et morcelle la mémoire).
static const uint32_t BLOC_TLS = 44 * 1024;

// WiFiClientSecure (Arduino 2.0.17) remet son numéro de connexion à 0 après stop() : un second stop() fermait alors le
// fichier n° 0 du module, par exemple l'historique des radiateurs.
class ClientChiffre : public WiFiClientSecure {
  public:
    void stop() override {
        WiFiClientSecure::stop();
        sslclient->socket = -1;
    }
};

// Lit une adresse http:// (simple, quelques Ko) ou https:// (chiffrée, ~45 Ko : GitHub). Le corps
// de la réponse (4 Ko au plus) est lu dans un tampon fixe.
bool lireHttps(const String& url, std::string& sortie, String& erreur, const char* service);

}  // namespace socle
