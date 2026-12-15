#pragma once
// Serveur web du socle (port 80) : l'application compressée, l'API JSON, le mot de passe.
//
// Le mot de passe se choisit dans l'application (Plus › Sécurité), jamais dans le code : tant qu'il n'est pas
// défini, tout est ouvert (premier réglage). Une fois défini, le navigateur le demande (utilisateur "admin")
// pour l'application, l'API et la mise à jour.
//
// Routes du socle : GET /api/journal?depuis=, POST /api/journal/note?x=, POST /api/securite?mdp=,
// POST /api/redemarrer. Chaque appareil ajoute les siennes avec route().

#include <Arduino.h>
#include <WebServer.h>

#include <cstring>
#include <functional>
#include <string>

namespace socle {

class Web {
  public:
    using Gestionnaire = std::function<void()>;

    // Démarré par le réseau une fois connecté (le portail de configuration occupe le port 80 avant).
    void demarrer(uint16_t port = 80);
    bool demarre() const { return serveur_ != nullptr; }
    void boucle();

    // Ajoute une route ; `protegee` : soumise au mot de passe s'il est défini. Les routes ajoutées avant le
    // démarrage sont gardées et installées au démarrage.
    void route(const char* chemin, HTTPMethod methode, Gestionnaire g, bool protegee = true);
    // Route d'envoi de fichier (multipart) : `envoi` reçoit les morceaux, `fin` répond. Toujours protégée : sans
    // le mot de passe, les morceaux sont ignorés.
    using GestionnaireEnvoi = std::function<void(HTTPUpload&)>;
    void routeEnvoi(const char* chemin, Gestionnaire fin, GestionnaireEnvoi envoi);
    // L'application (page HTML compressée gzip, générée à la compilation).
    void application(const uint8_t* gz, size_t taille);

    // Réponses
    void json(const std::string& corps, int code = 200);
    // Réponse JSON envoyée par morceaux de 1 Ko pendant qu'on l'écrit (pas de grosse chaîne en mémoire).
    class Flux {
      public:
        explicit Flux(WebServer* s);
        ~Flux() { fin(); }
        Flux& operator+=(const std::string& t) { return ajouter(t.data(), t.size()); }
        Flux& operator+=(const char* t) { return ajouter(t, strlen(t)); }
        Flux& operator+=(char c) { return ajouter(&c, 1); }
        void fin();

      private:
        Flux& ajouter(const char* t, size_t n);
        WebServer* s_;
        std::string tampon_;
        bool fini_ = false;
    };
    // À utiliser dans un gestionnaire : web().fluxJson([](Web::Flux& j) { j += "{..."; });
    void fluxJson(const std::function<void(Flux&)>& ecrire);
    void ok();
    void erreur(const char* message);  // {"ok":false,"error":"..."} (code 200 : l'application lit le message)
    String arg(const char* nom);
    bool a(const char* nom);
    WebServer* serveur() { return serveur_; }

    // Mot de passe
    bool motDePasseDefini() const { return mdp_.length() > 0; }
    bool definirMotDePasse(const String& mdp);

  private:
    struct Route {
        String chemin;
        HTTPMethod methode;
        Gestionnaire g;
        bool protegee;
        GestionnaireEnvoi envoi;
    };
    bool autorise();
    // Action (POST) : seulement depuis l'application (en-tête X-Socle), jamais depuis la page d'un autre site.
    bool depuisApplication();
    void installer(const Route& r);

    WebServer* serveur_ = nullptr;
    Route routes_[48];
    size_t nroutes_ = 0;
    const uint8_t* app_ = nullptr;
    size_t appTaille_ = 0;
    String mdp_;
};

Web& web();

}  // namespace socle
