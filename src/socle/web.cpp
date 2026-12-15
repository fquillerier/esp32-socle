#include "web.h"

#include "journal.h"
#include "json.h"
#include "noyau.h"
#include "textes.h"

namespace socle {

static Web g_web;
Web& web() { return g_web; }

static const char* UTILISATEUR = "admin";

void Web::demarrer(uint16_t port) {
    if (serveur_) return;
    mdp_ = noyau().reglagesSocle().getString("mdp", "");
    serveur_ = new WebServer(port);
    static const char* ENTETES[] = {"X-Socle"};
    serveur_->collectHeaders(ENTETES, 1);

    route("/api/journal", HTTP_GET, [this] {
        uint32_t depuis = a("depuis") ? strtoul(arg("depuis").c_str(), nullptr, 10) : 0;
        json(noyau().journalBrut().json(depuis, JOURNAL_LIGNES));
    });
    route("/api/journal/note", HTTP_POST, [this] {
        String x = arg("x");
        if (!x.length()) return erreur(t("err.json"));
        noyau().journal('M', "%s", x.c_str());
        ok();
    });
    route("/api/securite", HTTP_POST, [this] {
        if (!definirMotDePasse(arg("mdp"))) return erreur(t("err.mdp_longueur"));
        ok();
    });
    route("/api/redemarrer", HTTP_POST, [this] {
        noyau().redemarrer("demandé depuis l'application");
        ok();
    });

    for (size_t i = 0; i < nroutes_; i++) installer(routes_[i]);
    serveur_->onNotFound([this] {
        // Toute autre adresse : l'application (elle gère sa navigation elle-même).
        if (!autorise()) return;
        if (app_) {
            serveur_->sendHeader("Content-Encoding", "gzip");
            serveur_->sendHeader("Cache-Control", "no-cache");
            serveur_->send_P(200, "text/html; charset=utf-8", (const char*)app_, appTaille_);
        } else {
            serveur_->send(404, "text/plain", "introuvable");
        }
    });
    serveur_->begin();
    noyau().journal('S', "Serveur web démarré%s", motDePasseDefini() ? ", protégé par mot de passe" : "");
}

void Web::boucle() {
    if (serveur_) serveur_->handleClient();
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
                if (u.status == UPLOAD_FILE_START)
                    permis = (!motDePasseDefini() || serveur_->authenticate(UTILISATEUR, mdp_.c_str())) &&
                             serveur_->hasHeader("X-Socle");
                if (permis) e(u);
            });
        return;
    }
    HTTPMethod m = r.methode;
    serveur_->on(r.chemin.c_str(), r.methode, [this, g, p, m] {
        if (p && !autorise()) return;
        if (m != HTTP_GET && !depuisApplication()) return;
        g();
    });
}

void Web::application(const uint8_t* gz, size_t taille) {
    app_ = gz;
    appTaille_ = taille;
}

bool Web::autorise() {
    if (!motDePasseDefini() || serveur_->authenticate(UTILISATEUR, mdp_.c_str())) return true;
    serveur_->requestAuthentication(BASIC_AUTH, "Module", t("err.auth"));
    return false;
}

bool Web::depuisApplication() {
    if (serveur_->hasHeader("X-Socle")) return true;
    serveur_->send(403, "application/json",
                   "{\"ok\":false,\"error\":\"action refusée : elle ne vient pas de l'application\"}");
    return false;
}

Web::Flux::Flux(WebServer* s) : s_(s) {
    tampon_.reserve(1100);
    s_->sendHeader("Cache-Control", "no-store");
    s_->setContentLength(CONTENT_LENGTH_UNKNOWN);
    s_->send(200, "application/json", "");
}

Web::Flux& Web::Flux::ajouter(const char* t, size_t n) {
    tampon_.append(t, n);
    if (tampon_.size() >= 1024) {
        s_->sendContent(tampon_.data(), tampon_.size());
        tampon_.clear();
    }
    return *this;
}

void Web::Flux::fin() {
    if (fini_) return;
    fini_ = true;
    if (!tampon_.empty()) s_->sendContent(tampon_.data(), tampon_.size());
    s_->sendContent("");  // fin de la réponse par morceaux
}

void Web::fluxJson(const std::function<void(Flux&)>& ecrire) {
    Flux f(serveur_);
    ecrire(f);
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
