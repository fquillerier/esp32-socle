#include "json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

namespace socle {

std::string jsonTexte(const char* s) {
    std::string o = "\"";
    for (const char* p = s ? s : ""; *p; p++) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
            case '"':
                o += "\\\"";
                break;
            case '\\':
                o += "\\\\";
                break;
            case '\n':
                o += "\\n";
                break;
            case '\r':
                o += "\\r";
                break;
            case '\t':
                o += "\\t";
                break;
            default:
                if (c < 0x20) {
                    char b[8];
                    snprintf(b, sizeof(b), "\\u%04x", c);
                    o += b;
                } else {
                    o += (char)c;
                }
        }
    }
    return o + "\"";
}

std::string jsonNombre1(float v) {
    if (isnan(v) || isinf(v)) return "null";
    char b[24];
    snprintf(b, sizeof(b), "%.1f", (double)v);
    if (b[0] == '-' && b[1] == '0' && b[2] == '.' && b[3] == '0' && !b[4]) return "0.0";
    return b;
}

std::string jsonNombreOuNull(bool present, float v) { return present ? jsonNombre1(v) : "null"; }

std::string jsonDate(uint32_t epoch) {
    if (!epoch) return "null";
    time_t t = epoch;
    struct tm utc;
    gmtime_r(&t, &utc);
    char b[32];
    strftime(b, sizeof(b), "\"%Y-%m-%dT%H:%M:%S+00:00\"", &utc);
    return b;
}

// Position juste après les deux-points de `cle` (dans `objet` si donné), ou npos ; `fin` = fin de la zone.
static size_t chercherValeur(const std::string& doc, const char* objet, const char* cle, size_t& fin) {
    size_t debut = 0;
    fin = doc.size();
    if (objet && *objet) {
        size_t k = doc.find(std::string("\"") + objet + "\"");
        if (k == std::string::npos) return std::string::npos;
        debut = doc.find('{', k);
        if (debut == std::string::npos) return std::string::npos;
        int niveau = 0;
        for (size_t i = debut; i < doc.size(); i++) {
            if (doc[i] == '{') niveau++;
            if (doc[i] == '}' && --niveau == 0) {
                fin = i;
                break;
            }
        }
    }
    std::string motif = std::string("\"") + cle + "\"";
    size_t k = doc.find(motif, debut);
    if (k == std::string::npos || k >= fin) return std::string::npos;
    k = doc.find(':', k + motif.size());
    if (k == std::string::npos || k >= fin) return std::string::npos;
    return k + 1;
}

std::string jsonLireTexte(const std::string& doc, const char* objet, const char* cle) {
    size_t fin, k = chercherValeur(doc, objet, cle, fin);
    if (k == std::string::npos) return "";
    k = doc.find('"', k);
    if (k == std::string::npos || k >= fin) return "";
    size_t e = doc.find('"', k + 1);
    if (e == std::string::npos || e > fin) return "";
    return doc.substr(k + 1, e - k - 1);
}

bool jsonLireNombre(const std::string& doc, const char* objet, const char* cle, float& valeur) {
    size_t fin, k = chercherValeur(doc, objet, cle, fin);
    if (k == std::string::npos) return false;
    while (k < fin && (doc[k] == ' ' || doc[k] == '\t' || doc[k] == '\n' || doc[k] == '\r')) k++;
    if (k >= fin) return false;
    char c = doc[k];
    if (!(c == '-' || (c >= '0' && c <= '9'))) return false;
    char* e = nullptr;
    std::string t = doc.substr(k, 32);
    float v = strtof(t.c_str(), &e);
    if (e == t.c_str()) return false;
    valeur = v;
    return true;
}

}  // namespace socle
