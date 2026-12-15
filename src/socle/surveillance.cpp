#include "surveillance.h"

#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>
#include <ping/ping_sock.h>

#include "noyau.h"

namespace socle {

static const uint32_t TOUS_LES_MS = 900000UL;  // 15 min
static const uint8_t REDEMARRER_APRES = 2;     // échecs de suite

static volatile int g_reponses = 0;
static volatile bool g_fini = true;
static esp_ping_handle_t g_ping = nullptr;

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
    cfg.count = 1;
    cfg.timeout_ms = 2000;
    cfg.task_stack_size = 3072;
    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = surReponse;
    cbs.on_ping_end = surFin;
    g_reponses = 0;
    g_fini = false;
    if (esp_ping_new_session(&cfg, &cbs, &g_ping) != ESP_OK) {
        g_ping = nullptr;
        g_fini = true;
        return;
    }
    esp_ping_start(g_ping);
}

void Surveillance::boucle() {
    static uint32_t dernier = 0;
    static bool premier = true;  // premier contrôle 1 min après le démarrage
    static bool attente = false, arme = false;
    static uint8_t echecs = 0, echecsConnexion = 0;
    if (WiFi.status() != WL_CONNECTED) {  // la perte du Wi-Fi est gérée par le réseau
        attente = false;
        echecs = 0;
        return;
    }
    if (attente && g_fini) {
        attente = false;
        if (g_reponses > 0) {
            if (!arme)
                noyau().journal('S', "Contrôle réseau : la box %s répond", WiFi.gatewayIP().toString().c_str());
            else if (echecs)
                noyau().journal('S', "Contrôle réseau : la box répond de nouveau");
            arme = true;
            echecs = 0;
        } else if (arme) {
            echecs++;
            noyau().journal('E', "Contrôle réseau : la box ne répond pas (%u/%u) · Wi-Fi %d dBm", echecs,
                            REDEMARRER_APRES, (int)WiFi.RSSI());
            if (echecs >= REDEMARRER_APRES)
                noyau().redemarrer("surveillance : réseau injoignable depuis environ 30 min");
        }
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
        attente = !g_fini;
    }
}

}  // namespace socle
