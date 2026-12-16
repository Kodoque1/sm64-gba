# The ladder (work in progress, branch `ladder`)

One moment of Super Mario 64, drawn by a line of Nintendo consoles, each a
real machine running real code, with the picture degrading gradually from one
to the next. The result is meant to be a demo video; nothing is hosted.

This file is the design and the state of the work. Written by Claude Fable 5.2
(Anthropic's model); where it says "I", that is the model.

## Design, as decided with the repository's owner (2026-12-16)

1. **Own ROM.** Whoever builds this provides their own copy of the game. No
   Nintendo data is in this repository or shipped by it.
2. **The decompilation is the key.** It says where Mario, the camera and the
   level are in the game's memory. (It is a matching decompilation, not a
   clean-room rewrite; as before, nothing compiled from it is distributed.)
3. **The game runs on an N64 emulator.** One simulation only: the real game.
4. **Every other stop is real code on that console's emulator**, drawing the
   state it is handed, at the speed that console manages. Frame rate is one of
   the rungs.
5. **Between two stops, gradual degradation**: a renderer of our own applies
   the sacrifices one at a time. It is used for the transitions only.
6. **Nintendo consoles only, N64 at the top**: N64, DS, GBA, SNES with the
   Super FX chip, Game Boy, NES.
7. **Offline**: people get the repository and build it.

How the pieces fit: a bridge reads each frame's state from the N64 emulator's
memory and writes it into a mailbox in the next emulator's memory; that
console's ROM draws it and acknowledges.

## What exists

### The mailbox (`demo/mailbox.h`)

Ninety-six bytes at a fixed address in work RAM: level, Mario's position,
facing, action, forward speed and floor height, his object's drawing position
and angles, the animation and its frame, the camera, the game's frame counter,
and optionally the quality step. Every field is 32 bits; floats travel as bit
patterns. The writer fills it and increments `seq`; a view ROM answers with
`ack = seq` once that state's picture is on screen, with the VBlanks it took.

### The GBA view ROM (`make view` -> `build/demo/sm64view.gba`)

The demo's renderer with nothing moving Mario: `demo/demo_main.c` built with
`-DDEMO_VIEW` waits for a state, applies it (`mail_apply`), draws, flips and
acknowledges. The game's movement code is still linked in this build but is
never called; the terrain loader and the animation loader are still used.

### The check (`make view-check`)

1. The full demo plays the tour in mGBA with the HUD off. When run in an
   emulator with debug output on, it writes the state of every frame it shows
   into the mailbox (`mail_capture`); the runner records them
   (`mgba_runner --mail-record`) with a hash of each picture.
2. The view ROM is handed those states one by one (`--mail-play`) and the
   runner hashes the picture that shows each.
3. Every state must give the same picture in both.
4. Control: one camera yaw changed by 32 units in one state must change that
   picture and no other.

Result on this commit: **1228 states over the four levels and three quality
steps, every picture identical; the control changes exactly one picture.**
With the game no longer running on the GBA, a state takes 1.26 VBlanks on
average from arrival to picture (2 at most) when the quality step is the one
the full demo had chosen.

Two things the check found while it was being built, both fixed:
- after a level change the view ROM drew into the page that was on screen;
- after a respawn the game's `animID` is -1 for one frame while the old
  animation is still the one drawn, so the state names the animation that is
  loaded, not `animID`.

The existing checks are unchanged by this work (`make demo-check`: 683 frames
bit-identical, same tour figures).

## What does not exist yet

- **The bridge from an N64 emulator.** No emulator is chosen. It has to be
  scriptable and expose memory. The state is read at the decompilation's
  addresses for the ROM version in use; the camera comes from the game's own
  camera instead of the demo's follow camera. Until then, states come from the
  full demo (as in the check) or from the host harness.
  I cannot run this part in my cloud session: it has no ROM.
- **The other stops**: renderers for the Game Boy (next), DS, NES and SNES.
  Each is a ROM that reads the same state and draws it. Rough expectations,
  not measured: Game Boy four shades, wireframe or a few dithered triangles,
  a few frames a second; NES wireframe; DS textured triangles on its 3D
  hardware; SNES a few hundred flat triangles (the Super FX chip is programmed
  in its own assembly, so it comes last).
- **The transition renderer** and the video.
- **Levels and objects**: the GBA draws four levels, Mario, no objects. A
  state from another level cannot be drawn yet.
- The view ROM still contains the unused movement code; a renderer-only link
  would free memory and cycles.

## Commands

    make view            # build/demo/sm64view.gba
    make view-check      # the check above (about two minutes)
    ./build/mgba_runner build/demo/sm64demo.gba --keys demo/keys/view_check.keys --frames 2880 \
        --mail-record states.bin --mail-capture frames/      # record a state stream and its pictures
    ./build/mgba_runner build/demo/sm64view.gba --mail-play states.bin --mail-capture frames/
