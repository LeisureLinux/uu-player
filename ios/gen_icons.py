#!/usr/bin/env python3
"""Generate iOS AppIcon.appiconset from ../assets/logo.png."""
import json
import os
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "..", "assets", "logo.png")
ICONSET = os.path.join(ROOT, "Assets.xcassets", "AppIcon.appiconset")

# Required iPhone/iPad sizes for iOS 15+
SIZES = [
    ("Icon-20@2x.png", 40),
    ("Icon-20@3x.png", 60),
    ("Icon-29@2x.png", 58),
    ("Icon-29@3x.png", 87),
    ("Icon-40@2x.png", 80),
    ("Icon-40@3x.png", 120),
    ("Icon-60@2x.png", 120),
    ("Icon-60@3x.png", 180),
    ("Icon-76@2x.png", 152),
    ("Icon-83.5@2x.png", 167),
    ("Icon-1024.png", 1024),
]


def main():
    if not os.path.exists(SRC):
        print("missing:", SRC, file=sys.stderr)
        sys.exit(1)
    os.makedirs(ICONSET, exist_ok=True)
    images = []
    try:
        from PIL import Image
        src = Image.open(SRC).convert("RGBA")
        for fn, size in SIZES:
            # Resize with LANCZOS, keep square (logo.png is 128x128)
            im = src.resize((size, size), Image.LANCZOS)
            im.save(os.path.join(ICONSET, fn))
            images.append({"filename": fn, "idiom": "iphone" if size <= 180 else "ipad",
                           "size": f"{size // (2 if '@2x' in fn else 3 if '@3x' in fn else 1)}x{size // (2 if '@2x' in fn else 3 if '@3x' in fn else 1)}",
                           "scale": "2x" if "@2x" in fn else ("3x" if "@3x" in fn else "1x")})
        # 1024x1024 marketing icon
        images[-1] = {"filename": "Icon-1024.png", "idiom": "ios-marketing",
                      "size": "1024x1024", "scale": "1x"}
    except ImportError:
        raise SystemExit("Pillow required")

    with open(os.path.join(ICONSET, "Contents.json"), "w") as f:
        json.dump({"images": images, "info": {"version": 1, "author": "xcode"}}, f, indent=2)
    print("iOS AppIcon.appiconset generated from assets/logo.png")


if __name__ == "__main__":
    main()
