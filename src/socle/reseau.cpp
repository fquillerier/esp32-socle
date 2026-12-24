#include "reseau.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <string.h>

#include "json.h"
#include "noyau.h"
#include "web.h"

namespace socle {

static Reseau g_reseau;
Reseau& reseau() { return g_reseau; }

static WiFiManager g_wm;

// Fournie par la bibliothèque Wi-Fi d'Espressif, sans en-tête public : la connexion utilise-t-elle les trames de
// gestion protégées (PMF, obligatoires en WPA3) ?
extern "C" uint16_t esp_wifi_sta_pmf_enabled(void);
static const uint32_t CONNEXION_MS = 25000UL;  // délai pour rejoindre un nouveau réseau
static const uint32_t PORTAIL_S =
    300;  // le portail se referme après 5 min sans action, le module réessaie son réseau...
// ...et rouvre le portail s'il reste introuvable : 1 min sans réseau enregistré, 5 min avec (0.24.1 : une coupure de
// la box ne doit pas faire basculer le module en point d'accès au bout d'une minute).
static const uint32_t PORTAIL_APRES_MS = 60000UL;
static const uint32_t PORTAIL_APRES_ENREGISTRE_MS = 300000UL;

const char* Reseau::qualite(int r) {
    if (r >= -60) return "excellent";
    if (r >= -67) return "bon";
    if (r >= -75) return "moyen";
    if (r >= -82) return "faible";
    return "très faible";
}

bool Reseau::connecte() const { return WiFi.status() == WL_CONNECTED; }
int Reseau::rssi() const { return connecte() ? WiFi.RSSI() : 0; }
String Reseau::ssid() const { return connecte() ? WiFi.SSID() : String(); }
String Reseau::ip() const { return connecte() ? WiFi.localIP().toString() : String(); }

void Reseau::demarrer() {
    dernier_.reserve(128);  // même emplacement à chaque changement de réseau (voir maj.cpp)
    const Identite& id = noyau().identite();
    WiFi.setHostname(id.nom);  // avant WiFi.mode(), pour être transmis à la box
    WiFi.mode(WIFI_STA);
    // Module sur secteur : radio toujours à l'écoute. En veille (réglage par défaut d'Arduino), il ne reçoit qu'au
    // réveil suivant, et le 23/12 il est devenu injoignable alors qu'il se croyait connecté.
    WiFi.setSleep(false);
    // Canal de 20 MHz : conseillé par Espressif quand il y a beaucoup de Wi-Fi autour ; le débit suffit largement.
    esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    // Mode du réseau enregistré, toujours réglé : la bibliothèque garde le dernier mode en mémoire flash.
    reseauSimple_ = noyau().reglagesSocle().getString("wifi_simple", "");
    wifi_config_t conf = {};
    char ssid[sizeof(conf.sta.ssid) + 1] = "";
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) memcpy(ssid, conf.sta.ssid, sizeof(conf.sta.ssid));
    reglerMode(ssid[0] && reseauSimple_ == ssid);
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);  // plusieurs bornes du même nom : la plus forte
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.setAutoReconnect(true);

    g_wm.setHostname(id.hote());
    g_wm.setTitle(id.titre);
    g_wm.setConfigPortalBlocking(false);  // l'appareil continue de tourner pendant le portail
    g_wm.setConfigPortalTimeout(PORTAIL_S);
    g_wm.setConnectTimeout(20);
    g_wm.setSaveConfigCallback([] { noyau().journal('S', "Réseau Wi-Fi choisi depuis le point d'accès"); });
    // Connecté : la ligne complète (signal, IP, adresse) est écrite par boucle() ; rien ici, pour ne pas la doubler.
    if (!g_wm.autoConnect(id.pointAcces)) {
        portailOuvert_ = true;
        portailMs_ = millis();
        noyau().journal('S', "Wi-Fi : réseau introuvable, point d'accès « %s » ouvert", id.pointAcces);
    }
    noyau().vivant();  // autoConnect() a pu prendre 20 s et plus
    routes();
}

void Reseau::portail(bool ouvrir) {
    const Identite& id = noyau().identite();
    if (ouvrir && !portailOuvert_) {
        web().arreter();  // le portail a son propre serveur sur le port 80
        g_wm.startConfigPortal(id.pointAcces);
        portailOuvert_ = true;
        portailMs_ = millis();
        noyau().journal('S', "Wi-Fi : réseau toujours introuvable, point d'accès « %s » ouvert", id.pointAcces);
    } else if (!ouvrir && portailOuvert_) {
        g_wm.stopConfigPortal();
        portailOuvert_ = false;
        web().reprendre();
    }
}

