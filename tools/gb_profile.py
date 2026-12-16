#!/usr/bin/env python3
"""Where the Game Boy view ROM spends its instructions.

    gb_profile.py HISTOGRAM MAP [MAP...]

HISTOGRAM: gb_runner --profile (instructions executed per address). MAP: the linker's map
of a build whose functions are all global (make gb-profile builds one with -Dstatic=).
"""
import re
import sys

import numpy as np

hist = np.fromfile(sys.argv[1], "<u4")
syms = []
for path in sys.argv[2:]:
    for m in re.finditer(r"^\s+([0-9A-Fa-f]{8})\s+(_\w+|\.\w+|\w+)", open(path).read(), re.M):
        a = int(m.group(1), 16)
        if 0x150 <= a < 0x8000 and not m.group(2).startswith(("s__", "l__", ".__")):
            syms.append((a, m.group(2)))
syms = sorted(set(syms))
total = hist.sum()
rows = []
for i, (a, name) in enumerate(syms):
    end = syms[i + 1][0] if i + 1 < len(syms) else 0x8000
    n = int(hist[a:end].sum())
    if n:
        rows.append((n, name))
print("%d instructions" % total)
for n, name in sorted(rows, reverse=True)[:24]:
    print("%5.1f%%  %s" % (100.0 * n / total, name))
