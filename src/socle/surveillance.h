#pragma once
// Surveillance du réseau (reprise du spa, 4.0.17) : « Wi-Fi connecté mais le module ne répond plus ».
// Toutes les 15 min, deux contrôles qui regardent le réseau lui-même :
//  - une connexion réseau libre (dans le module, rien n'est envoyé) : sans elle, plus rien ne peut se connecter ;
//  - un ping vers la box, actif seulement une fois qu'elle a répondu au moins une fois.
// Deux échecs de suite (environ 30 min) : redémarrage, avec la raison dans le journal.

namespace socle {

class Surveillance {
  public:
    void boucle();
};

Surveillance& surveillance();

}  // namespace socle
