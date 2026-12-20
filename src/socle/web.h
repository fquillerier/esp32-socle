#pragma once
// Serveur web du socle (port 80) : l'application compressée, l'API JSON, le mot de passe.
//
// Le mot de passe se choisit dans l'application (Plus › Sécurité), jamais dans le code : tant qu'il n'est pas
// défini, tout est ouvert (premier réglage). Une fois défini :
//  - la page et les routes publiques (lecture de l'accueil) restent ouvertes ;
//  - le reste demande une session : POST /api/connexion?mdp= renvoie un jeton aléatoire dans un cookie
//    (HttpOnly, SameSite=Strict). Le module garde l'empreinte des jetons (10 appareils), même après un
//    redémarrage ; un jeton inutilisé 10 jours expire. Sans session : 401 JSON (pas de fenêtre du navigateur).
//  - 5 mauvais mots de passe bloquent la connexion 1 minute ; changer le mot de passe déconnecte les autres.
//
// Routes du socle : GET /api/journal?depuis=, POST /api/journal/note?x=, POST /api/securite?mdp=,
// POST /api/connexion?mdp=, POST /api/deconnexion, POST /api/deconnexion/tous, POST /api/redemarrer.
// Chaque appareil ajoute les siennes avec route().

#include <Arduino.h>
#include <WebServer.h>
#include <errno.h>
#include <lwip/sockets.h>

#include <cstring>
#include <functional>
#include <string>

namespace socle {

// WebServer d'Arduino garde son WiFiServer en protégé : on l'expose pour savoir si le port 80 écoute vraiment.
class ServeurWeb : public WebServer {
  public:
    using WebServer::WebServer;
    bool ecoute() { return (bool)_server; }

    // WebServer ne sert qu'une connexion à la fois et attend jusqu'à 5 s qu'elle envoie sa requête : une connexion
    // ouverte d'avance et muette (Safari, iPhone) bloquait toutes les autres. 0.25.6 : les connexions acceptées
    // attendent dans une petite file, et on sert la première qui envoie sa requête. Une connexion muette n'est
    // fermée qu'après 10 s, ou quand la file est pleine : WebKit envoie parfois sa requête bien plus tard sur une
    // connexion ouverte d'avance, et la couper (0.25.4, après 250 ms) l'empêchait d'afficher la page.
    // Appelé avant handleClient(), qui n'est lancé que s'il y a une connexion à servir (renvoie true) : sinon
    // WebServer accepterait lui-même la connexion suivante et l'attendrait 5 s, hors de la file (0.25.7).
    bool trierClients() {
        uint32_t t = millis();
        // 1. État de la file, en un seul passage : connexions fermées ou muettes depuis 10 s libérées.
        int e[N_FILE];
        for (int i = 0; i < N_FILE; i++) {
            e[i] = -2;  // place libre
            if (file_[i].fd() < 0) continue;
            e[i] = etat(file_[i].fd());
            if (e[i] < 0 || (e[i] == 0 && t - depuis_[i] > 10000UL)) {
                file_[i].stop();
                file_[i] = WiFiClient();
                e[i] = -2;
            }
        }
        // 2. Nouvelles connexions : dans une place libre, sinon à la place de la plus ancienne muette. 0.25.9 : une
        //    connexion qui a une requête n'est jamais évincée (iPhone et Chrome mobile en ouvrent jusqu'à 6 d'un coup,
        //    et la 0.25.6 jetait justement celles qui portaient la requête) ; si la file est pleine de requêtes, la
        //    nouvelle reste en attente dans lwIP jusqu'au tour suivant.
        while (_server.hasClient()) {
            int place = -1;
            for (int i = 0; i < N_FILE && place < 0; i++)
                if (e[i] == -2) place = i;
            if (place < 0)
                for (int i = 0; i < N_FILE; i++)
                    if (e[i] == 0 && (place < 0 || (int32_t)(depuis_[i] - depuis_[place]) < 0)) place = i;
            if (place < 0) break;
            if (file_[place].fd() >= 0) file_[place].stop();
            file_[place] = _server.available();
            depuis_[place] = t;
            e[place] = file_[place].fd() >= 0 ? etat(file_[place].fd()) : -1;
            if (e[place] < 0) {
                file_[place] = WiFiClient();
                e[place] = -2;
            }
        }
        // 3. Servir la plus ancienne connexion qui a une requête.
        bool servir = _currentStatus != HC_NONE;
        if (!servir) {
            int pret = -1;
            for (int i = 0; i < N_FILE; i++)
                if (e[i] > 0 && (pret < 0 || (int32_t)(depuis_[i] - depuis_[pret]) < 0)) pret = i;
            if (pret >= 0) {
                _currentClient = file_[pret];
                _currentStatus = HC_WAIT_READ;
                _statusChange = t;
                file_[pret] = WiFiClient();
                servir = true;
            }
        }
        // 0.25.7 : WiFiClient::connected() (appelé par handleClient) lit errno sans le remettre à zéro ; une erreur
        // laissée par une autre connexion faisait passer une connexion saine pour fermée. On part d'un errno neutre.
        if (servir) errno = EWOULDBLOCK;
        return servir;
    }

