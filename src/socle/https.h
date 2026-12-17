#pragma once
// Lecture d'une petite ressource HTTPS (manifeste de mise à jour, météo), avec un diagnostic précis en cas
// d'échec : nom introuvable (DNS), connexion ou chiffrement refusé (avec l'erreur de mbedtls), délai dépassé,
// code HTTP, et la mémoire disponible au moment de l'essai. Connexion chiffrée sans vérification du
// certificat : les données sont publiques, et les fichiers de mise à jour sont vérifiés par leur empreinte.

#include <Arduino.h>

#include <string>

namespace socle {

// Une seule requête sortante à la fois dans tout le module (météo, manifeste, téléchargement d'une version,
// poignée de main MQTT chiffrée) : deux connexions chiffrées simultanées (~45 Ko chacune) épuisaient la mémoire.
class JetonTls {
  public:
    explicit JetonTls(uint32_t attenteMs, bool inutilise = true);
    ~JetonTls();
    bool ok() const { return ok_; }

  private:
    bool ok_;
};

// Plus petit bloc libre qui permet une connexion chiffrée (en dessous, l'essai échoue et morcelle la mémoire).
static const uint32_t BLOC_TLS = 44 * 1024;

// Lit une adresse http:// (simple, quelques Ko : la météo) ou https:// (chiffrée, ~45 Ko : GitHub). Le corps
// de la réponse (4 Ko au plus) est lu dans un tampon fixe.
bool lireHttps(const String& url, std::string& sortie, String& erreur, const char* service);

}  // namespace socle
