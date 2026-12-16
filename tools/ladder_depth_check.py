#!/usr/bin/env python3
"""Checks on the N64's depth pictures before the router uses them.

1. Same moment as the colour picture. The depth is read when the display list has been drawn,
   the colour one video interrupt later. In both, Mario is what differs between the run that
   draws him and the run that does not; the two silhouettes must be the same pixels, and must
   fit worse against the colour pictures of the frames before and after (the control).
2. Right distance. Turned into a distance with the level's near and far planes, the depth on
   Mario must be the distance from the camera to Mario that the state itself gives.
3. Right place. Carried back into the level along the pixel's direction, the depth on Mario
   must land where the state says Mario is (the router's rules about places rest on this).

    ladder_depth_check.py --n64 A --n64-nomario B --depth ZA --depth-nomario ZB --states states.bin
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n64", required=True)
    ap.add_argument("--n64-nomario", required=True)
    ap.add_argument("--depth", required=True)
    ap.add_argument("--depth-nomario", required=True)
    ap.add_argument("--states", required=True)
    ap.add_argument("--step", type=int, default=1)
    a = ap.parse_args()
    states = L.load_states(a.states)

    def colour_matte(k):
        A = L.load_rgb(os.path.join(a.n64, "%06d.ppm" % k)).astype(np.int16)
        B = L.load_rgb(os.path.join(a.n64_nomario, "%06d.ppm" % k)).astype(np.int16)
        return np.abs(A - B).max(axis=2) > 24

    def overlap(m, c):
        return (m & c).sum() / max(1, m.sum())

    same, before, after, ratio, used, off = [], [], [], [], 0, []
    n64_ext = L.n64_extent()
    for k in range(1, len(states) - 1, a.step):
        za = L.load_depth(os.path.join(a.depth, "%06d.z" % k))
        zb = L.load_depth(os.path.join(a.depth_nomario, "%06d.z" % k))
        m = za < zb - 1e-6  # Mario is in front of what is there without him
        if m.sum() < 200:
            continue
        used += 1
        same.append(overlap(m, colour_matte(k)))
        before.append(overlap(m, colour_matte(k - 1)))
        after.append(overlap(m, colour_matte(k + 1)))
        d = np.median(L.depth_to_distance(za[m], states[k]["level"]))
        p = states[k]["gfx_pos"]
        ratio.append(d / L.view_distance(states[k], (p[0], p[1] + 60.0, p[2])))  # about the middle of his body
        world = L.unproject(L.depth_to_distance(za, states[k]["level"]), n64_ext, L.camera_basis(states[k]))[m]
        off.append(np.median(world, axis=0) - np.array([p[0], p[1] + 60.0, p[2]]))
    same, before, after, ratio = map(np.array, (same, before, after, ratio))
    print("%d states with Mario on screen" % used)
    print("depth silhouette inside the colour silhouette: same frame %.3f (worst %.3f), frame before %.3f, frame after %.3f"
          % (same.mean(), same.min(), before.mean(), after.mean()))
    print("distance from depth / distance from the state, on Mario: median %.3f, 5%% %.3f, 95%% %.3f"
          % (np.median(ratio), np.percentile(ratio, 5), np.percentile(ratio, 95)))
    off = np.array(off)
    away = np.linalg.norm(off, axis=1)
    print("place in the level from depth, on Mario, against the state: median %.0f units away, 90%% within %.0f "
          "(median offset %+.0f, %+.0f, %+.0f; he is about 160 tall)"
          % (np.median(away), np.percentile(away, 90), *np.median(off, axis=0)))
    ok = same.mean() > 0.95 and same.mean() > before.mean() + 0.05 and same.mean() > after.mean() + 0.05
    ok = ok and abs(np.median(ratio) - 1) < 0.05 and np.median(away) < 60
    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
