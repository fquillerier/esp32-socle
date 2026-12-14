#pragma once
// Petits outils JSON pour les réponses de l'API (pas de bibliothèque : les réponses sont construites à la main).
// Code pur, testé sur PC.

#include <stdint.h>

#include <string>

namespace socle {

// Chaîne JSON entre guillemets, caractères spéciaux échappés (UTF-8 conservé).
std::string jsonTexte(const char* s);
inline std::string jsonTexte(const std::string& s) { return jsonTexte(s.c_str()); }
// Nombre avec une décimale ("20.5"), ou "null" si absent.
std::string jsonNombre1(float v);
std::string jsonNombreOuNull(bool present, float v);
inline const char* jsonBool(bool b) { return b ? "true" : "false"; }

}  // namespace socle
