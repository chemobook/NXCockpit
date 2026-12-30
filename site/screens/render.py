#!/usr/bin/env python3
"""Redraws the Cardputer screens as sharp SVG: docs/shots/{en,ru}-NAME.svg.

The firmware's own drawing code (cardputer/src/app.cpp) runs with the values seen on a real
Cardputer; graph lines are traced from the 240x135 screenshots in real/. Needs g++ and fontTools.
    python3 site/screens/render.py"""
import glob, os, subprocess, tempfile
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.ttLib import TTFont
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
OUT = os.path.join(ROOT, "docs", "shots")
FONTS = {b: TTFont(f"/usr/share/fonts/truetype/dejavu/DejaVuSans{'-Bold' if b else ''}.ttf") for b in (False, True)}

# Graph lines traced from real screenshots. Each entry: series, colour, scale, and where the line sits
# in the screenshot (name, graph top and height; see graph() in app.cpp).
CPU, GPU, RAM, TEMP, FAN, PWR = (0x338CED, 0x9887EF, 0x00A888, 0xE76624, 0xE24D8B, 0xD28E05)
GRAPHS = {"load-graph": [(0, CPU, 0, 100, "load-graph", 22, 55), (1, GPU, 0, 100, "load-graph", 79, 55)],
          "mem-graph": [(2, RAM, 0, 100, "mem-graph", 22, 55), (3, TEMP, 20, 90, "mem-graph", 79, 55)],
          "cpu-graph": [(0, CPU, 0, 100, "cpu-graph", 22, 55), (3, TEMP, 20, 90, "cpu-graph", 79, 55)],
          "sens-graph": [(3, TEMP, 20, 90, "temp-graph", 22, 55), (5, PWR, 0, 20, "power-graph", 22, 110)]}
SCREENS = ["over", "over2", "cpu", "gpu", "ram", "system", "system2", "system3", "sensors", "power", "profile", "simple", "simple-cpu", "uv", "uv-trial", "mem"]


def state(lang, name):
    """What the real screen showed: cpu/gpu = MHz target override mV load governor; misc = RAM MHz, RAM load, SoC, fan, FPS, battery, watts."""
    ru = lang == "ru"
    cpu, gpu = [1129, 0, 0, 655, 49, 1], [844, 0, 0, 640, 19, 1]
    misc = [2500, 3, 41, 16, 30, 80, 1.9]
    keys = []
    if name == "over":
        cpu[0], misc[0], misc[2] = (1130 if ru else 1124), (2500 if ru else 2499), 50
    elif name == "over2":
        misc[3], misc[4], misc[6], keys = 30, (30 if ru else 31), (1.9 if ru else 1.7), ["down"]
    elif name in ("load-graph", "mem-graph"):
        cpu[4], gpu[4] = (50, 18) if ru else (49, 19)
        keys = ["]", "]"] + ["down"] * (2 if name == "load-graph" else 3)
    elif name == "cpu":
        cpu[2], cpu[3], cpu[4], keys = 1963, (685 if ru else 655), (52 if ru else 50), ["2"]
    elif name == "cpu-graph":
        keys = ["2", "]", "]", "down"]
    elif name == "gpu":
        gpu[4], keys = (65 if ru else 64), ["3"]
    elif name == "ram":
        misc[1], keys = 31, ["4"]
    elif name.startswith("system"):
        keys = ["5"] + ["down"] * {"system": 0, "system2": 1, "system3": 4}[name]
    elif name == "sensors":
        misc[2], misc[3], keys = 49, 23, ["6"]
    elif name == "power":
        misc[5], misc[6], keys = 100, 0.0, ["6", "down"]
    elif name == "sens-graph":
        misc[6], keys = (2.0 if ru else 1.9), ["6", "]", "]", "down", "down"]
    elif name == "profile":
        keys = ["7"]
    elif name == "simple":
        cpu[4], gpu[4], misc[2] = 64, 82, 55
    elif name == "simple-cpu":
        cpu, keys = [1963, 0, 0, 800, 64, 1], ["2"]
    elif name in ("uv", "uv-trial"):
        keys = ["u"]
    elif name == "mem":
        keys = ["m"]
    lines = (["ru"] if ru else []) + ["cpu " + " ".join(map(str, cpu)), "gpu " + " ".join(map(str, gpu)), "misc " + " ".join(map(str, misc)),
             "profile 1785 921 2500 0 0 0 0 0 0 1963 1152 2500"] + [f"key {k}" for k in keys] + (["simple"] if name.startswith("simple") else []) + ({"uv": ["uv sliders"], "uv-trial": ["uv trial"], "mem": ["uv sliders"]}.get(name, []))
    if name in GRAPHS:
        now = [cpu[4], gpu[4], misc[1], misc[2], misc[3], misc[6]]
        lines += ["hist " + " ".join(f"{v:.3f}" for v in row) for row in history(lang, name, now)]
    return "\n".join(lines) + "\n"


