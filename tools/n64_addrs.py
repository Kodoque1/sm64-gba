#!/usr/bin/env python3
"""Where the game keeps what the ladder reads: addresses from the decompilation's link map
(the map of a build that matches the user's ROM), plus the field offsets and level numbers
printed by build/n64/offsets (n64/offsets.c, compiled against the decompilation's headers).

    n64_addrs.py --map sm64/build/us/sm64.us.map --offsets build/n64/offsets > build/n64/us.addrs
"""
import argparse
import re
import subprocess
import sys

SYMBOLS = ["gMarioStates", "gMarioObject", "gLakituState", "gCurrLevelNum", "gGlobalTimer", "sFOVState", "gHudDisplay"]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--map", required=True)
    ap.add_argument("--offsets", required=True)
    a = ap.parse_args()
    text = open(a.map, errors="replace").read()
    sys.stdout.write(subprocess.run([a.offsets], capture_output=True, text=True, check=True).stdout)
    for name in SYMBOLS:
        m = re.search(r"^\s+0x([0-9a-fA-F]{8,16})\s+%s\s*$" % re.escape(name), text, re.M)
        if not m:
            sys.exit("n64_addrs: %s not in %s" % (name, a.map))
        print("%s 0x%08x" % (name, int(m.group(1), 16) & 0xFFFFFFFF))


if __name__ == "__main__":
    main()
