#!/usr/bin/env python3
"""The router, first version: one picture made of pixels from two real consoles.

Every pixel of the result comes from the N64 emulator's picture or from the GBA emulator's
picture of the same moment; nothing is drawn here. What this tool decides is who owns what:
the sky, the level (by the GBA's four distance bands) and Mario with his shadow.

Each console is run twice on the same states, with and without Mario:
  N64  --shots, with and without --no-mario   (the game's states are identical in both)
  GBA  --mail-index, with and without --mail-flags 1
so each console gives a picture of the world alone, and what it draws for Mario is the
difference between its two pictures (N64) or the pixels its palette marks as Mario (GBA).

    ladder_route.py --n64 A_DIR --n64-nomario B_DIR --gba G_DIR --gba-nomario H_DIR \\
                    --states states.bin --out DIR [--stills FILE] [--video FILE]
"""
import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L

CW, CH = 720, 504
N64_LINES_DRAWN = 224  # the game draws 224 of its 240 lines (8 blank above and below)

# who draws what, stage by stage: (sky, far level, near level, Mario), 'N' or 'G'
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


def compose(k, a, stage):
    ext, n64_ext = extents()
    A = L.load_rgb(os.path.join(a.n64, "%06d.ppm" % k))
    B = L.load_rgb(os.path.join(a.n64_nomario, "%06d.ppm" % k))
    diff = np.abs(A.astype(int) - B.astype(int)).max(axis=2) > 24
    diff[:16] = False
    diff[-16:] = False
    An, Bn = n64_to_canvas(A, ext, n64_ext), n64_to_canvas(B, ext, n64_ext)
    Mn = n64_to_canvas((diff * 255).astype(np.uint8), ext, n64_ext) > 127

    gi, gp = L.load_index(os.path.join(a.gba, "%06d.idx" % k))
    hi, hp = L.load_index(os.path.join(a.gba_nomario, "%06d.idx" % k))
    gs, hs = L.gba_screen_index(gi), L.gba_screen_index(hi)
    G, H = gba_to_canvas(gp[gs], ext), gba_to_canvas(hp[hs], ext)
    gc, hc = gba_to_canvas(L.classes(gs), ext), gba_to_canvas(L.classes(hs), ext)
    Mg = (gc == L.MARIO) | (gc == L.SHADOW)

    sky, far, near, mario = stage
    gba_owns = np.zeros((CH, CW), bool)
    if sky == "G":
        gba_owns |= hc == L.SKY
    if far == "G":
        gba_owns |= (hc >= 1) & (hc <= 3)
    if near == "G":
        gba_owns |= hc == 0
    out = np.where(gba_owns[..., None], H, Bn)
    if mario == "G":
        out = np.where(Mg[..., None], G, out)
    else:
        out = np.where(Mn[..., None], An, out)
    return out, dict(gba_share=float(gba_owns.mean()), bands=[int((hc == b).sum()) for b in range(4)])


def caption(img, stage):
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im)
    text = "sky %s   far level %s   near level %s   Mario %s" % tuple(NAMES[x] for x in stage)
    d.rectangle((0, CH - 18, CW, CH), fill=(0, 0, 0))
    d.text((8, CH - 15), text, fill=(235, 235, 235))
    return im


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n64", required=True)
    ap.add_argument("--n64-nomario", required=True)
    ap.add_argument("--gba", required=True)
    ap.add_argument("--gba-nomario", required=True)
    ap.add_argument("--states", required=True, help="the state stream (the stage cycle restarts at each level change)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--stills", help="one picture per stage, side by side, of the state given by --still-state")
    ap.add_argument("--still-state", type=int, default=120)
    ap.add_argument("--video")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    raw = open(a.states, "rb").read()
    count = len(raw) // 100  # struct MailState: 25 32-bit fields
    levels = [int.from_bytes(raw[100 * k:100 * k + 4], "little", signed=True) for k in range(count)]

    if a.stills:
        tiles = [caption(compose(a.still_state, a, st)[0], st) for st in STAGES[:6]]
        sheet = Image.new("RGB", (3 * CW, 2 * CH))
        for i, t in enumerate(tiles):
            sheet.paste(t, ((i % 3) * CW, (i // 3) * CH))
        sheet.save(a.stills, quality=90)

    if a.video:
        cuts = [0] + [k for k in range(1, count) if levels[k] != levels[k - 1]] + [count]
        share = []
        for k in range(count):
            seg = max(i for i in range(len(cuts) - 1) if cuts[i] <= k)
            pos = (k - cuts[seg]) / max(1, cuts[seg + 1] - cuts[seg])
            stage = STAGES[min(len(STAGES) - 1, int(pos * len(STAGES)))]
            img, info = compose(k, a, stage)
            share.append(info["gba_share"])
            caption(img, stage).save(os.path.join(a.out, "%06d.jpg" % k), quality=92)
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", "30", "-i", os.path.join(a.out, "%06d.jpg"),
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18", a.video], check=True)
        print("%d frames; share of the picture drawn by the GBA, mean %.2f" % (count, sum(share) / len(share)))


if __name__ == "__main__":
    main()