def history(lang, name, now):
    """300 samples whose graph repeats the line on the real screenshot."""
    rows = [list(now) for _ in range(300)]
    for series, colour, lo, hi, shot, y, h in GRAPHS[name]:
        im = Image.open(os.path.join(HERE, "real", f"{lang}-{shot}.png")).convert("RGB")
        want = (colour >> 16, colour >> 8 & 255, colour & 255)
        top, gh = y + 19, h - 23
        found = {}
        for x in range(8, 228):
            for py in range(top, top + gh + 2):
                if sum(abs(a - b) for a, b in zip(im.getpixel((x, py)), want)) < 60:
                    found[x] = lo + (top + gh - py + 0.3) / gh * (hi - lo)
                    break
        assert len(found) > 150, (lang, name, series, len(found))
        for i in range(300):
            x = 227 - (299 - i) * 219 // 299
            rows[i][series] = found[min(found, key=lambda k: abs(k - x))]
    return rows


def colour(c):
    """The panel is RGB565: round the colour the way the real screen shows it."""
    r, g, b = int(c) >> 16 & 0xF8, int(c) >> 8 & 0xFC, int(c) & 0xF8
    return f"#{r | r >> 5:02x}{g | g >> 6:02x}{b | b >> 5:02x}"


def svg(ops):
    out, glyphs, lines = [], {}, []

    def flush():
        # graph() draws every segment twice, one pixel apart: keep one and make it a smooth 1.7 px stroke
        if not lines:
            return
        segments, col = lines[0::2], lines[0][4]
        d = f"M{segments[0][0] + .5} {segments[0][1] + 1}" + "".join(f"L{s[2] + .5} {s[3] + 1}" for s in segments)
        out.append(f'<path d="{d}" fill="none" stroke="{colour(col)}" stroke-width="1.6" stroke-linejoin="round" stroke-linecap="round"/>')
        lines.clear()

    for op in ops.splitlines():
        kind, rest = op.split(" ", 1)
        if kind == "line":
            seg = [int(v) for v in rest.split()]
            if lines and seg[4] != lines[0][4]:
                flush()
            lines.append(seg)
            continue
        flush()
        if kind == "rect":
            x, y, w, h, c, r = map(int, rest.split())
            out.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{colour(c)}"' + (f' rx="{r}"' if r else "") + "/>")
        elif kind == "frame":
            x, y, w, h, c, *r = map(int, rest.split())
            out.append(f'<rect x="{x + .5}" y="{y + .5}" width="{w - 1}" height="{h - 1}" rx="{r[0] if r else 1}" fill="none" stroke="{colour(c)}"/>')
        elif kind == "tri":
            a, b, c, d, e, f, col = map(int, rest.split())
            out.append(f'<path d="M{a + .5} {b + .5}L{c + .5} {d + .5}L{e + .5} {f + .5}Z" fill="{colour(col)}"/>')
        elif kind == "circle":
            x, y, r, c = map(int, rest.split())
            out.append(f'<circle cx="{x + .5}" cy="{y + .5}" r="{r + .25}" fill="{colour(c)}"/>')
        else:
            x, base, c, size, a_width, text = rest.split(" ", 5)
            x, size = int(x), int(size)
            bold = size in (22, 34) or (size == 15 and int(a_width) >= 10)
            font = FONTS[bold]
            shapes, cmap, scale = font.getGlyphSet(), font.getBestCmap(), size / font["head"].unitsPerEm
            uses = []
            for ch in text:
                name = cmap.get(ord(ch))
                if name is None:
                    continue
                gid = f"{'b' if bold else 'r'}{size}-{ord(ch)}"
                if gid not in glyphs:
                    pen = SVGPathPen(shapes)
                    shapes[name].draw(pen)
                    glyphs[gid] = f'<path id="{gid}" transform="scale({scale:.6f} {-scale:.6f})" d="{pen.getCommands()}"/>'
                if ch != " ":
                    uses.append(f'<use href="#{gid}" x="{x}" y="{base}"/>')
                x += round(shapes[name].width * scale)  # the same whole-pixel advances as the firmware's font
            out.append(f'<g fill="{colour(c)}">' + "".join(uses) + "</g>")
    flush()
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 240 135" width="960" height="540"><defs>'
            + "".join(glyphs.values()) + "</defs>" + "".join(out) + "</svg>\n")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        exe, src = os.path.join(tmp, "drive"), os.path.join(ROOT, "cardputer", "src")
        subprocess.run(["g++", "-std=gnu++17", "-O1", "-I", os.path.join(HERE, "shim"), "-I", src,
                        os.path.join(HERE, "drive.cpp"), os.path.join(src, "app.cpp"), "-o", exe], check=True)
        for lang in ("en", "ru"):
            for name in [*SCREENS, *GRAPHS]:
                path = os.path.join(tmp, "state")
                with open(path, "w") as f:
                    f.write(state(lang, name))
                ops = subprocess.run([exe, path], check=True, capture_output=True, text=True).stdout
                with open(os.path.join(OUT, f"{lang}-{name}.svg"), "w") as f:
                    f.write(svg(ops))
    print("drawn", len(glob.glob(os.path.join(OUT, "*.svg"))), "screens")


if __name__ == "__main__":
    main()
