#include "https.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/semphr.h>

#include <memory>
#include <new>

#include "noyau.h"

namespace socle {

static portMUX_TYPE g_section = portMUX_INITIALIZER_UNLOCKED;

static SemaphoreHandle_t verrouTls() {
    static SemaphoreHandle_t v = xSemaphoreCreateMutex();
    return v;
}

static volatile int g_enAttente = 0;

JetonTls::JetonTls(uint32_t attenteMs, bool actif) {
    ok_ = false;
    if (!actif) return;  // connexion non chiffrée : pas de jeton
    SemaphoreHandle_t v = verrouTls();
    ok_ = xSemaphoreTake(v, 0) == pdTRUE;  // libre : pris tout de suite, sans se signaler
    if (ok_ || !attenteMs) return;
    // Occupé : on se signale, pour qu'une connexion MQTT chiffrée (qui garde le jeton toute sa session) le rende.
    portENTER_CRITICAL(&g_section);
    g_enAttente++;
    portEXIT_CRITICAL(&g_section);
    ok_ = xSemaphoreTake(v, pdMS_TO_TICKS(attenteMs)) == pdTRUE;
    portENTER_CRITICAL(&g_section);
    g_enAttente--;
    portEXIT_CRITICAL(&g_section);
}

bool JetonTls::demande() { return g_enAttente > 0; }

JetonTls::~JetonTls() {
    if (ok_) xSemaphoreGive(verrouTls());
}

// Corps de la réponse : tampon fixe (pas de chaîne qui grandit pendant la connexion).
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
    bool tls = url.startsWith("https://");
    // Seules les connexions chiffrées prennent le jeton : une lecture en HTTP simple (quelques Ko) ne fait plus
    // attendre une mise à jour ni couper la connexion MQTT chiffrée.
    JetonTls jeton(60000, tls);
    if (tls && !jeton.ok()) {
        erreur = String(service) + " : une autre requête est en cours";
        return false;
    }
    if (tls && ESP.getMaxAllocHeap() < BLOC_TLS) {
        erreur = String(service) + " : mémoire trop morcelée pour une connexion chiffrée" + memoire();
        return false;
    }
    activite(service);
    // Le client chiffré n'est construit que pour une adresse https:// (avant 0.20, il l'était à chaque relevé
    // météo, dans la pile de 6 Ko de la tâche de fond).
    WiFiClientSecure* securise = nullptr;
    WiFiClient simple;
    if (tls) {
        securise = new (std::nothrow) WiFiClientSecure();
        if (!securise) {
            erreur = String(service) + " : mémoire insuffisante" + memoire();
            activite("");
            return false;
        }
        securise->setInsecure();
        securise->setHandshakeTimeout(20);
    }
    std::unique_ptr<WiFiClientSecure> libere(securise);
    WiFiClient& client = tls ? (WiFiClient&)*securise : simple;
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
            char msg[96] = "";
            if (tls) securise->lastError(msg, sizeof(msg));
            // Messages courts : le journal garde 120 caractères par ligne.
            erreur = String(service) + " : " + (msg[0] ? String(msg) : HTTPClient::errorToString(code)) + memoire();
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
