#include "historique_flash.h"

#include <LittleFS.h>

#include "noyau.h"

namespace socle {

static const uint32_t ECRITURE_MS = 1800000UL;  // 30 min

bool StockageFichier::lire(size_t position, void* donnees, size_t n) {
    File f = LittleFS.open(chemin_, "r");
    if (!f) return false;
    bool ok = f.seek(position) && f.read((uint8_t*)donnees, n) == n;
    f.close();
    return ok;
}

bool StockageFichier::ecrire(size_t position, const void* donnees, size_t n) {
    File f = LittleFS.open(chemin_, "r+");
    if (!f) return false;
    bool ok = f.seek(position) && f.write((const uint8_t*)donnees, n) == n;
    f.close();
    return ok;
}

bool StockageFichier::vider(size_t tailleTotale) {
    // Le fichier est créé à sa taille finale : les écritures suivantes ne font que remplacer.
    File f = LittleFS.open(chemin_, "w");
    if (!f) return false;
    static uint8_t zeros[512];
    size_t fait = 0;
    while (fait < tailleTotale) {
        size_t n = tailleTotale - fait > sizeof(zeros) ? sizeof(zeros) : tailleTotale - fait;
        if (f.write(zeros, n) != n) break;
        fait += n;
    }
    f.close();
    return fait == tailleTotale;
}

bool historiqueFlash(Historique& h, StockageFichier& s, size_t tailleEnreg, uint32_t capacite, uint16_t version) {
    if (!LittleFS.begin(true)) {
        noyau().journal('E', "Mémoire flash (LittleFS) illisible : historique désactivé");
        return false;
    }
    bool ok = h.ouvrir(&s, tailleEnreg, capacite, version);
    noyau().journal(ok ? 'S' : 'E', "Historique : %lu enregistrements%s", (unsigned long)h.nombre(),
                    ok ? "" : " (fichier impossible à créer)");
    noyau().chaque(ECRITURE_MS, [&h] { h.ecrire(); });
    noyau().avantRedemarrage([&h] { h.ecrire(); });
    return ok;
}

}  // namespace socle
