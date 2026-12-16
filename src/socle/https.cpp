#include "https.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/semphr.h>

#include "noyau.h"

namespace socle {

static SemaphoreHandle_t verrouTls() {
    static SemaphoreHandle_t v = xSemaphoreCreateMutex();
    return v;
}

JetonTls::JetonTls(uint32_t attenteMs) { ok_ = xSemaphoreTake(verrouTls(), pdMS_TO_TICKS(attenteMs)) == pdTRUE; }
JetonTls::~JetonTls() {
    if (ok_) xSemaphoreGive(verrouTls());
}

static String memoire() {
    return " (mémoire " + String(ESP.getFreeHeap() / 1024) + " Ko, bloc " + String(ESP.getMaxAllocHeap() / 1024) +
           " Ko)";
}

bool lireHttps(const String& url, std::string& sortie, String& erreur, const char* service) {
    // Nom du serveur : vérifié à part, pour distinguer un problème de DNS d'un problème de connexion.
    int d = url.indexOf("://"), f = url.indexOf('/', d + 3);
    String hote = url.substring(d + 3, f < 0 ? url.length() : f);
    IPAddress ip;
    if (!WiFi.hostByName(hote.c_str(), ip)) {
        erreur = String(service) + " : nom " + hote + " introuvable (DNS)";
        return false;
    }
    JetonTls jeton(60000);
    if (!jeton.ok()) {
        erreur = String(service) + " : une autre connexion chiffrée est en cours";
        return false;
    }
    if (ESP.getMaxAllocHeap() < BLOC_TLS) {
        erreur = String(service) + " : mémoire trop morcelée pour une connexion chiffrée" + memoire();
        return false;
    }
    activite(service);
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(20);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    http.setConnectTimeout(10000);
    http.setTimeout(15000);
    if (!http.begin(client, url)) {
        erreur = String(service) + " : adresse impossible à ouvrir";
        activite("");
        return false;
    }
    int code = http.GET();
    if (code != 200) {
        if (code < 0) {
            char tls[96] = "";
            client.lastError(tls, sizeof(tls));
            // Messages courts : le journal garde 120 caractères par ligne.
            erreur = String(service) + " : " + (tls[0] ? String(tls) : HTTPClient::errorToString(code)) + memoire();
        } else {
            erreur = String(service) + " a répondu " + String(code);
        }
        http.end();
        activite("");
        return false;
    }
    sortie = http.getString().c_str();
    http.end();
    activite("");
    return true;
}

}  // namespace socle