void Reseau::lancerMdns(uint32_t maintenant) {
    const Identite& id = noyau().identite();
    mdnsMs_ = maintenant;
    MDNS.end();
    bool b = MDNS.begin(id.hote());
    bool a = b && MDNS.addService("http", "tcp", 80);
    if (!a && !mdnsEchec_)  // une seule ligne tant que l'échec dure ; nouvel essai chaque minute
        noyau().journal('E', "mDNS : %s.local non annoncé (begin %s, addService %s)", id.hote(), b ? "OK" : "refusé",
                        a ? "OK" : "refusé");
    else if (a && mdnsEchec_)
        noyau().journal('S', "mDNS : %s.local annoncé", id.hote());
    mdnsOk_ = a;
    mdnsEchec_ = !a;
}

// Vrai tant que la connexion est refaite en WPA2 : le reste de la boucle attend la connexion définitive.
bool Reseau::passerEnWpa2(bool connecte, uint32_t maintenant) {
    switch (wpa2_.tour(connecte, connecte && esp_wifi_sta_pmf_enabled(), !portailOuvert_ && !travail_, maintenant)) {
        case EssaiWpa2::COUPER:
            // Après la connexion : WiFi.begin() remet le choix automatique à chaque fois. Réglage relu par la
            // bibliothèque à la connexion suivante.
            if (esp_wifi_disable_pmf_config(WIFI_IF_STA) != ESP_OK)
                noyau().journal('W', "Wi-Fi : réglage WPA2 refusé par le module");
            esp_wifi_disconnect();
            etaitConnecte_ = false;
            break;
        case EssaiWpa2::CONNECTER:
            esp_wifi_connect();
            break;
        case EssaiWpa2::ABANDONNER:
            noyau().journal('W', "Wi-Fi : la box n'accepte pas le WPA2 seul, retour au choix automatique");
            if (!connecte) {
                esp_wifi_disconnect();
                WiFi.begin();
            }
            break;
        default:
            break;
    }
    return wpa2_.enCours();
}

void Reseau::reglerMode(bool simple) {
    uint8_t p = WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G;
    if (!simple) p |= WIFI_PROTOCOL_11N;
    if (esp_wifi_set_protocol(WIFI_IF_STA, p) != ESP_OK) noyau().journal('W', "Wi-Fi : réglage du mode refusé");
    simple_ = simple;
}

bool Reseau::simplifier() {
    if (simple_ || simpleRefuse_ || !connecte() || portailOuvert_ || travail_) return false;
    reseauSimple_ = WiFi.SSID();  // la boucle change de mode au tour suivant
    return true;
}

// Vrai pendant un changement de mode. Le mode voulu dépend seulement du réseau joint : un réseau choisi depuis le point
// d'accès repart donc en mode normal.
bool Reseau::changerMode(bool connecte, uint32_t maintenant) {
    if (!bascule_.enCours()) {
        if (!connecte || portailOuvert_ || travail_) return false;
        bool voulu = !simpleRefuse_ && reseauSimple_.length() && reseauSimple_ == WiFi.SSID();
        if (voulu == simple_) return false;
        reglerMode(voulu);
        esp_wifi_disconnect();
        etaitConnecte_ = false;
        bascule_.lancer(maintenant);
        return true;
    }
    switch (bascule_.tour(connecte, maintenant)) {
        case Bascule::CONNECTER:
            esp_wifi_connect();  // pas WiFi.begin(), qui remettrait le choix automatique du WPA3
            break;
        case Bascule::REUSSI:
            if (simple_) noyau().reglagesSocle().putString("wifi_simple", reseauSimple_);
            break;
        case Bascule::REFUSE:
            if (simple_) {
                noyau().journal('W', "Wi-Fi : la box refuse le mode simplifié, retour au mode normal");
                simpleRefuse_ = true;
                reseauSimple_ = "";
                noyau().reglagesSocle().remove("wifi_simple");
            }
            reglerMode(false);
            esp_wifi_disconnect();
            WiFi.begin();
            essaiMs_ = maintenant;
            break;
        default:
            break;
    }
    return bascule_.enCours();
}

