#pragma once
// Connexion chiffrée économe, pour une liaison ouverte en permanence avec un serveur d'internet : environ 15 Ko, contre
// 40 à 45 Ko pour WiFiClientSecure, dont les deux tampons de 16 Ko ne se règlent pas. Chiffrement : BearSSL
// (src/bearssl), TLS 1.2. Le certificat est toujours vérifié (nom, autorité de racines.h, dates) : il faut l'heure.
//
// Limite : un enregistrement chiffré reçu doit tenir dans RECEPTION. Les messages MQTT y tiennent très largement.

#include <Arduino.h>
#include <WiFi.h>

#include <memory>

namespace socle {

class TlsLeger {
  public:
    // Mémoire à avoir d'un seul tenant pour ouvrir une connexion.
    static size_t taille();

    TlsLeger();
    ~TlsLeger();
    bool connect(const char* hote, uint16_t port, uint32_t maintenant);  // `maintenant` : epoch, 0 si inconnu
    size_t write(const uint8_t* p, size_t n);
    int available();
    int read();
    int peek();
    bool connected();
    void stop();
    // Raison du dernier échec de connect(), ou de la coupure par le chiffrement ; vide s'il n'y en a pas.
    const String& erreur() const { return erreur_; }

  private:
    struct Session;
    bool avancer(unsigned voulu, uint32_t delaiMs);
    void noterErreur();

    WiFiClient tcp_;
    std::unique_ptr<Session> s_;
    String erreur_;
};

}  // namespace socle
