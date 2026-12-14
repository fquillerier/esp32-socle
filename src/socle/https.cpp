#include "https.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

namespace socle {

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
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(20);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    http.setConnectTimeout(10000);
    http.setTimeout(15000);
    if (!http.begin(client, url)) {
        erreur = String(service) + " : adresse impossible à ouvrir";
        return false;
    }
    int code = http.GET();
    if (code != 200) {
        if (code < 0) {
            char tls[96] = "";
            client.lastError(tls, sizeof(tls));
            erreur = String(service) + " : " + HTTPClient::errorToString(code) + (tls[0] ? String(", ") + tls : "") +
                     ", " + hote + " = " + ip.toString() + memoire();
        } else {
            erreur = String(service) + " a répondu " + String(code);
        }
        http.end();
        return false;
    }
    sortie = http.getString().c_str();
    http.end();
    return true;
}

}  // namespace socle
