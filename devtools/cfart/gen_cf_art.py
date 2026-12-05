#!/usr/bin/env python3
"""SkyLyrics CurseForge art: wordmark, square project logo, banner and icon.

Same scheme as every joszza mod (Waterfalls is the reference): the pixel wordmark straight on a game screenshot.
Screenshot from the player: shots/rainy_lyrics.jpg (floating word-by-word lyrics over a rainy forest pond). The
lyrics fill 23-47 % of the height, so the mark sits low, over the dark pond, with a light wash from the bottom.

usage (from the mod folder): py -I devtools/cfart/gen_cf_art.py [out_dir]
"""
import os
import sys

from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from font import GLYPHS                                        # noqa: E402

OUT = sys.argv[1] if len(sys.argv) > 1 else HERE
SQUARE_SHOT = os.path.join(HERE, 'shots', 'rainy_lyrics.jpg')
BANNER_SHOT = SQUARE_SHOT
NAME = 'skylyrics'
TAGLINE = 'THE LYRICS OF YOUR MUSIC IN THE SKY'

TOP = (255, 242, 250)        # almost white at the top of a letter
BOT = (214, 92, 166)         # the rose of the lyrics at the bottom
EDGE = (255, 255, 255)       # the lit top-left edge
DEEP = (44, 12, 32)          # the extrusion
INK = (12, 4, 10)
SUB = (252, 236, 246)        # the subtitle's flat face


