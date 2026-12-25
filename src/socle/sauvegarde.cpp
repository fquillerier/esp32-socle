#include "sauvegarde.h"

#include <nvs.h>
#include <nvs_flash.h>

#include <cstring>

#include "json.h"
#include "noyau.h"
#include "web.h"

namespace socle {

Sauvegarde& sauvegarde() {
    static Sauvegarde s;
    return s;
}

// Jamais sauvegardés : secrets, données et compteurs du socle.
static const char* const EXCLUES_SOCLE[] = {"mdp", "mq_mdp", "journal", "demarrages", "sessions", "production"};

bool Sauvegarde::exclue(const char* espace, const char* cle) const {
    if (strcmp(espace, "socle") == 0) {
        for (const char* e : EXCLUES_SOCLE)
            if (strcmp(e, cle) == 0) return true;
        return false;
    }
    return exclues_.count(cle) > 0;
}

static std::string hex(const uint8_t* p, size_t n) {
    static const char* H = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; i++) {
        s += H[p[i] >> 4];
        s += H[p[i] & 15];
    }
    return s;
}

std::string Sauvegarde::exporter() const {
    const Identite& id = noyau().identite();
    std::string out = std::string("# socle-reglages ") + id.nom + " " + id.version + "\n";
    const char* espaces[2] = {"socle", app_.c_str()};
    for (int k = 0; k < 2; k++) {
        const char* esp = espaces[k];
        const char* nomFichier = k ? "app" : "socle";
        nvs_handle_t h;
        if (nvs_open(esp, NVS_READONLY, &h) != ESP_OK) continue;
        nvs_iterator_t it = nvs_entry_find("nvs", esp, NVS_TYPE_ANY);
        while (it) {
            nvs_entry_info_t e;
            nvs_entry_info(it, &e);
            it = nvs_entry_next(it);
            if (exclue(nomFichier, e.key)) continue;
            std::string ligne = std::string(nomFichier) + "\t" + e.key + "\t";
            bool ok = true;
            switch (e.type) {
                case NVS_TYPE_STR: {
                    size_t n = 0;
                    nvs_get_str(h, e.key, nullptr, &n);
                    std::string v(n, '\0');
                    ok = n && nvs_get_str(h, e.key, &v[0], &n) == ESP_OK;
                    if (ok) v.resize(n - 1);
                    ligne += "s\t" + hex((const uint8_t*)v.data(), v.size());  // hexadécimal : tabulations, accents
                    break;
                }
                case NVS_TYPE_BLOB: {
                    size_t n = 0;
                    nvs_get_blob(h, e.key, nullptr, &n);
                    std::string v(n, '\0');
                    ok = nvs_get_blob(h, e.key, &v[0], &n) == ESP_OK;
                    ligne += "b\t" + hex((const uint8_t*)v.data(), n);
                    break;
                }
#define SOCLE_ENTIER(T, CT, F, NOM)                       \
    case T: {                                             \
        CT v;                                             \
        ok = F(h, e.key, &v) == ESP_OK;                   \
        ligne += NOM "\t" + std::to_string((long long)v); \
        break;                                            \
    }
                    SOCLE_ENTIER(NVS_TYPE_U8, uint8_t, nvs_get_u8, "u8")
                    SOCLE_ENTIER(NVS_TYPE_I8, int8_t, nvs_get_i8, "i8")
                    SOCLE_ENTIER(NVS_TYPE_U16, uint16_t, nvs_get_u16, "u16")
                    SOCLE_ENTIER(NVS_TYPE_I16, int16_t, nvs_get_i16, "i16")
                    SOCLE_ENTIER(NVS_TYPE_U32, uint32_t, nvs_get_u32, "u32")
                    SOCLE_ENTIER(NVS_TYPE_I32, int32_t, nvs_get_i32, "i32")
                    SOCLE_ENTIER(NVS_TYPE_I64, int64_t, nvs_get_i64, "i64")
#undef SOCLE_ENTIER
                case NVS_TYPE_U64: {
                    uint64_t v;
                    ok = nvs_get_u64(h, e.key, &v) == ESP_OK;
                    ligne += "u64\t" + std::to_string((unsigned long long)v);
                    break;
                }
                default:
                    ok = false;
            }
            if (ok) out += ligne + "\n";
        }
        nvs_release_iterator(it);
        nvs_close(h);
    }
    return out;
}

