// Tests sur PC des parties pures du socle : g++ -std=c++17 -Isrc test/host/test_socle.cpp
// src/socle/{version,json,journal,textes}.cpp
#include <stdio.h>
#include <string.h>

#include <string>

#include "socle/journal.h"
#include "socle/json.h"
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

int main() {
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
        // Redémarrage : la mémoire est conservée
        Journal j2;
        j2.attacher(&m);
        CHECK(j2.dernier() == 2 && strcmp(j2.ligne(2)->texte, "erreur \"x\"") == 0, "repris après redémarrage");
        // Tampon plein : les plus anciennes disparaissent
        for (int i = 0; i < 250; i++) j2.ajouter('S', "x", 0, i);
        CHECK(j2.dernier() == 252 && j2.ligne(1) == nullptr && j2.ligne(60) != nullptr, "circulaire");
        CHECK(j2.json(0, 5).find("\"n\":248") != std::string::npos, "les 5 plus récentes");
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

    printf("%d vérifications, %d échec(s)\n", n, ko);
    return ko ? 1 : 0;
}
