#pragma once
// Comparaison de numéros de version "1.10.2" > "1.9.0" (jusqu'à 4 nombres, un "v" initial est ignoré).
// Code pur, testé sur PC.

namespace socle {

// -1 si a < b, 0 si égales, 1 si a > b.
int compareVersions(const char* a, const char* b);

}  // namespace socle
