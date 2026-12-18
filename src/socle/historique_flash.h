#pragma once
// Historique dans un fichier de la mémoire flash (LittleFS), écrit toutes les 30 min et avant un redémarrage.

#include "historique.h"

namespace socle {

class StockageFichier : public Stockage {
  public:
    explicit StockageFichier(const char* chemin) : chemin_(chemin) {}
    bool lire(size_t position, void* donnees, size_t n) override;
    bool ecrire(size_t position, const void* donnees, size_t n) override;
    bool vider(size_t tailleTotale) override;

  private:
    const char* chemin_;
};

// Monte LittleFS (le formate s'il est illisible), ouvre l'historique et planifie ses écritures (échecs et pertes
// signalés au journal). Refuse un fichier de plus de 40 Ko : LittleFS a besoin d'autant de place libre pour le
// réécrire.
bool historiqueFlash(Historique& h, StockageFichier& s, size_t tailleEnreg, uint32_t capacite, uint16_t version);

}  // namespace socle
