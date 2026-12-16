#!/usr/bin/env python3
"""The router: one picture made of pixels from two or three real consoles.

Every pixel of the result comes from an emulator's picture of the same moment: the N64's, the
GBA's or (with --gb) the Game Boy's. Nothing is drawn here. What this tool decides is who
owns what.

A frontier is a distance from the camera. The N64 emulator gives the distance of every pixel
(its depth picture, m64_runner --depth). Nearer than the first frontier is the N64's; beyond
it the GBA's; with a Game Boy, beyond a second frontier, RATIO times farther, the Game Boy's.
Mario changes console as a whole, when a frontier crosses him. Moving the frontiers from
beyond the far plane to the camera hands the picture down the ladder continuously, the sky
first. Each frontier is a band (--dither, half an octave of distance by default) in which
its two consoles alternate in an ordered pattern on the GBA's pixel grid; each pixel is still
one console's. --dither 0 gives hard frontiers.

Each console is run twice on the same states, with and without Mario:
  N64        m64_runner --shots --depth, with and without --no-mario (identical game states)
  GBA        mgba_runner --mail-index, with and without --mail-flags 1
  Game Boy   gb_runner, with and without --mail-flags 1
so each console gives a picture of the world alone. What a console draws for Mario is where
its two pictures differ (N64: in depth, or in colour for his shadow; Game Boy: in shade), or
the pixels its palette marks as Mario or shadow (GBA).

    ladder_route.py --n64 A --n64-nomario B --depth ZA --depth-nomario ZB --gba G --gba-nomario H \\
                    [--gb E --gb-nomario EH] --states states.bin --out DIR \\
                    [--stills FILE] [--video FILE] [--dither 0.5]

--steps gives the first version instead: N64 and GBA only, ownership by class (sky, the GBA's
four distance bands, Mario) in six steps; it needs no depth.
"""
import argparse
import math
import multiprocessing
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L

EXT = N64_EXT = None  # the canvas (set in main: it depends on which consoles take part)
CW = CH = 0
BAR = 20              # the strip under the picture

# --steps: who draws what, stage by stage: (sky, far level, near level, Mario), 'N' or 'G'
STAGES = [
    ("N", "N", "N", "N"),
    ("G", "N", "N", "N"),
    ("G", "G", "N", "N"),
    ("G", "G", "G", "N"),
    ("G", "G", "G", "G"),
    ("N", "N", "N", "G"),
    ("N", "N", "N", "N"),
]
NAMES = {"N": "N64", "G": "GBA"}

# the sweep: one cycle, in frames. The frontiers wait beyond everything (all N64), come in to
# the camera, wait (all on the last console), and go back out, evenly in the logarithm of distance.
HOLD, SWEEP = 24, 156
NEAREST = 200.0  # nothing is ever drawn nearer than this in these levels' demos
RATIO = 2.5      # the Game Boy's frontier is this many times farther than the GBA's

BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], np.float32) / 16 + 1 / 32
N64_INK, GBA_INK, GB_INK = (235, 235, 235), (120, 120, 120), (139, 172, 15)


def n64_to_canvas(img, mode=Image.BILINEAR):
    h, w = img.shape[:2]
    x0 = (0.5 - 0.5 * EXT[0] / N64_EXT[0]) * w
    y0 = (0.5 - 0.5 * EXT[1] / N64_EXT[1]) * h
    return np.asarray(Image.fromarray(img).resize((CW, CH), mode, box=(x0, y0, w - x0, h - y0)))


def gba_to_canvas(a):
    return L.to_canvas(a, EXT, (L.GBA_TX, L.GBA_TY), CW, CH)


def gb_to_canvas(a):
    return L.to_canvas(a, EXT, (L.GB_TX, L.GB_TY), CW, CH)


def load_frame(k, a, state=None):
    """everything the consoles say about state k, on the canvas"""
    A = L.load_rgb(os.path.join(a.n64, "%06d.ppm" % k))
    B = L.load_rgb(os.path.join(a.n64_nomario, "%06d.ppm" % k))
    matte = np.abs(A.astype(np.int16) - B.astype(np.int16)).max(axis=2) > 24
    matte[:16] = False
    matte[-16:] = False
    f = {}
    if a.depth:
        za = L.load_depth(os.path.join(a.depth, "%06d.z" % k))
        zb = L.load_depth(os.path.join(a.depth_nomario, "%06d.z" % k))
        body = za < zb - 1e-6
        matte |= body
        level = state["level"]
        f["dist"] = n64_to_canvas(L.depth_to_distance(zb, level).astype(np.float32), Image.NEAREST)
        if body.sum() >= 20:
            f["mario_dist"] = float(np.median(L.depth_to_distance(za[body], level)))
        else:  # not on screen: where the state says he is
            p = state["gfx_pos"]
            f["mario_dist"] = float(L.view_distance(state, (p[0], p[1] + 60.0, p[2])))
    f["An"], f["Bn"] = n64_to_canvas(A), n64_to_canvas(B)
    f["Mn"] = n64_to_canvas((matte * 255).astype(np.uint8)) > 127

    gi, gp = L.load_index(os.path.join(a.gba, "%06d.idx" % k))
    hi, hp = L.load_index(os.path.join(a.gba_nomario, "%06d.idx" % k))
    gs, hs = L.gba_screen_index(gi), L.gba_screen_index(hi)
    f["G"], f["H"] = gba_to_canvas(gp[gs]), gba_to_canvas(hp[hs])
    gc = gba_to_canvas(L.classes(gs))
    f["hc"] = gba_to_canvas(L.classes(hs))
    f["Mg"] = (gc == L.MARIO) | (gc == L.SHADOW)

    if a.gb:
        e = L.load_gb(os.path.join(a.gb, "%06d.pgm" % k))
        eh = L.load_gb(os.path.join(a.gb_nomario, "%06d.pgm" % k))
        f["E"], f["EH"] = gb_to_canvas(L.DMG[e]), gb_to_canvas(L.DMG[eh])
        f["Me"] = gb_to_canvas(e != eh)
    return f


