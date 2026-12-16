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

static void* g_reserve = nullptr;

void prendreReserveTls() {
    if (g_reserve) return;
    if (xSemaphoreTake(verrouTls(), 0) != pdTRUE) return;  // une connexion est en cours : plus tard
    g_reserve = malloc(RESERVE_TLS);
    xSemaphoreGive(verrouTls());
}

bool reserveTlsPrise() { return g_reserve != nullptr; }

JetonTls::JetonTls(uint32_t attenteMs, bool libererReserve) {
    ok_ = xSemaphoreTake(verrouTls(), pdMS_TO_TICKS(attenteMs)) == pdTRUE;
    if (ok_ && libererReserve && g_reserve) {
        free(g_reserve);
        g_reserve = nullptr;
        reserve_ = true;
    }
}

JetonTls::~JetonTls() {
    if (!ok_) return;
    if (reserve_ && !g_reserve) g_reserve = malloc(RESERVE_TLS);  // aussitôt, dans le trou laissé par la connexion
    xSemaphoreGive(verrouTls());
}

// Corps de la réponse : tampon fixe (pas de chaîne qui grandit dans le trou de la réserve pendant la connexion).
static char g_corps[4096];
class FluxTampon : public Stream {
  public:
    size_t n = 0;
    bool plein = false;
    size_t write(uint8_t c) override {
        if (n + 1 >= sizeof(g_corps)) {
            plein = true;
            return 0;
        }
        g_corps[n++] = (char)c;
        return 1;
    }
    size_t write(const uint8_t* b, size_t l) override {
        size_t k = 0;
        while (k < l && write(b[k])) k++;
        return k;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}
};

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
    FluxTampon corps;
    http.writeToStream(&corps);
    http.end();
    activite("");
    if (corps.plein) {
        erreur = String(service) + " : réponse trop longue";
        return false;
    }
    sortie.assign(g_corps, corps.n);
    return true;
}

}  // namespace socle
