#pragma once
// Ce que tout module montre de lui-même dans Home Assistant, en plus de ses propres entités : « Dernière alerte » (les
// erreurs du journal), « Firmware » (version et mise à jour) et, s'il sait le faire, « Mode production ».
//
//   static socle::HaModule ha("", true);         // préfixe des identifiants ; avec les avertissements
//   mqtt : ha.abonner() une fois, ha.decouverte(dev) avec la découverte de l'appareil, ha.etats("Radiateurs LVI")
//   avec ses états, ha.alertes() à chaque passage une fois connecté.
//
// Sujets : <nom>/alerte, <nom>/maj, <nom>/maj/installer, <nom>/production, <nom>/production/set.

#include <stdint.h>

#include <string>

namespace socle {

class HaModule {
  public:
    using Ignorer = bool (*)(const char* texte);

    // `prefixe` : devant les identifiants (« spa_ » donne sensor.spa_alerte), vide sinon. `ignorer` : erreurs du
    // journal à ne pas signaler.
    explicit HaModule(const char* prefixe, bool avertissements, Ignorer ignorer = nullptr)
        : prefixe_(prefixe), avertissements_(avertissements), ignorer_(ignorer) {}

    void abonner();
    void decouverte(const std::string& dev);  // `dev` : bloc JSON de l'appareil (Mqtt::jsonAppareil)
    void etats(const char* titre);
    // Une ligne du journal au plus par appel, dans l'ordre : celles d'une coupure partent à la reconnexion.
    void alertes();

  private:
    std::string debut(const char* composant, const char* cle, const char* nom) const;

    const char* prefixe_;
    bool avertissements_;
    Ignorer ignorer_;
    uint32_t lue_ = 0;  // dernière ligne du journal examinée
};

}  // namespace socle
