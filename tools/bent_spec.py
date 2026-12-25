"""bent_spec.py - Mementoz's BENT page: what goes on the sepia board (drawn by tools/bent_board.py, the family's shared
board; this file only says what is on this plugin's board).

The board is the echo's inside: two long bucket chips fed by one clock, the compander round them, the preamp and the
trimmers. The bends:
  CLOCK FINGER  a finger on the clock's timing cap          -> the time wanders, hums and follows the playing
  LEAK          a lifted resistor on the buckets' supply    -> every repeat loses charge: thin, crumbling echoes
  STARVE        a pot in the supply line                    -> the headroom sags and gates
  BIAS          the bias trimmer turned off its mark        -> one side of the wave is squashed
  BLEED         the clock balance trimmer wound out         -> the clock whines through
  PUMP          the compander's timing cap swapped          -> the level breathes and lurches
  CHIPS         STOCK / TAP / LOOP                          -> a second head between the chips / only they feed back
  BEND          the toggle that switches all of it in (down = the stock machine)
Sepia solder mask, a finger with a knotted string tied round it in the copper, REV GC-127.

Q-Links in COLUMNS (the house direction): the shared bent_board.py draws two rows of four panels, so this file
registers a two-column layout at run time (as other plugins of the family do); bent_board.py stays byte-identical.
"""
import math

from PIL import Image, ImageDraw

import bent_board as bb

# ---- sepia mask and the reminder-finger mascot, registered at run time ----------------------------------------------
bb.MASKS["sepia"] = dict(sub=(38, 26, 16), pour=(82, 60, 40), hi=(96, 72, 49), hi2=(122, 94, 66), hatch=(116, 88, 60),
                         panel=(27, 19, 12), line=(234, 220, 190), dim=(204, 188, 156), edge=(40, 28, 17), bevel=(130, 102, 72))

_mascot = bb.mascot_mask


def _mascot_mask(kind, x, y, s=1.0):
    if kind != "finger":
        return _mascot(kind, x, y, s)
    m = Image.new("L", (bb.W * bb.K, bb.H * bb.K), 0)
    d = ImageDraw.Draw(m)
    at = lambda px, py: (bb.P(x + px * s), bb.P(y + py * s))  # noqa: E731
    ell = lambda cx, cy, r, fill=255: d.ellipse([at(cx - r, cy - r), at(cx + r, cy + r)], fill=fill)  # noqa: E731

    def stroke(pts, w, fill=255):
        for px, py in pts:
            ell(px, py, w / 2, fill)

    def line(a, b, w, fill=255):
        stroke([(a[0] + (b[0] - a[0]) * k / 60, a[1] + (b[1] - a[1]) * k / 60) for k in range(61)], w, fill)
    bez = lambda a, b, c, e, n=60: bb.bezier(a, b, c, e, n)  # noqa: E731
    # a fist with the first finger held up
    d.rounded_rectangle([at(44, 78), at(130, 128)], radius=bb.P(20 * s), fill=255)
    line((66, 22), (66, 96), 32)                                   # the finger
    for k in range(3):                                             # the folded fingers
        ell(92 + 17 * k, 80 + 3 * k, 12)
        line((86 + 17 * k, 82), (84 + 17 * k, 98), 3, 0)
    stroke(bez((50, 108), (64, 92), (96, 96), (112, 108), 80), 15)  # the thumb across
    stroke(bez((52, 118), (68, 104), (96, 108), (114, 119), 80), 3, 0)
    line((60, 24), (70, 21), 3, 0)                                 # the nail
    stroke(bez((58, 36), (58, 18), (74, 18), (74, 36), 60), 2.6, 0)
    # the string: two turns round the finger and a bow with its ends
    for yy in (52, 61):
        line((47, yy + 4), (85, yy - 3), 6.5, 0)
        line((45, yy + 4), (87, yy - 3), 3.2)
    for loop in (((85, 55), (108, 28), (132, 48), (90, 58)), ((85, 57), (118, 60), (122, 84), (88, 60))):
        stroke(bez(*loop, 90), 4.5)
    ell(86, 56, 5.5)
    stroke(bez((86, 56), (102, 66), (96, 76), (112, 78), 50), 3.6)
    return m, [], []


