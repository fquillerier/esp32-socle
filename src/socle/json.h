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
// Date pour Home Assistant ("2026-12-25T16:00:00+00:00", guillemets compris), ou null si `epoch` vaut 0.
std::string jsonDate(uint32_t epoch);
inline const char* jsonBool(bool b) { return b ? "true" : "false"; }

// Lecture minimale d'un document JSON connu (manifeste de mise à jour) : la valeur texte de `cle`, cherchée dans
// l'objet `objet` s'il est donné (sinon au premier niveau trouvé). Chaîne vide si absente. Pas d'échappement
// complexe : suffisant pour des adresses, versions et empreintes.
std::string jsonLireTexte(const std::string& doc, const char* objet, const char* cle);
// Même recherche pour une valeur numérique (ex. "temperature_2m":4.3). Faux si absente ou non numérique.
bool jsonLireNombre(const std::string& doc, const char* objet, const char* cle, float& valeur);

}  // namespace socle
