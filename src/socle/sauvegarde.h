#pragma once
// Sauvegarde des paramètres : un fichier texte à télécharger (Plus › État du module), à renvoyer après une
// réinstallation par USB ou sur un module neuf. Seulement les paramètres : ni l'historique, ni le journal, ni
// les compteurs, ni les mots de passe (application, MQTT), qui se ressaisissent.
//
// Format : une ligne d'en-tête « # socle-reglages <nom> <version> », puis « espace<TAB>clé<TAB>type<TAB>valeur »
// pour les espaces de réglages « socle » et « app ». Types : s (texte), b (octets en hexadécimal),
// u8 i8 u16 i16 u32 i32 u64 i64.
// API : GET /api/reglages/export, POST /api/reglages/import (corps : le fichier), puis redémarrage.

#include <set>
#include <string>

namespace socle {

class Sauvegarde {
  public:
    void demarrer();
    // Clé de l'appareil (espace « app ») à ne pas sauvegarder : une donnée, pas un paramètre (ex. "energie").
    void exclure(const char* cle) { exclues_.insert(cle); }
    // Espace de réglages de l'appareil, s'il n'utilise pas « app » (ex. le spa : « jacuzzi »). Dans le fichier, il
    // s'appelle toujours « app ». À appeler avant demarrer().
    void espaceApp(const char* nom) { app_ = nom; }

  private:
    bool exclue(const char* espace, const char* cle) const;
    std::string exporter() const;
    std::string importer(const std::string& texte, int& ecrites);
    std::set<std::string> exclues_;
    std::string app_ = "app";
};

Sauvegarde& sauvegarde();

}  // namespace socle
