#!/usr/bin/env python3
"""Make the XMB icon (ICON0.PNG, 320x176) and background (PIC1.PNG, 1920x1080)
from images in the player's own copy of the game. The results go to
~/ps3out/xmb (or the folder given) and are packaged by package.sh; they are
game-derived and must never be committed.

usage: make_xmb_art.py <background image> [<logo image>] [out dir]
"""
import os, sys
from PIL import Image, ImageFilter, ImageEnhance

def cover(im, w, h):
    s = max(w / im.width, h / im.height)
    im = im.resize((max(w, round(im.width * s)), max(h, round(im.height * s))), Image.LANCZOS)
    x, y = (im.width - w) // 2, (im.height - h) // 2
    return im.crop((x, y, x + w, y + h))

def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    bg = Image.open(sys.argv[1]).convert("RGB")
    logo = Image.open(sys.argv[2]).convert("RGBA") if len(sys.argv) > 2 and sys.argv[2] else None
    out = sys.argv[3] if len(sys.argv) > 3 else os.path.expanduser("~/ps3out/xmb")
    os.makedirs(out, exist_ok=True)

    pic1 = cover(bg, 1920, 1080)
    pic1 = ImageEnhance.Brightness(pic1).enhance(1.0)
    pic1.save(os.path.join(out, "PIC1.PNG"))

    icon = cover(bg, 320, 176).convert("RGBA")
    if logo:
        lw = 300
        lh = round(logo.height * lw / logo.width)
        if lh > 160:
            lh = 160; lw = round(logo.width * lh / logo.height)
        l = logo.resize((lw, lh), Image.LANCZOS)
        shadow = Image.new("RGBA", l.size, (0, 0, 0, 0))
        shadow.putalpha(l.getchannel("A").filter(ImageFilter.GaussianBlur(4)))
        pos = ((320 - lw) // 2, (176 - lh) // 2)
        icon.alpha_composite(shadow, pos)
        icon.alpha_composite(l, pos)
    icon.convert("RGB").save(os.path.join(out, "ICON0.PNG"))
    print("wrote", out)

if __name__ == "__main__":
    main()
