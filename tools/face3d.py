"""Mementoz's pages as stomp3d scenes: the light cast box with its black field and the dark deck beside it (PEDAL), and one
panel of the same deck (MORE). make_skin.py --scene exports them, tools/stomp3d/bake.py bakes them into tools/chassis*/.
MIT, (c) 2026 GreasyCratez.
"""
import math
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "stomp3d"))
import stomp3d  # noqa: E402
import gc_mark  # noqa: E402
import skin  # noqa: E402
import wordmark  # noqa: E402

FONT = os.path.join(HERE, "fonts", "Montserrat-SemiBold.ttf")
NARROW = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
K = stomp3d.K

# ---- the box (flat page pixels) ----------------------------------------------------------------------------------
BOX = [30, 52, 622, 524]                     # almost square, a little wider than tall
CAST = (188, 189, 185)                       # light grey cast metal
BLACK = (21, 21, 23)
WHITE = (232, 232, 228)
INK = (22, 22, 24)                           # print on the cast metal
RED = (176, 34, 34)                          # softened

KNOB_X = [87, 189, 291, 393, 495, 597]
KNOB_Y, KNOB, LABEL_Y = 134, 78, 200
FACE = [("Blend", "BLEND"), ("Level", "LEVEL"), ("Feedback", "FEEDBACK"), ("Chorus / Vibrato", "CHRS/VIBR"), ("Depth", "DEPTH"), ("Delay", "DELAY")]
EDGE_AT, EDGE_Y, SLOPE = 327.0, 190.0, .62   # the long diagonal edge of the black field: a point on it and its fall
OVER = (196, 240)
STATUS = (372, 439)
FOOT = (341, 521)

# ---- the deck ----------------------------------------------------------------------------------------------------
DECK = [672, 22, 582, 584]
COL_X = [770, 963, 1156]
ROW_Y = [118, 226, 334, 442]
D_KNOB = 56
PICT = (694, 518, 538, 80)                   # the repeats picture
MORE = [322, 22, 636, 584]
MORE_X = [484, 796]
MORE_Y = [170, 266, 362, 456]
DECK_COL = (34, 33, 36)
DINK = (214, 212, 204)


def edge(x):
    return EDGE_Y + (x - EDGE_AT) * SLOPE


STYLES = {
    "black": dict(shape="spun", height=.32, cuts=0, flutes=0, skirt=(17, 17, 19), cap_color=(24, 24, 26), metal=.0, rough=.42),
}


def _slabs(page):
    if page == "more":
        return [dict(id="deck", rect=MORE, height=.42, color=DECK_COL, finish="satin", radius=18, bevel=.05)]
    return [dict(id="box", rect=BOX, height=.90, color=CAST, finish="powder", radius=20, bevel=.07, jacks=[[-1, 330], [-1, 462], [1, 462]]),
            dict(id="deck", rect=DECK, height=.42, color=DECK_COL, finish="satin", radius=18, bevel=.05)]


def _field(pr):
    """The black field: a rounded top left corner, then the long edge falling to the right."""
    x0, y0, x1, y1 = BOX[0] + 13, BOX[1] + 13, BOX[0] + BOX[2] - 13, BOX[1] + BOX[3] - 13
    top = max(y0 + 2, edge(x0 + 74))
    pts = [(x0, top + 26)]
    pts += [(x0 + 26 - 26 * math.cos(a), top + 26 - 26 * math.sin(a)) for a in (i * math.pi / 2 / 8 for i in range(9))]
    xt = x0 + 74                                                     # where the flat top meets the diagonal
    pts += [(xt - 18, top), (xt + 2, top + 5)]
    xe = x1
    pts += [(xe, edge(xe)), (x1, y1 - 14)]
    pts += [(x1 - 14 + 14 * math.cos(a), y1 - 14 + 14 * math.sin(a)) for a in (i * math.pi / 2 / 6 for i in range(7))]
    pts += [(x0 + 14 - 14 * math.sin(a), y1 - 14 + 14 * math.cos(a)) for a in (i * math.pi / 2 / 6 for i in range(7))]
    pr.d.polygon(pts, fill=BLACK + (255,))


def _on(x, y):                               # the ink that reads at x, y
    return WHITE if y > edge(x) else INK


