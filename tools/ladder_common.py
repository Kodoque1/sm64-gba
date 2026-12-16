"""Shared by the ladder's tools: the two consoles' pictures of one moment on one canvas.

Both consoles look from the same point in the same direction, with different fields of view:
  N64: the game's vertical field of view (45 degrees unless a cutscene changes it), 4:3 picture;
  GBA: the renderer's frustum, |x| <= 0.6 z and |y| <= 0.4 z, 3:2 picture.
The canvas is the part of the view both of them see.
"""
import math
import numpy as np
from PIL import Image

GBA_TX, GBA_TY = 0.6, 0.4


def n64_extent(fov_deg=45.0):
    ty = math.tan(math.radians(fov_deg) / 2)
    return ty * 4 / 3, ty


def canvas_extent(fov_deg=45.0):
    nx, ny = n64_extent(fov_deg)
    return min(nx, GBA_TX), min(ny, GBA_TY)


def sample_grid(cw, ch, ext, src_ext, sw, sh):
    """for each canvas pixel, the source pixel that looks in the same direction"""
    cx = (np.arange(cw) + 0.5) / cw * 2 - 1
    cy = (np.arange(ch) + 0.5) / ch * 2 - 1
    u = (cx * ext[0] / src_ext[0] * 0.5 + 0.5) * sw
    v = (cy * ext[1] / src_ext[1] * 0.5 + 0.5) * sh
    return np.clip(u.astype(int), 0, sw - 1), np.clip(v.astype(int), 0, sh - 1)


def load_index(path):
    """a GBA index picture (mgba_runner --mail-index): indices at render size, and the palette as RGB"""
    raw = open(path, "rb").read()
    nl = raw.index(b"\n")
    w, h = map(int, raw[:nl].split())
    idx = np.frombuffer(raw, np.uint8, w * h, nl + 1).reshape(h, w)
    pal = np.frombuffer(raw, "<u2", 256, nl + 1 + w * h).astype(int)
    rgb = np.stack([(pal & 31), (pal >> 5) & 31, (pal >> 10) & 31], 1)
    rgb = ((rgb << 3) | (rgb >> 2)).astype(np.uint8)
    return idx, rgb


def gba_screen_index(idx):
    """the index picture as the GBA's screen shows it: scaled to 240 x 160 by the BG2 affine registers"""
    h, w = idx.shape
    pa, pd = (w << 8) // 240, (h << 8) // 160
    return idx[((np.arange(160) * pd) >> 8)][:, (np.arange(240) * pa) >> 8]


# what a palette index of the view ROM (built with an import) says a pixel is
SKY, MARIO, SHADOW = 100, 101, 102   # level pixels: their distance band 0 (near) to 3 (far)


def classes(screen_idx):
    c = np.full(screen_idx.shape, SKY, np.uint8)
    lvl = screen_idx < 192
    c[lvl] = screen_idx[lvl] & 3
    c[(screen_idx >= 192) & (screen_idx < 224)] = MARIO
    c[screen_idx == 255] = SHADOW
    return c


def load_rgb(path):
    return np.asarray(Image.open(path).convert("RGB"))
