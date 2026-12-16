#!/usr/bin/env python3
"""Check on Mario's pose as read from the N64's display list (m64_runner --poses).

The imported model, placed part by part with those matrices and projected with the game's
own field of view, must cover what the N64 itself drew for Mario: the pixels whose depth
differs between the run that draws him and the run that does not. The control uses the
pose of a third of a second later.

    ladder_pose_check.py --rom build/gb/sm64view.gb --poses poses.bin --depth ZA --depth-nomario ZB
"""
import argparse
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L


def load_model(rom):
    b = open(rom, "rb").read()[6 * 0x4000:7 * 0x4000]
    nv, nt = b[0], b[1]
    v = np.frombuffer(b, "<i2", nv * 4, 4).reshape(nv, 4)
    part = np.frombuffer(b, np.uint8, nv * 8, 4).reshape(nv, 8)[:, 6]
    t = np.frombuffer(b, np.uint8, nt * 4, 4 + nv * 8).reshape(nt, 4)
    return v[:, :3].astype(float), part, t[:, :3]


def silhouette(verts, part, tris, pose, w, h):
    m = pose.reshape(20, 12).astype(float)
    r = m[part][:, :9].reshape(-1, 3, 3)
    cam = np.einsum("ni,nij->nj", verts, r) / 1024.0 + m[part][:, 9:]
    ty = math.tan(math.radians(22.5))
    z = np.maximum(cam[:, 2], 1.0)
    sx = (0.5 + 0.5 * cam[:, 0] / z / (ty * 4 / 3)) * w
    sy = (0.5 - 0.5 * cam[:, 1] / z / ty) * h
    im = Image.new("L", (w, h))
    d = ImageDraw.Draw(im)
    for a, b, c in tris:
        d.polygon([(sx[a], sy[a]), (sx[b], sy[b]), (sx[c], sy[c])], fill=255)
    return np.asarray(im) > 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--poses", required=True)
    ap.add_argument("--depth", required=True)
    ap.add_argument("--depth-nomario", required=True)
    ap.add_argument("--step", type=int, default=4)
    a = ap.parse_args()
    verts, part, tris = load_model(a.rom)
    raw = np.fromfile(a.poses, np.uint8).reshape(-1, 484)
    poses = raw[:, 4:].copy().view("<i2")
    same, later = [], []
    for k in range(0, len(raw) - 10, a.step):
        za = L.load_depth(os.path.join(a.depth, "%06d.z" % k))
        zb = L.load_depth(os.path.join(a.depth_nomario, "%06d.z" % k))
        body = za < zb - 1e-6
        if body.sum() < 200:
            continue
        h, w = body.shape
        for pose, out in ((poses[k], same), (poses[k + 10], later)):
            s = silhouette(verts, part, tris, pose, w, h)
            out.append((s & body).sum() / max(1, (s | body).sum()))
    same, later = np.array(same), np.array(later)
    print("model placed by the N64's matrices against the N64's own Mario (overlap / union, %d states): "
          "median %.3f, lowest tenth %.3f; with the pose of a third of a second later %.3f"
          % (len(same), np.median(same), np.percentile(same, 10), np.median(later)))
    ok = np.median(same) > 0.6 and np.median(same) > np.median(later) + 0.1
    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
