// Tests sur PC des parties pures du socle : g++ -std=c++17 -Isrc test/host/test_socle.cpp
// src/socle/{version,json,journal,textes}.cpp
#include <stdio.h>
#include <string.h>

#include <string>

#include "socle/automate.h"
#include "socle/controle_box.h"
#include "socle/historique.h"
#include "socle/journal.h"
#include "socle/json.h"
#include "socle/mode_wifi.h"
#include "socle/mqtt_ws.h"
#include "socle/reprise.h"
#include "socle/textes.h"
#include "socle/version.h"

using namespace socle;

static int n = 0, ko = 0;
#define CHECK(c, ...)                          \
    do {                                       \
        n++;                                   \
        if (!(c)) {                            \
            ko++;                              \
            printf("ÉCHEC l.%d : ", __LINE__); \
            printf(__VA_ARGS__);               \
            printf("\n");                      \
        }                                      \
    } while (0)

// Tunnel MQTT : lien simulé (ce que le serveur envoie, ce que le module a écrit).
struct LienTest {
    std::string recu, ecrit;
    bool ouvert = true;
    size_t accepte = SIZE_MAX;  // octets acceptés avant la coupure
    size_t write(const uint8_t* p, size_t n) {
        if (!ouvert || ecrit.size() + n > accepte) return 0;
        ecrit.append((const char*)p, n);
        return n;
    }
    int read() {
        if (recu.empty()) return -1;
        int c = (uint8_t)recu[0];
        recu.erase(0, 1);
        return c;
    }
    int available() { return (int)recu.size(); }
    bool connected() { return ouvert; }
    void stop() { ouvert = false; }
};
struct OutilsTest {
    static uint32_t t;
    static uint32_t ms() { return t; }
    static void pause() { t += 10; }
    static uint32_t alea() { return 0x04030201; }
};
uint32_t OutilsTest::t = 0;
using Ws = FluxWs<LienTest, OutilsTest>;

static std::string lireTout(Ws& ws) {
    std::string s;
    for (int c; (c = ws.lire()) >= 0;) s += (char)c;
    return s;
}

