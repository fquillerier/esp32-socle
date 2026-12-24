#!/usr/bin/env python3
"""Écrit src/socle/racines.h : les autorités de certification reconnues par la liaison MQTT passant par un tunnel
(nom et clé publique de chaque autorité, au format de BearSSL ; tout reste en mémoire flash).

Toute la liste de Mozilla, et pas seulement les autorités de Cloudflare : il en change sans prévenir, et ses chaînes
remontent parfois à une racine plus ancienne qui a signé la nouvelle (« --ajouter », dans une liste antérieure).

  pip install cryptography certifi ; pip download certifi==2024.8.30 --no-deps   (à décompresser dans ancien/)
  outils/racines.py $(python3 -m certifi) --anciennes ancien/certifi/cacert.pem --ajouter "GlobalSign Root CA" \
      --ajouter "SecureTrust CA" --ajouter "AAA Certificate Services" --sortie src/socle/racines.h
"""
import argparse

from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID

def lire(chemin):
    return x509.load_pem_x509_certificates(open(chemin, "rb").read())

def nom_commun(c):
    n = c.subject.get_attributes_for_oid(NameOID.COMMON_NAME)
    return n[0].value if n else ""

COURBES = {"secp256r1": "BR_EC_secp256r1", "secp384r1": "BR_EC_secp384r1", "secp521r1": "BR_EC_secp521r1"}

def octets(n):
    return n.to_bytes((n.bit_length() + 7) // 8, "big")

def tableau(certificats):
    """Les octets de toutes les autorités à la suite, et une ligne par autorité qui dit où sont son nom et sa clé."""
    donnees, lignes = b"", []
    for nom, cle in sorted({c.subject.public_bytes(): c.public_key() for c in certificats}.items(), key=lambda e: e[0]):
        def ou(b):
            nonlocal donnees
            donnees += b
            return "D(%d), %d" % (len(donnees) - len(b), len(b))
        ligne = "{{%s}, BR_X509_TA_CA, " % ou(nom)
        if isinstance(cle, rsa.RSAPublicKey):
            k = cle.public_numbers()
            ligne += "{BR_KEYTYPE_RSA, {.rsa = {%s, %s}}}}," % (ou(octets(k.n)), ou(octets(k.e)))
        else:
            point = cle.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
            ligne += "{BR_KEYTYPE_EC, {.ec = {%s, %s}}}}," % (COURBES[cle.curve.name], ou(point))
        lignes.append(ligne)
    return donnees, lignes

if __name__ == "__main__":
    a = argparse.ArgumentParser()
    a.add_argument("liste")
    a.add_argument("--anciennes")
    a.add_argument("--ajouter", action="append", default=[])
    a.add_argument("--sortie", required=True)
    o = a.parse_args()
    certificats = lire(o.liste)
    if o.ajouter:
        anciens = {nom_commun(c): c for c in lire(o.anciennes)}
        certificats += [anciens[n] for n in o.ajouter]
    donnees, lignes = tableau(certificats)
    with open(o.sortie, "w", encoding="utf-8") as f:
        f.write("#pragma once\n// Écrit par outils/racines.py : ne pas modifier à la main. %d autorités.\n" % len(lignes))
        f.write("// clang-format off\n#include \"../bearssl/bearssl.h\"\n\nnamespace socle {\n\n")
        f.write("static const uint8_t RACINES_OCTETS[] = {\n")
        for i in range(0, len(donnees), 32):
            f.write(",".join(str(b) for b in donnees[i:i + 32]) + ",\n")
        f.write("};\n\n#define D(i) (unsigned char*)(RACINES_OCTETS + i)\n")
        f.write("static const br_x509_trust_anchor RACINES[] = {\n" + "\n".join(lignes) + "\n};\n#undef D\n")
        f.write("static const size_t NRACINES = %d;\n\n}  // namespace socle\n" % len(lignes))
    print("%d autorités, %d octets" % (len(lignes), len(donnees)))
