#!/usr/bin/env python3
"""Write the PC port's Windows icon from its picture.

The icon's picture is port/icon/icon.png, a square at least as large as the
largest size below. Windows picks whichever size suits where it shows the
icon, from a window's title bar to Explorer's largest thumbnails, so the
icon file holds the picture scaled to each. Run it again whenever the
picture changes.

usage: make_icon.py <picture.png> <output.ico>
"""
import sys

from PIL import Image

# The sizes Windows shows an icon at, in pixels each way.
SIZES = [16, 24, 32, 48, 64, 128, 256]


def main():
    picture_path, icon_path = sys.argv[1:]
    picture = Image.open(picture_path)
    if picture.width != picture.height or picture.width < max(SIZES):
        sys.exit(f"{picture_path}: must be square, and at least {max(SIZES)} pixels each way")
    picture.save(icon_path, sizes=[(size, size) for size in SIZES])


if __name__ == "__main__":
    main()
