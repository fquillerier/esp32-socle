#include "maj.h"

#include <HTTPClient.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <mbedtls/ecp.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#include "https.h"
#include "json.h"
#include "noyau.h"
#include "reprise.h"
#include "reseau.h"
#include "textes.h"
#include "version.h"
#include "web.h"

namespace socle {

static Maj g_maj;
Maj& maj() { return g_maj; }

// Après un redémarrage demandé pour installer : 20 s pour que le Wi-Fi et l'heure soient là.
static const uint32_t APRES_DEMARRAGE_MS = 20000UL;
// Version spéciale mémorisée avant le redémarrage : « la dernière publiée » (Home Assistant).
static const char* const DERNIERE = "derniere";

// Assez de mémoire pour installer sans redémarrer ? 120 Ko libres et 80 Ko d'un bloc (0.25.2).
static bool memoireSuffisante() { return ESP.getFreeHeap() >= 120UL * 1024 && ESP.getMaxAllocHeap() >= 80UL * 1024; }

// Vérifie la signature ECDSA (DER, en hexadécimal) de l'empreinte SHA-256 du fichier avec la clé de l'appareil.
// Renvoie "" si elle est bonne. Une vérification impossible (mémoire) refuse aussi le fichier, avec sa vraie cause.
static String erreurSignature(const uint8_t empreinte[32], const String& sigHex) {
    const char* fausse = "signature absente ou fausse : ce fichier n'a pas été publié par le dépôt de l'appareil";
    const char* cle = noyau().identite().clePublique;
    if (!cle) return "";  // appareil sans clé : l'empreinte seule
    size_t n = sigHex.length() / 2;
    if (n < 8 || n > 80 || sigHex.length() % 2) return fausse;
    uint8_t sig[80];
    for (size_t i = 0; i < n; i++) sig[i] = (uint8_t)strtoul(sigHex.substring(2 * i, 2 * i + 2).c_str(), nullptr, 16);
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int r = mbedtls_pk_parse_public_key(&pk, (const unsigned char*)cle, strlen(cle) + 1);
    if (r == 0) r = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, empreinte, 32, sig, n);
    mbedtls_pk_free(&pk);
    if (r == 0) return "";
    if (r == MBEDTLS_ERR_ECP_VERIFY_FAILED) return fausse;
    char err[96];
    snprintf(err, sizeof(err), "signature non vérifiée, erreur -0x%04x (mémoire %u Ko, bloc %u Ko)", (unsigned)-r,
             ESP.getFreeHeap() / 1024, ESP.getMaxAllocHeap() / 1024);
    return err;
}

static String prefixe() { return "https://github.com/" + String(noyau().identite().depot) + "/releases/download/"; }
// Une seule variante depuis 0.20 (la version légère n'existe plus) : la clé "complet" des manifestes publiés.
static const char* variante() { return "complet"; }

void Maj::demarrer(const char* versionMin) {
    versionMin_ = versionMin;
    // Textes réécrits à chaque vérification : capacité réservée une fois (une réaffectation réutilise le même
    // emplacement au lieu d'en prendre un nouveau ailleurs et de morceler la mémoire).
    url_.reserve(192);
    sha_.reserve(72);
    ver_.reserve(24);
    sig_.reserve(160);
    derniere_.reserve(24);
    derniereUrl_.reserve(192);
    derniereSha_.reserve(72);
    erreurVerif_.reserve(200);
    apresDemarrage_ = noyau().reglagesSocle().getString("maj_apres", "");
    if (apresDemarrage_.length()) {
        noyau().reglagesSocle().remove("maj_apres");
        redemarre_ = true;
    }
    noyau().reglagesSocle().remove("maj_auto");  // réglage d'avant 0.20 : plus d'installation automatique
    routes();
}

// Lit un manifeste (diagnostic précis en cas d'échec : https.h).
static bool lireTexte(const String& url, std::string& sortie, String& erreur) {
    return lireHttps(url, sortie, erreur, "GitHub");
}

void Maj::echec(const String& pourquoi) {
    snprintf(etat_, sizeof(etat_), "erreur: %s", pourquoi.c_str());
    pct_ = -1;
    noyau().journal('E', "Mise à jour échouée : %s", pourquoi.c_str());
    if (direct_) echecDirect_ = true;
}