def _pedal(sc):
    pr, d = sc.print, sc.print.d
    _field(pr)
    for x, (_p, label) in zip(KNOB_X, FACE):
        pr.text((x, LABEL_Y), label, NARROW, 19, _on(x, LABEL_Y), track=.3)
    # overload
    pr.text((OVER[0] + 24, OVER[1]), "OVERLOAD", NARROW, 18, WHITE, track=.6, anchor="lm")
    # the small red box
    d.rounded_rectangle([98, 264, 226, 304], radius=3, fill=RED + (255,), outline=WHITE + (255,), width=2)
    pr.text((162, 284), "WARM", FONT, 29, (246, 244, 238), track=.5, bold=.7)
    # the name: two lines of our own thin squared-round letters
    for word, x, y, h in (("MEMEN", 96, 312, 68), ("TOZ", 122, 402, 68)):
        m = wordmark.mask(h * K, word)
        art = Image.new("RGBA", m.size, WHITE + (255,))
        art.putalpha(m)
        pr.paste(art, x, y)
        pr.note("name " + word, (x, y, x + m.width / K, y + m.height / K), None, WHITE, wide=True)
    # the red slanted words along the edge, on the metal
    ang = math.degrees(math.atan(SLOPE))
    cx = 520
    pr.text((cx + 8, edge(cx) - 19), "Echo / Chorus / Vibrato", NARROW, 24, RED, track=.8, angle=-ang, check=False, bold=.3)
    # jacks' words, reading up the sides
    pr.text((58, 330), "OUT L", NARROW, 17.5, WHITE, track=1, angle=90)
    pr.text((58, 462), "OUT R", NARROW, 17.5, WHITE, track=1, angle=90)
    pr.text((626, 462), "INPUT", NARROW, 17.5, WHITE, track=1, angle=90)
    # our mark where the maker's line sits
    pr.mark(gc_mark, 527, 532, 130, WHITE)


def _block(d, x, y, w, h, colour=(86, 82, 80)):
    d.rounded_rectangle([x, y, x + w, y + h], radius=10, outline=colour + (255,), width=1.6)


def _head(sc, box, title):
    pr = sc.print
    x, y, w = box[0], box[1], box[2]
    pr.text((x + 24, y + 23), title, FONT, 19, DINK, track=3.5, anchor="lm", wide=True)
    pr.mark(gc_mark, x + w - 62, y + 23, 72, DINK)
    pr.d.line([(x + 22, y + 41), (x + w - 22, y + 41)], fill=RED + (255,), width=2.4)


def _controls(sc, widgets):
    pr = sc.print
    for w in widgets:
        if w.get("label") is None:
            continue
        if w["kind"] == "knob":                       # the name beside the knob: a standing knob can never cover it
            pr.text((w["wx"], w["cy"] - 17), w["label"], NARROW, 19, DINK, track=.6)
        else:
            pr.text((w["cx"], w["cy"] - 36), w["label"], NARROW, 19, DINK, track=.8)


def _deck(sc, widgets):
    pr, d = sc.print, sc.print.d
    _head(sc, DECK, "DECK")
    for x in COL_X:
        _block(d, x - 89, 72, 178, 436)
    _controls(sc, widgets)
    px, py, pw, ph = PICT
    d.rounded_rectangle([px, py, px + pw, py + ph], radius=7, fill=(12, 11, 12, 255), outline=(92, 86, 80, 255), width=1.6)
    pr.text((px + 12, py + 15), "REPEATS", NARROW, 17.5, (176, 168, 156), track=1.6, anchor="lm")


def _more(sc, widgets):
    d = sc.print.d
    _head(sc, MORE, "MORE")
    for x in MORE_X:
        _block(d, x - 120, 72, 240, 436)
    _controls(sc, widgets)
    pr = sc.print
    for x, t in zip(MORE_X, ("MACHINE", "WEAR")):      # the titles head their columns; the Q-Link frames start below
        pr.text((x, 93), t, FONT, 19, (176, 168, 156), track=3)


def build(page, widgets):
    sc = stomp3d.Scene(slabs=_slabs(page), styles=STYLES, camera=dict(zoom=.992, sy=-.010))
    if page == "more":
        _more(sc, widgets)
    else:
        _pedal(sc)
        _deck(sc, widgets)
    skin.scene(sc, widgets, NARROW, window=(10, 9, 10), rim=(98, 92, 86), key=(52, 49, 52))
    return sc
