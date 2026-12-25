#!/usr/bin/env python3
"""Mementoz skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG) from code, plus screen previews.

  PEDAL   the box (six knobs, footswitch, OVERLOAD lamp) and the deck beside it: three Q-Link columns.
  MORE    the rest, on a panel of the same deck: three columns.
  BENT    the circuit-bent board (tools/bent_board.py + tools/bent_spec.py), two columns.

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>] [--scene <dir> [--page more]]
MIT, (c) 2026 GreasyCratez.
"""
import argparse
import json
import math
import os
import shutil
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
from gen_ui import Obj, obj, dump_json, entry, component_definition, button_data, knob_overlay_data, overlay_component  # noqa: E402
import bent_board  # noqa: E402
import bent_spec   # noqa: E402
import face3d as F  # noqa: E402
import stomp3d     # noqa: E402
import skin        # noqa: E402

FONT_VALUE = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
VALUE_COL = (246, 214, 168)
SS = 4
BGC = "ff101012"
R = "%d %d %d %d"

PARAMS = ["Output", "Blend", "Level", "Feedback", "Chorus / Vibrato", "Depth", "Delay", "Engage", "Sync", "Division", "Long", "Tone", "Ducking", "Spread",
          "Tails", "Runaway", "Age", "Hiss", "Low Cut", "Clock Finger", "Leak", "Starve", "Bias", "Bleed", "Pump", "Chips", "Bend", "Overload"]
P = {n: i for i, n in enumerate(PARAMS)}
CHOICES = {"Division": ["1/1", "1/2", "1/4D", "1/4", "1/4T", "1/8D", "1/8", "1/8T", "1/16D", "1/16", "1/16T"], "Chips": ["STOCK", "TAP", "LOOP"]}
BOOLS = ["Engage", "Sync", "Long", "Tails", "Runaway", "Bend"]

COLUMNS = {
    "PEDAL": [["Delay", "Feedback", "Blend", "Level"], ["Chorus / Vibrato", "Depth", "Sync", "Division"], ["Tone", "Ducking", "Spread", "Runaway"]],
    "MORE": [["Engage", "Long", "Tails", "Output"], ["Age", "Hiss", "Low Cut"]],
}
SHORT = {"Chorus / Vibrato": "CHRS/VIBR", "Runaway": "RUNAWAY", "Output": "OUTPUT TRIM"}
KEYS2 = {"Sync": ("FREE", "SYNC"), "Engage": ("BYPASS", "ON"), "Long": ("NORMAL", "LONG"), "Tails": ("CUT", "TAILS"), "Runaway": ("HOLD", "HOLD")}

DEMO = {"Output": 24 / 36, "Blend": .45, "Level": .4, "Feedback": .38, "Chorus / Vibrato": 0, "Depth": .25, "Delay": .55, "Engage": 1, "Sync": 0, "Division": .5,
        "Long": 0, "Tone": .5, "Ducking": 0, "Spread": 0, "Tails": 1, "Runaway": 0, "Age": .15, "Hiss": .2, "Low Cut": 0, "Overload": 0}
DEMO_TEXT = {"Output": "+0.0 dB", "Blend": "45 %", "Level": "+0 dB", "Feedback": "38 %", "Chorus / Vibrato": "Cho 0.6", "Depth": "25 %", "Delay": "326 ms",
             "Division": "1/8D", "Tone": "Stock", "Ducking": "Off", "Spread": "Off", "Age": "15 %", "Hiss": "20 %", "Low Cut": "Off"}
ECHO_FRAMES = 21


def H(name):
    return "Parameter %d" % P[name]


def font(size):
    return ImageFont.truetype(FONT_VALUE, size)


