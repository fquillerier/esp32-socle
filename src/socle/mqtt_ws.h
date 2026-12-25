#pragma once
// MQTT dans une connexion web (WebSocket, RFC 6455) : un tunnel Cloudflare ne laisse passer que du web. Posé sur une
// connexion déjà ouverte (chiffrée), il emballe ce que le client MQTT envoie et déballe ce qu'il reçoit.
//
// `Lien` : write(données, n), read(), available(), connected(), stop(). `Outils` : ms(), pause(), alea().
// Code pur, testé sur PC.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>

namespace socle {

template <class Lien, class Outils>
class FluxWs {
  public:
    static const uint32_t REPONSE_MS = 15000UL;

    explicit FluxWs(Lien& lien) : lien_(lien) {}

    // Demande l'ouverture. Rend le code HTTP du serveur : 101, la liaison est ouverte ; 0, pas de réponse.
    int ouvrir(const std::string& hote) {
        reste_ = 0;
        nEntete_ = 0;
        fermeture_ = 0;
        uint8_t cle[16];
        for (uint8_t& c : cle) c = (uint8_t)Outils::alea();
        std::string d = "GET /mqtt HTTP/1.1\r\nHost: " + hote +
                        "\r\nUser-Agent: esp32-socle\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                        "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: mqtt\r\nSec-WebSocket-Key: " +
                        base64(cle, sizeof(cle)) + "\r\n\r\n";
        if (lien_.write((const uint8_t*)d.data(), d.size()) != d.size()) return 0;
        return lireReponse();
    }

    size_t ecrire(const uint8_t* p, size_t n) {
        size_t fait = 0;
        while (fait < n) {
            size_t k = n - fait < MORCEAU ? n - fait : MORCEAU;
            if (!trame(BINAIRE, p + fait, k)) break;
            fait += k;
        }
        return fait;
    }

    // Octets MQTT lisibles tout de suite.
    int disponible() {
        while (!reste_ && lien_.available() > 0)
            if (!entete((uint8_t)lien_.read())) {
                lien_.stop();
                return 0;
            }
        if (!reste_) return 0;
        int d = lien_.available();
        return d <= 0 ? 0 : (uint32_t)d < reste_ ? d : (int)reste_;
    }

    int lire() {
        if (disponible() <= 0) return -1;
        reste_--;
        return lien_.read();
    }

    // Code donné par le serveur en fermant la liaison (RFC 6455, 7.4) ; 0 s'il n'en a pas donné.
    uint16_t fermeture() const { return fermeture_; }

  private:
    enum : uint8_t { BINAIRE = 2, FERMETURE = 8, PING = 9, PONG = 10 };
    static const size_t MORCEAU = 1024;  // une trame par morceau : un message MQTT peut en couvrir plusieurs
    static const size_t CONTROLE_MAX = 125;

    int lireReponse() {
        uint32_t debut = Outils::ms();
        char ligne[16] = "";  // « HTTP/1.1 101 »
        size_t n = 0;
        uint8_t fin = 0;  // caractères de la ligne vide finale déjà vus
        while (fin < 4) {
            if (lien_.available() <= 0) {
                if (!lien_.connected() || Outils::ms() - debut >= REPONSE_MS) return 0;
                Outils::pause();
                continue;
            }
            char c = (char)lien_.read();
            if (n < sizeof(ligne) - 1) ligne[n++] = c;
            fin = c == "\r\n\r\n"[fin] ? fin + 1 : c == '\r' ? 1 : 0;
        }
        if (strncmp(ligne, "HTTP/1.", 7) || ligne[8] != ' ') return 0;
        int code = 0;
        for (size_t i = 9; i < 12 && ligne[i] >= '0' && ligne[i] <= '9'; i++) code = code * 10 + (ligne[i] - '0');
        return code;
    }

    // Envoi d'une trame, masquée comme l'exige la norme pour un client.
    bool trame(uint8_t type, const uint8_t* p, size_t n) {
        size_t e = 0;
        tampon_[e++] = 0x80 | type;
        if (n < 126) {
            tampon_[e++] = 0x80 | (uint8_t)n;
        } else {
            tampon_[e++] = 0x80 | 126;
            tampon_[e++] = (uint8_t)(n >> 8);
            tampon_[e++] = (uint8_t)n;
        }
        uint32_t m = Outils::alea();
        uint8_t* masque = tampon_ + e;
        for (int i = 0; i < 4; i++) tampon_[e++] = (uint8_t)(m >> (8 * i));
        for (size_t i = 0; i < n; i++) tampon_[e + i] = p[i] ^ masque[i & 3];
        return lien_.write(tampon_, e + n) == e + n;
    }

    // Un octet hors données : en-tête d'une trame, ou contenu d'une trame de contrôle. Faux : liaison à fermer.
    bool entete(uint8_t c) {
        entete_[nEntete_++] = c;
        if (nEntete_ < 2) return true;
        uint8_t type = entete_[0] & 0x0F, court = entete_[1] & 0x7F;
        if (entete_[1] & 0x80) return false;  // un serveur ne masque jamais
        if (type >= FERMETURE) {
            if (court > CONTROLE_MAX) return false;
            if (nEntete_ < 2u + court) return true;
            nEntete_ = 0;
            if (type == FERMETURE && court >= 2) fermeture_ = (uint16_t)(entete_[2] << 8 | entete_[3]);
            if (type == PING) return trame(PONG, entete_ + 2, court);
            return type == PONG;
        }
        if (type > BINAIRE) return false;
        size_t taille = court == 127 ? 10 : court == 126 ? 4 : 2;
        if (nEntete_ < taille) return true;
        uint64_t n = court;
        if (taille > 2) {
            n = 0;
            for (size_t i = 2; i < taille; i++) n = n << 8 | entete_[i];
        }
        nEntete_ = 0;
        reste_ = (uint32_t)n;
        return n <= 0x7FFFFFFF;
    }

    static std::string base64(const uint8_t* p, size_t n) {
        static const char* const T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string s;
        for (size_t i = 0; i < n; i += 3) {
            uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
            s += T[v >> 18];
            s += T[v >> 12 & 63];
            s += i + 1 < n ? T[v >> 6 & 63] : '=';
            s += i + 2 < n ? T[v & 63] : '=';
        }
        return s;
    }

    Lien& lien_;
    uint32_t reste_ = 0;  // octets de données à lire dans la trame en cours
    size_t nEntete_ = 0;
    uint16_t fermeture_ = 0;
    uint8_t entete_[2 + CONTROLE_MAX];
    uint8_t tampon_[8 + MORCEAU];
};

}  // namespace socle
