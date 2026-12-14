# esp32-socle

Socle commun des modules ESP32 de la maison : le spa, les radiateurs, et les suivants.

Chaque appareil n'apporte que ce qui lui est propre (le bus du spa, la radio des radiateurs, ses pages) ; le
socle fournit le reste, identique partout :

| Brique | Rôle | État |
|---|---|---|
| Noyau | identité, journal (survit aux redémarrages et coupures), heure, réglages, tâches planifiées, redémarrage propre, chien de garde | ✅ 0.1 |
| Textes | catalogue des textes, français ; l'anglais s'ajoutera sans toucher au code | ✅ 0.1 |
| Réseau | point d'accès de configuration, nom `.local`, recherche des réseaux, changement avec retour sur l'ancien | à venir |
| Web | serveur, application compressée, mot de passe, API | à venir |
| Mise à jour | en ligne depuis GitHub (SHA-256), versions complète et légère, version antérieure | à venir |
| MQTT / Home Assistant | connexion chiffrée ou non, déclaration des entités | à venir |
| Historique | fichier circulaire en flash, écritures groupées | à venir |
| Interface | style, menus et pages communes de l'application | à venir |

## Utilisation (PlatformIO)

```ini
[env:esp32dev]
platform = espressif32@6.3.2
framework = arduino
board = esp32dev
board_build.partitions = min_spiffs.csv
lib_deps = https://github.com/fquillerier/esp32-socle.git#v0.1.0
```

Chaque appareil fixe la version du socle qu'il utilise : une évolution du socle n'arrive dans un appareil que
lorsqu'on la reprend volontairement.

## Tests

Les parties pures (journal, versions, JSON, textes) se testent sur PC :

```sh
g++ -std=c++17 -Isrc test/host/test_socle.cpp src/socle/{version,json,journal,textes,historique}.cpp -o t && ./t
```
