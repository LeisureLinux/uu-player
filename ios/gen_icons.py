#!/usr/bin/env python3
"""Generate iOS AppIcon.appiconset from ../assets/logo.png using macOS sips (no deps)."""
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "..", "assets", "logo.png")
ICONSET = os.path.join(ROOT, "Assets.xcassets", "AppIcon.appiconset")

# (filename, point size, scale, idiom)
SIZES = [
    ("Icon-20@2x.png", 20, 2, "iphone"),
    ("Icon-20@3x.png", 20, 3, "iphone"),
    ("Icon-29@2x.png", 29, 2, "iphone"),
    ("Icon-29@3x.png", 29, 3, "iphone"),
    ("Icon-40@2x.png", 40, 2, "iphone"),
    ("Icon-40@3x.png", 40, 3, "iphone"),
    ("Icon-60@2x.png", 60, 2, "iphone"),
    ("Icon-60@3x.png", 60, 3, "iphone"),
    ("Icon-76@2x.png", 76, 2, "ipad"),
    ("Icon-83.5@2x.png", 83.5, 2, "ipad"),
    ("Icon-1024.png", 1024, 1, "ios-marketing"),
]


def main():
    if not os.path.exists(SRC):
        print("missing:", SRC, file=sys.stderr)
        sys.exit(1)
    os.makedirs(ICONSET, exist_ok=True)
    images = []
    for fn, pt, scale, idiom in SIZES:
        px = int(pt * scale)
        dst = os.path.join(ICONSET, fn)
        subprocess.run(
            ["sips", "-z", str(px), str(px), SRC, "--out", dst],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        images.append({
            "filename": fn,
            "idiom": idiom,
            "size": f"{pt:g}x{pt:g}",
            "scale": f"{scale}x",
        })
    with open(os.path.join(ICONSET, "Contents.json"), "w") as f:
        json.dump({"images": images, "info": {"version": 1, "author": "xcode"}}, f, indent=2)
    print("iOS AppIcon.appiconset generated from assets/logo.png")


if __name__ == "__main__":
    main()
