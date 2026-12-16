#pragma once
// Surveillance (reprise du spa, 4.0.17, puis renforcée) : « le module tourne mais ne répond plus ».
//  - Toutes les 15 min :
//    · une connexion réseau libre (dans le module, rien n'est envoyé) ;
//    · un ping vers la box, actif une fois qu'elle a répondu au moins une fois ; un ping impossible à lancer
//      (mémoire) compte comme un échec ;
//    · une vraie requête HTTP du module vers lui-même (/api/vie), depuis une tâche à part : le serveur web doit
//      répondre en moins de 8 s.
//    Deux échecs de suite (environ 30 min) : redémarrage, avec la raison dans le journal.
//  - Chaque minute : mémoire libre sous 16 Ko ou plus grand bloc sous 6 Ko, 3 min de suite : redémarrage.
//  - Wi-Fi absent 30 min (et personne sur le point d'accès de réglage) : redémarrage.
//  - Signe de vie toutes les 10 min en mémoire flash (heure, durée de fonctionnement, mémoire, Wi-Fi). Après un
//    démarrage qui n'a pas été demandé (débranchement, plantage, chien de garde), le journal donne le dernier :
//    on sait quand le module a décroché et dans quel état. Bilan dans le journal toutes les 6 h.

namespace socle {

class Surveillance {
  public:
    void boucle();
};

Surveillance& surveillance();

}  // namespace socle
