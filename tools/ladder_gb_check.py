#!/usr/bin/env python3
"""Checks on the Game Boy rung.

1. The emulated ROM draws what its C says: every picture the emulator shows equals the picture
   the same C (gb/view.c) draws when built for the host (gb/host_view.c).
2. It looks from the same place as the GBA: on the shared canvas, the part of the picture the
   Game Boy leaves to the sky must be the part the GBA does, and Mario (on the Game Boy a
   stand-in box, so only roughly) must stand in the same place. The control compares with the GBA's picture of a moment a third of a second later.
3. How long the Game Boy takes per picture.

    ladder_gb_check.py --emu E_DIR --emu-nomario EH_DIR --host H_DIR --host-nomario HH_DIR \\
                       --gba G_DIR --gba-nomario GH_DIR --timing emu.txt
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L

SHIFT = 10  # the control: the GBA's picture this many states later


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("emu", "emu-nomario", "host", "host-nomario", "gba", "gba-nomario", "timing"):
        ap.add_argument("--" + name, required=True)
    a = ap.parse_args()
    n = len([f for f in os.listdir(a.host) if f.endswith(".pgm")])
    ok = True

    differ = 0
    for d_emu, d_host in ((a.emu, a.host), (a.emu_nomario, a.host_nomario)):
        for k in range(n):
            name = "%06d.pgm" % k
            p = os.path.join(d_emu, name)
            if not os.path.exists(p) or open(p, "rb").read() != open(os.path.join(d_host, name), "rb").read():
                differ += 1
    print("emulated ROM against the host build: %d of %d pictures differ" % (differ, 2 * n))
    ok = ok and differ == 0

    ext, n64_ext, cw, ch = L.canvas(with_gb=True, width=360)

    def gba(k):
        gs = L.classes(L.gba_screen_index(L.load_index(os.path.join(a.gba, "%06d.idx" % k))[0]))
        hs = L.classes(L.gba_screen_index(L.load_index(os.path.join(a.gba_nomario, "%06d.idx" % k))[0]))
        return (L.to_canvas(hs, ext, (L.GBA_TX, L.GBA_TY), cw, ch) == L.SKY,
                L.to_canvas(gs, ext, (L.GBA_TX, L.GBA_TY), cw, ch) == L.MARIO)

    def centre(m):
        ys, xs = np.nonzero(m)
        return np.array([xs.mean(), ys.mean()]) if len(xs) >= 6 else None

    def iou(x, y):  # y: the GBA's sky; only when it has a fair amount (5% of the picture)
        return (x & y).sum() / (x | y).sum() if y.mean() > 0.05 else None

    cache = {}
    sky, sky_c, dist, dist_c, holes = [], [], [], [], []
    for k in range(0, n - SHIFT, 2):
        for j in (k, k + SHIFT):
            if j not in cache:
                cache[j] = gba(j)
        cache.pop(k - 2, None)
        lab_h = np.frombuffer(open(os.path.join(a.host_nomario, "%06d.lab" % k), "rb").read(), np.uint8).reshape(96, 160)
        lab_g = np.frombuffer(open(os.path.join(a.host, "%06d.lab" % k), "rb").read(), np.uint8).reshape(96, 160)
        gb_sky = L.to_canvas(lab_h, ext, (L.GB_TX, L.GB_TY), cw, ch) == 0
        gb_mario = L.to_canvas(lab_g, ext, (L.GB_TX, L.GB_TY), cw, ch) == 2
        v, vc = iou(gb_sky, cache[k][0]), iou(gb_sky, cache[k + SHIFT][0])
        if v is not None and vc is not None:
            sky.append(v)
            sky_c.append(vc)
        holes.append(float((gb_sky & ~cache[k][0]).mean()))
        c0, c1, c2 = centre(gb_mario), centre(cache[k][1]), centre(cache[k + SHIFT][1])
        if c0 is not None and c1 is not None and c2 is not None:
            dist.append((c0 - c1) * 720 / cw)
            dist_c.append((c0 - c2) * 720 / cw)
    print("sky, Game Boy against GBA (overlap / union, %d states): median %.3f, lowest tenth %.3f; control %.3f"
          % (len(sky), np.median(sky), np.percentile(sky, 10), np.median(sky_c)))
    print("left to the background by the Game Boy where the GBA has none: mean %.2f%% of the picture, worst %.2f%%"
          % (100 * np.mean(holes), 100 * np.max(holes)))
    dist, dist_c = np.array(dist), np.array(dist_c)
    away, away_c = np.hypot(dist[:, 0], dist[:, 1]), np.hypot(dist_c[:, 0], dist_c[:, 1])
    print("Mario's place, Game Boy against GBA (720-wide canvas, %d states): sideways median %+.1f pixels (size %.1f), "
          "up/down median %+.1f; apart median %.1f, control %.1f"
          % (len(dist), np.median(dist[:, 0]), np.median(np.abs(dist[:, 0])), np.median(dist[:, 1]),
             np.median(away), np.median(away_c)))
    ok = ok and np.median(sky) > 0.85 and np.median(sky) > np.median(sky_c) + 0.03
    # sideways is the camera's doing; up and down also depends on Mario's pose, which a box does not follow
    ok = ok and np.median(np.abs(dist[:, 0])) < 8 and np.median(away) < np.median(away_c)

    frames = np.array([int(l.split()[1]) for l in open(a.timing) if l.strip()])
    print("Game Boy frames per picture: mean %.0f, worst %d = %.1f s and %.1f s of Game Boy time"
          % (frames.mean(), frames.max(), frames.mean() / 59.73, frames.max() / 59.73))
    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