    // État d'une connexion sans rien lire : 1 requête arrivée, 0 en attente, -1 fermée ou en erreur. N'utilise pas
    // WiFiClient::connected(), trompé par un errno laissé par un autre appel.
    static int etat(int fd) {
        char b;
        errno = 0;
        int n = lwip_recv(fd, &b, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n > 0) return 1;
        if (n == 0) return -1;
        return (errno == EWOULDBLOCK || errno == EAGAIN) ? 0 : -1;
    }

  private:
    static const int N_FILE = 8;
    WiFiClient file_[N_FILE];
    uint32_t depuis_[N_FILE] = {};
};

class Web {
  public:
    using Gestionnaire = std::function<void()>;

    // Démarré par le réseau une fois connecté (le portail de configuration occupe le port 80 avant).
    void demarrer(uint16_t port = 80);
    bool demarre() const { return serveur_ != nullptr; }
    // Libère le port 80 (portail Wi-Fi de réglage, qui a son propre serveur) puis le reprend. Avant 0.20, le portail
    // rouvert après une perte du Wi-Fi démarrait son serveur sur le port 80 déjà pris par celui-ci.
    void arreter();
    void reprendre();
    void relancer();  // stop() puis begin() : à chaque reconnexion du Wi-Fi
    void boucle();

