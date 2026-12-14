#pragma once
// Lecture de la réponse d'Open-Meteo (« current ») et libellé du temps. Code pur, testé sur PC.

#include <string>

namespace socle {

struct MeteoActuelle {
    float temperature = 0;  // °C
    int code = -1;          // code WMO
    bool jour = true;
};

// Vrai si la réponse contient au moins la température actuelle.
bool lireOpenMeteo(const std::string& doc, MeteoActuelle& m);
// Libellé court en français du code WMO (« Couvert », « Pluie »…), vide si inconnu.
const char* libelleMeteo(int code);

}  // namespace socle