bb.mascot_mask = _mascot_mask

# ---- the two-column layout --------------------------------------------------------------------------------------
COL_X = (40, 962)                 # left / right column of panels
ROW_Y = (44, 186, 328, 470)       # the four panels of a column, top to bottom


def _slot_box(row, col):
    """row 0 = the left column (spec "top"), row 1 = the right column (spec "bottom"); col = place, top to bottom."""
    return COL_X[row], ROW_Y[col], bb.SLOT_W, bb.SLOT_H


def _qlink_rects():
    return ["%d %d %d %d" % (x - 6, ROW_Y[0] - 6, bb.SLOT_W + 12, ROW_Y[3] + bb.SLOT_H - ROW_Y[0] + 12) for x in COL_X]


_layout = bb.control_layout


def _control_layout(ctl, row, col):
    out = _layout(ctl, row, col)
    for wd in out:
        if wd["kind"] == "bseg":                                  # the shared board's 40 px segments: finger size
            wd.update(y=wd["y"] - 4, h=48)
    return out


bb.control_layout = _control_layout
bb.slot_box = _slot_box
bb.qlink_rects = _qlink_rects
bb.SLOT_X = list(COL_X)


def qlink_columns(spec):
    return [[c["param"] for c in spec["top"]], [c["param"] for c in spec["bottom"]]]


LPAD = bb.SLOT_W + 14
RPAD = -14


def lpad(k):
    return (COL_X[0] + LPAD, ROW_Y[k] + bb.SLOT_H + 14)


def rpad(k):
    return (COL_X[1] + RPAD, ROW_Y[k] - 14)


# ---- the parts ----------------------------------------------------------------------------------------------------
CHIP = [(486, 116), (486, 204)]     # the two bucket chips (top left corners)
CHIP_W, CHIP_H = 330, 44


def parts(d, lyr):
    _ = lyr
    for x, y in CHIP:                                            # long packages, pins on both sides
        for k in range(14):
            px = x + 14 + k * 22.5
            d.rectangle([bb.P(px), bb.P(y - 9), bb.P(px + 8), bb.P(y + CHIP_H + 9)], fill=(196, 198, 200))
        d.rounded_rectangle([bb.P(x), bb.P(y), bb.P(x + CHIP_W), bb.P(y + CHIP_H)], radius=bb.P(4), fill=(22, 21, 20), outline=(70, 66, 60), width=bb.PW(1.5))
        d.pieslice([bb.P(x - 8), bb.P(y + 14), bb.P(x + 8), bb.P(y + 30)], -90, 90, fill=(60, 56, 50))
        bb.silk_text(d, (x + CHIP_W / 2, y + CHIP_H / 2), "BBD  4096 STAGES", 16, anchor="mm")
    # the clock and the compander
    bb.dip(d, 506, 340, 14, 120, 40, ("CLOCK",))
    bb.dip(d, 704, 340, 16, 130, 40, ("COMPANDER",))
    bb.film_box(d, 560, 396, 54, 24, "240p")
    bb.film_box(d, 660, 396, 60, 22, "2n7")
    bb.film_box(d, 734, 396, 60, 22, "2n7")
    for x, y, t in ((858, 130, "10u"), (858, 214, "47u"), (850, 396, "1u")):
        bb.electrolytic(d, x, y, 16, t)
    for x, y, t in ((410, 160, "BIAS 1"), (410, 240, "BIAS 2"), (880, 300, "BAL")):     # trimmers
        d.rounded_rectangle([bb.P(x - 19), bb.P(y - 19), bb.P(x + 19), bb.P(y + 19)], radius=bb.P(4), fill=(52, 84, 160), outline=(24, 40, 84), width=bb.PW(1.5))
        d.ellipse([bb.P(x - 12), bb.P(y - 12), bb.P(x + 12), bb.P(y + 12)], fill=(216, 196, 140))
        d.line([bb.P(x - 9), bb.P(y + 5), bb.P(x + 9), bb.P(y - 5)], fill=(90, 70, 30), width=bb.PW(3))
        bb.silk_text(d, (x, y + 31), t, 13, anchor="mm")
    for x0, x1, y in ((500, 580, 306), (800, 880, 456), (378, 470, 462), (600, 690, 456)):
        bb.resistor(d, x0, x1, y)