def finish(f, gba_owns, gb_owns, mario):
    """the world from its owners, then Mario from his: 'N', 'G' or 'E' (the Game Boy)"""
    out = np.where(gba_owns[..., None], f["H"], f["Bn"])
    who = gba_owns.astype(np.uint8)  # 0 N64, 1 GBA, 2 Game Boy
    if gb_owns is not None:
        out = np.where(gb_owns[..., None], f["EH"], out)
        who[gb_owns] = 2
    m, pic, w = {"N": (f["Mn"], f["An"], 0), "G": (f["Mg"], f["G"], 1), "E": (f.get("Me"), f.get("E"), 2)}[mario]
    out = np.where(m[..., None], pic, out)
    who[m] = w
    return out, [float((who == c).mean()) for c in range(3)]


def compose_steps(f, stage):
    sky, far, near, mario = stage
    hc = f["hc"]
    gba_owns = np.zeros((CH, CW), bool)
    if sky == "G":
        gba_owns |= hc == L.SKY
    if far == "G":
        gba_owns |= (hc >= 1) & (hc <= 3)
    if near == "G":
        gba_owns |= hc == 0
    return finish(f, gba_owns, None, mario)


def dither_pattern():
    """an ordered pattern whose cells are the GBA's pixels as they land on the canvas"""
    u, v = L.sample_grid(CW, CH, EXT, (L.GBA_TX, L.GBA_TY), 240, 160)
    return BAYER[v % 4][:, u % 4]


def beyond(dist, frontier, dither, pattern):
    """the pixels on the far side of a frontier (math.inf: none; 0: all)"""
    if frontier == math.inf:
        return np.zeros((CH, CW), bool)
    if frontier <= 0 or dither <= 0:
        return dist > frontier
    with np.errstate(divide="ignore"):
        p = (np.log2(dist) - math.log2(frontier)) / dither + 0.5  # 0 nearer than the band, 1 beyond it
    return p > pattern


def frontiers(t, with_gb):
    """(N64 | GBA, GBA | Game Boy) for the sweep's position t"""
    if not with_gb:
        return t, None
    return t, (t * RATIO if 0 < t < math.inf else t)


def compose_frontier(f, t, with_gb, dither, pattern):
    t1, t2 = frontiers(t, with_gb)
    gba_owns = beyond(f["dist"], t1, dither, pattern)
    gb_owns = beyond(f["dist"], t2, dither, pattern) if with_gb else None
    m = f["mario_dist"]
    return finish(f, gba_owns, gb_owns, "E" if with_gb and m > t2 else "G" if m > t1 else "N")


def sweep_at(i, far, with_gb):
    """the first frontier at frame i of a level's stretch"""
    i %= 2 * (HOLD + SWEEP)
    if i < HOLD:
        return math.inf
    if i < HOLD + SWEEP:
        u = (i - HOLD + 1) / SWEEP
    elif i < 2 * HOLD + SWEEP:
        return 0.0
    else:
        u = 1 - (i - 2 * HOLD - SWEEP + 1) / SWEEP
    return far * ((NEAREST / RATIO if with_gb else NEAREST) / far) ** u


def strip(img, text, gauge=None):
    """the picture with a strip under it: a line of text and, for the frontiers, a line from
    the camera (left) to the far plane (right) inked by owner, with a dot where Mario is"""
    im = Image.new("RGB", (CW, CH + BAR))
    im.paste(Image.fromarray(img), (0, 0))
    d = ImageDraw.Draw(im)
    d.text((8, CH + 4), text, fill=(235, 235, 235))
    if gauge is not None:
        t1, t2, mario, far = gauge
        x0, x1, y = CW - 250, CW - 10, CH + BAR // 2

        def x(dist):
            if dist == math.inf:
                return x1
            if dist <= 0:
                return x0
            u = (math.log(min(max(dist, NEAREST), far)) - math.log(NEAREST)) / (math.log(far) - math.log(NEAREST))
            return x0 + u * (x1 - x0)
        xa, xb = x(t1), x(t2) if t2 is not None else x1
        d.line((x0, y, xa, y), fill=N64_INK, width=3)
        d.line((xa, y, xb, y), fill=GBA_INK, width=3)
        if t2 is not None:
            d.line((xb, y, x1, y), fill=GB_INK, width=3)
        xm = x(mario)
        d.ellipse((xm - 3, y - 3, xm + 3, y + 3), fill=(230, 60, 50))
    return im


