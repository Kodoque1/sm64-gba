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

Two more rules, for the demo:
  --centre mario   the frontiers are distances from Mario, in the level, not from the camera:
                   he carries a bubble of N64 through a GBA ring and a Game Boy world. One arc
                   over the video: all N64, the bubble closes in, breathes, and at the end
                   closes on Mario altogether until everything is the Game Boy's.
  --gb-memory live (with --gb-timing, gb_runner's frames per picture)
                   the Game Boy's part of the level is shown as the Game Boy last drew it. One
                   Game Boy, as slow as it is: it starts a picture, finishes it seconds later,
                   and only then starts the next, of the moment it is then. Each of its
                   pictures is carried to the present view point by point (every pixel's place
                   in the level is known from the N64's depth), so the level stays put and what
                   moved since, Mario, stays where the Game Boy saw him. Where it has not looked
                   yet, nothing is shown.
  --gb-memory N    the same with every picture shown N game frames late: as many Game Boys as
                   it takes, taking turns.

  --gb-ghost each|live|N (with --gb-timing)
                   the level stays in the present on every console; only Mario is shown as
                   late as the Game Boy is. Its Mario of an earlier moment (the pixels that
                   differ between its two pictures of that moment) is stood up where he stood
                   then, as a cut-out facing the present camera, sized by distance and hidden
                   by whatever the N64's depth says is in front of that spot now.
                   each: every moment's picture, shown when it was finished (about 7 s later;
                         it takes as many Game Boys as that is frames, taking turns);
                   live: one Game Boy: each picture it manages to finish leaves its Mario
                         standing in the level;  N: every picture, N game frames late.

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
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ladder_common as L

EXT = N64_EXT = None  # the canvas (set in main: it depends on which consoles take part)
CW = CH = 0
BAR = 20              # the strip under the picture
CAPTION_FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"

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
UNSEEN = (15, 56, 15)   # where the Game Boy has not looked yet: its darkest shade
MEMORY_SOURCES = 8      # how many of its past pictures are searched, newest first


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


def upsample(x):
    return np.repeat(np.repeat(x, 2, axis=0), 2, axis=1)[:CH, :CW]


_sources = {}


def gb_source(s, a, states):
    """a past Game Boy picture, the N64's distances of that moment, and that moment's camera"""
    if s not in _sources:
        if len(_sources) > 2 * MEMORY_SOURCES:
            _sources.pop(next(iter(_sources)))
        zb = L.load_depth(os.path.join(a.depth_nomario, "%06d.z" % s))
        _sources[s] = (L.DMG[L.load_gb(os.path.join(a.gb, "%06d.pgm" % s))],
                       L.depth_to_distance(zb, states[s]["level"]).astype(np.float32), L.camera_basis(states[s]))
    return _sources[s]


def gb_memory(points, sources, a, states):
    """for each point of the level in view now, what the Game Boy last showed there"""
    h, w = points.shape[:2]
    out = np.empty((h, w, 3), np.uint8)
    out[:] = UNSEEN
    todo = np.ones((h, w), bool)
    for s in sources:
        pic, seen, basis = gb_source(s, a, states)
        u, v, z = L.project(points, basis, (L.GB_TX, L.GB_TY))
        un, vn, _ = L.project(points, basis, N64_EXT)
        ok = todo & (z > 32) & (u >= 0) & (u < 1) & (v >= 0) & (v < 1) & (un >= 0) & (un < 1) & (vn >= 0) & (vn < 1)
        sh, sw = seen.shape
        then = seen[np.clip((vn * sh).astype(int), 0, sh - 1), np.clip((un * sw).astype(int), 0, sw - 1)]
        ok &= z <= then * 1.04 + 15   # it was not hidden behind something at that moment
        out[ok] = pic[np.clip((v * 96).astype(int), 0, 95), np.clip((u * 160).astype(int), 0, 159)][ok]
        todo &= ~ok
    return out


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
    rule = f.get("rule", f["dist"])  # the distance the frontiers cut: from the camera, or from Mario
    gba_owns = beyond(rule, t1, dither, pattern)
    gb_owns = beyond(rule, t2, dither, pattern) if with_gb else None
    m = f["mario_dist"]
    mario = "E" if with_gb and m > t2 else "G" if m > t1 else "N"
    if mario == "E" and f.get("memory"):
        mario = "G"  # the Game Boy's side is the past; Mario now is not in it
    return finish(f, gba_owns, gb_owns, mario)


def place_and_memory(f, k, a, states, sources):
    """the two demo rules, both from where each pixel is in the level (at half the canvas's resolution)"""
    half = f["dist"][::2, ::2]
    points = L.unproject(half, EXT, L.camera_basis(states[k]))
    if a.centre == "mario":
        p = states[k]["gfx_pos"]
        away = np.linalg.norm(points - np.array([p[0], p[1] + 60.0, p[2]]), axis=2).astype(np.float32)
        away[~np.isfinite(half)] = np.inf
        f["rule"] = upsample(away)
        f["mario_dist"] = 80.0  # he is the N64's until the bubble is smaller than he is
    if sources is not None:
        f["EH"] = upsample(gb_memory(points, sources, a, states))
        f["memory"] = True


def gb_ghosts(img, f, k, a, states, sources):
    """stand the Game Boy's Mario of each source moment where he stood then; returns how many are in view"""
    now = L.camera_basis(states[k])
    todo = []
    for s in sources:
        p = states[s]["gfx_pos"]
        spot = np.array([p[0], p[1] + 60.0, p[2]])
        un, vn, zn = L.project(spot, now, EXT)
        if zn > 32:
            todo.append((float(zn), s, spot, float(un), float(vn)))
    shown = 0
    for zn, s, spot, un, vn in sorted(todo, reverse=True):  # far to near
        e = L.load_gb(os.path.join(a.gb, "%06d.pgm" % s))
        mask = e != L.load_gb(os.path.join(a.gb_nomario, "%06d.pgm" % s))
        if mask.sum() < 4:
            continue
        us, vs, zs = L.project(spot, L.camera_basis(states[s]), (L.GB_TX, L.GB_TY))
        scale = L.GB_TX * CW / (160.0 * EXT[0]) * float(zs) / zn  # canvas pixels per Game Boy pixel
        ys, xs = np.nonzero(mask)
        x0 = int(max(0, un * CW + (xs.min() - us * 160) * scale - 1))
        x1 = int(min(CW, un * CW + (xs.max() + 1 - us * 160) * scale + 1))
        y0 = int(max(0, vn * CH + (ys.min() - vs * 96) * scale - 1))
        y1 = int(min(CH, vn * CH + (ys.max() + 1 - vs * 96) * scale + 1))
        if x1 <= x0 or y1 <= y0:
            continue
        gx = np.floor(us * 160 + (np.arange(x0, x1) + 0.5 - un * CW) / scale).astype(int)
        gy = np.floor(vs * 96 + (np.arange(y0, y1) + 0.5 - vn * CH) / scale).astype(int)
        ok = ((gx >= 0) & (gx < 160))[None, :] & ((gy >= 0) & (gy < 96))[:, None]
        gxc, gyc = np.clip(gx, 0, 159), np.clip(gy, 0, 95)
        ok &= mask[gyc][:, gxc] & (f["dist"][y0:y1, x0:x1] >= zn * 0.97 - 20)  # nothing in front of that spot now
        img[y0:y1, x0:x1][ok] = L.DMG[e[gyc][:, gxc]][ok]
        shown += bool(ok.any())
    return shown


def bubble(k, count):
    """The N64 bubble's radius at frame k of the demo, one arc over the whole video: all N64
    for a moment; the bubble closes in on Mario; it breathes between 380 and 950 units; at
    the end it closes on him altogether (he goes to the GBA, then to the Game Boy with the
    rest), and the last second and a half are all Game Boy."""
    t, total = k / 30.0, count / 30.0

    def breathing(x):
        return 380.0 * (950.0 / 380.0) ** (0.5 - 0.5 * math.cos(2 * math.pi * (x - 5.0) / 8.0))
    if t < 1.5:
        return math.inf
    if t < 5.0:
        return 6000.0 * (380.0 / 6000.0) ** ((t - 1.5) / 3.5)
    if t < total - 7.5:
        return breathing(t)
    if t < total - 1.5:
        return breathing(total - 7.5) * (12.0 / breathing(total - 7.5)) ** ((t - (total - 7.5)) / 6.0)
    return 0.0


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


_font = None


def captioned(img, caption):
    """the picture with one sentence under it"""
    global _font
    if _font is None:
        try:
            _font = ImageFont.truetype(CAPTION_FONT, 13)
        except OSError:
            _font = ImageFont.load_default()
    bar = 26
    im = Image.new("RGB", (CW, CH + bar))
    im.paste(Image.fromarray(img), (0, 0))
    d = ImageDraw.Draw(im)
    d.text(((CW - d.textlength(caption, font=_font)) / 2, CH + 5), caption, fill=(235, 235, 235), font=_font)
    return im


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


_a = _states = _cuts = _pattern = _memory = _ghosts = _timeline = None


def ghost_schedule(a, states, cuts):
    """per frame, the moments whose Game Boy Mario is standing in the level, or None without --gb-ghost"""
    if not a.gb_ghost or not a.gb:
        return None
    took = {int(l.split()[0]): int(l.split()[1]) for l in open(a.gb_timing) if l.strip()} if a.gb_timing else {}
    out = [[] for _ in states]
    for c0, c1 in zip(cuts[:-1], cuts[1:]):
        if a.gb_ghost == "live":   # one Game Boy: a picture, then the next of the moment it is then
            t, pics = float(c0), []
            while t < c1 and int(math.ceil(t)) < c1:
                s = int(math.ceil(t))
                t = s + took[s] / 59.73 * 30.0
                pics.append((s, t))
            for k in range(c0, c1):
                out[k] = [s for s, done in pics if done <= k]
        else:                      # every moment's picture, each shown once it was finished
            late = (lambda s: took[s] / 59.73 * 30.0) if a.gb_ghost == "each" else (lambda s: float(a.gb_ghost))
            s = c0 - 1
            for k in range(c0, c1):
                while s + 1 < c1 and (s + 1) + late(s + 1) <= k:
                    s += 1
                out[k] = [s] if s >= c0 else []
    return out


def gb_schedule(a, states, cuts):
    """per frame, the Game Boy pictures that exist by then (newest first), or None without --gb-memory"""
    if not a.gb_memory or not a.gb:
        return None
    out = [[] for _ in states]
    for c0, c1 in zip(cuts[:-1], cuts[1:]):
        if a.gb_memory == "live":
            took = {int(l.split()[0]): int(l.split()[1]) for l in open(a.gb_timing) if l.strip()}
            pics, t = [], float(c0)
            while t < c1:
                s = int(math.ceil(t))
                if s >= c1:
                    break
                t = s + took[s] / 59.73 * 30.0  # Game Boy frames to game frames
                pics.append((s, t))
            for k in range(c0, c1):
                out[k] = [s for s, done in pics if done <= k][-MEMORY_SOURCES:][::-1]
        else:
            for k in range(c0 + int(a.gb_memory), c1):  # the newest picture that is ready, and one per second before it
                out[k] = [x for x in range(k - int(a.gb_memory), c0 - 1, -30)][:MEMORY_SOURCES]
    return out


def demo_text(t, sources, k, a):
    text = (frontier_text(t, True) if a.centre != "mario" or t == math.inf or t <= 0 else
            "N64 within %d units of Mario, GBA to %d, Game Boy beyond" % (round(t), round(t * RATIO)))
    if sources is not None:
        text += "  |  Game Boy: " + ("as of %.1f s ago" % ((k - sources[0]) / 30.0) if sources else "nothing drawn yet")
    return text


def render(j):
    """frame j of the video: the state the timeline puts there"""
    a = _a
    k = _timeline[j]
    seg = max(i for i in range(len(_cuts) - 1) if _cuts[i] <= k)
    if a.steps:
        pos = (k - _cuts[seg]) / max(1, _cuts[seg + 1] - _cuts[seg])
        stage = STAGES[min(len(STAGES) - 1, int(pos * len(STAGES)))]
        img, share = compose_steps(load_frame(k, a), stage)
        im = strip(img, steps_text(stage))
    else:
        gb = bool(a.gb)
        far = L.LEVEL_PLANES[_states[k]["level"]][1]
        t = bubble(j, len(_states)) if a.centre == "mario" else sweep_at(k - _cuts[seg], far, gb)
        f = load_frame(k, a, _states[k])
        sources = _memory[k] if _memory is not None else None
        if a.centre == "mario" or sources is not None:
            place_and_memory(f, k, a, _states, sources)
        img, share = compose_frontier(f, t, gb, a.dither, _pattern)
        ghosts = _ghosts[k] if _ghosts is not None else None
        if ghosts:
            gb_ghosts(img, f, k, a, _states, ghosts)
        if a.caption:
            im = captioned(img, a.caption)
        elif a.centre == "mario" or sources is not None or ghosts is not None:
            text = demo_text(t, sources, k, a)
            if ghosts is not None:
                text += "  |  Game Boy's Mario: " + ("none finished yet" if not ghosts else
                                                      "%d finished, left where they stood" % len(ghosts) if a.gb_ghost == "live"
                                                      else "%.1f s ago" % ((k - ghosts[0]) / 30.0))
            im = strip(img, text)
        else:
            im = strip(img, frontier_text(t, gb), frontiers(t, gb) + (f["mario_dist"], far))
    im.save(os.path.join(a.out, "%06d.jpg" % j), quality=92)
    return share


def main():
    global _a, _states, _cuts, _pattern, _memory, _ghosts, _timeline, EXT, N64_EXT, CW, CH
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
    ap.add_argument("--centre", choices=["camera", "mario"], default="camera", help="what the frontiers are distances from")
    ap.add_argument("--gb-memory", help="'live' or a delay in game frames: show the Game Boy's side as it last drew it")
    ap.add_argument("--gb-timing", help="gb_runner's output (frames per picture), for 'live' and 'each'")
    ap.add_argument("--gb-ghost", help="'each', 'live' or a delay in game frames: the Game Boy's Mario, as late as it is")
    ap.add_argument("--dither", type=float, default=0.5,
                    help="width of a frontier's band, in octaves of distance (0: hard frontiers)")
    ap.add_argument("--stills", help="six pictures of the state given by --still-state, side by side")
    ap.add_argument("--still-state", type=int, default=120)
    ap.add_argument("--video")
    ap.add_argument("--caption", help="one sentence under the picture instead of the rule's description")
    ap.add_argument("--audio", help="the game's sound (m64_runner --audio), put under the video with --audio-index")
    ap.add_argument("--audio-index")
    ap.add_argument("--order", help="the levels' stretches of the state stream in this order in the video, e.g. 1,0")
    ap.add_argument("--frames", help="render only these states (comma separated) into --out, as the video would show them")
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
    stretches = [list(range(c0, c1)) for c0, c1 in zip(_cuts[:-1], _cuts[1:])]
    _timeline = [k for i in ([int(x) for x in a.order.split(",")] if a.order else range(len(stretches))) for k in stretches[i]]
    _ghosts = ghost_schedule(a, states, _cuts)
    _memory = gb_schedule(a, states, _cuts)
    if _memory is not None and a.gb_memory == "live":
        made = sorted({s for per in _memory for s in per})
        print("one Game Boy, live: %d pictures in %d game frames (states %s)" % (len(made), count, " ".join(map(str, made))))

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

    if a.frames:
        for k in a.frames.split(","):
            render(_timeline.index(int(k)))

    if a.video:
        with multiprocessing.Pool() as pool:
            share = np.array(pool.map(render, range(len(_timeline)), chunksize=16))
        sound = []
        if a.audio and a.audio_index:
            # each state's sound, in the video's order; 5 ms of fade where the order jumps
            lines = [l.split() for l in open(a.audio_index)]
            rate = int(lines[0][1])
            spans = [(int(l[0]) // 4, int(l[1]) // 4) for l in lines[1:] if len(l) == 2]
            pcm = np.fromfile(a.audio, "<i2").reshape(-1, 2)
            parts, j = [], 0
            while j < len(_timeline):
                e = j
                while e + 1 < len(_timeline) and _timeline[e + 1] == _timeline[e] + 1 and _timeline[e + 1] < len(spans):
                    e += 1
                part = pcm[spans[_timeline[j]][0]:spans[_timeline[e]][1]].astype(np.float32)
                n = min(len(part) // 2, rate // 200)
                ramp = np.linspace(0, 1, n, dtype=np.float32)[:, None]
                part[:n] *= ramp
                part[len(part) - n:] *= ramp[::-1]
                parts.append(part)
                j = e + 1
            wav = os.path.join(a.out, "sound.raw")
            np.concatenate(parts).astype("<i2").tofile(wav)
            sound = ["-f", "s16le", "-ar", str(rate), "-ac", "2", "-i", wav]
            print("sound: %.2f s for %.2f s of picture" % (sum(len(p) for p in parts) / rate, len(_timeline) / 30.0))
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", "30", "-i", os.path.join(a.out, "%06d.jpg")] + sound
                       + ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "18"] + (["-c:a", "aac", "-b:a", "192k"] if sound else [])
                       + [a.video], check=True)
        print("%d frames; mean share of the picture: N64 %.2f, GBA %.2f, Game Boy %.2f" % ((count,) + tuple(share.mean(axis=0))))


if __name__ == "__main__":
    main()