    // Ajoute une route ; `protegee` : demande une session si le mot de passe est défini (sinon publique). Les routes
    // ajoutées avant le démarrage sont gardées et installées au démarrage.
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
    // Réponse JSON écrite d'abord dans un tampon fixe (6 Ko, réservé une fois) puis envoyée à la fin : le générateur
    // peut tenir un verrou, il est relâché avant l'envoi (un téléphone lent ne bloque plus les données de
    // l'appareil). Au-delà de 6 Ko (journal, historique, liste des appareils), la réponse part par morceaux. Aucune
    // réservation de mémoire.
    class Flux {
      public:
        explicit Flux(WebServer* s) : s_(s) {}
        ~Flux() { fin(); }
        Flux& operator+=(const std::string& t) { return ajouter(t.data(), t.size()); }
        Flux& operator+=(const char* t) { return ajouter(t, strlen(t)); }
        Flux& operator+=(char c) { return ajouter(&c, 1); }
        // Écriture formatée (printf) directement dans le tampon, sans texte intermédiaire.
        Flux& f(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
        void fin();

      private:
        Flux& ajouter(const char* t, size_t n);
        void envoyer();  // en-têtes (première fois) puis contenu du tampon
        WebServer* s_;
        size_t n_ = 0;
        bool enMorceaux_ = false, fini_ = false;
    };
    // À utiliser dans un gestionnaire : web().fluxJson([](Web::Flux& j) { j += "{..."; });
    void fluxJson(const std::function<void(Flux&)>& ecrire);
    // 0.25.3 : envoi borné. WiFiClient::write (Arduino 2.0.9) attend jusqu'à 10 s par écriture quand l'appareil en
    // face ne lit plus (téléphone en veille, répéteur Wi-Fi), sans fermer la connexion : une réponse de quelques
    // dizaines de morceaux bloquait la boucle jusqu'au chien de garde (30 s). Une écriture incomplète ferme
    // maintenant la connexion ; les écritures suivantes de la même réponse ne font plus rien.
    // Écrit tel quel (réponse de taille connue). Faux si la connexion a été fermée.
    bool ecrire(const char* d, size_t n);
    // Un morceau d'une réponse « par morceaux » (après send(200, type, "") avec CONTENT_LENGTH_UNKNOWN) ; n = 0 :
    // fin de la réponse. Remplace WebServer::sendContent.
    bool morceau(const char* d, size_t n);
    bool morceau(const String& s) { return morceau(s.c_str(), s.length()); }
    void ok();
    void erreur(const char* message);  // {"ok":false,"error":"..."} (code 200 : l'application lit le message)
    String arg(const char* nom);
    bool a(const char* nom);
    WebServer* serveur() { return serveur_; }

    // Mot de passe
    bool motDePasseDefini() const { return mdp_.length() > 0; }
    // Téléchargement d'une version en cours : seules les routes légères répondent (mise à jour, module,
    // connexion, contrôle) ; les autres reçoivent 503. Une requête lourde en même temps que la connexion
    // chiffrée épuisait la mémoire (plantage du 17/12 à 12:36 pendant un /api/etat).
    void occuper(bool o) { occupe_ = o; }
    bool definirMotDePasse(const String& mdp);
    // Vrai si la requête en cours a une session valide (ou s'il n'y a pas de mot de passe).
    bool connecte();
    int sessions() const;

  private:
    volatile bool occupe_ = false;
    struct Route {
        String chemin;
        HTTPMethod methode;
        Gestionnaire g;
        bool protegee;
        GestionnaireEnvoi envoi;
    };
    bool autorise();
    // Sessions : empreinte SHA-256 (16 premiers octets) du jeton et dernière utilisation (epoch, 0 : inconnue).
    struct Session {
        uint8_t h[16];
        uint32_t vu;
    };
    static const int NSESSIONS = 10;
    static const uint32_t INACTIVITE = 10 * 86400;
    int chercherSession();   // index de la session du cookie, -1 sinon
    String ouvrirSession();  // nouveau jeton (remplace la plus ancienne si plein)
    void enregistrerSessions();
    void cookie(const String& jeton, uint32_t duree);
    Session sessions_[NSESSIONS] = {};
    uint32_t sessionsEcritesA_ = 0;
    uint8_t echecs_ = 0;
    uint32_t bloqueJusqua_ = 0;  // millis
    // Action (POST) : seulement depuis l'application (en-tête X-Socle), jamais depuis la page d'un autre site.
    bool depuisApplication();
    void installer(const Route& r);

    ServeurWeb* serveur_ = nullptr;
    bool arrete_ = false;
    uint32_t verifieMs_ = 0;    // dernier contrôle de l'écoute
    uint32_t sourdDepuis_ = 0;  // millis du premier contrôle raté (0 : écoute)
    void verifierEcoute();
    Route routes_[96];  // 0.23.1 : 48 ne suffisaient pas au spa (46 routes à lui + 23 du socle)
    size_t nroutes_ = 0;
    const uint8_t* app_ = nullptr;
    size_t appTaille_ = 0;
    uint32_t appCrc_ = 0;  // empreinte du contenu, pour l'étiquette (ETag)
    String mdp_;
};

Web& web();

}  // namespace socle