static bool dehex(const std::string& s, std::string& out) {
    if (s.size() % 2) return false;
    out.clear();
    for (size_t i = 0; i < s.size(); i += 2) {
        char b[3] = {s[i], s[i + 1], 0};
        char* f;
        long v = strtol(b, &f, 16);
        if (*f) return false;
        out += (char)v;
    }
    return true;
}

std::string Sauvegarde::importer(const std::string& texte, int& ecrites) {
    ecrites = 0;
    const Identite& id = noyau().identite();
    std::string entete = std::string("# socle-reglages ") + id.nom + " ";
    if (texte.compare(0, entete.size(), entete) != 0)
        return std::string("ce fichier n'est pas une sauvegarde de « ") + id.nom + " »";
    nvs_handle_t hs[2] = {0, 0};
    for (int k = 0; k < 2; k++)
        if (nvs_open(k ? app_.c_str() : "socle", NVS_READWRITE, &hs[k]) != ESP_OK) return "réglages inaccessibles";
    size_t pos = texte.find('\n');
    while (pos != std::string::npos && pos + 1 < texte.size()) {
        size_t fin = texte.find('\n', pos + 1);
        std::string l = texte.substr(pos + 1, fin == std::string::npos ? std::string::npos : fin - pos - 1);
        pos = fin;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        size_t a = l.find('\t'), b = a == std::string::npos ? a : l.find('\t', a + 1),
               c = b == std::string::npos ? b : l.find('\t', b + 1);
        if (c == std::string::npos) continue;
        std::string esp = l.substr(0, a), cle = l.substr(a + 1, b - a - 1), type = l.substr(b + 1, c - b - 1),
                    val = l.substr(c + 1);
        int k = esp == "socle" ? 0 : esp == "app" ? 1 : -1;
        if (k < 0 || cle.empty() || cle.size() > 15 || exclue(esp.c_str(), cle.c_str())) continue;
        nvs_handle_t h = hs[k];
        esp_err_t r = ESP_FAIL;
        std::string bin;
        long long n = atoll(val.c_str());
        if (type == "s" && dehex(val, bin))
            r = nvs_set_str(h, cle.c_str(), bin.c_str());
        else if (type == "b" && dehex(val, bin))
            r = nvs_set_blob(h, cle.c_str(), bin.data(), bin.size());
        else if (type == "u8")
            r = nvs_set_u8(h, cle.c_str(), (uint8_t)n);
        else if (type == "i8")
            r = nvs_set_i8(h, cle.c_str(), (int8_t)n);
        else if (type == "u16")
            r = nvs_set_u16(h, cle.c_str(), (uint16_t)n);
        else if (type == "i16")
            r = nvs_set_i16(h, cle.c_str(), (int16_t)n);
        else if (type == "u32")
            r = nvs_set_u32(h, cle.c_str(), (uint32_t)n);
        else if (type == "i32")
            r = nvs_set_i32(h, cle.c_str(), (int32_t)n);
        else if (type == "i64")
            r = nvs_set_i64(h, cle.c_str(), (int64_t)n);
        else if (type == "u64")
            r = nvs_set_u64(h, cle.c_str(), strtoull(val.c_str(), nullptr, 10));
        if (r == ESP_OK) ecrites++;
    }
    for (int k = 0; k < 2; k++) {
        nvs_commit(hs[k]);
        nvs_close(hs[k]);
    }
    return "";
}

void Sauvegarde::demarrer() {
    Web& w = web();
    w.route("/api/reglages/export", HTTP_GET, [this, &w] {
        std::string t = exporter();
        w.serveur()->sendHeader("Content-Disposition",
                                String("attachment; filename=\"reglages-") + noyau().identite().nom + ".txt\"");
        w.serveur()->sendHeader("Cache-Control", "no-store");
        w.serveur()->send(200, "text/plain; charset=utf-8", t.c_str());
    });
    w.route("/api/reglages/import", HTTP_POST, [this, &w] {
        std::string t = w.arg("plain").c_str();
        int n = 0;
        std::string err = t.size() > 16384 ? "fichier trop gros" : importer(t, n);
        if (!err.empty()) return w.erreur(err.c_str());
        noyau().journal('W', "Paramètres restaurés depuis une sauvegarde (%d réglages)", n);
        w.json("{\"ok\":true,\"n\":" + std::to_string(n) + "}");
        noyau().redemarrer("paramètres restaurés", 1500);
    });
}

}  // namespace socle
