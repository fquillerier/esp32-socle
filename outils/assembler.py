#!/usr/bin/env python3
"""Assemble l'application web d'un appareil : le socle (web/socle.html, socle.css, socle.js) + les parties de
l'appareil, puis la compresse (gzip) dans un en-tête C pour le firmware.

L'appareil fournit un fichier HTML découpé par des commentaires :
  <!--STYLE--> css <!--/STYLE-->        <!--VUES--> sections <!--/VUES-->
  <!--MENU--> groupes du menu Plus <!--/MENU-->   <!--MODULE--> cartes de la page État du module <!--/MODULE-->
  <!--MENU-APPLI--> entrées ajoutées au groupe « Application » du menu Plus (facultatif) <!--/MENU-APPLI-->
  <!--SCRIPT--> javascript <!--/SCRIPT-->
Ses vues doivent comprendre v-home et v-hist.

  assembler.py --socle chemin/esp32-socle/web --appareil web/appareil.html --titre "Radiateurs" \
               --entete src/webui.h [--html build/index.html]
"""
import argparse, gzip, io, os, re, sys

def partie(src, nom):
    m = re.search(r"<!--%s-->(.*?)<!--/%s-->" % (nom, nom), src, re.S)
    return m.group(1).strip("\n") if m else ""

def assembler(socle, appareil, titre):
    lire = lambda p: open(p, encoding="utf-8").read()
    page = lire(os.path.join(socle, "socle.html"))
    app = lire(appareil)
    remplacements = {
        "/*SOCLE:STYLE*/": lire(os.path.join(socle, "socle.css")),
        "/*APPAREIL:STYLE*/": partie(app, "STYLE"),
        "<!--APPAREIL:VUES-->": partie(app, "VUES"),
        "<!--APPAREIL:MENU-->": partie(app, "MENU"),
        "<!--APPAREIL:MENU-APPLI-->": partie(app, "MENU-APPLI"),  # facultatif : entrées du groupe Application
        "<!--APPAREIL:MODULE-->": partie(app, "MODULE"),  # cartes ajoutées à État du module (ex. l'espion)
        "/*SOCLE:SCRIPT*/": lire(os.path.join(socle, "socle.js")),
        "/*APPAREIL:SCRIPT*/": partie(app, "SCRIPT"),
        "{{TITRE}}": titre,
    }
    for k, v in remplacements.items():
        if k not in page:
            sys.exit("repère absent du socle : " + k)
        page = page.replace(k, v)
    for v in ("v-home", "v-hist"):
        if 'id="%s"' % v not in page:
            sys.exit("vue obligatoire absente de l'appareil : " + v)
    return page

def entete(html, nom):
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode="wb", compresslevel=9, mtime=0) as g:  # mtime=0 : fichier reproductible
        g.write(html.encode("utf-8"))
    data = buf.getvalue()
    lignes = [", ".join("0x%02x" % b for b in data[i:i + 20]) for i in range(0, len(data), 20)]
    return ("// GÉNÉRÉ par esp32-socle/outils/assembler.py : ne pas modifier.\n"
            "// Application : %d octets, compressée : %d octets.\n#pragma once\n#include <stdint.h>\n\n"
            "static const uint8_t %s[] = {\n    %s};\n" % (len(html.encode("utf-8")), len(data), nom, ",\n    ".join(lignes)))

if __name__ == "__main__":
    a = argparse.ArgumentParser()
    a.add_argument("--socle", required=True)
    a.add_argument("--appareil", required=True)
    a.add_argument("--titre", required=True)
    a.add_argument("--entete")
    a.add_argument("--nom", default="WEBUI_GZ")
    a.add_argument("--html")
    o = a.parse_args()
    html = assembler(o.socle, o.appareil, o.titre)
    if o.html:
        os.makedirs(os.path.dirname(o.html) or ".", exist_ok=True)
        open(o.html, "w", encoding="utf-8").write(html)
    if o.entete:
        os.makedirs(os.path.dirname(o.entete) or ".", exist_ok=True)
        open(o.entete, "w", encoding="utf-8").write(entete(html, o.nom))
    print("application assemblée : %d octets" % len(html.encode("utf-8")))