static void testTunnel() {
    {
        LienTest l;
        Ws ws(l);
        l.recu = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n";
        l.recu += "\x82\x02";
        l.recu += "ab";
        CHECK(ws.ouvrir("mqtt.exemple.fr") == 101, "ouverture");
        CHECK(l.ecrit.find("GET /mqtt HTTP/1.1\r\nHost: mqtt.exemple.fr\r\n") == 0, "demande");
        CHECK(l.ecrit.find("Sec-WebSocket-Protocol: mqtt\r\n") != std::string::npos, "sous-protocole");
        CHECK(l.ecrit.find("Sec-WebSocket-Key: AQEBAQEBAQEBAQEBAQEBAQ==\r\n\r\n") != std::string::npos, "clé");
        CHECK(lireTout(ws) == "ab", "données arrivées avec la réponse");
    }
    for (int code : {403, 502}) {
        LienTest l;
        Ws ws(l);
        l.recu = "HTTP/1.1 " + std::to_string(code) + " Non\r\n\r\n";
        CHECK(ws.ouvrir("h") == code, "refus %d", code);
    }
    {
        LienTest l;
        Ws ws(l);
        uint32_t avant = OutilsTest::t;
        CHECK(ws.ouvrir("h") == 0 && OutilsTest::t - avant >= Ws::REPONSE_MS, "serveur muet : abandon");
        l.recu = "SSH-2.0-OpenSSH_9.6\r\n\r\n";
        CHECK(ws.ouvrir("h") == 0, "ce n'est pas du web");
    }
    {  // envoi : petite trame, puis message découpé
        LienTest l;
        Ws ws(l);
        CHECK(ws.ecrire((const uint8_t*)"abcde", 5) == 5, "envoi");
        CHECK(l.ecrit ==
                  "\x82\x85\x01\x02\x03\x04"
                  "\x60\x60\x60\x60\x64",
              "trame masquée");
        l.ecrit = "";
        std::string gros(1500, 'x');
        CHECK(ws.ecrire((const uint8_t*)gros.data(), gros.size()) == 1500, "gros envoi");
        CHECK(l.ecrit.size() == 1500 + 2 * 8, "deux trames : %u", (unsigned)l.ecrit.size());
        CHECK((uint8_t)l.ecrit[1] == 0xFE && l.ecrit[2] == 4 && l.ecrit[3] == 0, "longueur sur deux octets");
        l.accepte = l.ecrit.size() + 1040;
        CHECK(ws.ecrire((const uint8_t*)gros.data(), gros.size()) == 1024, "coupure au milieu : envoi partiel signalé");
    }
    {  // réception : trames morcelées, longue, vide, ping au milieu
        LienTest l;
        Ws ws(l);
        std::string flux = "\x02\x02";
        flux += "ab";
        flux += "\x89\x02";
        flux += "hi";
        flux += std::string("\x80\x00", 2);
        flux += std::string("\x82\x7E\x01\x00", 4) + std::string(256, 'y');
        std::string lu;
        for (char c : flux) {
            l.recu += c;
            lu += lireTout(ws);
        }
        CHECK(lu == "ab" + std::string(256, 'y'), "données reçues octet par octet : %u", (unsigned)lu.size());
        CHECK(l.ecrit ==
                  "\x8A\x82\x01\x02\x03\x04"
                  "\x69\x6B",
              "réponse au ping");
        CHECK(l.ouvert, "liaison gardée");
        l.recu = "\x82\x05";
        l.recu += "abc";
        CHECK(ws.disponible() == 3, "seulement ce qui est arrivé");
        l.recu += "de\x82\x01";
        l.recu += "f";
        CHECK(ws.disponible() == 5, "jamais au-delà de la trame");
    }
    const std::string fautes[] = {"\x88\x02\x03\xE8", "\x82\x81", "\x83\x01", "\x89\x7E",
                                  "\x82\x7F\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF"};
    for (const std::string& f : fautes) {
        LienTest l;
        Ws ws(l);
        l.recu = f;
        CHECK(ws.lire() < 0 && !l.ouvert, "fermeture ou trame invalide : liaison fermée");
        CHECK(ws.fermeture() == (f[0] == '\x88' ? 1000 : 0), "code de fermeture %u", ws.fermeture());
    }
}

// Automate de la boucle : horloge simulée, avancée par les étapes elles-mêmes.
static uint32_t g_ms = 0;
static int g_lignes = 0;
static uint32_t g_derniereMs = 0;
static std::string g_etapes, g_detail;

static void testAutomate(uint32_t depart) {
    g_ms = depart;
    g_lignes = 0;
    g_etapes = "";
    Automate a([]() -> uint32_t { return g_ms; });
    a.quandEtape([](const char* n) { g_etapes += std::string(n) + ";"; });
    a.quandLente([](const Automate::Etape&, uint32_t ms, const char* d) {
        g_lignes++;
        g_derniereMs = ms;
        g_detail = d;
    });
    static uint32_t duree;
    static int nb, nbPeriode;
    duree = 1;
    nb = nbPeriode = 0;
    CHECK(a.ajouter("a",
                    [&a] {
                        nb++;
                        g_ms += duree;
                        a.detail("/api/x");
                    }),
          "ajout");
    CHECK(a.ajouter("b", [] { nbPeriode++; }, 250), "ajout périodique");
    CHECK(!a.ajouter("vide", nullptr), "étape vide refusée");
    a.tour();
    CHECK(g_etapes == "a;b;;", "ordre et fin de tour : %s", g_etapes.c_str());
    for (int i = 0; i < 999; i++) a.tour();  // 1 s
    CHECK(nb == 1000 && nbPeriode == 4 && a.tours() == 1000, "périodes : %d, %d", nb, nbPeriode);
    CHECK(g_lignes == 0 && a.plusLongue()->maxMs == 1, "rien de lent");
    duree = 499;
    a.tour();
    CHECK(g_lignes == 0, "sous le seuil");
    duree = 600;
    a.tour();
    CHECK(g_lignes == 1 && g_derniereMs == 600 && g_detail == "/api/x", "étape lente notée : %s", g_detail.c_str());
    for (int i = 0; i < 10; i++) a.tour();
    CHECK(g_lignes == 1 && a.etape(0).lentes == 11, "pas répété, mais compté : %u", (unsigned)a.etape(0).lentes);
    duree = 2000;
    a.tour();
    CHECK(g_lignes == 2, "nettement plus long : noté");
    duree = 700;
    g_ms += Automate::SILENCE_MS;
    a.tour();
    CHECK(g_lignes == 3, "noté de nouveau après 10 min");
    CHECK(std::string(a.plusLongue()->nom) == "a" && a.plusLongue()->maxMs == 2000, "plus longue");
    a.nouveauBilan();
    CHECK(a.plusLongue()->maxMs == 0, "bilan remis à zéro");
    while (a.nombre() < Automate::MAX_ETAPES) a.ajouter("c", [] {});
    CHECK(!a.ajouter("trop", [] {}), "liste pleine refusée");
}

