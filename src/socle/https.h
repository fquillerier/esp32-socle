#pragma once
// Lecture d'une petite ressource HTTPS (manifeste de mise à jour, météo), avec un diagnostic précis en cas
// d'échec : nom introuvable (DNS), connexion ou chiffrement refusé (avec l'erreur de mbedtls), délai dépassé,
// code HTTP, et la mémoire disponible au moment de l'essai. Connexion chiffrée sans vérification du
// certificat : les données sont publiques, et les fichiers de mise à jour sont vérifiés par leur empreinte.

#include <Arduino.h>

#include <string>

namespace socle {

bool lireHttps(const String& url, std::string& sortie, String& erreur, const char* service);

}  // namespace socle
