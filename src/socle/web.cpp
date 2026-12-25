#include "web.h"

#include <esp_random.h>
#include <lwip/sockets.h>
#include <mbedtls/sha256.h>
#include <rom/crc.h>

#include <cstdarg>

#include "automate.h"
#include "icone.h"
#include "journal.h"
#include "json.h"
#include "noyau.h"
#include "socle.h"
#include "textes.h"

namespace socle {

static const uint32_t ENVOI_MAX_MS = 180000UL;   // réception d'un fichier de mise à jour
static const uint32_t REPONSE_MAX_MS = 15000UL;  // envoi d'une réponse, toutes écritures comprises
static uint32_t g_requeteMs = 0;                 // début de la requête en cours

static Web g_web;
Web& web() { return g_web; }

static void empreinte(const String& jeton, uint8_t sortie[16]) {
    uint8_t h[32];
    mbedtls_sha256((const unsigned char*)jeton.c_str(), jeton.length(), h, 0);
    memcpy(sortie, h, 16);
}

static bool vide(const uint8_t h[16]) {
    for (int i = 0; i < 16; i++)
        if (h[i]) return false;
    return true;
}

void Web::demarrer(uint16_t port) {
    if (serveur_) return;
    mdp_ = noyau().reglagesSocle().getString("mdp", "");
    noyau().reglagesSocle().getBytes("sessions", sessions_, sizeof(sessions_));
    g_flux = noyau().tamponWeb(g_fluxTaille);
    serveur_ = new ServeurWeb(port);
    static const char* ENTETES[] = {"X-Socle", "Cookie", "If-None-Match"};
    serveur_->collectHeaders(ENTETES, 3);

    route("/api/journal", HTTP_GET, [this] {
        uint32_t depuis = a("depuis") ? strtoul(arg("depuis").c_str(), nullptr, 10) : 0;
        size_t n = a("n") ? (size_t)atoi(arg("n").c_str()) : JOURNAL_LIGNES;  // ?n=5 : les 5 dernières lignes
        if (n < 1 || n > JOURNAL_LIGNES) n = JOURNAL_LIGNES;
        fluxJson([depuis, n](Flux& j) {
            noyau().journalBrut().ecrireJson(
                depuis, n, [&j](const std::string& m) { j += m; }, [](bool v) { noyau().verrouJournal(v); });
        });
    });
    route("/api/journal/note", HTTP_POST, [this] {
        String x = arg("x");
        if (!x.length()) return erreur(t("err.json"));
        noyau().journal('M', "%s", x.c_str());
        ok();
    });
    route("/api/securite", HTTP_POST, [this] {
        if (!definirMotDePasse(arg("mdp"))) return erreur(t("err.mdp_longueur"));
        // Les autres appareils sont déconnectés ; celui-ci reste connecté.
        memset(sessions_, 0, sizeof(sessions_));
        cookie(ouvrirSession(), INACTIVITE);
        ok();
    });
    // Publique et minuscule : la surveillance vérifie par là que le serveur web répond.
    route("/api/vie", HTTP_GET, [this] { serveur_->send(200, "text/plain", "ok"); }, false);
    route(
        "/api/connexion", HTTP_POST,
        [this] {
            if (!motDePasseDefini()) return ok();
            if (bloqueJusqua_ && (int32_t)(millis() - bloqueJusqua_) < 0)
                return erreur("trop d'essais : réessayez dans une minute");
            String m = arg("mdp");
            // Comparaison en temps constant (pas d'indice sur la longueur commune).
            uint8_t d = m.length() != mdp_.length();
            for (size_t i = 0; i < m.length(); i++) d |= (uint8_t)m[i] ^ (uint8_t)mdp_[i % mdp_.length()];
            if (d) {
                if (++echecs_ >= 5) {
                    echecs_ = 0;
                    bloqueJusqua_ = millis() + 60000;
                    if (!bloqueJusqua_) bloqueJusqua_ = 1;
                    noyau().journal('W', "Connexion bloquée 1 min après 5 mauvais mots de passe (%s)",
                                    serveur_->client().remoteIP().toString().c_str());
                }
                return erreur("mot de passe incorrect");
            }
            echecs_ = 0;
            bloqueJusqua_ = 0;
            cookie(ouvrirSession(), INACTIVITE);
            noyau().journal('S', "Connexion d'un appareil (%s)", serveur_->client().remoteIP().toString().c_str());
            ok();
        },
        false);
    route(
        "/api/deconnexion", HTTP_POST,
        [this] {
            int i = chercherSession();
            if (i >= 0) {
                memset(&sessions_[i], 0, sizeof(Session));
                enregistrerSessions();
            }
            cookie("", 0);
            ok();
        },
        false);
    route("/api/deconnexion/tous", HTTP_POST, [this] {
        memset(sessions_, 0, sizeof(sessions_));
        enregistrerSessions();
        cookie("", 0);
        noyau().journal('S', "Tous les appareils ont été déconnectés");
        ok();
    });
    route("/api/redemarrer", HTTP_POST, [this] {
        noyau().redemarrer("demandé depuis l'application");
        ok();
    });

    for (size_t i = 0; i < nroutes_; i++) installer(routes_[i]);
    serveur_->onNotFound([this] {
        const String& u = serveur_->uri();
        g_requeteMs = millis();
        automate().detail(u.c_str());
        // Mode installation : les routes de l'appareil n'existent pas ; sans cela, elles recevraient la page.
        if (occupe_ && u.startsWith("/api/")) return repondreOccupe();
        // Mode production : de même, mais elles n'existeront pas plus tard.
        if (noyau().production() && u.startsWith("/api/")) {
            serveur_->send(404, "application/json", "{\"ok\":false,\"error\":\"arrêté en mode production\"}");
            return;
        }
        // Écran d'accueil (iPhone, Android) : manifeste et icône. Sans eux, iOS demande plusieurs icônes au
        // lancement et recevait chaque fois la page entière (50 Ko) : la page elle-même pouvait ne pas s'ouvrir.
        if (u == "/manifest.webmanifest") {
            std::string t = jsonTexte(titre());
            std::string j = "{\"name\":" + t + ",\"short_name\":" + t +
                            ",\"start_url\":\"/\",\"scope\":\"/\",\"display\":\"standalone\","
                            "\"background_color\":\"#f4f6f5\",\"theme_color\":\"#f3f5f4\",\"icons\":[{\"src\":"
                            "\"/icone-180.png\",\"sizes\":\"180x180\",\"type\":\"image/png\"}]}";
            serveur_->sendHeader("Cache-Control", "no-cache");
            serveur_->send(200, "application/manifest+json", j.c_str());
            return;
        }
        if (u == "/icone-180.png" || u == "/apple-touch-icon.png" || u == "/apple-touch-icon-precomposed.png" ||
            u == "/favicon.ico") {
            serveur_->sendHeader("Cache-Control", "max-age=604800");
            serveur_->send_P(200, "image/png", (const char*)ICONE_PNG, ICONE_PNG_TAILLE);
            return;
        }
        // Un fichier inconnu (.png, .js…) : 404 immédiat, pas la page entière.
        int barre = u.lastIndexOf('/');
        if (u.indexOf('.', barre < 0 ? 0 : barre) >= 0) {
            serveur_->send(404, "text/plain", "introuvable");
            return;
        }
        // Toute autre adresse : l'application (elle gère sa navigation elle-même).
        if (app_) {
            // La page (60 Ko et plus) n'est renvoyée que si elle a changé. Le navigateur la garde et
            // redemande avec son étiquette : même version, réponse 304 de quelques octets au lieu de la page entière,
            // qui occupait la boucle du module (et le bus du spa) plusieurs secondes à chaque ouverture.
            // L'étiquette porte aussi une empreinte du contenu, et le 304 part sans Content-Type ni
            // Content-Length (WebServer y mettait text/plain et 0 : Safari met à jour les en-têtes de sa copie avec
            // ceux du 304, et pouvait afficher une page vide).
            char etiquette[40];
            snprintf(etiquette, sizeof(etiquette), "\"%s-%08x\"", noyau().identite().version, (unsigned)appCrc_);
            if (serveur_->header("If-None-Match") == etiquette) {
                WiFiClient c = serveur_->client();
                c.printf(
                    "HTTP/1.1 304 Not Modified\r\nETag: %s\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n",
                    etiquette);
                return;
            }
            serveur_->sendHeader("ETag", etiquette);
            serveur_->sendHeader("Cache-Control", "no-cache");
            serveur_->sendHeader("Content-Encoding", "gzip");
            serveur_->setContentLength(appTaille_);
            serveur_->send(200, "text/html; charset=utf-8", "");
            ecrire((const char*)app_, appTaille_);  // 0.25.3 : borné (voir ecrire)
        } else {
            serveur_->send(404, "text/plain", "introuvable");
        }
    });
    serveur_->begin();  // noté dans la ligne Wi-Fi du réseau
}

void Web::boucle() {
    if (!serveur_ || arrete_) return;
    if (serveur_->trierClients()) serveur_->handleClient();
    if (millis() - verifieMs_ >= 10000) verifierEcoute();
}

// 0.24.1 : après le portail de réglage, begin() pouvait échouer sans rien dire (bind du port 80 refusé tant que le
// serveur du portail ne l'a pas libéré) : le module tournait, la page ne répondait plus jusqu'à la coupure. On
// contrôle l'écoute toutes les 10 s et on relance ; toujours sourd après 2 min, on redémarre le module.
void Web::verifierEcoute() {
    uint32_t maintenant = millis();
    verifieMs_ = maintenant;
    if (serveur_->ecoute()) {
        if (sourdDepuis_) noyau().journal('S', "Serveur web de nouveau à l'écoute");
        sourdDepuis_ = 0;
        return;
    }
    if (!sourdDepuis_) {
        sourdDepuis_ = maintenant ? maintenant : 1;
        noyau().journal('E', "Serveur web sourd (port 80 non ouvert), relance");
    } else if (maintenant - sourdDepuis_ > 120000) {
        noyau().journal('E', "Serveur web toujours sourd après 2 min : redémarrage");
        noyau().redemarrer("serveur web sourd");
        return;
    }
    serveur_->begin();
}

void Web::arreter() {
    if (!serveur_ || arrete_) return;
    serveur_->stop();
    arrete_ = true;
    noyau().journal('S', "Serveur web arrêté le temps du point d'accès de réglage");
}

void Web::reprendre() {
    if (!serveur_ || !arrete_) return;
    serveur_->begin();
    arrete_ = false;
    verifieMs_ = millis() - 9000;  // premier contrôle 1 s après
    noyau().journal('S', serveur_->ecoute() ? "Serveur web repris" : "Serveur web repris, port 80 pas encore libre");
}

void Web::relancer() {
    if (!serveur_) return;
    serveur_->stop();
    serveur_->begin();
    arrete_ = false;
    verifieMs_ = millis() - 9000;
}

void Web::route(const char* chemin, HTTPMethod methode, Gestionnaire g, bool protegee) {
    if (nroutes_ >= sizeof(routes_) / sizeof(routes_[0])) {
        noyau().journal('E', "trop de routes web (%s)", chemin);
        return;
    }
    routes_[nroutes_] = {chemin, methode, g, protegee, nullptr};
    if (serveur_) installer(routes_[nroutes_]);
    nroutes_++;
}

void Web::routeEnvoi(const char* chemin, Gestionnaire fin, GestionnaireEnvoi envoi) {
    if (nroutes_ >= sizeof(routes_) / sizeof(routes_[0])) return;
    routes_[nroutes_] = {chemin, HTTP_POST, fin, true, envoi};
    if (serveur_) installer(routes_[nroutes_]);
    nroutes_++;
}

void Web::installer(const Route& r) {
    Gestionnaire g = r.g;
    bool p = r.protegee;
    if (r.envoi) {
        GestionnaireEnvoi e = r.envoi;
        serveur_->on(
            r.chemin.c_str(), HTTP_POST,
            [this, g] {
                if (!autorise() || !depuisApplication()) return;
                g();
            },
            [this, e] {
                HTTPUpload& u = serveur_->upload();
                static bool permis = false;
                static uint32_t debut = 0;
                // Le fichier entier (1,3 Mo) arrive pendant une seule étape de la boucle. Le chien de garde est réarmé
                // à chaque bloc reçu, donc seulement tant que l'envoi avance, et l'envoi est borné : avant 0.29.0, un
                // envoi de plus de 30 s redémarrait le module en plein transfert.
                if (u.status == UPLOAD_FILE_START) {
                    permis = connecte() && serveur_->hasHeader("X-Socle");
                    debut = millis();
                    automate().detail("envoi d'un fichier");
                }
                bool tropLong = millis() - debut > ENVOI_MAX_MS;
                if (u.status != UPLOAD_FILE_ABORTED && (!permis || tropLong)) {
                    if (permis) noyau().journal('E', "Envoi d'un fichier abandonné : plus de 3 min");
                    // Connexion coupée : la lecture s'arrête, et UPLOAD_FILE_ABORTED suit.
                    lwip_shutdown(serveur_->client().fd(), SHUT_RDWR);
                    return;
                }
                noyau().vivant();
                if (permis) e(u);
            });
        return;
    }
    HTTPMethod m = r.methode;
    serveur_->on(r.chemin.c_str(), r.methode, [this, g, p, m] {
        if (p && !autorise()) return;
        if (m != HTTP_GET && !depuisApplication()) return;
        if (occupe_) {
            const String& u = serveur_->uri();
            if (!u.startsWith("/api/maj") && u != "/api/module" && u != "/api/vie" && u != "/api/connexion")
                return repondreOccupe();
        }
        g_requeteMs = millis();
        activite(serveur_->uri().c_str());
        automate().detail(serveur_->uri().c_str());
        g();
        activite("");
    });
}

void Web::repondreOccupe() {
    serveur_->send(503, "application/json", "{\"ok\":false,\"occupe\":true,\"error\":\"mise à jour en cours\"}");
}

void Web::application(const uint8_t* gz, size_t taille) {
    app_ = gz;
    appTaille_ = taille;
    appCrc_ = crc32_le(0, gz, taille);
}

bool Web::autorise() {
    if (connecte()) return true;
    serveur_->sendHeader("Cache-Control", "no-store");
    serveur_->send(401, "application/json", "{\"ok\":false,\"connexion\":true,\"error\":\"connexion nécessaire\"}");
    return false;
}

bool Web::connecte() {
    if (!motDePasseDefini()) return true;
    int i = chercherSession();
    if (i < 0) return false;
    uint32_t e = noyau().epoch();
    if (e) {
        Session& s = sessions_[i];
        if (s.vu && e > s.vu + INACTIVITE) {  // 10 jours sans servir : expirée
            memset(&s, 0, sizeof(s));
            enregistrerSessions();
            return false;
        }
        // Prolongée à chaque usage ; écrite en mémoire flash au plus une fois par heure (usure).
        if (!s.vu || e > s.vu + 3600) {
            s.vu = e;
            enregistrerSessions();
            String c = serveur_->header("Cookie");
            int p = c.indexOf("socle=");
            if (p >= 0) cookie(c.substring(p + 6, p + 6 + 32), INACTIVITE);
        }
    }
    return true;
}

int Web::chercherSession() {
    String c = serveur_->header("Cookie");
    int p = c.indexOf("socle=");
    if (p < 0) return -1;
    String jeton = c.substring(p + 6, p + 6 + 32);
    if (jeton.length() != 32) return -1;
    uint8_t h[16];
    empreinte(jeton, h);
    for (int i = 0; i < NSESSIONS; i++)
        if (!vide(sessions_[i].h) && memcmp(sessions_[i].h, h, 16) == 0) return i;
    return -1;
}

String Web::ouvrirSession() {
    uint8_t alea[16];
    esp_fill_random(alea, sizeof(alea));
    char hex[33];
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", alea[i]);
    String jeton(hex);
    // Une place libre, sinon la session la moins récemment utilisée.
    int k = 0;
    for (int i = 0; i < NSESSIONS; i++) {
        if (vide(sessions_[i].h)) {
            k = i;
            break;
        }
        if (sessions_[i].vu < sessions_[k].vu) k = i;
    }
    empreinte(jeton, sessions_[k].h);
    sessions_[k].vu = noyau().epoch();
    enregistrerSessions();
    return jeton;
}

int Web::sessions() const {
    int n = 0;
    for (int i = 0; i < NSESSIONS; i++) n += !vide(sessions_[i].h);
    return n;
}

void Web::enregistrerSessions() { noyau().reglagesSocle().putBytes("sessions", sessions_, sizeof(sessions_)); }

void Web::cookie(const String& jeton, uint32_t duree) {
    serveur_->sendHeader("Set-Cookie",
                         "socle=" + jeton + "; Max-Age=" + String(duree) + "; Path=/; HttpOnly; SameSite=Strict");
}

bool Web::depuisApplication() {
    if (serveur_->hasHeader("X-Socle")) return true;
    serveur_->send(403, "application/json",
                   "{\"ok\":false,\"error\":\"action refusée : elle ne vient pas de l'application\"}");
    return false;
}

// Un seul gestionnaire web à la fois (boucle principale). 6 Ko : l'état courant y tient ; 1 Ko en mode production.
static char* g_flux = nullptr;
static size_t g_fluxTaille = 0;

void Web::Flux::envoyer() {
    if (!enMorceaux_) {
        enMorceaux_ = true;
        s_->sendHeader("Cache-Control", "no-store");
        s_->setContentLength(CONTENT_LENGTH_UNKNOWN);
        s_->send(200, "application/json", "");
    }
    if (n_) web().morceau(g_flux, n_);
    n_ = 0;
}

Web::Flux& Web::Flux::ajouter(const char* t, size_t n) {
    while (n) {
        if (n_ == g_fluxTaille) envoyer();
        size_t k = n < g_fluxTaille - n_ ? n : g_fluxTaille - n_;
        memcpy(g_flux + n_, t, k);
        n_ += k;
        t += k;
        n -= k;
    }
    return *this;
}

Web::Flux& Web::Flux::f(const char* fmt, ...) {
    for (int essai = 0; essai < 2; essai++) {
        va_list ap;
        va_start(ap, fmt);
        int k = vsnprintf(g_flux + n_, g_fluxTaille - n_, fmt, ap);
        va_end(ap);
        if (k < 0) return *this;
        if ((size_t)k < g_fluxTaille - n_) {
            n_ += k;
            return *this;
        }
        envoyer();  // pas la place : on vide le tampon et on recommence
    }
    return *this;
}

void Web::Flux::fin() {
    if (fini_) return;
    fini_ = true;
    if (enMorceaux_) {
        envoyer();
        web().morceau("", 0);  // fin de la réponse par morceaux
        return;
    }
    // Tout tient dans le tampon : une réponse d'une pièce, de taille connue.
    s_->sendHeader("Cache-Control", "no-store");
    s_->setContentLength(n_);
    s_->send(200, "application/json", "");
    if (n_) web().ecrire(g_flux, n_);
}

bool Web::ecrire(const char* d, size_t n) {
    if (!serveur_) return false;
    WiFiClient c = serveur_->client();
    // 0.28.2 : adresse lue avant l'envoi et vérifiée (remoteIP() renvoie n'importe quoi si la connexion est fermée).
    struct sockaddr_in a = {};
    socklen_t la = sizeof(a);
    bool connue = lwip_getpeername(c.fd(), (struct sockaddr*)&a, &la) == 0;
    size_t fait = 0;
    while (fait < n) {
        if (!c.connected()) return false;
        size_t k = n - fait < 1436 ? n - fait : 1436;
        // 0.29.0 : borne aussi le total. Un appareil très lent, qui lit un peu toutes les quelques secondes, pouvait
        // tenir la boucle au-delà du chien de garde (15 s + une dernière écriture de 10 s : sous les 30 s).
        bool tropLong = millis() - g_requeteMs > REPONSE_MAX_MS;
        size_t w = tropLong ? 0 : c.write((const uint8_t*)d + fait, k);
        fait += w;
        if (w < k) {  // l'appareil ne lit plus (10 s) ou trop lentement (15 s) : on abandonne la réponse
            noyau().journal('W', "Envoi abandonné : %s ne lit plus la réponse (%s, %u/%u octets)",
                            connue ? IPAddress(a.sin_addr.s_addr).toString().c_str() : "appareil déconnecté",
                            serveur_->uri().c_str(), (unsigned)fait, (unsigned)n);
            // shutdown, pas stop() : c est une copie, stop() ne fermerait pas la connexion du serveur.
            lwip_shutdown(c.fd(), SHUT_RDWR);
            return false;
        }
    }
    return true;
}

bool Web::morceau(const char* d, size_t n) {
    if (!serveur_ || !serveur_->client().connected()) return false;
    if (n == 0) {
        serveur_->sendContent("", 0);  // « 0 » final, et WebServer sait que la réponse est finie
        return true;
    }
    char tete[12];
    int k = snprintf(tete, sizeof(tete), "%x\r\n", (unsigned)n);
    return ecrire(tete, k) && ecrire(d, n) && ecrire("\r\n", 2);
}

void Web::fluxJson(const std::function<void(Flux&)>& ecrire) {
    Flux f(serveur_);
    ecrire(f);  // les verrous pris par le générateur sont relâchés à son retour, avant l'envoi
    f.fin();
}

void Web::json(const std::string& corps, int code) {
    serveur_->sendHeader("Cache-Control", "no-store");
    serveur_->send(code, "application/json", corps.c_str());
}

void Web::ok() { json("{\"ok\":true}"); }

void Web::erreur(const char* message) { json("{\"ok\":false,\"error\":" + jsonTexte(message) + "}"); }

String Web::arg(const char* nom) { return serveur_ ? serveur_->arg(nom) : String(); }

bool Web::a(const char* nom) { return serveur_ && serveur_->hasArg(nom); }

bool Web::definirMotDePasse(const String& mdp) {
    if (mdp.length() < 8 || mdp.length() > 32) return false;
    mdp_ = mdp;
    noyau().reglagesSocle().putString("mdp", mdp_);
    noyau().journal('S', "Mot de passe de l'application changé");
    return true;
}

}  // namespace socle