// Morceaux écrits dans une mémoire qui tient lieu de fichier ; vrai s'ils sont croissants et sans recouvrement.
static bool appliquer(std::string& d, const Morceau* m, size_t n, size_t taille) {
    size_t libre = 0;
    for (size_t i = 0; i < n; i++) {
        if (m[i].position < libre || m[i].position + m[i].n > taille || taille != d.size()) return false;
        memcpy(&d[m[i].position], m[i].donnees, m[i].n);
        libre = m[i].position + m[i].n;
    }
    return true;
}

int main() {
    testTunnel();
    testAutomate(0);
    testAutomate(0xFFFFFF00u);  // compteur de millisecondes qui repasse par zéro (tous les 49 jours)

    // Téléchargement coupé : reprise tant qu'il avance
    {
        Reprise r;
        for (int i = 0; i < Reprise::SANS_PROGRES; i++) CHECK(r.encore(0), "essai %d sans rien recevoir", i);
        CHECK(!r.encore(0), "abandon : rien n'arrive");
        Reprise a;
        for (int i = 1; i <= Reprise::TOTAL; i++) CHECK(a.encore(i * 1000), "avance : reprise %d", i);
        CHECK(a.total() == Reprise::TOTAL && !a.encore(100000), "abandon après trop de coupures");
        Reprise b;
        for (int i = 0; i < 4; i++) CHECK(b.encore(500), "bloqué au même endroit");
        CHECK(b.encore(600) && b.encore(600), "un progrès remet le compte à zéro");
    }
    // Mode simplifié : pertes qui durent
    {
        QualiteLiaison q;
        CHECK(q.aJuger() && !q.nombre(), "rien de mesuré");
        for (int i = 0; i < 200; i++) CHECK(!q.noter(5, 5), "liaison bonne");
        CHECK(!q.aJuger() && q.nombre() == 4 && !q.perdus(), "jugée, sans perte");
        CHECK(!q.noter(1, 5), "un seul mauvais contrôle");
        for (int i = 0; i < 4; i++) CHECK(!q.noter(5, 5), "isolé");
        CHECK(!q.perdus(), "oublié après 4 contrôles");
        CHECK(!q.noter(4, 5) && !q.noter(4, 5) && q.noter(4, 5), "3 pertes en 3 contrôles");
        q.vider();
        CHECK(q.aJuger() && !q.noter(2, 5) && q.noter(3, 5) && q.perdus() == 5, "décidé dès le 2e contrôle");
        q.vider();
        for (int i = 0; i < 20; i++) CHECK(!q.noter(0, 5) && q.aJuger(), "coupure : pas des pertes");
    }
    for (uint32_t t0 : {0u, 0xFFFFFF80u}) {
        Bascule b;
        uint32_t t = t0;
        CHECK(!b.enCours() && b.tour(true, t) == Bascule::RIEN, "au repos");
        b.lancer(t);
        CHECK(b.enCours() && b.tour(true, t + 100) == Bascule::RIEN, "pause");
        CHECK(b.tour(false, t += Bascule::PAUSE_MS) == Bascule::CONNECTER, "connexion");
        CHECK(b.tour(false, t + 3000) == Bascule::RIEN && b.enCours(), "attente");
        CHECK(b.tour(true, t + 4000) == Bascule::REUSSI && !b.enCours(), "réussi");
        b.lancer(t);
        CHECK(b.tour(false, t += Bascule::PAUSE_MS) == Bascule::CONNECTER, "connexion");
        CHECK(b.tour(false, t += Bascule::DELAI_MS) == Bascule::REFUSE && !b.enCours(), "refus");
    }

    // Contrôle de la box
    {
        const uint32_t PAS = ControleBox::REESSAI_MS;
        ControleBox b;
        uint32_t t = 0xffff0000UL;  // le compteur de millisecondes repasse par zéro pendant l'essai
        for (int i = 0; i < 50; i++) CHECK(b.noter(0, t += PAS) == ControleBox::RIEN, "jamais répondu : rien");
        CHECK(b.noter(5, t += PAS) == ControleBox::RIEN && b.arme() && !b.mauvais(), "première réponse");
        CHECK(b.noter(0, t += PAS) == ControleBox::RIEN && b.noter(0, t += PAS) == ControleBox::RIEN, "deux échecs");
        CHECK(b.noter(3, t += PAS) == ControleBox::RIEN && !b.mauvais(), "3 réponses sur 5 : liaison bonne");
        // Aucune réponse : relance au 3e contrôle, redémarrage au 16e.
        int relances = 0, k = 0;
        ControleBox::Action a = ControleBox::RIEN;
        while (k < 100 && a != ControleBox::REDEMARRER) {
            a = b.noter(0, t += PAS);
            k++;
            if (a == ControleBox::RELANCER_WIFI) {
                relances++;
                CHECK(k == 3, "relance au 3e échec : %d", k);
            }
        }
        CHECK(k == 16 && relances == 1, "redémarrage au 16e échec : %d, %d relance(s)", k, relances);
    }
    {
        // Liaison à moitié perdue (1 réponse sur 5) : relances espacées de 30 min, jamais de redémarrage.
        ControleBox b;
        uint32_t t = 1000, derniere = 0;
        b.noter(5, t);
        int relances = 0;
        for (int i = 0; i < 90; i++) {  // 3 h
            ControleBox::Action a = b.noter(1, t += ControleBox::REESSAI_MS);
            CHECK(a != ControleBox::REDEMARRER, "pas de redémarrage tant que la box répond");
            if (a != ControleBox::RELANCER_WIFI) continue;
            if (relances++) CHECK(t - derniere >= ControleBox::ENTRE_RELANCES_MS, "relances trop proches");
            derniere = t;
        }
        CHECK(relances == 6, "une relance par demi-heure : %d en 3 h", relances);
    }

    // Versions
    CHECK(compareVersions("1.10.2", "1.9.0") == 1, "1.10.2 > 1.9.0");
    CHECK(compareVersions("v0.13.1", "0.13.1") == 0, "v ignoré");
    CHECK(compareVersions("0.9", "0.9.0") == 0, "0.9 == 0.9.0");
    CHECK(compareVersions("1.0.0", "1.0.1") == -1, "1.0.0 < 1.0.1");
    CHECK(compareVersions("", "0.0.1") == -1, "vide < 0.0.1");

    // JSON
    CHECK(jsonTexte("a\"b\\c\nd") == "\"a\\\"b\\\\c\\nd\"", "échappement : %s", jsonTexte("a\"b\\c\nd").c_str());
    CHECK(jsonTexte("Pièce é") == "\"Pièce é\"", "UTF-8 conservé");
    CHECK(jsonTexte(std::string("\x01")) == "\"\\u0001\"", "contrôle");
    CHECK(jsonNombre1(20.46f) == "20.5" && jsonNombre1(-0.01f) == "0.0", "nombres : %s", jsonNombre1(-0.01f).c_str());
    CHECK(jsonDate(1766678400) == "\"2025-12-25T16:00:00+00:00\"" && jsonDate(0) == "null", "date : %s",
          jsonDate(1766678400).c_str());
    CHECK(jsonNombreOuNull(false, 1) == "null", "null");

    {
        std::string m =
            "{\"version\":\"1.2.0\",\"complet\":{\"url\":\"https://a/v1.2.0/c.bin\",\"sha256\":\"ab\"},"
            "\"leger\":{\"url\":\"https://a/v1.2.0/l.bin\",\"sha256\":\"cd\"}}";
        CHECK(jsonLireTexte(m, nullptr, "version") == "1.2.0", "version");
        CHECK(
            jsonLireTexte(m, "leger", "url") == "https://a/v1.2.0/l.bin" && jsonLireTexte(m, "leger", "sha256") == "cd",
            "objet leger");
        CHECK(jsonLireTexte(m, "complet", "sha256") == "ab" && jsonLireTexte(m, "absent", "url").empty() &&
                  jsonLireTexte(m, "complet", "version").empty(),
              "objet complet, absences");
    }

    {
        float f;
        CHECK(jsonLireNombre("{\"a\":{\"b\":12.5}}", "a", "b", f) && f == 12.5f &&
                  !jsonLireNombre("{\"b\":1}", "a", "b", f),
              "nombre dans un objet");
    }

    // UTF-8 : pas de caractère coupé
    {
        char b[6];
        copieUtf8(b, sizeof(b), "abcdé");  // 'é' = 2 octets : "abcd" + é = 6 octets, ne tient pas
        CHECK(strcmp(b, "abcd") == 0, "coupe UTF-8 : %s", b);
        copieUtf8(b, sizeof(b), "abé");
        CHECK(strcmp(b, "abé") == 0, "UTF-8 entier");
    }

    // Journal
    {
        static MemoireJournal m;
        memset(&m, 0xA5, sizeof(m));  // mémoire non initialisée
        Journal j;
        j.attacher(&m);
        CHECK(j.dernier() == 0, "mémoire invalide effacée");
        j.numeroDemarrage(3);
        j.ajouter('S', "Démarrage", 1734190000, 12);
        j.ajouter('E', "erreur \"x\"", 0, 40);
        std::string js = j.json(0, 10);
        CHECK(js.find("\"t\":\"S\"") != std::string::npos && js.find("\\\"x\\\"") != std::string::npos &&
                  js.find("\"d\":3") != std::string::npos,
              "json : %s", js.c_str());
        CHECK(j.json(2, 10) == "[]", "rien après 2");
        CHECK(j.json(99, 10).find("\"n\":1,") != std::string::npos, "numéro inconnu : tout depuis le début");
        // Redémarrage : la mémoire est conservée
        Journal j2;
        j2.attacher(&m);
        CHECK(j2.dernier() == 2 && strcmp(j2.ligne(2)->texte, "erreur \"x\"") == 0, "repris après redémarrage");
        // Tampon plein : les plus anciennes disparaissent
        for (int i = 0; i < 250; i++) j2.ajouter('S', "x", 0, i);
        CHECK(j2.dernier() == 252 && j2.ligne(252 - JOURNAL_LIGNES) == nullptr &&
                  j2.ligne(252 - JOURNAL_LIGNES + 1) != nullptr,
              "circulaire");
        CHECK(j2.json(0, 5).find("\"n\":248") != std::string::npos, "les 5 plus récentes");
        // Lecture sous verrou : chaque prise est rendue, et le résultat ne change pas.
        {
            int pris = 0, prises = 0;
            bool equilibre = true;
            std::string avec;
            j2.ecrireJson(
                0, 5, [&avec](const std::string& m) { avec += m; },
                [&](bool v) {
                    if (v) {
                        prises++;
                        equilibre &= pris == 0;
                    } else {
                        equilibre &= pris == 1;
                    }
                    pris += v ? 1 : -1;
                });
            CHECK(equilibre && pris == 0 && prises == 6 && avec == j2.json(0, 5), "verrou du journal : %d prises",
                  prises);
        }
        // Copie flash et restauration après coupure
        static LigneJournal copie[30];
        size_t k = j2.copier(copie, 30);
        CHECK(k == 30 && copie[29].seq == 252, "copie des 30 dernières");
        memset(&m, 0, sizeof(m));
        Journal j3;
        j3.attacher(&m);
        j3.restaurer(copie, k);
        CHECK(j3.dernier() == 252 && j3.ligne(223) != nullptr && j3.ligne(222) == nullptr, "restauration");
        j3.ajouter('S', "après", 0, 0);
        CHECK(j3.dernier() == 253, "la numérotation continue");
        // Mode production : 40 lignes, le reste de la mémoire appartient à d'autres.
        Journal p;
        p.attacher(&m, true);
        CHECK(p.dernier() == 253 && p.ligne(224) && !p.ligne(222), "passage en production : lignes reprises");
        memset(&m.lignes[JOURNAL_LIGNES_PRODUCTION], 0x5A,
               sizeof(m) - offsetof(MemoireJournal, lignes) - JOURNAL_LIGNES_PRODUCTION * sizeof(LigneJournal));
        for (int i = 0; i < 100; i++) p.ajouter('W', "alerte", 0, i);
        CHECK(((uint8_t*)&m)[sizeof(m) - 1] == 0x5A && m.lignes[JOURNAL_LIGNES_PRODUCTION].seq == 0x5A5A5A5AUL,
              "rien n'est écrit au-delà des 40 cases");
        CHECK(p.dernier() == 353 && p.ligne(314) && !p.ligne(313), "circulaire sur 40 lignes");
        Journal p2;
        p2.attacher(&m, true);
        CHECK(p2.dernier() == 353 && p2.ligne(314), "redémarrage en production");
        Journal c;
        c.attacher(&m);
        CHECK(c.dernier() == 353 && c.ligne(314) && !c.ligne(313), "retour au mode complet : lignes reprises");
        for (int i = 0; i < 80; i++) c.ajouter('S', "x", 0, i);
        CHECK(c.ligne(314) && strcmp(c.ligne(314)->texte, "alerte") == 0, "tampon entier de nouveau utilisé");
    }

    // Textes
    {
        CHECK(strcmp(t("err.auth"), "mot de passe requis") == 0, "texte du socle");
        CHECK(strcmp(t("cle.inconnue"), "cle.inconnue") == 0, "clé inconnue visible");
        static const Texte MIEN[] = {{"err.auth", "code requis", "code required"},
                                     {"radio.ok", "radio prête", nullptr}};
        textes().ajouter(MIEN, 2);
        CHECK(strcmp(t("err.auth"), "code requis") == 0, "l'appareil peut reformuler");
        textes().langue(Langue::EN);
        CHECK(strcmp(t("err.auth"), "code required") == 0 && strcmp(t("radio.ok"), "radio prête") == 0,
              "anglais, sinon français");
        textes().langue(Langue::FR);
    }

    // Historique circulaire
    {
        struct Memoire : Stockage {
            std::string d;
            int ecritures = 0;
            bool lire(size_t p, void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(o, d.data() + p, k);
                return true;
            }
            bool ecrire(size_t p, const void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(&d[p], o, k);
                ecritures++;
                return true;
            }
            bool vider(size_t t) override {
                d.assign(t, '\0');
                return true;
            }
            bool remplacer(const Morceau* m, size_t n, size_t t) override {
                ecritures++;
                return appliquer(d, m, n, t);
            }
        } mem;
        struct E {
            uint32_t t;
            int16_t c;
            uint8_t piece, flags;
        };
        Historique h;
        CHECK(h.ouvrir(&mem, sizeof(E), 10, 1) && h.nombre() == 0, "nouveau fichier");
        for (uint32_t i = 1; i <= 4; i++) {
            E e{1000 + i, (int16_t)(200 + i), 0, 0};
            h.ajouter(&e);
        }
        CHECK(h.enAttente() == 4 && mem.ecritures == 1, "en attente, pas encore écrit");
        int vus = 0;
        h.parcourir(1002, [&](const uint8_t*) { vus++; });
        CHECK(vus == 3, "parcours en attente compris : %d", vus);
        CHECK(h.ecrire() && h.enAttente() == 0 && mem.ecritures == 2, "4 enregistrements et l'en-tête : un passage");
        for (uint32_t i = 5; i <= 13; i++) {
            E e{1000 + i, (int16_t)(200 + i), 0, 0};
            h.ajouter(&e);
        }
        h.ecrire();
        uint32_t premier = 0, dernier = 0;
        vus = 0;
        h.parcourir(0, [&](const uint8_t* r) {
            uint32_t t;
            memcpy(&t, r, 4);
            if (!vus) premier = t;
            dernier = t;
            vus++;
        });
        CHECK(vus == 10 && premier == 1004 && dernier == 1013, "circulaire : %d, %u..%u", vus, premier, dernier);
        Historique h2;
        CHECK(h2.ouvrir(&mem, sizeof(E), 10, 1) && h2.nombre() == 10, "relu après redémarrage");
        Historique h3;
        CHECK(h3.ouvrir(&mem, sizeof(E), 10, 2) && h3.nombre() == 0, "format changé : effacé");
    }

    // Historique : même contenu qu'un anneau de référence, relu après chaque écriture (tour du fichier, lots de 1 à 64)
    {
        struct Anneau : Stockage {
            std::string d;
            bool lire(size_t p, void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(o, d.data() + p, k);
                return true;
            }
            bool ecrire(size_t p, const void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(&d[p], o, k);
                return true;
            }
            bool vider(size_t t) override {
                d.assign(t, '\0');
                return true;
            }
            bool remplacer(const Morceau* m, size_t n, size_t t) override { return appliquer(d, m, n, t); }
        };
        for (uint32_t cap : {1u, 7u, 64u, 100u}) {
            Anneau mem;
            Historique h;
            h.ouvrir(&mem, 12, cap, 1);
            uint32_t t = 0;
            bool bon = true;
            for (int lot = 0; bon && lot < 300; lot++) {
                for (int k = 0; k <= lot * 37 % 64; k++) {
                    uint32_t e[3] = {++t, t * 3, ~t};
                    h.ajouter(e);
                }
                bon = h.ecrire() && h.enAttente() == 0;
                Historique relu;
                bon = bon && relu.ouvrir(&mem, 12, cap, 1) && relu.nombre() == (t < cap ? t : cap);
                uint32_t attendu = t < cap ? 1 : t - cap + 1;
                relu.parcourir(0, [&](const uint8_t* p) {
                    uint32_t e[3];
                    memcpy(e, p, sizeof(e));
                    bon = bon && e[0] == attendu && e[1] == attendu * 3 && e[2] == ~attendu;
                    attendu++;
                });
                bon = bon && attendu == t + 1;
            }
            CHECK(bon, "anneau de %u enregistrements", (unsigned)cap);
        }
    }

    // Historique : lecture par paquets (0.28.2), fichier plein et tête au milieu
    {
        struct Compte : Stockage {
            std::string d;
            int lectures = 0;
            bool lire(size_t p, void* o, size_t k) override {
                lectures++;
                if (p + k > d.size()) return false;
                memcpy(o, d.data() + p, k);
                return true;
            }
            bool ecrire(size_t p, const void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(&d[p], o, k);
                return true;
            }
            bool vider(size_t t) override {
                d.assign(t, '\0');
                return true;
            }
            bool remplacer(const Morceau* m, size_t n, size_t t) override { return appliquer(d, m, n, t); }
        } mem;
        struct E {
            uint32_t t, v;
        };
        Historique h;
        h.ouvrir(&mem, sizeof(E), 300, 1);
        for (uint32_t i = 1; i <= 450; i++) {
            E e{i, i * 7};
            h.ajouter(&e);
        }
        h.ecrire();
        mem.lectures = 0;
        uint32_t attendu = 151, faux = 0;
        h.parcourir(0, [&](const uint8_t* r) {
            E e;
            memcpy(&e, r, sizeof(e));
            if (e.t != attendu || e.v != attendu * 7) faux++;
            attendu++;
        });
        CHECK(attendu == 451 && !faux, "300 relevés dans l'ordre : fin %u, %u faux", attendu - 1, faux);
        CHECK(mem.lectures <= 6, "lecture par paquets : %d lectures", mem.lectures);
    }

    // Historique : écriture qui échoue (rien n'avance, rien ne fuit)
    {
        struct Panne : Stockage {
            std::string d;
            bool enPanne = false;
            bool lire(size_t p, void* o, size_t k) override {
                if (p + k > d.size()) return false;
                memcpy(o, d.data() + p, k);
                return true;
            }
            bool ecrire(size_t p, const void* o, size_t k) override {
                if (enPanne || p + k > d.size()) return false;
                memcpy(&d[p], o, k);
                return true;
            }
            bool vider(size_t t) override {
                d.assign(t, '\0');
                return true;
            }
            bool remplacer(const Morceau* m, size_t n, size_t t) override { return !enPanne && appliquer(d, m, n, t); }
        } mem;
        struct E {
            uint32_t t;
            uint32_t v;
        };
        Historique h;
        CHECK(h.ouvrir(&mem, sizeof(E), 100, 1), "ouverture");
        for (uint32_t i = 1; i <= 5; i++) {
            E e{i, i};
            h.ajouter(&e);
        }
        CHECK(h.ecrire() && h.nombre() == 5, "5 écrits");
        mem.enPanne = true;
        for (uint32_t i = 6; i <= 8; i++) {
            E e{i, i};
            h.ajouter(&e);
        }
        CHECK(!h.ecrire() && h.enAttente() == 3 && h.nombre() == 8, "échec : gardés en attente");
        Historique relu;
        CHECK(relu.ouvrir(&mem, sizeof(E), 100, 1) && relu.nombre() == 5, "fichier inchangé : %u", relu.nombre());
        for (uint32_t i = 9; i <= 9 + Historique::EN_ATTENTE_MAX; i++) {
            E e{i, i};
            h.ajouter(&e);
        }
        CHECK(h.enAttente() == Historique::EN_ATTENTE_MAX && h.perdus() == 4, "file bornée : %u en attente, %u perdus",
              (unsigned)h.enAttente(), (unsigned)h.perdus());
        mem.enPanne = false;
        CHECK(h.ecrire() && h.enAttente() == 0, "reprise");
        uint32_t premier = 0, dernier = 0, vus = 0, avant = 0;
        bool ordre = true;
        h.parcourir(0, [&](const uint8_t* r) {
            uint32_t t;
            memcpy(&t, r, 4);
            if (!vus) premier = t;
            if (vus && t <= avant) ordre = false;
            avant = dernier = t;
            vus++;
        });
        CHECK(
            vus == 5 + Historique::EN_ATTENTE_MAX && premier == 1 && dernier == 9 + Historique::EN_ATTENTE_MAX && ordre,
            "après reprise : %u relevés, %u..%u", vus, premier, dernier);
        CHECK(Historique::tailleFichier(8, 4096) == 20 + 32768, "taille du fichier");
    }

    printf("%d vérifications, %d échec(s)\n", n, ko);
    return ko ? 1 : 0;
}