# ------------------------------------------------------------------------------------------------------------------
# widget tables (flat page positions; tools/face3d.py builds the 3D scenes from them)
# ------------------------------------------------------------------------------------------------------------------
def control(p, x, y, label=None):
    label = label or SHORT.get(p, p.upper())
    if p in KEYS2:
        off, on = KEYS2[p]
        n = p.lower().replace(" ", "_")
        d = dict(kind="button", param=p, label=label, cx=x, cy=y + 10, w=148, h=48, lines=[off], text_on=on, sizes=[23], lit=(222, 140, 70), pure=1.2, glow=.30,
                 ink=(236, 232, 222), ink_on=(28, 16, 8), off="key_%s_off.png" % n, on="key_%s_on.png" % n, pad=12, pad_y=12)
        return d
    return dict(kind="knob", param=p, label=label, cx=x - 52, cy=y, wx=x + 30, wy=y + 14, size=F.D_KNOB, style="black", ww=108, wh=28)


def pedal_widgets():
    wg = [dict(kind="led", param="Overload", cx=F.OVER[0], cy=F.OVER[1], r=9, colors=[(255, 52, 40)], off=(80, 20, 20), frames=2, strip="lamp_over.png"),
          dict(kind="led", param="Engage", cx=F.STATUS[0], cy=F.STATUS[1], r=10, colors=[(255, 100, 40)], off=(86, 34, 16), frames=2, strip="lamp_on.png")]
    for x, (p, _label) in zip(F.KNOB_X, F.FACE):
        wg.append(dict(kind="knob", param=p, id="face " + p, cx=x, cy=F.KNOB_Y, wy=None, size=F.KNOB, style="black", face=True))
    wg.append(dict(kind="stomp", param="Engage", id="foot", cx=F.FOOT[0], cy=F.FOOT[1], size=66))
    for c, names in enumerate(COLUMNS["PEDAL"]):
        for r, p in enumerate(names):
            wg.append(control(p, F.COL_X[c], F.ROW_Y[r]))
    return wg


def more_widgets():
    wg = []
    cols = [COLUMNS["MORE"][0], COLUMNS["MORE"][1]]
    for c, names in enumerate(cols):
        for r, p in enumerate(names):
            wg.append(control(p, F.MORE_X[c], F.MORE_Y[r]))
    return wg


# ------------------------------------------------------------------------------------------------------------------
def echo_strip(box):
    """The repeats: the note, then every echo of it, softer and darker by what Feedback leaves."""
    x, y, w, h = box
    im_all = Image.new("RGBA", (w, h * ECHO_FRAMES), (0, 0, 0, 0))
    for f in range(ECHO_FRAMES):
        fb = f / (ECHO_FRAMES - 1)
        g = min(1.0, fb * 1.3)                       # the loop: unity at about three quarters
        im = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        n = 11
        step = w / n
        a = 1.0
        for k in range(n):
            if k:
                a = 1.0 * g ** (k - 1) * .82
            if a < .035:
                break
            t = k / (n - 1)
            col = tuple(int(u + (v - u) * min(1.0, t * 1.25)) for u, v in zip((250, 208, 140), (128, 62, 40)))
            cx = (k + .5) * step
            for j in range(-3, 4):                    # a little burst, its fine detail fading with each pass
                hh = a * h * .47 * (1.0 - .2 * abs(j)) * (1.0 - (.34 if j % 2 else 0.0) * (1.0 - t))
                d.rounded_rectangle([(cx + j * 4.6 - 1.6) * SS, (h / 2 - hh) * SS, (cx + j * 4.6 + 1.6) * SS, (h / 2 + hh) * SS], radius=1.6 * SS, fill=col + (255,))
        im_all.paste(im.resize((w, h), Image.LANCZOS), (0, f * h))
    return im_all


def film_image(image, frames):
    return obj(("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", image), ("numFrames", frames), ("handleName", "Data"))


class Page:
    def __init__(self, name, widgets):
        self.name, self.key = name, name.lower()
        self.ch = stomp3d.Chassis(os.path.join(HERE, "chassis" + ("" if name == "PEDAL" else "_" + self.key)))
        self.face = skin.place(self.ch, widgets)
        self.extra = []
        self.rects = [frame_rect(self, i, c) for i, c in enumerate(COLUMNS[name])]