def frontier_text(t, with_gb):
    last = "Game Boy" if with_gb else "GBA"
    if t == math.inf:
        return "all N64"
    if t <= 0:
        return "all " + last
    if with_gb:
        return "N64 to %d units, GBA to %d, Game Boy beyond" % (round(t), round(t * RATIO))
    return "GBA beyond %5d units, N64 nearer" % round(t)


def steps_text(stage):
    return "sky %s   far level %s   near level %s   Mario %s" % tuple(NAMES[x] for x in stage)


_a = _states = _cuts = _pattern = None


def render(k):
    a = _a
    seg = max(i for i in range(len(_cuts) - 1) if _cuts[i] <= k)
    if a.steps:
        pos = (k - _cuts[seg]) / max(1, _cuts[seg + 1] - _cuts[seg])
        stage = STAGES[min(len(STAGES) - 1, int(pos * len(STAGES)))]
        img, share = compose_steps(load_frame(k, a), stage)
        im = strip(img, steps_text(stage))
    else:
        gb = bool(a.gb)
        far = L.LEVEL_PLANES[_states[k]["level"]][1]
        t = sweep_at(k - _cuts[seg], far, gb)
        f = load_frame(k, a, _states[k])
        img, share = compose_frontier(f, t, gb, a.dither, _pattern)
        im = strip(img, frontier_text(t, gb), frontiers(t, gb) + (f["mario_dist"], far))
    im.save(os.path.join(a.out, "%06d.jpg" % k), quality=92)
    return share


def main():
    global _a, _states, _cuts, _pattern, EXT, N64_EXT, CW, CH
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n64", required=True)
    ap.add_argument("--n64-nomario", required=True)
    ap.add_argument("--depth", help="depth pictures of the run with Mario")
    ap.add_argument("--depth-nomario")
    ap.add_argument("--gba", required=True)
    ap.add_argument("--gba-nomario", required=True)
    ap.add_argument("--gb", help="Game Boy pictures (a third console, beyond the GBA)")
    ap.add_argument("--gb-nomario")
    ap.add_argument("--states", required=True, help="the state stream (the cycle restarts at each level change)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--steps", action="store_true", help="the first version: six steps by class, N64 and GBA")
    ap.add_argument("--dither", type=float, default=0.5,
                    help="width of a frontier's band, in octaves of distance (0: hard frontiers)")
    ap.add_argument("--stills", help="six pictures of the state given by --still-state, side by side")
    ap.add_argument("--still-state", type=int, default=120)
    ap.add_argument("--video")
    a = ap.parse_args()
    if not a.steps and not (a.depth and a.depth_nomario):
        ap.error("the frontiers need --depth and --depth-nomario (or use --steps)")
    if a.steps or not a.gb_nomario:
        a.gb = None
    os.makedirs(a.out, exist_ok=True)
    EXT, N64_EXT, CW, CH = L.canvas(with_gb=bool(a.gb))
    states = L.load_states(a.states)
    count = len(states)
    _a, _states, _pattern = a, states, dither_pattern()
    _cuts = [0] + [k for k in range(1, count) if states[k]["level"] != states[k - 1]["level"]] + [count]

    if a.stills:
        k = a.still_state
        f = load_frame(k, a, states[k])
        if a.steps:
            tiles = [strip(compose_steps(f, st)[0], steps_text(st)) for st in STAGES[:6]]
        else:
            gb = bool(a.gb)
            far = L.LEVEL_PLANES[states[k]["level"]][1]
            m = f["mario_dist"]
            marks = [math.inf, far, m * 1.6, m * 0.8, m * 0.3, 0.0] if gb else [math.inf, far, m * 2.5, m * 1.02, m * 0.7, 0.0]
            tiles = [strip(compose_frontier(f, t, gb, a.dither, _pattern)[0], frontier_text(t, gb), frontiers(t, gb) + (m, far))
                     for t in marks]
        sheet = Image.new("RGB", (3 * CW, 2 * (CH + BAR)))
        for i, t in enumerate(tiles):
            sheet.paste(t, ((i % 3) * CW, (i // 3) * (CH + BAR)))
        sheet.save(a.stills, quality=90)

    if a.video:
        with multiprocessing.Pool() as pool:
            share = np.array(pool.map(render, range(count), chunksize=16))
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", "30", "-i", os.path.join(a.out, "%06d.jpg"),
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18", a.video], check=True)
        print("%d frames; mean share of the picture: N64 %.2f, GBA %.2f, Game Boy %.2f" % ((count,) + tuple(share.mean(axis=0))))


if __name__ == "__main__":
    main()
