#pragma once
// Clé publique commune à tous les appareils du socle (ECDSA P-256). La CI de chaque appareil signe ses versions avec
// la clé privée, gardée dans les secrets GitHub ; la mise à jour en ligne refuse tout fichier non signé par elle.
// Rien de secret ici : une clé publique ne permet que de vérifier.
namespace socle {

static const char CLE_PUBLIQUE[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE+zVdPxN1Kz6jHsPdz+TZ8cHghqqh\n"
    "ZNPgbT6E5PwRRZjFCmRq6b8QzYksYPF9F7gLCZBr6TCYt6aXs9rlBJkFdQ==\n"
    "-----END PUBLIC KEY-----\n";

}  // namespace socle