def page_children(pg, defs):
    children = []
    for w in pg.extra:
        children.append(entry(w["param"] + " picture", "Image", film_image(w["strip"], w["frames"]), R % tuple(w["box"]), "No", "Hide", "Always",
                              remap=[("Data", H(w["param"]))]))
    order = {"led": 0, "knob": 1, "button": 2, "stomp": 3}
    for w in sorted(pg.face, key=lambda q: order[q["kind"]]):
        if w["param"] == "Runaway":                   # springs back when the finger lifts
            children.append(skin.entry_for(w, H, [("Data", "ResetOnGestureEnd/" + H(w["param"]))]))
        else:
            children.append(skin.entry_for(w, H, [("Data", H(w["param"]))]))
    return children


def frame_rect(pg, k, names):
    """The Q-Link frame round one column of the deck, as it landed on the screen."""
    own = [wd for wd in pg.face if wd["param"] in names and wd["kind"] in ("knob", "button") and not wd.get("face")]
    # the same gap round the controls on every side; MORE has room to take its button names well inside
    return skin.qrect(own, names, pad=10 if pg.name == "PEDAL" else 22)


def build_tui(pages):
    defs = []
    for pg in pages:
        defs += list(skin.defs(pg.face, VALUE_COL, 23.0).items())
    defs.append(("knob overlay", overlay_component("KnobOverlay", knob_overlay_data(False), BGC)))
    tabs = []
    for k, pg in enumerate(pages):
        tabs.append(obj(("version", 1), ("tabName", pg.name), ("fnKeyIndex", k), ("fnKeySubIndex", 0),
                        ("componentDefinition", component_definition([], page_children(pg, defs), BGC, bg_image="bg_%s.png" % pg.key)), ("qlinkBoundsData", pg.rects)))
    bdefs, bchildren, brects = bent_board.tui_page(bent_spec.SPEC, H)
    defs += list(bdefs.items())
    tabs.append(obj(("version", 1), ("tabName", "BENT"), ("fnKeyIndex", len(pages)), ("fnKeySubIndex", 0),
                    ("componentDefinition", component_definition([], bchildren, BGC, bg_image="bg_bent.png")), ("qlinkBoundsData", brects)))
    replacements = [obj(("key", H(n)), ("value", list(c))) for n, c in CHOICES.items()] + [obj(("key", H(n)), ("value", ["Off", "On"])) for n in BOOLS]
    seen, uniq = set(), []
    for k, v in defs:
        if k not in seen:
            seen.add(k)
            uniq.append(obj(("key", k), ("value", v)))
    return obj(("pageData", obj(("version", 1),
                                ("componentDefinitions", obj(("version", 2), ("importFiles", []), ("localComponentDefinitions", uniq))),
                                ("replacementStrings", replacements), ("info", obj(("version", 1), ("type", "CompleteDescription"))), ("tabs", tabs))))


def build_qlinks():
    def qmap(cols):
        m = {13 + c - 4 * r: P[p] for c, params in enumerate(cols) for r, p in enumerate(params)}
        return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))
    sets = [COLUMNS["PEDAL"], COLUMNS["MORE"], bent_spec.qlink_columns(bent_spec.SPEC)]
    entries = [obj(("Tab", k + 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap(c))) for k, c in enumerate(sets)]
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))), ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))),
               ("Program Mode Q-Links", qmap(COLUMNS["PEDAL"])))


# ------------------------------------------------------------------------------------------------------------------
def render_preview(pg, bg, assets, frame=None, demo=None, text=None):
    val = {**DEMO, **(demo or {})}
    norm = lambda p: float(val.get(p, 0))  # noqa: E731
    words = {**DEMO_TEXT, **(text or {})}
    im = bg.convert("RGBA")
    for w in pg.extra:
        im.alpha_composite(stomp3d.frame(assets[w["strip"]], int(round(norm(w["param"]) * (w["frames"] - 1))), w["frames"]), tuple(w["box"][:2]))
    order = {"led": 0, "knob": 1, "button": 2, "stomp": 3}
    for w in sorted(pg.face, key=lambda q: order[q["kind"]]):
        skin.preview(im, w, assets, norm, words.get(w["param"], ""), font(22), VALUE_COL)
    if frame is not None:
        d = ImageDraw.Draw(im)
        x, y, a, b = map(int, pg.rects[frame].split())
        d.rounded_rectangle([x, y, x + a, y + b], radius=10, outline=(255, 162, 26, 255), width=3)
    return im


