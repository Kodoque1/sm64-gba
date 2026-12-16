#!/usr/bin/env python3
"""The router: one picture made of pixels from two real consoles.

Every pixel of the result comes from the N64 emulator's picture or from the GBA emulator's
picture of the same moment; nothing is drawn here. What this tool decides is who owns what.

The frontier is a distance from the camera. The N64 emulator gives the distance of every pixel
(its depth picture, m64_runner --depth); whatever is farther than the frontier is the GBA's,
whatever is nearer is the N64's. Mario changes console as a whole, when the frontier crosses
him. Moving the frontier from beyond the far plane to the camera hands the picture over
continuously, the sky first. The frontier is a band (--dither, half an octave of distance by
default) in which the two consoles alternate in an ordered pattern on the GBA's pixel grid;
each pixel is still one console's. --dither 0 gives a hard frontier.

Each console is run twice on the same states, with and without Mario:
  N64  --shots --depth, with and without --no-mario   (the game's states are identical in both)
  GBA  --mail-index, with and without --mail-flags 1
so each console gives a picture of the world alone. What the N64 draws for Mario is where its
two runs differ (in depth, or in colour for his shadow); what the GBA draws for him is the
pixels its palette marks as Mario or shadow.

    ladder_route.py --n64 A --n64-nomario B --depth ZA --depth-nomario ZB --gba G --gba-nomario H \\
                    --states states.bin --out DIR [--stills FILE] [--video FILE] [--dither 0.5]

--steps gives the first version instead: ownership by class (sky, the GBA's four distance
bands, Mario) in six steps; it needs no depth.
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

CW, CH = 720, 504
N64_LINES_DRAWN = 224  # the game draws 224 of its 240 lines (8 blank above and below)
BAR = 20               # the strip under the picture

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

# the sweep: one cycle, in frames. The frontier waits beyond everything (all N64), comes in to
# the camera, waits (all GBA), and goes back out. It moves evenly in the logarithm of distance.
HOLD, SWEEP = 24, 156
NEAREST = 200.0  # nothing is ever drawn nearer than this in these levels' demos

BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], np.float32) / 16 + 1 / 32


def extents(fov=45.0):
    nx, ny = L.n64_extent(fov)
    return (min(nx, L.GBA_TX), min(ny * N64_LINES_DRAWN / 240.0, L.GBA_TY)), (nx, ny)


def n64_to_canvas(img, ext, n64_ext, mode=Image.BILINEAR):
    h, w = img.shape[:2]
    x0 = (0.5 - 0.5 * ext[0] / n64_ext[0]) * w
    y0 = (0.5 - 0.5 * ext[1] / n64_ext[1]) * h
    return np.asarray(Image.fromarray(img).resize((CW, CH), mode, box=(x0, y0, w - x0, h - y0)))


def gba_to_canvas(a, ext):
    u, v = L.sample_grid(CW, CH, ext, (L.GBA_TX, L.GBA_TY), 240, 160)
    return a[v][:, u]


def load_frame(k, a, state=None):
    """everything the two consoles say about state k, on the canvas"""
    ext, n64_ext = extents()
    A = L.load_rgb(os.path.join(a.n64, "%06d.ppm" % k))
    B = L.load_rgb(os.path.join(a.n64_nomario, "%06d.ppm" % k))
    matte = np.abs(A.astype(np.int16) - B.astype(np.int16)).max(axis=2) > 24
    matte[:16] = False
    matte[-16:] = False
    f = dict(ext=ext)
    if a.depth:
        za = L.load_depth(os.path.join(a.depth, "%06d.z" % k))
        zb = L.load_depth(os.path.join(a.depth_nomario, "%06d.z" % k))
        body = za < zb - 1e-6
        matte |= body
        level = state["level"]
        dist = L.depth_to_distance(zb, level).astype(np.float32)
        f["dist"] = n64_to_canvas(dist, ext, n64_ext, Image.NEAREST)
        if body.sum() >= 20:
            f["mario_dist"] = float(np.median(L.depth_to_distance(za[body], level)))
        else:  # not on screen: where the state says he is
            p = state["gfx_pos"]
            f["mario_dist"] = float(L.view_distance(state, (p[0], p[1] + 60.0, p[2])))
    f["An"], f["Bn"] = n64_to_canvas(A, ext, n64_ext), n64_to_canvas(B, ext, n64_ext)
    f["Mn"] = n64_to_canvas((matte * 255).astype(np.uint8), ext, n64_ext) > 127

    gi, gp = L.load_index(os.path.join(a.gba, "%06d.idx" % k))
    hi, hp = L.load_index(os.path.join(a.gba_nomario, "%06d.idx" % k))
    gs, hs = L.gba_screen_index(gi), L.gba_screen_index(hi)
    f["G"], f["H"] = gba_to_canvas(gp[gs], ext), gba_to_canvas(hp[hs], ext)
    gc = gba_to_canvas(L.classes(gs), ext)
    f["hc"] = gba_to_canvas(L.classes(hs), ext)
    f["Mg"] = (gc == L.MARIO) | (gc == L.SHADOW)
    return f


def finish(f, gba_owns, mario_gba):
    out = np.where(gba_owns[..., None], f["H"], f["Bn"])
    if mario_gba:
        out = np.where(f["Mg"][..., None], f["G"], out)
        share = (gba_owns & ~f["Mg"]).sum() + f["Mg"].sum()
    else:
        out = np.where(f["Mn"][..., None], f["An"], out)
        share = (gba_owns & ~f["Mn"]).sum()
    return out, share / float(CW * CH)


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
    return finish(f, gba_owns, mario == "G")


def dither_pattern():
    """an ordered pattern whose cells are the GBA's pixels as they land on the canvas"""
    u, v = L.sample_grid(CW, CH, extents()[0], (L.GBA_TX, L.GBA_TY), 240, 160)
    return BAYER[v % 4][:, u % 4]


