#!/usr/bin/env python3
"""Which of Mario's 20 animated parts each of his display lists belongs to.

The N64 hands its graphics chip, for every part it draws, the part's matrix (model to view
space) and then the part's display list. This table lets the bridge (n64/m64_runner.c
--poses) recognise those display lists by address and so read Mario's pose as the N64 itself
computed it. Parts are numbered as in tools/gen_skeleton.py and the imported model.

    mario_parts.py --decomp sm64 --elf sm64/build/us/sm64.us.elf > build/n64/mario_parts.txt

Output lines: segmented address, part, 1 if it is the part's own list (0: a list drawn under
it, after nodes that may have turned or scaled it further).
"""
import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_skeleton as G

LAYOUTS = ["mario_geo_body", "mario_geo_medium_poly_body", "mario_geo_low_poly_body"]


def walk(nodes, parent, parts, dls, cur, own):
    for cmd, args, children in nodes:
        if cmd == "GEO_ANIMATED_PART":
            idx = len(parts)
            parts.append(parent)
            if args[4] != "NULL":
                dls.append((args[4], idx, 1))
            walk(children, idx, parts, dls, idx, 1)
        elif cmd == "GEO_SWITCH_CASE":
            if children:
                n0 = len(parts)
                walk([children[0]], parent, parts, dls, cur, own)
                for alt in children[1:]:  # the other cases stand for the same parts
                    walk([alt], parent, parts[:n0], dls, cur, own)
        else:
            turned = own and cmd not in ("GEO_ROTATION_NODE", "GEO_SCALE", "GEO_TRANSLATE_ROTATE", "GEO_ROTATE")
            if cmd.startswith("GEO_DISPLAY_LIST") or cmd.endswith("_WITH_DL"):
                if args and args[-1] != "NULL" and cur >= 0:
                    dls.append((args[-1], cur, 0))
            walk(children, parent, parts, dls, cur, 1 if turned else 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--decomp", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--nm", default="mips-linux-gnu-nm")
    a = ap.parse_args()
    syms = {}
    for line in subprocess.run([a.nm, a.elf], capture_output=True, text=True, check=True).stdout.splitlines():
        f = line.split()
        if len(f) == 3 and f[2].startswith("mario"):
            syms[f[2]] = int(f[0], 16) & 0xFFFFFFFF
    layouts = G.parse_layouts(open(os.path.join(a.decomp, "actors/mario/geo.inc.c")).read())
    seen = {}
    for name in LAYOUTS:
        parts, dls = [], []
        walk(G.build_tree(layouts, name), -1, parts, dls, -1, 1)
        if len(parts) != 20:
            sys.exit("mario_parts: %s has %d animated parts, expected 20" % (name, len(parts)))
        for dl, part, own in dls:
            if dl not in syms:
                sys.exit("mario_parts: %s not in %s" % (dl, a.elf))
            key = syms[dl]
            if key not in seen or own > seen[key][1]:
                seen[key] = (part, own)
    for addr in sorted(seen):
        print("0x%08x %d %d" % (addr, seen[addr][0], seen[addr][1]))


if __name__ == "__main__":
    main()
