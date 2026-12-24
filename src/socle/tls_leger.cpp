#include "tls_leger.h"

#include <new>

#include "../bearssl/bearssl.h"
#include "racines.h"

namespace socle {

static const size_t RECEPTION = 4096 + 325, EMISSION = 1200 + 85;  // données, plus ce qu'ajoute le chiffrement
static const uint32_t OUVERTURE_MS = 20000UL, ENVOI_MS = 10000UL;

struct TlsLeger::Session {
    br_ssl_client_context client;
    br_x509_minimal_context certificat;
    uint8_t reception[RECEPTION], emission[EMISSION];
};

size_t TlsLeger::taille() { return sizeof(Session); }

TlsLeger::TlsLeger() {}
TlsLeger::~TlsLeger() { stop(); }

// ECDHE seulement ; ChaCha20 d'abord, plus rapide que l'AES sans accélérateur.
static void preparer(br_ssl_client_context& c, br_x509_minimal_context& x, uint32_t maintenant) {
    static const uint16_t SUITES[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256};
    br_ssl_client_zero(&c);
    br_ssl_engine_set_versions(&c.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(&c.eng, SUITES, sizeof(SUITES) / sizeof(SUITES[0]));
    br_ssl_engine_set_default_ec(&c.eng);
    br_ssl_engine_set_default_rsavrfy(&c.eng);
    br_ssl_engine_set_default_ecdsa(&c.eng);
    br_ssl_engine_set_default_chapol(&c.eng);
    br_ssl_engine_set_default_aes_gcm(&c.eng);
    br_ssl_engine_set_prf_sha256(&c.eng, &br_tls12_sha256_prf);

    br_x509_minimal_init(&x, &br_sha256_vtable, RACINES, NRACINES);
    br_x509_minimal_set_rsa(&x, br_ssl_engine_get_rsavrfy(&c.eng));
    br_x509_minimal_set_ecdsa(&x, br_ssl_engine_get_ec(&c.eng), br_ssl_engine_get_ecdsa(&c.eng));
    br_x509_minimal_set_time(&x, maintenant / 86400 + 719528, maintenant % 86400);  // jours depuis l'an 0
    static const br_hash_class* const EMPREINTES[] = {&br_sha256_vtable, &br_sha384_vtable, &br_sha512_vtable};
    static const int NUMEROS[] = {br_sha256_ID, br_sha384_ID, br_sha512_ID};
    for (int i = 0; i < 3; i++) {
        br_ssl_engine_set_hash(&c.eng, NUMEROS[i], EMPREINTES[i]);
        br_x509_minimal_set_hash(&x, NUMEROS[i], EMPREINTES[i]);
    }
    br_ssl_engine_set_x509(&c.eng, &x.vtable);
}

bool TlsLeger::connect(const char* hote, uint16_t port, uint32_t maintenant) {
    stop();
    erreur_ = "";
    if (!maintenant) {
        erreur_ = "heure inconnue : certificat impossible à vérifier";
        return false;
    }
    IPAddress ip;
    if (!WiFi.hostByName(hote, ip)) {
        erreur_ = "nom du serveur introuvable (DNS)";
        return false;
    }
    s_.reset(new (std::nothrow) Session);
    if (!s_) {
        erreur_ = "mémoire insuffisante pour la connexion chiffrée";
        return false;
    }
    if (!tcp_.connect(ip, port, 10000)) {
        erreur_ = "serveur injoignable";
        stop();
        return false;
    }
    tcp_.setNoDelay(true);
    preparer(s_->client, s_->certificat, maintenant);
    br_ssl_engine_context* e = &s_->client.eng;
    br_ssl_engine_set_buffers_bidi(e, s_->reception, sizeof(s_->reception), s_->emission, sizeof(s_->emission));
    uint32_t alea[8];
    for (uint32_t& a : alea) a = esp_random();
    br_ssl_engine_inject_entropy(e, alea, sizeof(alea));
    if (br_ssl_client_reset(&s_->client, hote, 0) && avancer(BR_SSL_SENDAPP, OUVERTURE_MS)) return true;
    noterErreur();
    stop();
    return false;
}

// Fait circuler les octets chiffrés, dans les deux sens, jusqu'à l'un des états `voulu`. Sans délai, traite seulement
// ce qui est déjà arrivé.
bool TlsLeger::avancer(unsigned voulu, uint32_t delaiMs) {
    if (!s_) return false;
    br_ssl_engine_context* e = &s_->client.eng;
    uint32_t debut = millis();
    for (;;) {
        unsigned etat = br_ssl_engine_current_state(e);
        if (etat & BR_SSL_CLOSED) return false;
        size_t n;
        if (etat & BR_SSL_SENDREC) {
            uint8_t* p = br_ssl_engine_sendrec_buf(e, &n);
            size_t k = tcp_.write(p, n);
            if (!k) return false;
            br_ssl_engine_sendrec_ack(e, k);
            continue;
        }
        if (etat & voulu) return true;
        int recus = etat & BR_SSL_RECVREC ? tcp_.available() : 0;
        if (recus > 0) {
            uint8_t* p = br_ssl_engine_recvrec_buf(e, &n);
            int k = tcp_.read(p, (size_t)recus < n ? recus : n);
            if (k <= 0) return false;
            br_ssl_engine_recvrec_ack(e, k);
            continue;
        }
        if (millis() - debut >= delaiMs || !tcp_.connected()) return false;
        delay(5);
    }
}

void TlsLeger::noterErreur() {
    int e = s_ ? br_ssl_engine_last_error(&s_->client.eng) : 0;
    if (e == BR_ERR_OK)
        erreur_ = "le serveur ne répond pas à la connexion chiffrée";
    else if (e == BR_ERR_X509_EXPIRED)
        erreur_ = "certificat du serveur refusé : dates non valables";
    else if (e == BR_ERR_X509_BAD_SERVER_NAME)
        erreur_ = "certificat du serveur refusé : il porte un autre nom";
    else if (e == BR_ERR_X509_NOT_TRUSTED)
        erreur_ = "certificat du serveur refusé : autorité inconnue";
    else if (e == BR_ERR_TOO_LARGE)
        erreur_ = "réponse trop longue : sans doute une page d'erreur du tunnel";
    else
        erreur_ = "connexion chiffrée impossible (erreur " + String(e) + ")";
}

size_t TlsLeger::write(const uint8_t* p, size_t n) {
    size_t fait = 0;
    while (fait < n) {
        if (!avancer(BR_SSL_SENDAPP, ENVOI_MS)) break;
        size_t k;
        uint8_t* b = br_ssl_engine_sendapp_buf(&s_->client.eng, &k);
        if (k > n - fait) k = n - fait;
        memcpy(b, p + fait, k);
        br_ssl_engine_sendapp_ack(&s_->client.eng, k);
        fait += k;
    }
    if (fait == n && s_) {
        br_ssl_engine_flush(&s_->client.eng, 0);
        if (avancer(BR_SSL_SENDAPP, ENVOI_MS)) return n;
    }
    stop();  // un envoi incomplet ne se rattrape pas
    return 0;
}

int TlsLeger::available() {
    if (!avancer(BR_SSL_RECVAPP, 0)) return 0;
    size_t n;
    br_ssl_engine_recvapp_buf(&s_->client.eng, &n);
    return n;
}

int TlsLeger::peek() {
    if (available() <= 0) return -1;
    size_t n;
    return *br_ssl_engine_recvapp_buf(&s_->client.eng, &n);
}

int TlsLeger::read() {
    int c = peek();
    if (c >= 0) br_ssl_engine_recvapp_ack(&s_->client.eng, 1);
    return c;
}

bool TlsLeger::connected() {
    if (!s_) return false;
    if (available() > 0) return true;
    if (br_ssl_engine_current_state(&s_->client.eng) != BR_SSL_CLOSED && tcp_.connected()) return true;
    if (br_ssl_engine_last_error(&s_->client.eng) != BR_ERR_OK) noterErreur();
    stop();
    return false;
}

void TlsLeger::stop() {
    tcp_.stop();
    s_.reset();
}

}  // namespace socle