void Reseau::boucle() {
    uint32_t maintenant = millis();
    if (portailOuvert_) {
        g_wm.process();
        // Le portail s'est refermé seul (délai) : on réessaie le réseau enregistré.
        if (!g_wm.getConfigPortalActive() && !g_wm.getWebPortalActive()) {
            portailOuvert_ = false;
            web().reprendre();
            essaiMs_ = maintenant;
            WiFi.mode(WIFI_STA);
            WiFi.begin();
        }
    }

    bool c = connecte();
    if (!bascule_.enCours() && passerEnWpa2(c, maintenant)) return;
    if (changerMode(c, maintenant)) return;
    if (c && !etaitConnecte_) {
        if (portailOuvert_) portail(false);
        const Identite& id = noyau().identite();
        // 0.24.1 : à chaque reconnexion, mDNS et serveur web repartent de zéro. Avant, MDNS.begin() sans end() et
        // un serveur gardé depuis le portail pouvaient laisser la page injoignable depuis le réseau.
        lancerMdns(maintenant);
        if (!web().demarre())
            web().demarrer();
        else
            web().relancer();
        // Une seule ligne pour le Wi-Fi et le serveur web (avant 0.20 : trois lignes à chaque démarrage).
        noyau().journal('S', "Wi-Fi « %s », %d dBm (%s), IP %s, http://%s.local%s", WiFi.SSID().c_str(), WiFi.RSSI(),
                        qualite(WiFi.RSSI()), WiFi.localIP().toString().c_str(), id.hote(),
                        web().motDePasseDefini() ? ", mot de passe actif" : "");
        wifi_ap_record_t ap;
        wifi_bandwidth_t largeur = WIFI_BW_HT40;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && esp_wifi_get_bandwidth(WIFI_IF_STA, &largeur) == ESP_OK)
            noyau().journal('S', "Wi-Fi : canal %u, box en %u MHz, module en %u MHz, trames protégées (WPA3) : %s",
                            ap.primary, ap.second == WIFI_SECOND_CHAN_NONE ? 20 : 40, largeur == WIFI_BW_HT20 ? 20 : 40,
                            esp_wifi_sta_pmf_enabled() ? "oui" : "non");
        noyau().journal('S', "Wi-Fi : mode %s, bibliothèque %s", simple_ ? "simplifié (802.11g)" : "normal (802.11n)",
                        esp_get_idf_version());
        if (quandConnecte_) quandConnecte_();
    } else if (!c && etaitConnecte_) {
        essaiMs_ = maintenant;
        noyau().journal('E', "Wi-Fi perdu, reconnexion");
    }
    etaitConnecte_ = c;
    // mDNS refusé → nouvel essai chaque minute tant que le Wi-Fi tient.
    if (c && !mdnsOk_ && maintenant - mdnsMs_ > 60000UL) lancerMdns(maintenant);
    // Réseau introuvable depuis un moment, hors changement en cours : on rouvre le portail.
    if (!c && !portailOuvert_ && !travail_ && essaiMs_ &&
        maintenant - essaiMs_ > (g_wm.getWiFiIsSaved() ? PORTAIL_APRES_ENREGISTRE_MS : PORTAIL_APRES_MS))
        portail(true);

    // Recherche asynchrone
    if (recherche_) {
        int n = WiFi.scanComplete();
        // Connecté, le module revient sur son canal entre deux canaux scannés : la recherche peut durer plus que
        // le délai d'Arduino (~6 s), qui la déclare alors ratée alors qu'elle continue. On attend les vrais
        // résultats jusqu'à 15 s ; un vrai échec garde la liste précédente.
        if (n == WIFI_SCAN_FAILED && maintenant - rechercheMs_ < 15000) n = WIFI_SCAN_RUNNING;
        if (n == WIFI_SCAN_FAILED) {
            recherche_ = false;
            rechercheEchec_ = true;
            noyau().journal('W', "Recherche Wi-Fi échouée (pas de réponse en 15 s)");
        } else if (n != WIFI_SCAN_RUNNING) {
            recherche_ = false;
            rechercheEchec_ = false;
            npoints_ = 0;
            for (int i = 0; i < n && npoints_ < MAX_POINTS; i++) {
                Point& p = points_[npoints_++];
                p.ssid = WiFi.SSID(i);
                p.bssid = WiFi.BSSIDstr(i);
                p.rssi = WiFi.RSSI(i);
                p.canal = WiFi.channel(i);
                p.ouvert = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
            }
            WiFi.scanDelete();
            rechercheA_ = noyau().epoch();
            noyau().journal('S', "Recherche Wi-Fi : %d points d'accès vus", npoints_);
        }
    }

    // Changement de réseau, avec retour sur l'ancien en cas d'échec
    if (travail_ == 1 && maintenant - travailMs_ > 800) {  // laisser partir la réponse HTTP
        noyau().journal('W', "Changement de réseau Wi-Fi : « %s »", nouveauSsid_.c_str());
        wpa2_.nouveauReseau();
        simpleRefuse_ = false;
        WiFi.disconnect(false);
        delay(100);
        reglerMode(reseauSimple_ == nouveauSsid_);
        if (nouveauMdp_.length())
            WiFi.begin(nouveauSsid_.c_str(), nouveauMdp_.c_str());
        else
            WiFi.begin(nouveauSsid_.c_str());
        travail_ = 2;
        travailMs_ = maintenant;
    } else if (travail_ == 2) {
        if (c) {
            fin(true, "Connecté à « " + WiFi.SSID() + " », " + String(WiFi.RSSI()) + " dBm (" + qualite(WiFi.RSSI()) +
                          "), IP " + WiFi.localIP().toString());
        } else if (maintenant - travailMs_ > CONNEXION_MS) {
            noyau().journal('E', "Échec de connexion à « %s » : retour à « %s »", nouveauSsid_.c_str(),
                            ancienSsid_.c_str());
            WiFi.disconnect(false);
            delay(100);
            reglerMode(reseauSimple_ == ancienSsid_);
            WiFi.begin(ancienSsid_.c_str(), ancienMdp_.c_str());
            travail_ = 3;
            travailMs_ = maintenant;
        }
    } else if (travail_ == 3) {
        if (c) {
            fin(false, "Connexion à « " + nouveauSsid_ + " » impossible (mot de passe ou signal ?) : retour à « " +
                           WiFi.SSID() + " »");
        } else if (maintenant - travailMs_ > CONNEXION_MS) {
            fin(false, "Connexion à « " + nouveauSsid_ + " » impossible, retour à « " + ancienSsid_ +
                           " » pas encore établi : le module réessaie seul, puis ouvre son point d'accès");
            essaiMs_ = maintenant;
        }
    }
}