SPEC = dict(
    mask="sepia",
    title="MEMENTOZ",
    rev="REV GC-127",
    mascot=("finger", 352, 488, 0.90),
    seed=127,
    top=[
        dict(kind="knob", param="Clock Finger", name="Clock Finger", pad_dx=LPAD, to=(506, 366),
             path=[lpad(0), (352, lpad(0)[1]), (368, 172), (368, 330), (390, 352), (492, 352), (506, 366)]),
        dict(kind="knob", param="Leak", name="Leak", pad_dx=LPAD, to=(486, 138),
             path=[lpad(1), (340, lpad(1)[1]), (340, 110), (356, 94), (460, 94), (486, 120), (486, 138)]),
        dict(kind="knob", param="Starve", name="Starve", pad_dx=LPAD, to=(500, 306), path=bb.route_hv(lpad(2), (500, 306))),
        dict(kind="knob", param="Bias", name="Bias", pad_dx=LPAD, to=(391, 240),
             path=[lpad(3), (350, lpad(3)[1] - 14), (350, 256), (366, 240), (391, 240)]),
    ],
    bottom=[
        dict(kind="knob", param="Bleed", name="Bleed", pad_dx=RPAD, to=(899, 300),
             path=[rpad(0), (930, rpad(0)[1]), (930, 284), (914, 300), (899, 300)]),
        dict(kind="knob", param="Pump", name="Pump", pad_dx=RPAD, to=(834, 360),
             path=[rpad(1), (936, rpad(1)[1]), (920, 204), (920, 344), (904, 360), (834, 360)]),
        dict(kind="seg", param="Chips", name="Chips", options=["STOCK", "TAP", "LOOP"]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(560, 340), (560, 300), (580, 280), (580, 248)],
        [(620, 340), (620, 248)],
        [(816, 138), (842, 130)],
        [(816, 226), (842, 214)],
        [(626, 360), (704, 360)],
        [(520, 204), (520, 180), (520, 160)],
        [(429, 160), (460, 160), (486, 186)],
        [(429, 240), (460, 240), (486, 226)],
        [(770, 380), (770, 430), (800, 456)],
    ],
    parts=parts,
    tape=[(620, 318, 60, 18, -6, 9)],
    wires=[
        ((652, 160), (700, 196), (740, 260), (770, 204), (240, 200, 40)),          # the tap between the chips
        ((816, 232), (790, 292), (540, 290), (508, 204), (236, 236, 236)),         # the loop back
        ((566, 380), (520, 440), (440, 380), (429, 240), (60, 160, 236)),
    ],
    leads=[((466, 462), (600, 396), 330, 110, (220, 40, 40), 70)],
    glue=[(810, 420, 18, 11)],
    kapton=[(786, 316, 44, 16, -8, 21)],
    sticker=(700, 530),
    notes=[
        (560, 74, "two chips in a row", 19, -3),
        (744, 82, "tap here", 19, 4),
        (540, 488, "wet thumb", 19, -3),
        (398, 108, "lift leg", 20, -6),
        (880, 250, "whine!", 20, 7),
        (782, 494, "breathe", 22, -5),
    ],
    arrows=[],
    skulls=[(352, 60, 10)],
    stars=[(930, 340), (905, 430), (352, 372)],
    tag=(846, 516),
    legend=(560, 566),
)

PRODUCT = "Mementoz"
TABS = ["PEDAL", "MORE", "BENT"]
ACTIVE = 2
DEMO = {"Clock Finger": (0.45, "45 %"), "Leak": (0.3, "30 %"), "Starve": (0.6, "60 %"), "Bias": (0.0, "Off"),
        "Bleed": (0.35, "35 %"), "Pump": (0.5, "50 %"), "Chips": (1, ""), "Bend": (1, "")}
