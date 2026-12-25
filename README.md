# esp32-socle

Socle commun des modules ESP32 de la maison : le spa, les radiateurs, et les suivants.

Chaque appareil n'apporte que ce qui lui est propre (le bus du spa, la radio des radiateurs, ses pages) ; le
socle fournit le reste, identique partout :

| Brique | Rôle | État |
|---|---|---|
| Noyau | identité, journal (survit aux redémarrages et coupures), heure, réglages, tâches planifiées, redémarrage propre | ✅ 0.1 |
| Boucle | automate : étapes nommées et chronométrées (`socle::etape`), chien de garde réarmé seulement par un tour complet ; une étape lente est notée au journal, celle qui fige le module aussi | ✅ 0.29 |
| Textes | catalogue des textes, français ; l'anglais s'ajoutera sans toucher au code | ✅ 0.1 |
| Réseau | point d'accès de configuration non bloquant, nom `.local`, recherche des réseaux, changement avec retour sur l'ancien ; page qui garde la saisie et réessaie seule pendant une coupure (0.31) | ✅ 0.2 |
| Web | serveur, application compressée, mot de passe, API, journal | ✅ 0.2 |
| Mise à jour | en ligne depuis GitHub (SHA-256), à la demande, version antérieure, envoi d'un fichier ; en mode installation, l'appareil ne démarre pas (`maj().enInstallation()`, à lire après `demarrer()`) | ✅ 0.3, mode installation 0.36 |
| MQTT / Home Assistant | connexion chiffrée ou non dans sa propre tâche, découverte, abonnements ; sur le port 443, par un tunnel web (WebSocket, chiffrement économe `tls_leger`, certificat vérifié contre `racines.h`, écrit par `outils/racines.py`) ; se coupe si la mémoire manque, et 1 h après un plantage (0.35) | ✅ 0.4, tunnel 0.34 |
| Module dans Home Assistant | « Dernière alerte », « Firmware » et « Mode production », communs à tous les appareils (`HaModule`, `ha.h`) ; `ha/historique.js` : lecture de l'historique de Home Assistant, commune aux cartes | ✅ 0.39 |
| Mémoire | `memoireLibre()`, `memoireMin()`, `memoireBloc()` : la seule à comparer à un seuil (`ESP.getFreeHeap()` compte environ 41 Ko inutilisables) ; MQTT s'ouvre au-dessus de 40 Ko et se coupe sous 12 Ko, redémarrage sous 8 Ko pendant 3 min | ✅ 0.39 |
| Historique | fichier circulaire en flash, enregistrement au choix de l'appareil, écritures groupées ; une écriture qui échoue ne fait rien avancer, au plus 64 relevés en attente, fichier limité à 40 Ko (leçons des radiateurs) | ✅ 0.23 |
| Courbe | `courbe(series, o)` dans `socle.js` : courbe SVG commune (mesure, consigne en pointillé, bandeau de chauffe, trous coupés), reprise des radiateurs | ✅ 0.23 |
| Calendrier | `SOCLE.calendrier(el, max)` dans `socle.js` : choix d'un jour sur un mois, en français, repris des radiateurs (2.3.1) ; `el.value` et « change » comme une liste | ✅ 0.28 |
| Météo | température extérieure lue par le téléphone chez Open-Meteo (comme le spa) ; le module ne garde que le lieu | ✅ 0.21 |
| Sécurité | actions (POST) acceptées seulement depuis l'application (en-tête X-Socle, contre les pages piégées), versions signées (ECDSA P-256) vérifiées avant installation | ✅ 0.9 |
| Surveillance | contrôle du réseau toutes les 15 min (connexion libre, ping de la box), redémarrage après 30 min sans réseau (repris du spa) | ✅ 0.9 |
| Mode production | pour un appareil piloté par Home Assistant (`Identite::modeProduction`) : au redémarrage, `noyau().production()` ; l'appareil ne démarre ni ses pages ni ses fonctions de dépannage, l'application se réduit à Home Assistant, Wi-Fi et mise à jour, le journal aux erreurs et avertissements (40 lignes, mémoire rendue). Quitté après un plantage. Avec `-Wl,--wrap=esp_wifi_init` dans les `build_flags` de l'appareil, la réserve du Wi-Fi y est limitée (0.39) | ✅ 0.37 |
| Sauvegarde | export et restauration des paramètres (fichier texte), sans historique, journal ni mots de passe | ✅ 0.9 |
| Interface | style du spa, en-tête, menu Plus, pages communes, dépannage protégé (0000), outil d'assemblage | ✅ 0.6 |

## Utilisation (PlatformIO)

```ini
[env:esp32dev]
platform = espressif32@6.9.0
framework = arduino
board = esp32dev
board_build.partitions = min_spiffs.csv
lib_deps = https://github.com/fquillerier/esp32-socle.git#<commit>  ; numéro complet du commit
```

Chaque appareil fixe la version du socle qu'il utilise, par le numéro de commit (comme le spa pour ses
bibliothèques) : une évolution du socle n'arrive dans un appareil que lorsqu'on la reprend volontairement.

## Tests

Les parties pures (journal, versions, JSON, textes) se testent sur PC :

```sh
g++ -std=c++17 -Isrc test/host/test_socle.cpp src/socle/{version,json,journal,textes,historique}.cpp -o t && ./t
```

## Application web d'un appareil

L'appareil écrit seulement ses parties (vues, menu, dépannage, style, script) dans un fichier HTML découpé par
des commentaires ; `outils/assembler.py` les fusionne avec le socle (`web/`) et produit l'en-tête compressé :

```sh
python3 outils/assembler.py --socle web --appareil examples/minimal/web/appareil.html --titre Exemple \
  --entete examples/minimal/src/webui.h --html build/index.html
```

`build/index.html?demo` s'ouvre dans un navigateur sans module (données fictives).

## Versions signées

Une seule clé pour tous les appareils : la clé publique est dans `src/socle/cle_publique.h` (ECDSA P-256). La mise à
jour en ligne exige dans le manifeste, pour chaque variante, `"sig"` : la signature DER, en hexadécimal, du fichier :

```sh
openssl dgst -sha256 -sign cle_privee.pem -out f.sig firmware.bin && xxd -p f.sig | tr -d '\n'
```

La clé privée reste dans les secrets GitHub du dépôt de chaque appareil ; l'envoi d'un fichier depuis l'application
(protégé par le mot de passe) reste possible sans signature.
