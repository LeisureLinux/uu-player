#!/usr/bin/env python3
"""Generate Android launcher icons from ../assets/logo.png (no duplicated binary assets)."""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "..", "assets", "logo.png")
RES = os.path.join(ROOT, "app", "src", "main", "res")

# legacy launcher icon densities
DENSITIES = {
    "mdpi": 48,
    "hdpi": 72,
    "xhdpi": 96,
    "xxhdpi": 144,
    "xxxhdpi": 192,
}

# adaptive icon foreground (108dp canvas, inner 72dp safe zone)
ADAPTIVE_DENSITIES = {
    "mdpi": 108,
    "hdpi": 162,
    "xhdpi": 216,
    "xxhdpi": 324,
    "xxxhdpi": 432,
}


def convert(src, dst, size, pad_ratio=0.0):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if pad_ratio > 0:
        # Place logo centered in the 72dp safe zone of a 108dp canvas
        inner = int(size * (72 / 108))
        pad = (size - inner) // 2
        from PIL import Image
        im = Image.open(src).convert("RGBA")
        im.thumbnail((inner, inner), Image.LANCZOS)
        canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        canvas.paste(im, ((size - im.width) // 2, (size - im.height) // 2))
        canvas.save(dst)
    else:
        subprocess.run(
            ["convert", src, "-background", "none", "-resize", f"{size}x{size}", dst],
            check=True,
        )


def main():
    if not os.path.exists(SRC):
        print("missing:", SRC, file=sys.stderr)
        sys.exit(1)
    try:
        from PIL import Image  # noqa: F401
        use_pil = True
    except ImportError:
        use_pil = False
        if subprocess.run(["which", "convert"], stdout=subprocess.DEVNULL).returncode != 0:
            print("need Pillow or ImageMagick convert", file=sys.stderr)
            sys.exit(1)

    for density, size in DENSITIES.items():
        dst = os.path.join(RES, f"mipmap-{density}", "ic_launcher.png")
        convert(SRC, dst, size, 0.0)
    for density, size in ADAPTIVE_DENSITIES.items():
        dst = os.path.join(RES, f"mipmap-{density}", "ic_launcher_foreground.png")
        if use_pil:
            convert(SRC, dst, size, pad_ratio=108)
        else:
            inner = int(size * (72 / 108))
            subprocess.run(
                ["convert", SRC, "-background", "none", "-resize", f"{inner}x{inner}",
                 "-gravity", "center", "-extent", f"{size}x{size}", dst],
                check=True,
            )
    print("Android launcher icons generated from assets/logo.png")


if __name__ == "__main__":
    main()
