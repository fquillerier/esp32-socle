#include "meteo_lecture.h"

#include "json.h"

namespace socle {

bool lireOpenMeteo(const std::string& doc, MeteoActuelle& m) {
    // "current_units" contient aussi "temperature_2m" (en texte) : on cherche bien dans l'objet "current":{...}.
    size_t k = doc.find("\"current\":");
    if (k == std::string::npos) return false;
    std::string cur = doc.substr(k);
    float t, c, j;
    if (!jsonLireNombre(cur, "current", "temperature_2m", t)) return false;
    m.temperature = t;
    m.code = jsonLireNombre(cur, "current", "weather_code", c) ? (int)c : -1;
    m.jour = jsonLireNombre(cur, "current", "is_day", j) ? j != 0 : true;
    return true;
}

const char* libelleMeteo(int c) {
    if (c == 0) return "Dégagé";
    if (c == 1 || c == 2) return "Partiellement nuageux";
    if (c == 3) return "Couvert";
    if (c == 45 || c == 48) return "Brouillard";
    if (c >= 51 && c <= 57) return "Bruine";
    if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return "Pluie";
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return "Neige";
    if (c >= 95) return "Orage";
    return "";
}

}  // namespace socle
