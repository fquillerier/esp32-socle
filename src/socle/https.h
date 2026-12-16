#pragma once
// Lecture d'une petite ressource HTTPS (manifeste de mise à jour, météo), avec un diagnostic précis en cas
// d'échec : nom introuvable (DNS), connexion ou chiffrement refusé (avec l'erreur de mbedtls), délai dépassé,
// code HTTP, et la mémoire disponible au moment de l'essai. Connexion chiffrée sans vérification du
// certificat : les données sont publiques, et les fichiers de mise à jour sont vérifiés par leur empreinte.

#include <Arduino.h>

#include <string>

namespace socle {

// Une seule connexion chiffrée à la fois dans tout le module (météo, manifeste, téléchargement d'une version) :
// chacune demande ~45 Ko d'un seul bloc ; deux en même temps épuisaient la mémoire (plantage, réseau muet).
//
// Réserve : 48 Ko d'un seul tenant, pris au démarrage. Le jeton la rend juste avant la connexion (qui trouve ainsi
// un grand trou libre) et la reprend juste après, pour que de petites allocations ne viennent pas le morceler
// entre deux connexions. `libererReserve` à false : exclusion seule (MQTT chiffré, dont la connexion dure et
// ne doit pas s'installer dans la réserve).
class JetonTls {
  public:
    explicit JetonTls(uint32_t attenteMs, bool libererReserve = true);
    ~JetonTls();
    bool ok() const { return ok_; }

  private:
    bool ok_, reserve_ = false;
};

static const size_t RESERVE_TLS = 48 * 1024;
void prendreReserveTls();  // au démarrage, puis par la surveillance si elle a manqué
bool reserveTlsPrise();

// Plus petit bloc libre qui permet une connexion chiffrée (en dessous, l'essai échoue et morcelle la mémoire).
static const uint32_t BLOC_TLS = 44 * 1024;

bool lireHttps(const String& url, std::string& sortie, String& erreur, const char* service);

}  // namespace socle
