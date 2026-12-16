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

A hundred bytes of state at a fixed address in work RAM (after a 32-byte header): level, Mario's position,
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

### The N64 end (`make ladder-gba ROM=...`)

The real game runs on mupen64plus, headless, from the owner's ROM (US release,
SHA-1 checked against the decompilation's). Three small pieces in `n64/`:

- `m64_video.c`, a video plugin that draws nothing: each time the game hands a
  display list to the graphics chip, it calls a hook and reports the list as
  drawn. That moment is when a frame's state is complete.
- `m64_input.c`, one controller whose buttons the runner sets from a script.
- `m64_runner.c` reads, at each display list, the level, Mario, his object's
  animation and the game's own camera from the emulated memory, and writes
  one mailbox state per game frame spent in a level the GBA can draw.

Addresses come from the decompilation: `tools/n64_addrs.py` takes the five
variables from the link map of a decomp build that matches the ROM, and
`n64/offsets.c` prints the field offsets from the decomp's headers. The camera
is the game's (position and the point it looks at), turned into the
renderer's yaw and pitch.

With no input the game plays its own demos. In the first 5000 game frames it
visits Whomp's Fortress and Cool Cool Mountain: **1555 states, which the GBA
view ROM draws at 30 a second (2 VBlanks each; the two level loads take 55
and 94).** Two runs of the emulator give byte-identical state streams.
For four of those moments I also took the N64's own picture, from a separate
run of the stock emulator with a stock video plugin at the same frame number:
same place, same pose, same camera in both. That comparison was done by eye
on four frames; it is not an automatic check yet.

What the pictures show the GBA does not have: objects, coins, water, the HUD,
textures. Its field of view is a little wider than the game's.

### The router, first version (`make ladder-route ROM=...`)

Chosen by the owner for the in-between: every pixel of a mixed picture comes
from a real console, and what moves is who owns what. `tools/ladder_route.py`
draws nothing; it picks, pixel by pixel, between the N64 emulator's picture
and the GBA emulator's picture of the same moment.

- **Two pictures per console**, with and without Mario. On the GBA a flag in
  the state says "do not draw Mario". On the N64 his model's scale is set to
  zero and his shadow made transparent in the game's memory each frame, which
  leaves the simulation alone: the two N64 runs write byte-identical states
  (the target fails otherwise). A first attempt that marked his object
  inactive stopped his animation and changed the game; that is why the check
  is there.
- **What a console draws for Mario**: on the N64, the pixels that differ
  between its two pictures; on the GBA, the pixels whose palette index is
  Mario's or the shadow's.
- **What a background pixel is**: the GBA's palette index says sky or level,
  and for the level one of four distance bands. The N64 has no such labels
  yet, so the GBA's labels are used for both.
- **Same view**: the N64's pictures are taken in the same run as the states
  (`m64_runner --shots`, our video plugin passing every call on to the stock
  one). The picture that shows a state is on screen one video interrupt after
  the state was read; that offset was found by aligning Mario's cap between
  the consoles over 60 frames (mean distance 5.8 pixels on a 480-wide canvas
  at the right offset, 9 or more at its neighbours). Fields of view: the game
  reports 45 degrees for all 1555 states and draws 224 of its 240 lines; the
  GBA's frustum is fixed; the canvas is what both see.
- **Stages** in the test video, per level: all N64; sky from the GBA; plus the
  far level; plus the near level (the N64's Mario in the GBA's world); all
  GBA; then only Mario from the GBA in the N64's world.

### The router, second version: a frontier that moves (same target)

The six stages above are cuts. The owner asked for the handover to be
continuous, so the frontier is now a distance from the camera: whatever is
farther is the GBA's, whatever is nearer is the N64's, and the distance sweeps
from beyond the far plane to the camera and back (evenly in the logarithm of
distance, 5.2 s each way). The stages remain as `ladder_route.py --steps`.

- **Where the distance comes from**: the N64 emulator's depth buffer, read
  with `glReadPixels` right after the stock plugin has drawn a state's display
  list (`m64_runner --depth`, a second hook in our plugin). The game clears
  its depth at the start of every list, so the buffer holds that frame only.
  Window depth becomes a distance with the level's near and far planes, taken
  from its geo layout (`LEVEL_PLANES` in `tools/ladder_common.py`).
- **Checked before use** (`tools/ladder_depth_check.py`, part of the target),
  on the 1552 states where Mario is on screen:
  - same moment as the colour picture: Mario's silhouette in depth (run with
    him against run without) lies 97.2% inside his silhouette in colour for
    the same state, 84.2% and 84.1% for the states before and after;
  - right distance: on Mario, distance from depth over the distance the
    state gives from camera to Mario: median 0.985, 5% to 95% 0.966 to 1.020
    (the depth sees his near side, the state his middle).
  The colour silhouette fails during fades between levels (states 599 to 607:
  everything is black); the depth one does not, so the router uses both.
- **One label for both consoles**: the mask is the N64's, at the N64's
  resolution. That removed the jagged edge the first version had where the
  GBA's sky met N64 geometry. The GBA's picture is still its own: where its
  silhouettes differ from the N64's by a few pixels, that shows inside its
  side of the frontier.
- **Mario** changes console as a whole, when the frontier passes the median
  distance of his pixels. So does nothing else yet: the GBA draws no objects.
- **The frontier is dithered** (`--dither W`, default 0.5): it is a band W
  octaves of distance wide in which the two consoles alternate in a 4 x 4
  ordered pattern whose cells are the GBA's pixels. Each pixel is still one
  console's. A wall facing the camera then dissolves instead of flipping.
  The owner compared this with a hard frontier (`make ladder-route DITHER=0`)
  and chose the dithered one for the demo video: more pleasing to the eye.
- The sky is at no distance, so it changes hands in one frame when the
  frontier leaves the far plane (or dissolves over the band with `--dither`).

Seen in the pictures, not fixed: the N64's HUD is cut wherever the GBA owns
the pixel behind it (the HUD is not a class yet; `--no-hud` removes only part
of it); objects, coins and water exist only on the N64 and vanish with the
region they are in; the cap alignment leaves a bias of about 4 pixels that I
have not explained (model difference or registration).

## What does not exist yet

- **Labels from the N64 side beyond distance** (which of its pixels are sky,
  level, which object): they need our own reading of the game's display lists.
- **Ownership per object**: the N64's objects (trees, coins, snowmen) vanish
  when the frontier passes them, because the GBA draws none.
- **A check of the bridge.** Nothing compares the two consoles automatically.
  A candidate: Mario's screen position in both pictures.
- **Other moments of the game.** Only the game's own demos have been run. The
  runner takes a controller script (`--keys`), not yet used to reach a level.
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

    make ladder-gba ROM=your.z64 MAP=sm64/build/us/sm64.us.map   # N64 -> states -> GBA -> build/n64/gba.mp4
    make ladder-route ROM=your.z64 MAP=...                       # both consoles in one picture -> build/n64/route.mp4
    make view            # build/demo/sm64view.gba
    make view-check      # the check above (about two minutes)
    ./build/mgba_runner build/demo/sm64demo.gba --keys demo/keys/view_check.keys --frames 2880 \
        --mail-record states.bin --mail-capture frames/      # record a state stream and its pictures
    ./build/mgba_runner build/demo/sm64view.gba --mail-play states.bin --mail-capture frames/
