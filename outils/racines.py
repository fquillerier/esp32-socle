#!/usr/bin/env python3
"""Écrit src/socle/racines.h : les autorités de certification reconnues par la liaison MQTT passant par un tunnel
(format du « certificate bundle » d'Espressif : nom et clé publique de chaque autorité, triés par nom).

Toute la liste de Mozilla, et pas seulement les autorités de Cloudflare : il en change sans prévenir, et ses chaînes
remontent parfois à une racine plus ancienne qui a signé la nouvelle (« --ajouter », dans une liste antérieure).

  pip install cryptography certifi ; pip download certifi==2024.8.30 --no-deps   (à décompresser dans ancien/)
  outils/racines.py $(python3 -m certifi) --anciennes ancien/certifi/cacert.pem --ajouter "GlobalSign Root CA" \
      --ajouter "SecureTrust CA" --ajouter "AAA Certificate Services" --sortie src/socle/racines.h
"""
import argparse, struct

from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.x509.oid import NameOID

def lire(chemin):
    return x509.load_pem_x509_certificates(open(chemin, "rb").read())

def nom_commun(c):
    n = c.subject.get_attributes_for_oid(NameOID.COMMON_NAME)
    return n[0].value if n else ""

def paquet(certificats):
    entrees = {}
    for c in certificats:
        cle = c.public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
        entrees[c.subject.public_bytes()] = cle
    sortie = struct.pack(">H", len(entrees))
    for nom in sorted(entrees):
        sortie += struct.pack(">HH", len(nom), len(entrees[nom])) + nom + entrees[nom]
    return len(entrees), sortie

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
    n, donnees = paquet(certificats)
    with open(o.sortie, "w", encoding="utf-8") as f:
        f.write("#pragma once\n// Écrit par outils/racines.py : ne pas modifier à la main. %d autorités.\n" % n)
        f.write("// clang-format off\n#include <stdint.h>\n\nnamespace socle {\n\nstatic const uint8_t RACINES[] = {\n")
        for i in range(0, len(donnees), 32):
            f.write(",".join(str(b) for b in donnees[i:i + 32]) + ",\n")
        f.write("};\n\n}  // namespace socle\n")
    print("%d autorités, %d octets" % (n, len(donnees)))
