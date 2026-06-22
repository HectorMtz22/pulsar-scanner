#!/usr/bin/env python3
# =============================================================================
#  embed_web.py  —  Empaqueta el dashboard en WebContent.h (gzip)
# -----------------------------------------------------------------------------
#  Comprime el HTML del dashboard y lo escribe como un arreglo de bytes en
#  WebContent.h, que WebInterface sirve con Content-Encoding: gzip. Así el
#  dashboard viaja dentro del firmware (no hace falta subir sistema de archivos).
#
#  Uso:
#       python embed_web.py                 # autodetecta el HTML fuente
#       python embed_web.py ruta/al.html    # fuente explícita
#
#  Sin dependencias externas (solo la stdlib).
# =============================================================================
import sys, gzip, os, io

ROOT = os.path.dirname(os.path.abspath(__file__))


def find_source(argv):
    if len(argv) > 1:
        return argv[1]
    for cand in ("data/index.html", "index.html"):
        p = os.path.join(ROOT, cand)
        if os.path.exists(p):
            return p
    sys.exit("embed_web: no encuentro data/index.html ni index.html")


def main():
    src = find_source(sys.argv)
    out = os.path.join(ROOT, "WebContent.h")

    with open(src, "rb") as f:
        raw = f.read()
    # mtime=0 → salida determinista (regenerar no produce diffs espurios).
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode="wb", compresslevel=9, mtime=0) as g:
        g.write(raw)
    gz = buf.getvalue()

    rel = os.path.relpath(src, ROOT)
    with open(out, "w") as f:
        f.write("// =============================================================================\n")
        f.write("//  WebContent.h  —  AUTOGENERADO por tools/embed_web.py · NO EDITAR A MANO\n")
        f.write(f"//  Fuente: {rel}   ({len(raw)} B  ->  {len(gz)} B gzip)\n")
        f.write("// =============================================================================\n")
        f.write("#pragma once\n#include <Arduino.h>\n\n")
        f.write("const uint8_t INDEX_HTML_GZ[] PROGMEM = {\n")
        for i in range(0, len(gz), 16):
            chunk = gz[i:i + 16]
            f.write("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",\n")
        f.write("};\n")
        f.write("const size_t INDEX_HTML_GZ_LEN = sizeof(INDEX_HTML_GZ);\n")

    ratio = (1 - len(gz) / len(raw)) * 100 if raw else 0
    print(f"embed_web: {rel} ({len(raw)} B) -> WebContent.h ({len(gz)} B gzip, -{ratio:.0f}%)")


if __name__ == "__main__":
    main()
