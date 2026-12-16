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
GB_TX, GB_TY = 0.625, 0.375          # the Game Boy view (gb/view.c): 160 x 96, focal length 128 pixels
N64_LINES_DRAWN = 224                # the game draws 224 of its 240 lines (8 blank above and below)
DMG = np.array([(155, 188, 15), (139, 172, 15), (48, 98, 48), (15, 56, 15)], np.uint8)  # its four shades, as its screen shows them


def canvas(with_gb=False, width=720, fov_deg=45.0):
    """the view all the consoles see: (half-extents, the N64's half-extents, canvas width, canvas height)"""
    ty = math.tan(math.radians(fov_deg) / 2)
    n64 = (ty * 4 / 3, ty)
    ext = (min(n64[0], GBA_TX), min(n64[1] * N64_LINES_DRAWN / 240.0, GBA_TY))
    if with_gb:
        ext = (min(ext[0], GB_TX), min(ext[1], GB_TY))
    return ext, n64, width, int(round(width * ext[1] / ext[0] / 2)) * 2


def load_gb(path):
    """a Game Boy picture (gb_runner, host_view): 96 x 160 shades, 0 light to 3 dark"""
    raw = open(path, "rb").read()
    return np.frombuffer(raw, np.uint8, 160 * 96, len(raw) - 160 * 96).reshape(96, 160)


def to_canvas(a, ext, src_ext, cw, ch):
    """a console's picture (any array, one entry per pixel) on the canvas, nearest pixel"""
    u, v = sample_grid(cw, ch, ext, src_ext, a.shape[1], a.shape[0])
    return a[v][:, u]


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


# ---------- the N64's depth (m64_runner --depth) ----------

# near and far planes of each level's camera, from its geo layout in the decompilation
# (GEO_CAMERA_FRUSTUM_WITH_FUNC(45, near, far, ...)); index = MailState.level
LEVEL_PLANES = {0: (100.0, 30000.0), 1: (100.0, 12800.0), 2: (100.0, 12800.0), 3: (100.0, 20000.0)}
STATE_BYTES = 100


def load_depth(path):
    """window depth per pixel, top row first: 0 at the near plane, 1 at the far plane or where nothing was drawn"""
    raw = open(path, "rb").read()
    a = raw.index(b"\n") + 1
    e = raw.index(b"\n", a) + 1
    w, h = map(int, raw[a:e].split())
    return np.frombuffer(raw, "<f4", w * h, e).reshape(h, w)


def depth_to_distance(z, level):
    """distance along the view direction, in the game's units; infinite where nothing was drawn"""
    near, far = LEVEL_PLANES[level]
    with np.errstate(divide="ignore"):
        d = far * near / (far - z.astype(np.float64) * (far - near))
    return np.where(z >= 1.0, np.inf, d)


def load_states(path):
    """the fields of each state the picture tools need"""
    import struct
    raw = open(path, "rb").read()
    out = []
    for k in range(len(raw) // STATE_BYTES):
        b = raw[STATE_BYTES * k:STATE_BYTES * (k + 1)]
        w, f = struct.unpack("<25i", b), struct.unpack("<25f", b)
        out.append(dict(level=w[0], gfx_pos=f[10:13], cam=w[19:22], cam_yaw=w[22] & 0xFFFF, cam_pitch=w[23] & 0xFFFF))
    return out


def view_distance(state, point):
    """distance of a point of the world from the camera, along the view direction"""
    y = state["cam_yaw"] * math.pi / 32768
    p = ((state["cam_pitch"] + 32768) % 65536 - 32768) * math.pi / 32768
    f = (-math.cos(p) * math.sin(y), -math.sin(p), -math.cos(p) * math.cos(y))
    return sum((point[i] - state["cam"][i]) * f[i] for i in range(3))


# ---------- where a pixel is in the level ----------

def camera_basis(state):
    """the camera of a state: position and the right, up and forward directions (world space)"""
    y = state["cam_yaw"] * math.pi / 32768
    p = ((state["cam_pitch"] + 32768) % 65536 - 32768) * math.pi / 32768
    f = np.array([-math.cos(p) * math.sin(y), -math.sin(p), -math.cos(p) * math.cos(y)])
    r = np.cross(f, [0.0, 1.0, 0.0])
    r /= np.linalg.norm(r)
    return np.array(state["cam"], float), r, np.cross(r, f), f


def unproject(dist, ext, basis):
    """world position of every pixel of a picture with half-extents ext, from its distance
    along the view direction (infinite: a point very far away in that direction)"""
    cam, r, u, f = basis
    h, w = dist.shape
    x = ((np.arange(w) + 0.5) / w * 2 - 1) * ext[0]
    y = -((np.arange(h) + 0.5) / h * 2 - 1) * ext[1]
    d = np.where(np.isfinite(dist), dist, 1e7)
    return cam + d[..., None] * (f + x[None, :, None] * r + y[:, None, None] * u)


def project(points, basis, ext):
    """where world points fall in a picture with half-extents ext: (across, down) as fractions
    of the picture, and the distance along the view direction"""
    cam, r, u, f = basis
    v = points - cam
    z = v @ f
    zs = np.where(np.abs(z) < 1e-6, 1e-6, z)
    return 0.5 + 0.5 * (v @ r) / zs / ext[0], 0.5 - 0.5 * (v @ u) / zs / ext[1], z