// Corps du téléchargement : chaque sortie est un simple « return », pour que les objets locaux (dont le jeton des
// connexions) soient détruits avant la fin de la tâche. Avant 1.9.1, un échec après la prise du jeton supprimait
// la tâche sans le rendre : plus aucune connexion possible (« une autre connexion chiffrée est en cours ») jusqu'au
// redémarrage.
void Maj::executer(void*) {
    telecharger(g_maj);
    g_maj.tache_ = nullptr;
    web().occuper(false);
    vTaskDelete(NULL);
}

// Ouvre le fichier à partir de l'octet `debut`. Les redirections de GitHub sont suivies ici : HTTPClient perdrait
// l'en-tête Range en passant au serveur suivant.
static int ouvrir(HTTPClient& http, WiFiClientSecure& client, const String& url, int debut) {
    String adresse = url;
    int code = -1;
    for (int saut = 0; saut < 4; saut++) {
        http.end();
        client.stop();
        if (!http.begin(client, adresse)) return -1;
        if (debut) http.addHeader("Range", "bytes=" + String(debut) + "-");
        code = http.GET();
        if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) break;
        adresse = http.getLocation();
        if (!adresse.startsWith("https://")) break;
    }
    return code;
}

void Maj::telecharger(Maj& m) {
    // Version choisie dans l'application : l'adresse et l'empreinte viennent du manifeste de cette version.
    if (!m.url_.length()) {
        std::string doc;
        String err;
        bool lu = false;
        for (int essai = 0; essai < 3 && !lu; essai++) {
            if (essai) vTaskDelay(pdMS_TO_TICKS(3000));
            lu = lireTexte(prefixe() + "v" + m.ver_ + "/manifest.json", doc, err);
        }
        if (!lu) {
            m.echec("manifeste de la version " + m.ver_ + " : " + err);
            return;
        }
        m.url_ = jsonLireTexte(doc, variante(), "url").c_str();
        m.sha_ = jsonLireTexte(doc, variante(), "sha256").c_str();
        m.sha_.toLowerCase();
        m.sig_ = jsonLireTexte(doc, variante(), "sig").c_str();
        if (!m.url_.startsWith(prefixe() + "v" + m.ver_ + "/") || m.url_.indexOf("..") >= 0 || m.sha_.length() != 64) {
            m.echec("manifeste de la version " + m.ver_ + " invalide");
            return;
        }
    }
    // Pas de ligne « téléchargement » : installer() a déjà écrit « mise à jour vers … ».
    JetonTls jeton(90000);
    if (!jeton.ok()) {
        m.echec("une autre connexion chiffrée est en cours, réessayez dans une minute");
        return;
    }
    activite("téléchargement d'une version");
    // Mémoire libre à chaque étape, en une ligne à la fin : pour savoir ce qui la consomme.
    uint32_t memDepart = ESP.getFreeHeap(), memConnexion = 0, memBas = memDepart, minAvant = ESP.getMinFreeHeap();
    int pctBas = 0;
    WiFiClientSecure client;
    client.setInsecure();  // pas de magasin de certificats : c'est l'empreinte SHA-256 qui garantit le fichier
    client.setTimeout(15);
    client.setHandshakeTimeout(20);
    HTTPClient http;
    http.setReuse(false);
    http.setTimeout(15000);
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    static uint8_t tampon[2048];
    int taille = 0, fait = 0;
    Reprise reprise;
    String erreur;  // vide : fichier complet
    while (true) {
        int code = ouvrir(http, client, m.url_, fait);
        bool definitif = false;
        if (code == (fait ? 206 : 200) && (!taille || http.getSize() == taille - fait)) {
            if (!taille) {
                memBas = ESP.getFreeHeap();
                // Plus bas pendant la connexion chiffrée, s'il est descendu sous celui d'avant ; sinon, la valeur
                // actuelle.
                memConnexion = ESP.getMinFreeHeap() < minAvant ? ESP.getMinFreeHeap() : memBas;
                int annonce = http.getSize();
                if (annonce <= 0 || !Update.begin(annonce, U_FLASH)) {
                    erreur = "pas de place pour " + String(annonce) + " octets";
                    break;
                }
                taille = annonce;
            }
            WiFiClient* flux = http.getStreamPtr();
            uint32_t derniereDonnee = millis();
            while (fait < taille) {
                uint32_t libre = ESP.getFreeHeap();
                if (libre < memBas) {
                    memBas = libre;
                    pctBas = m.pct_;
                }
                size_t dispo = flux->available();
                if (dispo) {
                    int n = flux->readBytes(tampon, dispo > sizeof(tampon) ? sizeof(tampon) : dispo);
                    if (n <= 0) continue;
                    if (n > taille - fait) n = taille - fait;
                    mbedtls_sha256_update(&sha, tampon, n);
                    if (Update.write(tampon, n) != (size_t)n) {
                        definitif = true;
                        break;
                    }
                    fait += n;
                    m.pct_ = (int)((int64_t)fait * 100 / taille);
                    derniereDonnee = millis();
                } else if (!http.connected() || millis() - derniereDonnee > 20000) {
                    break;
                } else {
                    delay(5);
                }
            }
            if (fait == taille) {
                erreur = "";
                break;
            }
            erreur = definitif ? String("écriture en flash échouée")
                               : "téléchargement interrompu à " + String(m.pct_) + " %";
        } else if (code < 0) {
            char tls[96] = "";
            client.lastError(tls, sizeof(tls));
            erreur = HTTPClient::errorToString(code) + (tls[0] ? String(", ") + tls : String()) + " (mémoire " +
                     String(ESP.getFreeHeap() / 1024) + " Ko, bloc " + String(ESP.getMaxAllocHeap() / 1024) + " Ko)";
        } else {
            erreur = "GitHub a répondu " + String(code);
            definitif = code == 404;
        }
        if (definitif || !reprise.encore(fait)) break;
        noyau().journal('W', "Installation : %s, reprise n°%u", erreur.c_str(), reprise.total());
        http.end();
        client.stop();
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    // Connexion fermée avant de vérifier la signature : elle garde ~50 Ko, et la vérification en a manqué le 24/12.
    http.end();
    client.stop();
    uint8_t empreinte[32];
    mbedtls_sha256_finish(&sha, empreinte);
    mbedtls_sha256_free(&sha);
    if (!erreur.length()) {
        char hex[65];
        for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", empreinte[i]);
        erreur = m.sha_ != hex ? String(t("maj.empreinte")) : erreurSignature(empreinte, m.sig_);
    }
    if (!erreur.length() && !Update.end(true)) erreur = String("vérification échouée (") + Update.errorString() + ")";
    bool ok = !erreur.length();
    if (!ok) {
        Update.abort();
        m.echec(erreur);
    }
    noyau().journal(
        'S', "Installation : mémoire %u Ko, connexion %u, téléchargement %u (à %d %%), pile libre %u octets",
        memDepart / 1024, memConnexion / 1024, memBas / 1024, pctBas, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    if (ok) {
        strlcpy(m.etat_, "fait", sizeof(m.etat_));
        m.pct_ = 100;
        noyau().redemarrer(("mise à jour vers " + m.ver_).c_str(), 1500);  // laisse l'application voir "fait"
    }
}

std::string Maj::installer(const String& url, const String& shaIn, const String& verIn, bool force, const char* qui) {
    String sha = shaIn, ver = verIn;
    sha.toLowerCase();
    if (ver.startsWith("v")) ver = ver.substring(1);
    bool verOk = ver.length() > 0 && ver.length() < 16 && isdigit((unsigned char)ver[0]);
    for (size_t i = 0; verOk && i < ver.length(); i++) verOk = isdigit((unsigned char)ver[i]) || ver[i] == '.';
    if (!verOk) return "version invalide";
    if (tache_) return "mise à jour déjà en cours";
    // Sans adresse : celle du manifeste de la version (lu par la tâche). Avec : elle doit appartenir à la version
    // publiée correspondante, dans le dépôt de l'appareil.
    if (url.length()) {
        String p = prefixe() + "v" + ver + "/";
        if (!url.startsWith(p) || url.indexOf("..") >= 0) return "adresse refusée";
        bool shaOk = sha.length() == 64;
        for (size_t i = 0; shaOk && i < sha.length(); i++) shaOk = isxdigit((unsigned char)sha[i]);
        if (!shaOk) return "empreinte invalide";
    }
    const char* actuelle = noyau().identite().version;
    int cmp = compareVersions(ver.c_str(), actuelle);
    if (cmp <= 0 && !force) return "pas plus récente";
    if (compareVersions(ver.c_str(), versionMin_) < 0) return "trop ancienne (pas de mise à jour en ligne)";
    // Redémarrage avant d'installer seulement si la mémoire le demande ou si une installation sans redémarrage vient
    // d'échouer (0.25.1). Pas systématique : le 23/12, une installation lancée 2 min après un démarrage est descendue
    // à 12 Ko, autant que les autres. C'est la consommation pendant le téléchargement qu'il faut réduire.
    // 0.25.2 : seuils relevés à 120 Ko libres et 80 Ko d'un bloc : le 20/12, le spa (130 Ko, bloc 71 Ko) est
    // descendu à 3 Ko pendant le téléchargement, 97 réservations refusées ; la mise à jour est passée de justesse.
    uint32_t libre = ESP.getFreeHeap(), bloc = ESP.getMaxAllocHeap();
    direct_ = false;
    if (!redemarre_ && millis() > 5UL * 60 * 1000 && memoireSuffisante() && !echecDirect_) {
        direct_ = true;
        noyau().journal('S', "%s : installation de %s sans redémarrage (mémoire %u Ko, bloc %u Ko)", qui, ver.c_str(),
                        libre / 1024, bloc / 1024);
    } else if (!redemarre_ && millis() > 5UL * 60 * 1000) {
        noyau().reglagesSocle().putString("maj_apres", ver);
        noyau().journal('W', "%s : redémarrage, puis installation de %s (mémoire %u Ko, bloc %u Ko%s)", qui,
                        ver.c_str(), libre / 1024, bloc / 1024, echecDirect_ ? ", après un échec" : "");
        strlcpy(etat_, "redemarrage", sizeof(etat_));
        noyau().redemarrer("mise à jour : mémoire à remettre d'un seul tenant", 1500);
        return "";
    }
    // Avec une clé de signature, l'adresse, l'empreinte et la signature viennent toujours du manifeste.
    bool signe = noyau().identite().clePublique != nullptr;
    url_ = signe ? String() : url;
    sha_ = signe ? String() : sha;
    sig_ = "";
    ver_ = ver;
    strlcpy(etat_, "telechargement", sizeof(etat_));
    pct_ = 0;
    noyau().journal('W', "%s : %s %s (installée : %s)", qui,
                    cmp > 0    ? "mise à jour vers"
                    : cmp == 0 ? "réinstallation de"
                               : "retour à",
                    ver.c_str(), actuelle);
    TaskHandle_t h = nullptr;
    web().occuper(true);  // pendant le téléchargement, le serveur web refuse les requêtes lourdes
    if (xTaskCreatePinnedToCore(executer, "maj", 12288, nullptr, 1, &h, 0) != pdPASS) {
        web().occuper(false);
        strlcpy(etat_, "erreur: démarrage impossible", sizeof(etat_));
        pct_ = -1;
        return "démarrage impossible";
    }
    tache_ = h;
    return "";
}

void Maj::installerDerniere(const char* qui) {
    if (tache_ || verifEnCours_) return;
    // Mémoire suffisante ou démarrage récent : lecture du manifeste, puis installation. Sinon : redémarrage d'abord,
    // comme pour une version choisie dans l'application.
    bool recent = millis() < 5UL * 60 * 1000;
    if (recent || (memoireSuffisante() && !echecDirect_)) {
        apresDemarrage_ = DERNIERE;
        redemarre_ = recent;
        noyau().journal('W', "%s : installation de la dernière version", qui);
        return;
    }
    noyau().reglagesSocle().putString("maj_apres", DERNIERE);
    noyau().journal('W', "%s : redémarrage, puis installation de la dernière version", qui);
    strlcpy(etat_, "redemarrage", sizeof(etat_));
    noyau().redemarrer("mise à jour demandée par Home Assistant", 1500);
}

void Maj::lireManifeste() {
    verifieA_ = noyau().epoch();
    std::string doc;
    String err;
    if (!lireTexte("https://github.com/" + String(noyau().identite().depot) + "/releases/latest/download/manifest.json",
                   doc, err)) {
        erreurVerif_ = err;
        return;
    }
    derniere_ = jsonLireTexte(doc, nullptr, "version").c_str();
    derniereUrl_ = jsonLireTexte(doc, variante(), "url").c_str();
    derniereSha_ = jsonLireTexte(doc, variante(), "sha256").c_str();
    erreurVerif_ = derniere_.length() ? "" : "manifeste illisible";
}

// La lecture du manifeste (connexion chiffrée, quelques secondes) tourne à part : la boucle de l'appareil
// (la radio des radiateurs, le bus du spa) n'est pas bloquée.
void Maj::tacheVerif(void*) {
    g_maj.lireManifeste();
    g_maj.verifFaite_ = true;
    g_maj.verifEnCours_ = false;
    vTaskDelete(NULL);
}

void Maj::boucle() {
    uint32_t maintenant = millis();
    if (verifFaite_) {
        verifFaite_ = false;
        decider();
    }
    if (tache_ || verifEnCours_ || !reseau().connecte()) return;
    // Installation demandée avant un redémarrage : 20 s après le démarrage, sur une mémoire neuve.
    if (apresDemarrage_.length() && maintenant >= APRES_DEMARRAGE_MS && apresDemarrage_ != DERNIERE) {
        String v = apresDemarrage_;
        apresDemarrage_ = "";
        // Sans adresse : la tâche lit le manifeste de cette version (adresse, empreinte, signature).
        std::string r = installer("", "", v, true, "Mise à jour demandée");
        if (!r.empty()) noyau().journal('E', "Mise à jour demandée (%s) impossible : %s", v.c_str(), r.c_str());
        redemarre_ = false;  // une seule installation « après redémarrage » ; les suivantes redémarreront de nouveau
        return;
    }
    // Lecture du manifeste de la dernière version : seulement à la demande (bouton, Home Assistant).
    bool derniere = apresDemarrage_ == DERNIERE && maintenant >= APRES_DEMARRAGE_MS;
    if (!aVerifier_ && !derniere) return;
    aVerifier_ = false;
    verifEnCours_ = true;
    if (xTaskCreatePinnedToCore(tacheVerif, "majverif", 12288, nullptr, 1, nullptr, 0) != pdPASS) verifEnCours_ = false;
}

void Maj::decider() {
    const char* actuelle = noyau().identite().version;
    // Home Assistant a demandé « la dernière » avant le redémarrage : installée si elle est plus récente.
    if (apresDemarrage_ == DERNIERE) {
        apresDemarrage_ = "";
        if (!derniere_.length()) {
            noyau().journal('E', "Mise à jour demandée : %s", erreurVerif_.c_str());
        } else if (compareVersions(derniere_.c_str(), actuelle) > 0) {
            std::string r = installer(derniereUrl_, derniereSha_, derniere_, false, "Home Assistant");
            if (!r.empty()) noyau().journal('E', "Mise à jour demandée impossible : %s", r.c_str());
        } else {
            noyau().journal('S', "Mise à jour demandée : %s est déjà la dernière version", actuelle);
        }
        redemarre_ = false;
    }
    // Vérification à la demande : on note seulement la dernière version (rien n'est installé tout seul).
}

std::string Maj::jsonEtat() const {
    const Identite& id = noyau().identite();
    return "{\"version\":" + jsonTexte(id.version) + ",\"variante\":" + jsonTexte(variante()) +
           ",\"depot\":" + jsonTexte(id.depot) + ",\"min\":" + jsonTexte(versionMin_) +
           ",\"etat\":" + jsonTexte(etat_) + ",\"progression\":" + std::to_string(pct_) +
           ",\"derniere\":" + jsonTexte(derniere_.c_str()) + ",\"verifieA\":" + std::to_string(verifieA_) +
           ",\"erreur\":" + jsonTexte(erreurVerif_.c_str()) + "}";
}

void Maj::routes() {
    Web& w = web();
    w.route("/api/maj", HTTP_GET, [this, &w] { w.json(jsonEtat()); });
    w.route("/api/maj/installer", HTTP_POST, [this, &w] {
        std::string r = installer(w.arg("url"), w.arg("sha"), w.arg("ver"), w.arg("force") == "1", "Application");
        if (!r.empty()) return w.erreur(r.c_str());
        w.ok();
    });
    // Envoi manuel d'un fichier .bin (multipart). La réponse part une fois le fichier reçu.
    w.routeEnvoi(
        "/update",
        [this, &w] {
            if (envoiOk_) {
                w.ok();
                noyau().redemarrer("mise à jour manuelle", 1500);
            } else {
                w.erreur(Update.hasError() ? Update.errorString() : "fichier refusé");
            }
        },
        [this](HTTPUpload& u) {
            if (u.status == UPLOAD_FILE_START) {
                envoiOk_ = false;
                noyau().journal('W', "Mise à jour manuelle : %s", u.filename.c_str());
                if (tache_ || !Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) Update.abort();
            } else if (u.status == UPLOAD_FILE_WRITE) {
                if (Update.isRunning() && Update.write(u.buf, u.currentSize) != u.currentSize) Update.abort();
            } else if (u.status == UPLOAD_FILE_END) {
                envoiOk_ = Update.isRunning() && Update.end(true);
                if (!envoiOk_) noyau().journal('E', "Mise à jour manuelle refusée : %s", Update.errorString());
            } else if (u.status == UPLOAD_FILE_ABORTED) {
                Update.abort();
            }
        });
}

}  // namespace socle