def compose_frontier(f, frontier, dither, pattern):
    """frontier: a distance; math.inf = nothing is the GBA's, 0 = everything is"""
    dist = f["dist"]
    if frontier == math.inf:
        gba_owns = np.zeros((CH, CW), bool)
    elif frontier <= 0 or dither <= 0:
        gba_owns = dist > frontier
    else:
        with np.errstate(divide="ignore"):
            p = (np.log2(dist) - math.log2(frontier)) / dither + 0.5  # 0 nearer than the band, 1 beyond it
        gba_owns = p > pattern
    return finish(f, gba_owns, f["mario_dist"] > frontier)


def frontier_at(i, far):
    """the frontier at frame i of a level's stretch"""
    i %= 2 * (HOLD + SWEEP)
    if i < HOLD:
        return math.inf
    if i < HOLD + SWEEP:
        u = (i - HOLD + 1) / SWEEP
    elif i < 2 * HOLD + SWEEP:
        return 0.0
    else:
        u = 1 - (i - 2 * HOLD - SWEEP + 1) / SWEEP
    return far * (NEAREST / far) ** u


def strip(img, text, gauge=None):
    """the picture with a strip under it: a line of text and, for the frontier, where it stands
    between the camera (left) and the far plane (right) and where Mario is"""
    im = Image.new("RGB", (CW, CH + BAR))
    im.paste(Image.fromarray(img), (0, 0))
    d = ImageDraw.Draw(im)
    d.text((8, CH + 4), text, fill=(235, 235, 235))
    if gauge is not None:
        frontier, mario, far = gauge
        x0, x1, y = CW - 250, CW - 10, CH + BAR // 2

        def x(dist):
            u = (math.log(min(max(dist, NEAREST), far)) - math.log(NEAREST)) / (math.log(far) - math.log(NEAREST))
            return x0 + u * (x1 - x0)
        xf = x1 if frontier == math.inf else x(frontier) if frontier > 0 else x0
        d.line((x0, y, xf, y), fill=(235, 235, 235), width=3)   # the N64's side
        d.line((xf, y, x1, y), fill=(110, 110, 110), width=1)   # the GBA's side
        xm = x(mario)
        d.ellipse((xm - 3, y - 3, xm + 3, y + 3), fill=(230, 60, 50))
    return im


def frontier_text(frontier):
    if frontier == math.inf:
        return "all N64"
    if frontier <= 0:
        return "all GBA"
    return "GBA beyond %5d units, N64 nearer" % round(frontier)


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
        far = L.LEVEL_PLANES[_states[k]["level"]][1]
        fr = frontier_at(k - _cuts[seg], far)
        f = load_frame(k, a, _states[k])
        img, share = compose_frontier(f, fr, a.dither, _pattern)
        im = strip(img, frontier_text(fr), (fr, f["mario_dist"], far))
    im.save(os.path.join(a.out, "%06d.jpg" % k), quality=92)
    return share


def main():
    global _a, _states, _cuts, _pattern
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n64", required=True)
    ap.add_argument("--n64-nomario", required=True)
    ap.add_argument("--depth", help="depth pictures of the run with Mario")
    ap.add_argument("--depth-nomario")
    ap.add_argument("--gba", required=True)
    ap.add_argument("--gba-nomario", required=True)
    ap.add_argument("--states", required=True, help="the state stream (the cycle restarts at each level change)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--steps", action="store_true", help="the first version: six steps by class")
    ap.add_argument("--dither", type=float, default=0.5,
                    help="width of the frontier's band, in octaves of distance (0: a hard frontier)")
    ap.add_argument("--stills", help="six pictures of the state given by --still-state, side by side")
    ap.add_argument("--still-state", type=int, default=120)
    ap.add_argument("--video")
    a = ap.parse_args()
    if not a.steps and not (a.depth and a.depth_nomario):
        ap.error("the frontier needs --depth and --depth-nomario (or use --steps)")
    os.makedirs(a.out, exist_ok=True)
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
            far = L.LEVEL_PLANES[states[k]["level"]][1]
            m = f["mario_dist"]
            marks = [math.inf, far, m * 2.5, m * 1.02, m * 0.7, 0.0]
            tiles = [strip(compose_frontier(f, t, a.dither, _pattern)[0], frontier_text(t), (t, m, far)) for t in marks]
        sheet = Image.new("RGB", (3 * CW, 2 * (CH + BAR)))
        for i, t in enumerate(tiles):
            sheet.paste(t, ((i % 3) * CW, (i // 3) * (CH + BAR)))
        sheet.save(a.stills, quality=90)

    if a.video:
        with multiprocessing.Pool() as pool:
            share = pool.map(render, range(count), chunksize=16)
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", "30", "-i", os.path.join(a.out, "%06d.jpg"),
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18", a.video], check=True)
        print("%d frames; share of the picture drawn by the GBA, mean %.2f" % (count, sum(share) / len(share)))


if __name__ == "__main__":
    main()