void Reseau::fin(bool ok, const String& message) {
    travail_ = 0;
    dernier_ = message;
    dernierOk_ = ok;
    dernierA_ = noyau().epoch();
    noyau().journal(ok ? 'S' : 'E', "%s", message.c_str());
}

std::string Reseau::jsonEtat() const {
    bool c = connecte();
    std::string j = "{\"ssid\":" + jsonTexte(c ? WiFi.SSID().c_str() : "") + ",\"rssi\":" + std::to_string(rssi()) +
                    ",\"qualite\":" + jsonTexte(c ? qualite(WiFi.RSSI()) : "") +
                    ",\"bssid\":" + jsonTexte(c ? WiFi.BSSIDstr().c_str() : "") +
                    ",\"canal\":" + std::to_string(c ? WiFi.channel() : 0) + ",\"ip\":" + jsonTexte(ip().c_str()) +
                    ",\"mac\":" + jsonTexte(WiFi.macAddress().c_str()) +
                    ",\"nom\":" + jsonTexte((std::string(noyau().identite().hote()) + ".local").c_str()) +
                    ",\"recherche\":" + jsonBool(recherche_) + ",\"rechercheEchec\":" + jsonBool(rechercheEchec_) +
                    ",\"rechercheA\":" + std::to_string(rechercheA_) + ",\"travail\":" + std::to_string(travail_) +
                    ",\"dernier\":" + jsonTexte(dernier_.c_str()) + ",\"dernierOk\":" + jsonBool(dernierOk_) +
                    ",\"dernierA\":" + std::to_string(dernierA_) + ",\"reseaux\":[";
    for (int i = 0; i < npoints_; i++) {
        if (i) j += ",";
        j += "{\"ssid\":" + jsonTexte(points_[i].ssid.c_str()) + ",\"bssid\":" + jsonTexte(points_[i].bssid.c_str()) +
             ",\"rssi\":" + std::to_string(points_[i].rssi) + ",\"canal\":" + std::to_string(points_[i].canal) +
             ",\"ouvert\":" + jsonBool(points_[i].ouvert) + "}";
    }
    return j + "]}";
}

void Reseau::routes() {
    Web& w = web();
    w.route("/api/wifi", HTTP_GET, [this, &w] { w.json(jsonEtat()); });
    w.route("/api/wifi/scan", HTTP_POST, [this, &w] {
        if (recherche_ || travail_) return w.erreur("occupé");
        // Asynchrone, sans les réseaux cachés (sans nom, ils ne s'affichent pas : la recherche est plus courte).
        WiFi.scanNetworks(true, false);
        recherche_ = true;
        rechercheMs_ = millis();
        w.ok();
    });
    w.route("/api/wifi/connect", HTTP_POST, [this, &w] {
        String s = w.arg("ssid"), p = w.arg("pass");
        if (!s.length() || s.length() > 32 || p.length() > 63)
            return w.erreur("nom de réseau ou mot de passe invalide");
        if (recherche_ || travail_) return w.erreur("occupé");
        ancienSsid_ = WiFi.SSID();
        ancienMdp_ = WiFi.psk();
        nouveauSsid_ = s;
        nouveauMdp_ = p;
        travail_ = 1;
        travailMs_ = millis();
        w.ok();
    });
    w.route("/api/wifi/oublier", HTTP_POST, [&w] {
        noyau().journal('W', "Réseau Wi-Fi oublié : point d'accès au redémarrage");
        w.ok();
        noyau().apres(800, [] {
            noyau().reglagesSocle().remove("wifi_simple");
            WiFi.disconnect(true, true);  // efface le réseau enregistré
            noyau().redemarrer("réseau Wi-Fi oublié");
        });
    });
}

}  // namespace socle
