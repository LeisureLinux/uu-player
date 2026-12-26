#!/usr/bin/env python3
"""Generate assets.h from ../assets (C byte arrays) for the Win7 C launcher."""
import os
import sys

ASSETS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets")

FILES = [
    ("index.html", "index_html"),
    ("core.js", "core_js"),
    ("style.css", "style_css"),
    ("hls.min.js", "hls_min_js"),
    ("logo.png", "logo_png"),
    ("leisurelinux.m3u", "leisurelinux_m3u"),
    ("README-Win7.txt", "readme_win7_txt"),
]


def main():
    out = ["#ifndef ASSETS_H", "#define ASSETS_H"]
    for fn, sym in FILES:
        path = os.path.join(ASSETS_DIR, fn)
        if not os.path.exists(path):
            print("missing:", path, file=sys.stderr)
            sys.exit(1)
        data = open(path, "rb").read()
        out.append("static const unsigned char data_%s[] = {" % sym)
        for i in range(0, len(data), 16):
            out.append("  " + ",".join("0x%02x" % b for b in data[i:i + 16]) + ",")
        out.append("};")
        out.append("static const unsigned int len_%s = %d;" % (sym, len(data)))
    out.append("#endif")
    open("assets.h", "w").write("\n".join(out) + "\n")
    print("assets.h written: %d bytes" % os.path.getsize("assets.h"))


if __name__ == "__main__":
    main()
