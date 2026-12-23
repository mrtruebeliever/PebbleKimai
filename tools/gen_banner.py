#!/usr/bin/env python3
"""Generates the appstore banner: the name, one line about the app, and two real
screens on a drawn Pebble Time 2 and Pebble Round 2.

Input:  store/screenshots/ (emery) and store/screenshots/gabbro/
Output: store/banner-720x320.png

The watch bodies are drawn, not photographed. Everything is drawn at 3x and
scaled down for smooth edges; the Time 2's screen ends up pixel for pixel.

Run from anywhere (needs Pillow and the Ubuntu font):  python3 tools/gen_banner.py
"""
import math
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHOTS = os.path.join(ROOT, "store", "screenshots")
OUT = os.path.join(ROOT, "store", "banner-720x320.png")
FONTS = "/usr/share/fonts/truetype/ubuntu/"

K = 3                      # supersampling factor
W, H = 720 * K, 320 * K

NAME = "PebbleKimai"
TAGLINE = ("Track your time in Kimai,", "one press away.")
TIME2, ROUND2 = "01-hero-running.png", "04-recent.png"
TEXT, SOFT, ACCENT = (255, 255, 255), (232, 246, 220), (255, 255, 255)


def background():
    """The icon's green, with its stopwatch dial large in the corner."""
    img = gradient((88, 176, 8), (48, 112, 0))
    d = ImageDraw.Draw(img)
    cx, cy, r, line = 84 * K, 176 * K, 218 * K, (92, 174, 20)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=line, width=9 * K)
    for i in range(60):
        a = math.radians(i * 6)
        r0 = r - (34 if i % 5 == 0 else 22) * K
        d.line([(cx + r0 * math.sin(a), cy - r0 * math.cos(a)),
                (cx + (r - 14 * K) * math.sin(a), cy - (r - 14 * K) * math.cos(a))],
               fill=line, width=(5 if i % 5 == 0 else 2) * K)
    return img


def font(name, size):
    f = ImageFont.truetype(os.path.join(FONTS, name), size * K)
    try:
        # Newer Ubuntu releases link every weight to one variable font, which
        # opens in its default weight.
        axes = [a["name"] for a in f.get_variation_axes()]
        bold = name.endswith("-B.ttf")
        f.set_variation_by_axes([(700 if bold else 400) if b"eight" in n else 100 for n in axes])
    except OSError:
        pass   # a plain font file: already the right weight
    return f


def gradient(top, bottom):
    img = Image.new("RGB", (1, H))
    for y in range(H):
        t = y / (H - 1)
        img.putpixel((0, y), tuple(int(top[i] * (1 - t) + bottom[i] * t) for i in range(3)))
    return img.resize((W, H))


def shadow(img, draw_shape):
    """A soft drop shadow; draw_shape(draw, offset) draws the body's outline."""
    sh = Image.new("L", img.size, 0)
    draw_shape(ImageDraw.Draw(sh), 8 * K)
    img.paste((0, 0, 0), (0, 0), sh.filter(ImageFilter.GaussianBlur(11 * K)))


def screen(path, scale):
    s = Image.open(os.path.join(SHOTS, path)).convert("RGB")
    # NEAREST keeps the pixels crisp, the way the watch shows them.
    return s.resize((round(s.width * scale * K), round(s.height * scale * K)), Image.NEAREST)


def round2(img, cx, cy, scr):
    cx, cy = cx * K, cy * K
    r = scr.width // 2
    body = r + 9 * K
    d = ImageDraw.Draw(img)
    for a in (-24, 0, 24):
        by = cy + int(body * math.sin(math.radians(a)))
        bx = cx + int(body * math.cos(math.radians(a)))
        d.rounded_rectangle((bx - 8 * K, by - 12 * K, bx + 5 * K, by + 12 * K), 3 * K, fill=(140, 126, 108))
    shadow(img, lambda s, o: s.ellipse((cx - body, cy - body + o, cx + body, cy + body + o), fill=140))
    d.ellipse((cx - body, cy - body, cx + body, cy + body), fill=(190, 174, 152))
    d.ellipse((cx - body + 4 * K, cy - body + 4 * K, cx + body - 4 * K, cy + body - 4 * K), fill=(10, 10, 12))
    mask = Image.new("L", scr.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, scr.width - 1, scr.height - 1), fill=255)
    img.paste(scr, (cx - r, cy - r), mask)


def time2(img, cx, cy, scr):
    cx, cy, p = cx * K, cy * K, 13 * K
    x0, y0 = cx - scr.width // 2 - p, cy - scr.height // 2 - p
    x1, y1 = x0 + scr.width + 2 * p, y0 + scr.height + 2 * p
    d = ImageDraw.Draw(img)
    for x, ys in ((x0 - 4 * K, (-28,)), (x1 - 3 * K, (-56, 0, 56))):
        for by in ys:
            d.rounded_rectangle((x, cy + (by - 18) * K, x + 7 * K, cy + (by + 18) * K), 3 * K, fill=(122, 126, 132))
    shadow(img, lambda s, o: s.rounded_rectangle((x0, y0 + o, x1, y1 + o), 24 * K, fill=165))
    d.rounded_rectangle((x0, y0, x1, y1), 24 * K, fill=(172, 176, 182))
    d.rounded_rectangle((x0 + 3 * K, y0 + 3 * K, x1 - 3 * K, y1 - 3 * K), 21 * K, fill=(12, 12, 14))
    img.paste(scr, (cx - scr.width // 2, cy - scr.height // 2))


def main():
    img = background()
    round2(img, 611, 162, screen("gabbro/" + ROUND2, 0.7))
    time2(img, 399, 160, screen(TIME2, 1))
    d = ImageDraw.Draw(img)
    size = 46
    while d.textlength(NAME, font=font("Ubuntu-B.ttf", size)) > 244 * K:
        size -= 1
    base = 158 * K
    d.text((26 * K, base), NAME, font=font("Ubuntu-B.ttf", size), fill=TEXT, anchor="ls")
    d.rounded_rectangle((28 * K, 172 * K, 84 * K, 177 * K), 2 * K, fill=ACCENT)
    for i, line in enumerate(TAGLINE):
        d.text((27 * K, (208 + 25 * i) * K), line, font=font("Ubuntu-R.ttf", 19), fill=SOFT, anchor="ls")
    img.resize((720, 320), Image.LANCZOS).save(OUT, optimize=True)
    print("wrote", OUT)


if __name__ == "__main__":
    main()