def check_params(path):
    with open(path, encoding="utf-8") as f:
        params = json.load(f)["params"]
    names = [p["name"] for p in params]
    if names != PARAMS:
        sys.exit("make_skin: the plugin's parameters are %s, the skin expects %s" % (names, PARAMS))
    for p in params:
        if p["name"] in CHOICES and p.get("choices") and p["choices"] != CHOICES[p["name"]]:
            sys.exit("make_skin: choices of %s differ: %s" % (p["name"], p["choices"]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    ap.add_argument("--scene", help="only write the 3D scene for tools/stomp3d/bake.py into this folder")
    ap.add_argument("--page", default="pedal", help="with --scene: pedal or more")
    a = ap.parse_args()
    check_params(a.params)
    if a.scene:
        F.build(a.page, pedal_widgets() if a.page == "pedal" else more_widgets()).export(a.scene)
        return
    pages = [Page("PEDAL", pedal_widgets()), Page("MORE", more_widgets())]
    pages[0].extra = [dict(kind="film", param="Feedback", box=pages[0].ch.rect(F.PICT[0] + 6, F.PICT[1] + 27, F.PICT[2] - 12, F.PICT[3] - 31),
                           strip="repeats.png", frames=ECHO_FRAMES)]
    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    os.makedirs(a.out)
    assets = {}

    def save(name, im):
        assets[name] = im
        im.save(os.path.join(a.out, name), optimize=True)

    line = dict(color=(236, 234, 228), width=4.6, edge=(0, 0, 0, 150), r1=.80)
    for pg in pages:
        skin.save_parts(pg.ch, pg.face, save, {"black": line}, F.NARROW)
        for w in pg.extra:
            save(w["strip"], echo_strip(w["box"]))
        pg.bg = pg.ch.background()
        pg.bg.convert("RGB").save(os.path.join(a.out, "bg_%s.png" % pg.key), optimize=True)
    bg_bent = bent_board.render_page(bent_spec.SPEC)
    bg_bent.save(os.path.join(a.out, "bg_bent.png"), optimize=True)
    for n, im in bent_board.make_assets(bent_spec.SPEC).items():
        save(n, im)
    for name, data in (("TUI.json", build_tui(pages)), ("Q-Links.json", build_qlinks())):
        with open(os.path.join(a.out, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(dump_json(data) + "\n")

    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        shots = [("PEDAL (clean)", 0, None, None, None),
                 ("PEDAL", 0, 0, {"Overload": 1, "Level": .85, "Feedback": .75, "Delay": .9, "Sync": 1, "Runaway": 1, "Chorus / Vibrato": .8},
                  {"Level": "+16 dB", "Feedback": "75 %", "Delay": "1/8D", "Chorus / Vibrato": "Vib 3.8"}),
                 ("PEDAL (off)", 0, 2, {"Engage": 0, "Feedback": 0}, {"Feedback": "0 %"}),
                 ("MORE", 1, 0, None, None), ("MORE (on)", 1, 1, {"Long": 1, "Tails": 0, "Engage": 0}, None)]
        for name, k, fr, demo, text in shots:
            render_preview(pages[k], pages[k].bg, assets, fr, demo, text).convert("RGB").save(os.path.join(a.preview, "Mementoz - %s.png" % name))
        bent_board.page_with_widgets(bg_bent, bent_spec.SPEC, assets, bent_spec.DEMO).convert("RGB").save(os.path.join(a.preview, "Mementoz - BENT.png"))
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    print("make_skin: %d files, %.1f KB" % (len(os.listdir(a.out)), total / 1024))


if __name__ == "__main__":
    main()
