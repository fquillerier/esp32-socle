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

bool StockageFichier::remplacer(const Morceau* m, size_t n, size_t tailleTotale) {
    static uint8_t tampon[512];
    const String neuf = copie();
    File de = LittleFS.open(chemin_, "r");
    File vers = LittleFS.open(neuf, "w");
    bool ok = de && vers && de.size() == tailleTotale;
    size_t pos = 0;
    for (size_t i = 0; ok && i <= n; i++) {
        const size_t jusque = i < n ? m[i].position : tailleTotale;
        if (pos < jusque) ok = de.seek(pos);
        while (ok && pos < jusque) {
            size_t k = jusque - pos < sizeof(tampon) ? jusque - pos : sizeof(tampon);
            ok = de.read(tampon, k) == k && vers.write(tampon, k) == k;
            pos += k;
        }
        if (ok && i < n) {
            ok = vers.write((const uint8_t*)m[i].donnees, m[i].n) == m[i].n;
            pos += m[i].n;
        }
    }
    if (de) de.close();
    if (vers) vers.close();
    // close() ne dit pas si l'écriture a échoué (flash pleine) : la taille enregistrée, elle, le montre.
    if (ok) {
        File f = LittleFS.open(neuf, "r");
        ok = f && f.size() == tailleTotale;
        if (f) f.close();
    }
    ok = ok && LittleFS.rename(neuf, chemin_);
    if (!ok) effacerCopie();
    return ok;
}

void StockageFichier::effacerCopie() {
    const String neuf = copie();
    if (LittleFS.exists(neuf)) LittleFS.remove(neuf);
}

// LittleFS recopie un fichier modifié : il faut autant de place libre que sa taille. Dans la partition de 128 Ko,
// au-delà de 40 Ko l'écriture finit par échouer (radiateurs 1.9.2 : 72 Ko, « Historique non enregistré »).
static const size_t TAILLE_MAX_FICHIER = 40 * 1024;

// Écriture planifiée : le journal dit quand elle se met à échouer, puis quand elle reprend (pas toutes les 30 min).
static void ecrireEtSignaler(Historique& h) {
    static bool enEchec = false;
    static uint32_t perdusSignales = 0;
    bool ok = h.ecrire();
    if (!ok && !enEchec)
        noyau().journal('E', "Historique non enregistré (%u relevés en attente)", (unsigned)h.enAttente());
    if (ok && enEchec) noyau().journal('S', "Historique de nouveau enregistré");
    if (h.perdus() != perdusSignales) {
        noyau().journal('E', "Historique : %lu relevés perdus (file pleine)",
                        (unsigned long)(h.perdus() - perdusSignales));
        perdusSignales = h.perdus();
    }
    enEchec = !ok;
}

bool historiqueFlash(Historique& h, StockageFichier& s, size_t tailleEnreg, uint32_t capacite, uint16_t version) {
    size_t taille = Historique::tailleFichier(tailleEnreg, capacite);
    if (taille > TAILLE_MAX_FICHIER) {
        noyau().journal('E', "Historique de %u Ko refusé (40 Ko au plus) : désactivé", (unsigned)(taille / 1024));
        return false;
    }
    if (!LittleFS.begin(true)) {
        noyau().journal('E', "Mémoire flash (LittleFS) illisible : historique désactivé");
        return false;
    }
    s.effacerCopie();
    bool ok = h.ouvrir(&s, tailleEnreg, capacite, version);
    // 0.25.1 : la ligne de démarrage (« Historique : N relevés en flash ») est écrite par l'appareil, comme sur les
    // radiateurs ; le socle ne note plus que l'échec (avant : deux lignes Historique à chaque démarrage du spa).
    if (!ok) noyau().journal('E', "Historique : fichier impossible à créer");
    noyau().chaque(ECRITURE_MS, [&h] { ecrireEtSignaler(h); });
    noyau().avantRedemarrage([&h] { h.ecrire(); });
    return ok;
}

}  // namespace socle
