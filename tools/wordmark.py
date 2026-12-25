"""wordmark.py - our own thin single-stroke letters with squared-round shoulders (M E N T O Z), for "MEMEN / TOZ".
Drawn here from lines and arcs: no font file, nothing traced. MIT, (c) 2026 GreasyCratez."""
import math

from PIL import Image, ImageDraw

H, W, T, R, GAP = 100.0, 96.0, 12.5, 36.0, 19.0          # cap height, letter width, stroke, corner radius, space


def _arc(cx, cy, r, a0, a1, n=18):
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def _letters():
    h = T / 2
    x0, x1, y0, y1, m = h, W - h, h, H - h, H / 2
    r = R - h

    def arch():                  # an upright, a rounded shoulder, the top, the other shoulder and down
        return [(x0, H)] + _arc(x0 + r, y0 + r, r, 180, 270) + _arc(x1 - r, y0 + r, r, 270, 360) + [(x1, H)]

    cut = 5.0                    # the small break that the O and the E carry
    return {
        "M": [arch(), [(W / 2, y0), (W / 2, H)]],
        "N": [arch()],
        "E": [[(W, y0)] + _arc(x0 + r, y0 + r, r, 270, 180) + _arc(x0 + r, y1 - r, r, 180, 90) + [(W, y1)], [(x0 + T + 3, m), (W - 6, m)]],
        "T": [[(0, y0), (W, y0)], [(W / 2, y0 + T), (W / 2, H)]],
        "O": [[(W / 2 - cut, y0)] + _arc(x0 + r, y0 + r, r, 270, 180) + _arc(x0 + r, y1 - r, r, 180, 90) + [(W / 2 - cut, y1)],
              [(W / 2 + cut, y0)] + _arc(x1 - r, y0 + r, r, 270, 360) + _arc(x1 - r, y1 - r, r, 0, 90) + [(W / 2 + cut, y1)]],
        "Z": [[(0, y0), (x1 - 12, y0)] + _arc(x1 - 12, y0 + 12, 12, 270, 385, 8) + [(x0 + 4, y1 - 14)] + _arc(x0 + 12, y1 - 12, 12, 205, 90, 8) + [(W, y1)]],
    }


def mask(height, word, k=4):
    """The word as an "L" mask, `height` pixels tall."""
    s = height * k / H
    w = len(word) * W + (len(word) - 1) * GAP
    im = Image.new("L", (int(w * s) + 2, int(H * s) + 1), 0)
    d = ImageDraw.Draw(im)
    abc, x = _letters(), 0.0
    for c in word:
        for line in abc[c]:
            pts = [((x + a) * s, b * s) for a, b in line]
            d.line(pts, fill=255, width=int(T * s), joint="curve")
        x += W + GAP
    return im.resize((im.width // k, im.height // k), Image.LANCZOS)


if __name__ == "__main__":
    mask(120, "MEMENTOZ").save("../build/wordmark.png")