def word(text, px, depth=None):
    """Draws one line of pixel letters; returns an RGBA image."""
    depth = max(3, int(px * 1.7)) if depth is None else depth
    cols = [GLYPHS[ch] for ch in text]
    w = (6 * len(text) - 1) * px + depth + px
    h = 7 * px + depth + px
    img = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    def cell(cx, cy, dx, dy, color):
        x = cx * px + dx
        y = cy * px + dy
        d.rectangle([x, y, x + px - 1, y + px - 1], fill=color)

    for layer in range(depth, 0, -1):                      # extrusion first (down-right), then the face
        for i, g in enumerate(cols):
            for ry, row in enumerate(g):
                for rx, c in enumerate(row):
                    if c == '1':
                        cell(i * 6 + rx, ry, layer, layer, DEEP)
    for i, g in enumerate(cols):
        for ry, row in enumerate(g):
            for rx, c in enumerate(row):
                if c == '1':
                    t = ry / 6
                    cell(i * 6 + rx, ry, 0, 0, tuple(int(TOP[k] + (BOT[k] - TOP[k]) * t) for k in range(3)))
    for i, g in enumerate(cols):                           # the lit edge on top / left of every block
        for ry, row in enumerate(g):
            for rx, c in enumerate(row):
                if c != '1':
                    continue
                x0, y0 = (i * 6 + rx) * px, ry * px
                if not (ry > 0 and g[ry - 1][rx] == '1'):
                    d.rectangle([x0, y0, x0 + px - 1, y0 + max(1, px // 5)], fill=EDGE)
                if not (rx > 0 and g[ry][rx - 1] == '1'):
                    d.rectangle([x0, y0, x0 + max(1, px // 5), y0 + px - 1], fill=EDGE)
    mask = img.split()[3].point(lambda a: 255 if a > 0 else 0)   # thin near-black outline around everything
    ring = Image.new('RGBA', img.size, INK + (255,))
    ring.putalpha(mask.filter(ImageFilter.MaxFilter(3)).point(lambda v: 255 if v else 0))
    out = Image.alpha_composite(ring, img)
    return out.crop(out.getbbox())


def stack(words, px, gap):
    imgs = [word(t, px) for t in words]
    w = max(i.width for i in imgs)
    out = Image.new('RGBA', (w, sum(i.height for i in imgs) + gap * (len(imgs) - 1)), (0, 0, 0, 0))
    y = 0
    for i in imgs:
        out.alpha_composite(i, ((w - i.width) // 2, y))
        y += i.height + gap
    return out


def subtitle(text, px):
    """Flat pixel letters with a dark outline, no extrusion."""
    img = word(text, px, depth=0)
    out = Image.new('RGBA', img.size, (0, 0, 0, 0))
    src, dst = img.load(), out.load()
    for y in range(img.height):
        for x in range(img.width):
            r, g, b, a = src[x, y]
            if a:
                dst[x, y] = INK + (255,) if (r + g + b) < 150 else SUB + (255,)
    return out


def scaled(img, width):
    k = width / img.width
    return img.resize((max(1, int(img.width * k)), max(1, int(img.height * k))), Image.NEAREST)


def logo_with_subtitle(px=12):
    mark = word('SKYLYRICS', px)
    sub = scaled(subtitle(TAGLINE, max(2, px // 3)), mark.width * 0.92)
    gap = int(px * 1.6)
    out = Image.new('RGBA', (max(mark.width, sub.width), mark.height + gap + sub.height), (0, 0, 0, 0))
    out.alpha_composite(mark, ((out.width - mark.width) // 2, 0))
    out.alpha_composite(sub, ((out.width - sub.width) // 2, mark.height + gap))
    return out


def background(path, size, focus, zoom=1.0, bright=1.08):
    shot = Image.open(path).convert('RGB')
    tw, th = size
    r = max(tw / shot.width, th / shot.height) * zoom
    im = shot.resize((max(tw, int(shot.width * r + 1)), max(th, int(shot.height * r + 1))), Image.LANCZOS)
    cx, cy = int(im.width * focus[0]), int(im.height * focus[1])
    left = min(max(0, cx - tw // 2), im.width - tw)
    top = min(max(0, cy - th // 2), im.height - th)
    out = im.crop((left, top, left + tw, top + th))
    return ImageEnhance.Brightness(out).enhance(bright).convert('RGBA')


def scrim(img, strength, reach):
    """Light dark wash from the bottom edge (the mark sits low, below the lyrics)."""
    w, h = img.size
    s = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(s)
    for y in range(h):
        sd.line([(0, y), (w, y)], fill=(8, 6, 12, int(strength * max(0.0, 1.0 - (h - 1 - y) / (h * reach)))))
    img.alpha_composite(s)


def square(n):
    # the whole shot; the two lines sit on the pond, below the floating lyrics
    img = background(SQUARE_SHOT, (n, n), focus=(0.5, 0.5), zoom=1.0)
    scrim(img, 105, 0.5)
    mark = scaled(stack(['SKY', 'LYRICS'], 10, gap=6), n * 0.70)
    img.alpha_composite(mark, ((n - mark.width) // 2, n - mark.height - int(n * 0.05)))
    return img


def banner(w=1280, h=640):
    # the band with the lyrics in its top half; mark + tagline below them, over the pond
    img = background(BANNER_SHOT, (w, h), focus=(0.5, 0.43), zoom=1.0)
    scrim(img, 115, 0.55)
    mark = scaled(word('SKYLYRICS', 10), w * 0.62)
    sub = scaled(subtitle(TAGLINE, 4), w * 0.56)
    top = h - int(h * 0.05) - sub.height - int(h * 0.025) - mark.height
    img.alpha_composite(mark, ((w - mark.width) // 2, top))
    img.alpha_composite(sub, ((w - sub.width) // 2, top + mark.height + int(h * 0.025)))
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    word('SKYLYRICS', 12).save(os.path.join(OUT, f'{NAME}_logo.png'))
    logo_with_subtitle().save(os.path.join(OUT, f'{NAME}_logo_subtitle.png'))
    for n in (400, 800):
        square(n).convert('RGB').save(os.path.join(OUT, f'{NAME}_square_{n}.png'))
    # the mod icon is the 800 px logo scaled down (smoother letters than a 256 px render)
    square(800).convert('RGB').resize((256, 256), Image.LANCZOS).save(os.path.join(OUT, f'{NAME}_icon_256.png'))
    banner().convert('RGB').save(os.path.join(OUT, f'{NAME}_banner.png'))
    print('art written to', OUT)


if __name__ == '__main__':
    main()
