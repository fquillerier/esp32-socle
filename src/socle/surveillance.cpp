#include "surveillance.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <ping/ping_sock.h>
#include <sdkconfig.h>

// La requête vers soi-même passe par l'interface de bouclage de lwIP ; sans elle, ce contrôle est désactivé
// (sinon il échouerait toujours et ferait redémarrer le module).
#ifdef CONFIG_LWIP_NETIF_LOOPBACK
#define SOCLE_CONTROLE_HTTP 1
#else
#define SOCLE_CONTROLE_HTTP 0
#warning "lwIP sans bouclage : contrôle HTTP de la surveillance désactivé"
#endif

#include "automate.h"
#include "controle_box.h"
#include "https.h"
#include "journal.h"
#include "memoire.h"
#include "noyau.h"
#include "reseau.h"

namespace socle {

static const uint32_t TOUS_LES_MS = 900000UL;  // 15 min
// Après un échec du contrôle HTTP, nouvel essai toutes les 2 min (au lieu de 15) et redémarrage au 3e échec :
// une page figée est traitée en 5 min environ au lieu de 30.
static const uint32_t HTTP_REESSAI_MS = 120000UL;
static const uint8_t HTTP_REDEMARRER_APRES = 3;

static volatile int g_reponses = 0;
static uint32_t g_pingsRecus = 0, g_pingsEnvoyes = 0;  // depuis le dernier bilan : qualité de la liaison
static volatile bool g_fini = true;
static esp_ping_handle_t g_ping = nullptr;

// Requête HTTP vers soi-même, depuis une tâche à part (le serveur web tourne dans la boucle principale).
static volatile int8_t g_http = -1;  // -1 en cours ou pas lancée, 0 échec, 1 réponse
// Contrôle exécuté dans la tâche de fond commune du socle (le serveur web tourne dans la boucle principale).
// 0.24.1 : sur l'adresse du module dans le réseau, plus sur 127.0.0.1 : le 19/12, la boucle locale répondait alors
// que la page était injoignable depuis le réseau depuis 5 h.
static bool controleHttp() {
    uint32_t ip = (uint32_t)WiFi.localIP();  // octets dans l'ordre réseau, comme s_addr
    if (!ip) return false;
    int fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    bool ok = false;
    struct timeval tv = {8, 0};
    lwip_setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    lwip_setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(80);
    a.sin_addr.s_addr = ip;
    if (lwip_connect(fd, (struct sockaddr*)&a, sizeof(a)) == 0) {
        static const char REQ[] = "GET /api/vie HTTP/1.0\r\n\r\n";
        if (lwip_send(fd, REQ, sizeof(REQ) - 1, 0) > 0) {
            char b[16] = {};
            int n = lwip_recv(fd, b, sizeof(b) - 1, 0);
            ok = n >= 9 && strncmp(b, "HTTP/1.", 7) == 0;
        }
    }
    lwip_close(fd);
    return ok;
}

static bool lancerHttp() {
    g_http = -1;
    if (noyau().enFond([] { g_http = controleHttp() ? 1 : 0; })) return true;
    g_http = 0;
    return false;
}

// Trace en mémoire RTC (non effacée par un plantage ou le chien de garde, perdue au débranchement) : ce que
// faisait le module et sa mémoire à ce moment-là.
struct Trace {
    uint32_t magie, tas, tasMin, bloc;
    char activite[40];
    char etape[24];  // étape de la boucle en cours (0.29.0)
};
static RTC_NOINIT_ATTR Trace g_trace;
static Trace g_avant;  // copie de la trace du démarrage précédent, prise avant que celui-ci n'écrive la sienne
// Mémoire presque épuisée, 3 min de suite : redémarrage propre plutôt qu'un plantage. Sous le plus bas normal des
// radiateurs (22 Ko, à l'envoi des pièces à Home Assistant).
static const uint32_t MEMOIRE_EPUISEE = 8 * 1024, BLOC_EPUISE = 4 * 1024;

static const uint32_t MAGIE_TRACE = 0x534f434d;  // 0.29.0 : étape ajoutée

// Ce que faisait le module quand la mémoire est descendue le plus bas (l'activité, pas celle de la minute du relevé).
static char g_minActivite[40];
static void noterMinimum() {
    static uint32_t vu = UINT32_MAX;
    uint32_t mini = memoireMin();
    if (mini >= vu) return;
    vu = mini;
    strlcpy(g_minActivite, g_trace.activite, sizeof(g_minActivite));
}

void activite(const char* texte) {
    noterMinimum();
    g_trace.magie = MAGIE_TRACE;
    g_trace.tas = memoireLibre();
    g_trace.tasMin = memoireMin();
    g_trace.bloc = memoireBloc();
    strncpy(g_trace.activite, texte ? texte : "", sizeof(g_trace.activite) - 1);
    g_trace.activite[sizeof(g_trace.activite) - 1] = 0;
}

void conserverTrace() {
    g_avant = g_trace;
    g_avant.activite[sizeof(g_avant.activite) - 1] = 0;
    g_avant.etape[sizeof(g_avant.etape) - 1] = 0;
    activite("");  // mémoire de ce démarrage-ci, au cas où il se figerait avant la première activité
    etapeEnCours("démarrage");
}

void etapeEnCours(const char* nom) { strlcpy(g_trace.etape, nom, sizeof(g_trace.etape)); }

// Réservation de mémoire refusée (n'importe quelle tâche) : notée ici, écrite au journal par la boucle.
static volatile uint32_t g_refusTaille = 0, g_refusNombre = 0;
static char g_refusActivite[40], g_refusTache[configMAX_TASK_NAME_LEN];
static void refus(size_t taille, uint32_t, const char*) {
    if (!g_refusNombre++) {
        g_refusTaille = taille;
        memcpy(g_refusActivite, g_trace.activite, sizeof(g_refusActivite));
        g_refusActivite[sizeof(g_refusActivite) - 1] = 0;
        strlcpy(g_refusTache, pcTaskGetName(nullptr), sizeof(g_refusTache));
    }
}

// Signe de vie, gardé en mémoire flash pour survivre à un débranchement.
struct Vie {
    uint32_t epoch, marche_s, tas, tasMin, bloc;
    int8_t rssi;
};

static void ecrireVie() {
    Vie v = {noyau().epoch(), millis() / 1000, memoireLibre(),
             memoireMin(),    memoireBloc(),   (int8_t)(WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0)};
    noyau().reglagesSocle().putBytes("vie", &v, sizeof(v));
}

static String duree(uint32_t s) {
    char b[32];
    if (s >= 86400)
        snprintf(b, sizeof(b), "%u j %u h", s / 86400, (s % 86400) / 3600);
    else
        snprintf(b, sizeof(b), "%u h %02u", s / 3600, (s % 3600) / 60);
    return b;
}

// Marge restante de la pile de chaque tâche connue (plus petite marge depuis sa création). Une pile qui
// déborde fait planter le module sans rapport avec la mémoire libre : jamais mesuré avant 0.20.
static void journalPiles(bool seulementSiBasse) {
    static const char* const TACHES[] = {"loopTask", "fond", "mqtt", "radio", "majverif", "maj"};
    char ligne[JOURNAL_LONGUEUR];
    size_t n = snprintf(ligne, sizeof(ligne), "Piles, marge :");
    bool basse = false;
    for (const char* nom : TACHES) {
        TaskHandle_t h = xTaskGetHandle(nom);
        if (!h) continue;
        unsigned marge = (unsigned)uxTaskGetStackHighWaterMark(h);  // en octets sur l'ESP32
        if (marge < 768) basse = true;
        if (n < sizeof(ligne)) n += snprintf(ligne + n, sizeof(ligne) - n, " %s %u", nom, marge);
    }
    if (!seulementSiBasse || basse) noyau().journal(basse ? 'E' : 'S', "%s octets", ligne);
}

// Après un démarrage qui n'a pas été demandé : UNE ligne (avant 0.20, deux : « Démarrage imprévu » coupée à 120
// caractères, puis « Juste avant »). Heure et durée : dernier signe de vie en flash (survit à un débranchement) ;
// activité et mémoire : la trace en mémoire RTC si elle a survécu (plantage, chien de garde), sinon le signe de vie.
static void rapportDemarrage() {
    esp_reset_reason_t r = esp_reset_reason();
    bool trace = g_avant.magie == MAGIE_TRACE && (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
                                                  r == ESP_RST_WDT || r == ESP_RST_BROWNOUT);
    Vie v{};
    bool vie = r != ESP_RST_SW && noyau().reglagesSocle().getBytes("vie", &v, sizeof(v)) == sizeof(v);
    // Redémarrage demandé : sa raison est dans la ligne « Démarrage n° ».
    if (r == ESP_RST_SW || (!vie && !trace)) {
        activite("démarrage");
        return;
    }
    char quand[48] = "";
    struct tm t;
    if (vie && v.epoch && noyau().heureLocale(v.epoch, t)) {
        char h[20];
        strftime(h, sizeof(h), "%d/%m %H:%M", &t);
        snprintf(quand, sizeof(quand), " vu le %s après %s ·", h, duree(v.marche_s).c_str());
    }
    uint32_t tas = trace ? g_avant.tas : v.tas, tasMin = trace ? g_avant.tasMin : v.tasMin,
             bloc = trace ? g_avant.bloc : v.bloc;
    char quoi[72] = "activité inconnue";
    if (trace)
        snprintf(quoi, sizeof(quoi), "%s%s%s", g_avant.etape[0] ? g_avant.etape : "entre deux tours",
                 g_avant.activite[0] ? ", " : "", g_avant.activite);
    noyau().journal('W', "Imprévu :%s %s · mémoire %u Ko (min %u), bloc %u Ko · Wi-Fi %d dBm", quand, quoi, tas / 1024,
                    tasMin / 1024, bloc / 1024, vie ? (int)v.rssi : 0);
    activite("démarrage");
}

Surveillance& surveillance() {
    static Surveillance s;
    return s;
}

static void surReponse(esp_ping_handle_t, void*) { g_reponses++; }
static void surFin(esp_ping_handle_t, void*) { g_fini = true; }

static bool connexionLibre() {
    int fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    lwip_close(fd);
    return true;
}

static void lancerPing() {
    IPAddress gw = WiFi.gatewayIP();
    if (gw == IPAddress(0, 0, 0, 0)) return;
    if (g_ping) {
        esp_ping_delete_session(g_ping);
        g_ping = nullptr;
    }
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    IP_ADDR4(&cfg.target_addr, gw[0], gw[1], gw[2], gw[3]);
    cfg.count = ControleBox::PINGS;
    cfg.timeout_ms = 2000;
    cfg.task_stack_size = 3072;
    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = surReponse;
    cbs.on_ping_end = surFin;
    g_reponses = 0;
    g_fini = false;
    if (esp_ping_new_session(&cfg, &cbs, &g_ping) != ESP_OK) {
        g_ping = nullptr;
        g_reponses = 0;
        g_fini = true;  // compté comme un échec (souvent : plus assez de mémoire)
        return;
    }
    esp_ping_start(g_ping);
}

void Surveillance::boucle() {
    static uint32_t dernier = 0;
    static bool premier = true;  // premier contrôle 1 min après le démarrage
    static bool attente = false;
    static ControleBox box;
    static QualiteLiaison qualite;
    static uint8_t echecsConnexion = 0, echecsHttp = 0, memoireBasse = 0;
    static bool debut = true, attenteHttp = false, relance = false;
    static uint32_t vieMs = 0, bilanMs = 0, memoireMs = 0, sansWifiMs = 0, attenteHttpMs = 0, pingMs = 0, relanceMs = 0;
    uint32_t maintenant = millis();
    noterMinimum();
    if (debut) {
        debut = false;
        heap_caps_register_failed_alloc_callback(refus);
        rapportDemarrage();
        ecrireVie();
        vieMs = bilanMs = maintenant;
    }
    if (maintenant - vieMs >= 600000UL) {  // 10 min
        vieMs = maintenant;
        ecrireVie();
    }
    static bool pilesVues = false;
    if (!pilesVues && maintenant >= 600000UL) {  // 10 min après le démarrage : tout a tourné au moins une fois
        pilesVues = true;
        journalPiles(false);
    }
    if (maintenant - bilanMs >= 6 * 3600000UL) {
        bilanMs = maintenant;
        journalPiles(false);
        noyau().journal(
            'S', "Bilan : %s de fonctionnement, mémoire %u Ko (minimum %u Ko), plus grand bloc %u Ko, Wi-Fi %d dBm",
            duree(maintenant / 1000).c_str(), memoireLibre() / 1024, memoireMin() / 1024, memoireBloc() / 1024,
            WiFi.status() == WL_CONNECTED ? (int)WiFi.RSSI() : 0);
        if (g_pingsEnvoyes)
            noyau().journal('S', "Liaison avec la box : %u réponses sur %u essais", (unsigned)g_pingsRecus,
                            (unsigned)g_pingsEnvoyes);
        g_pingsRecus = g_pingsEnvoyes = 0;
        if (const Automate::Etape* e = automate().plusLongue())
            noyau().journal('S', "Boucle : étape la plus longue %u ms (%s)", (unsigned)e->maxMs, e->nom);
        automate().nouveauBilan();
    }
    if (maintenant - memoireMs >= 60000UL) {
        memoireMs = maintenant;
        if (!g_trace.activite[0] || !strcmp(g_trace.activite, "démarrage")) activite("");
        static uint8_t pilesMin = 0;
        if (++pilesMin >= 15) {  // toutes les 15 min : seulement si une marge passe sous 768 octets
            pilesMin = 0;
            journalPiles(true);
        }
        if (g_refusNombre) {
            noyau().journal('E', "Mémoire : %u réservation(s) refusée(s), la première de %u octets (tâche %s, %s)",
                            (unsigned)g_refusNombre, (unsigned)g_refusTaille, g_refusTache,
                            g_refusActivite[0] ? g_refusActivite : "boucle principale");
            g_refusNombre = 0;
        }
        // Nouveau plus bas de mémoire, sous 30 Ko seulement : noté avec ce que faisait le module (pour trouver le
        // responsable). Au-dessus, le minimum se lit en tête du fichier du journal.
        static uint32_t plusBasNote = 30 * 1024;
        uint32_t plusBas = memoireMin();
        if (plusBas < plusBasNote) {
            plusBasNote = plusBas > 4096 ? plusBas - 4096 : 0;
            noyau().journal('W', "Mémoire au plus bas : %u Ko (pendant : %s)", plusBas / 1024,
                            g_minActivite[0] ? g_minActivite : "boucle principale");
        }
        uint32_t tas = memoireLibre(), bloc = memoireBloc();
        if (tas < MEMOIRE_EPUISEE || bloc < BLOC_EPUISE) {
            memoireBasse++;
            noyau().journal('E', "Mémoire presque épuisée : %u Ko libres, plus grand bloc %u Ko (%u/3)", tas / 1024,
                            bloc / 1024, memoireBasse);
            if (memoireBasse >= 3) noyau().redemarrer("surveillance : mémoire épuisée");
        } else {
            memoireBasse = 0;
        }
    }
    if (relance) {  // Wi-Fi coupé par le contrôle de la box : reconnexion au tour suivant 100 ms après, sans attendre
                    // ici
        if (maintenant - relanceMs < 100) return;
        relance = false;
        WiFi.begin();
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        qualite.vider();  // nouvelle connexion : à juger de nouveau
        attente = false;  // les échecs du contrôle de la box restent comptés : la relance du Wi-Fi passe par ici
        // Le réseau rouvre le point d'accès de réglage ; s'il ne revient pas en 30 min et que personne n'est en
        // train de régler, on redémarre (certaines pertes ne se rattrapent qu'ainsi).
        if (!sansWifiMs) sansWifiMs = maintenant;
        if (WiFi.softAPgetStationNum() > 0) sansWifiMs = maintenant;
        if (maintenant - sansWifiMs > 1800000UL) noyau().redemarrer("surveillance : Wi-Fi absent depuis 30 min");
        return;
    }
    sansWifiMs = 0;
    // 0.24.1 : un contrôle qui ne rend jamais la main (tâche de fond bloquée) bloquait tous les suivants sans rien
    // dire. Au bout d'une minute, il compte comme un échec.
    if (attenteHttp && g_http < 0 && maintenant - attenteHttpMs > 60000UL) {
        noyau().journal('E', "Contrôle réseau : le contrôle du serveur web n'a pas abouti en 1 min");
        g_http = 0;
    }
    if (attenteHttp && g_http >= 0) {
        attenteHttp = false;
        if (g_http) {
            if (echecsHttp) noyau().journal('S', "Contrôle réseau : le serveur web répond de nouveau");
            echecsHttp = 0;
        } else {
            echecsHttp++;
            noyau().journal('E', "Contrôle réseau : le serveur web ne répond pas (%u/%u) · mémoire %u Ko, bloc %u Ko",
                            echecsHttp, HTTP_REDEMARRER_APRES, memoireLibre() / 1024, memoireBloc() / 1024);
            if (echecsHttp >= HTTP_REDEMARRER_APRES) noyau().redemarrer("surveillance : le serveur web ne répond plus");
        }
    }
    if (attente && g_fini) {
        attente = false;
        int recus = g_reponses;
        g_pingsRecus += recus;
        g_pingsEnvoyes += ControleBox::PINGS;
        bool premiere = !box.arme();
        uint8_t avant = box.mauvais();
        ControleBox::Action action = box.noter(recus, maintenant);
        if (premiere && box.arme())
            noyau().journal('S', "Contrôle réseau : la box %s répond", WiFi.gatewayIP().toString().c_str());
        if (avant && !box.mauvais())
            noyau().journal(recus < ControleBox::PINGS ? 'W' : 'S',
                            "Contrôle réseau : liaison %s (%d/%u) après %u mauvais contrôle(s)",
                            recus < ControleBox::PINGS ? "meilleure, encore des pertes" : "rétablie", recus,
                            ControleBox::PINGS, avant);
        else if (box.mauvais() == 1 || action != ControleBox::RIEN)
            // Une ligne au premier mauvais contrôle et à chaque action, pas toutes les 2 min.
            noyau().journal('E', "Contrôle réseau : %d/%u réponses de la box · Wi-Fi %d dBm, canal %d%s", recus,
                            ControleBox::PINGS, (int)WiFi.RSSI(), (int)WiFi.channel(),
                            action == ControleBox::RELANCER_WIFI ? ", relance du Wi-Fi" : "");
        // Les pertes durent malgré la connexion : mode simplifié, une seule fois par réseau, avant toute relance.
        bool jugee = !qualite.aJuger();
        bool pertes = qualite.noter(recus, ControleBox::PINGS);
        unsigned essais = qualite.nombre() * ControleBox::PINGS, reponses = essais - qualite.perdus();
        if (action != ControleBox::REDEMARRER && pertes && reseau().simplifier()) {
            noyau().journal('W', "Contrôle réseau : %u réponses sur %u, passage en mode simplifié (802.11g)", reponses,
                            essais);
            qualite.vider();
            return;
        }
        if (!jugee && !qualite.aJuger())
            noyau().journal(pertes ? 'W' : 'S', "Contrôle réseau : %u réponses sur %u depuis la connexion, mode %s",
                            reponses, essais, reseau().simple() ? "simplifié" : "normal");
        if (action == ControleBox::REDEMARRER) {
            noyau().redemarrer("surveillance : réseau injoignable depuis environ 30 min");
        } else if (action == ControleBox::RELANCER_WIFI) {
            WiFi.disconnect(false);
            relanceMs = maintenant;
            relance = true;
            return;
        }
    }
    if ((box.mauvais() || (box.arme() && qualite.aJuger())) && !attente && g_fini &&
        maintenant - pingMs > ControleBox::REESSAI_MS) {
        lancerPing();
        attente = true;
        pingMs = maintenant;
    }
    if (SOCLE_CONTROLE_HTTP && echecsHttp && !attenteHttp && maintenant - attenteHttpMs > HTTP_REESSAI_MS) {
        lancerHttp();
        attenteHttp = true;
        attenteHttpMs = maintenant;
    }
    if (premier ? millis() < 60000UL : millis() - dernier < TOUS_LES_MS) return;
    premier = false;
    dernier = millis();
    if (!connexionLibre()) {
        echecsConnexion++;
        noyau().journal('E', "Contrôle réseau : plus aucune connexion réseau disponible (%u)", echecsConnexion);
        if (echecsConnexion >= 2) noyau().redemarrer("surveillance : plus de connexion réseau disponible");
    } else {
        echecsConnexion = 0;
    }
    if (g_fini) {
        lancerPing();
        pingMs = maintenant;
        attente = true;  // un ping impossible à lancer est traité au tour suivant, comme une absence de réponse
    }
    if (SOCLE_CONTROLE_HTTP && !attenteHttp) {
        lancerHttp();
        attenteHttp = true;
        attenteHttpMs = maintenant;
    }
}

}  // namespace socle
