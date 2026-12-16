#!/usr/bin/env python3
"""Where the Game Boy view ROM's code ended up (from the linker's map).

gb/home.c switches the cartridge's upper 16 KB to a level's bank, so it must
itself sit below 0x4000; everything else must end below 0x8000 (bank 1).
"""
import re
import sys

text = open(sys.argv[1]).read()
syms = {m.group(2): int(m.group(1), 16) for m in re.finditer(r"^\s+([0-9A-Fa-f]{4,8})\s+(\S+)", text, re.M)}
home = max(syms.get("_lv_copy", 0), syms.get("_vram_blit", 0))
end = max((syms[k] + syms.get("l_" + k[2:], 0)) for k in syms if k in ("s__CODE", "s__HOME", "s__INITIALIZER", "s__GSINIT", "s__GSFINAL"))
ram = max((syms[k] + syms.get("l_" + k[2:], 0)) for k in syms if k in ("s__DATA", "s__INITIALIZED", "s__BSS"))
print("gb map: bank switch helpers at 0x%04x, code and tables end at 0x%04x, work RAM used up to 0x%04x" % (home, end, ram))
if not (0 < home < 0x3F00) or end > 0x8000 or ram > 0xDE00:
    sys.exit("gb map: does not fit")
