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

### The Game Boy rung (`gb/`, `make gb-view`, `make ladder-route3`)

A third console, beyond the GBA: `build/gb/sm64view.gb`, a 128 KB MBC5
cartridge (32 KB of RAM) built with SDCC that only draws. Same contract as the GBA view: the
state arrives in the mailbox (at 0xC000, the bottom of work RAM; same layout),
the ROM draws it and answers with `ack`.

- **What it draws**: the same imported level mesh as the GBA (488 to 670
  vertices, 636 to 1058 triangles per level), one level per ROM bank, packed
  by `gb/gb_pack.c` from `build/import/import_data.c`. Nothing of it is in
  the repository; `*.gb` is ignored like `*.gba`.
- **Picture**: 160 x 96 pixels (20 x 12 tiles, dark bars above and below), 4
  shades. A level's colours become 13 grey levels (the 4 shades and 2 x 2
  ordered dither between them), each level's own colours spread over all of
  them: half by lightness within the level's range, half by rank among its
  triangles (added for the demo: by lightness alone, the snow level came out
  as one pale shade); the lightest is never given to the ground.
- **How, on an 8-bit CPU** (`gb/view.c`): frustum |x| <= 5/8 z, |y| <= 3/8 z,
  so the focal length is 128 pixels and projecting is an 8-step division;
  rotations by sines of 8 fractional bits; every polygon clipped to the
  frustum in camera space, so screen coordinates are whole pixels in a byte;
  256 depth buckets, far to near (no depth buffer); spans filled 8 pixels at
  a time into a back buffer in cartridge RAM that already has the tiles'
  format; then copied to video RAM in the gaps when it is writable.
- **Mario** is the imported low-poly model (136 vertices, 212 triangles, in
  its own ROM bank), drawn after the level, so he is never hidden by what is
  in front of him. The Game Boy animates nothing: see "Mario's pose" below.
- **The compiler** (SDCC 4.2.0) dies on two constructs, worked around in
  `main`: a write to address 0, and the address of a member of a struct at a
  constant address.

Checks (`tools/ladder_gb_check.py`, part of `make ladder-route3`), on the 1555
states of the N64's demos, each drawn with and without Mario:

- **The emulated ROM draws what its C says.** The same `gb/view.c` built for
  the host (`gb/host_view.c`) gives the same picture as the emulator's screen
  for all 3110. The runner also compares each screen with the ROM's back
  buffer: 0 differ.
- **Same view as the GBA.** Where the GBA shows a fair amount of sky (422 of
  the states sampled), the Game Boy's sky and the GBA's overlap 0.969 of
  their union (median; lowest tenth 0.940); against the GBA's picture a third
  of a second later, 0.810. Where the GBA has no sky, the Game Boy leaves
  0.09% of the picture uncovered on average (worst state 3.49%): pinholes at
  T-junctions that widening the spans by a pixel does not close.
- **Mario's place.** His centre on the Game Boy against the GBA's Mario, on
  the 720-wide canvas: sideways median -1.9 pixels (2.3 in size), up and down -2.3, apart 4.0; against the GBA's picture a third of a second later, 15.1. (With the first version's stand-in, two boxes
  at his position, they were 12.3 pixels apart, 18.3 for the control.)
- **Time.** The Game Boy needs 428 of its frames per picture on average, 541 at worst: 7.2 s and 9.1 s (349 and 460 without Mario). It is a slide show, and the video hides that: each state
  gets one picture however long it took.

#### Mario's pose: read from the N64's display list

The Game Boy has the model but not the game's animation code or data. It does
not need them: for every part of Mario the N64 draws, the game hands its
graphics chip the part's matrix (model to view space, loaded whole) and then
the part's display list, at the top level of the frame's list.
`m64_runner --poses` scans that level at each frame, and when a display list
is one of Mario's (`tools/mario_parts.py`: his 80 lists over three levels of
detail, mapped to his 20 animated parts from the decompilation's geo layout
and the ELF's symbols) takes the last matrix as that part's. Per state: 15
parts drawn, 12 numbers each (`struct MailPose` in `demo/mailbox.h`), written
after the mailbox. The Game Boy multiplies each vertex by its part's matrix
and has it in camera space; torso tilt and head turns come along for free,
since they are in the N64's matrices.

Checked before the Game Boy uses it (`tools/ladder_pose_check.py`): the
imported model placed with these matrices and projected with the game's field
of view, against the pixels the N64 itself drew for Mario (depth of the run
with him against the run without): overlap over union 0.835 (median of 385
states, lowest tenth 0.792); with the pose of a third of a second later,
0.382. It is not 1: the model is the low-poly one whatever the N64 chose.

#### Speed: what was done, and what the profile says now

The first version needed 520 Game Boy frames per picture (8.7 s). `make
gb-profile` runs one state an instruction at a time and counts by function.
It did not say what I expected (the span fill was 8%): over half was in the
compiler's general 16- and 32-bit multiply and divide, called from the
rotation, from clipping, and from a multiplication by 192 in every span.

- `gb/fast.c`: the multiplies and divides the renderer needs, in assembly,
  each with a C twin; the ROM tests every one against its twin when it
  starts (300 cases each; the runner refuses a ROM that reports a mismatch),
  and the host build runs the twins.
- Clipping in 16 bits, with the same half-widths of the view as the outcodes.
- Camera-space x and y of every vertex kept (in a second cartridge RAM bank's
  worth of room), so a clipped triangle is not transformed again.

Level alone: 520 -> 349 frames per picture. Mario's real model costs
about 80 more. The profile is now flat: multiply 18%, filling 18%, clipping
20%, the per-vertex and per-triangle loops 20%. What would move it next is
not one routine: skipping the parts of the level out of view before
transforming them (the GBA does), and the remaining loops in assembly.

One measurement bug found on the way: some states took exactly twice as long.
The ROM waited on the 32-bit sequence number; its CPU reads that a byte at a
time and the bridge writes between two instructions, so when the number
carried into its second byte the ROM could leave the wait with a torn value,
acknowledge that, and draw the state again. The pictures were right, the
times were not (the "worst" figures of the first version were such doubles).
It now waits on one byte.

Two things found on the way, both visible as uncovered pixels in the check:
projection that rounded toward the screen's centre left the first row and
column empty (now to the nearest pixel, and a vertex cut by a side of the
frustum lands exactly on that edge), and a span starting at x = 160 walked off
the buffer once spans were widened.

The router takes it as `--gb`: a second frontier 2.5 times farther than the
first. Nearer than the first is the N64's, between them the GBA's, beyond the
second the Game Boy's (shown in the green of its screen), and the pair sweeps
in and out together. The shared canvas is a little less tall with it (the
Game Boy's 3/8 against the N64's 0.387).

Weak points seen in the video: Cool Cool Mountain is nearly all light on the
Game Boy (snow and sky are both at the light end); Mario is about 20 pixels
tall there, unlit, and always on top; the N64's snowflakes and HUD stay on
top of the Game Boy's side.

### The demo's rules: a console is a place; far is the past (`make ladder-demo`)

Decided with the owner after the three-console sweep: the demo video uses
rules about the level and about time, and an exploded view of the mechanism
is kept for a later explainer, not the demo.

Both rest on knowing where each pixel is in the level: the N64's depth, carried
back along the pixel's direction from the state's camera
(`ladder_common.unproject`). Checked on Mario (`tools/ladder_depth_check.py`,
third check): the place found on his pixels is 35 units from where the state
puts his middle (median; 90% within 66; he is about 160 tall), with no
offset to one side (+2, -9, +1).

- **A console is a place** (`--centre mario`): the frontiers are distances
  from Mario in the level, not from the camera. He carries a bubble of N64
  through a ring of GBA and a Game Boy world. Because it is a sphere in the
  level, it climbs walls and crosses water as a circle would not on a
  screen. This works, and the owner chose to finish the demo on it alone:
  `make ladder-demo` renders one arc over the two demos (52 s), Cool Cool
  Mountain first and Whomp's Fortress last (`DEMO_ORDER`; the game plays them
  the other way round, but the fortress has the contrast for the Game Boy's
  ending): all N64 for a second and a half; the bubble closes in from 6000
  units to 380; it breathes between 380 and 950; in the last seconds it
  closes on Mario altogether (he goes to the GBA when it is smaller than he
  is, then to the Game Boy with everything else), and the video ends all Game
  Boy. Over the video the N64 draws 37% of the pixels, the GBA 27%, the Game
  Boy 37%. Under the picture, one sentence (`DEMO_CAPTION`): "Every pixel is
  drawn by an emulated N64, GBA or Game Boy running the same frame of the
  game." Not in it: objects on the two lower consoles (trees, coins and
  snowmen exist only inside the bubble).
- **Sound** is the game's own, from the N64 only: `n64/m64_audio.c` is an
  audio plugin that appends every buffer the game hands to its audio
  interface to a file (32006 Hz stereo; nothing is played, nothing waits),
  and the runner notes how many bytes were written at each display list, so
  each state's sound can be found again (`m64_runner --audio --audio-index`).
  1066.5 samples per state on average, for 1066.9 expected at 30 states a
  second; the states are byte-identical with the plugin attached. The router
  lays the states' sound under the video in the video's order (51.82 s of
  sound for 51.83 s of picture), with 5 ms of fade where the order jumps.
  The lower consoles are silent: nothing here makes the GBA or the Game Boy
  play anything.
- **For the demo, the N64 draws no HUD and no text** (`m64_runner --no-hud`):
  the digits, icons and the attract mode's "PRESS START" are textured
  rectangles in the frame's display list, and the runner blanks those
  commands on their way to the graphics chip. The game never reads the list
  back; the states stay byte-identical (the Makefile compares them).
- **Far is the past** (`--gb-memory`): the Game Boy's side shown as the Game
  Boy last drew it, each of its past pictures carried to the present view
  point by point, with a test that the point was not hidden then. Built and
  tried, and it does not hold up on this footage:
  - one Game Boy, as slow as it is (`live`), finishes 6 pictures in the 1555
    frames of the two demos; its side of the level is almost all "not looked
    at yet";
  - with every picture available 7.2 s late (as many Game Boys as it takes,
    taking turns) and eight seconds of them searched, still mostly empty: in
    these demos Mario slides and runs, and 7 s earlier the camera was looking
    at something else (in one stretch it moves 680 units in half a second);
  - half a second late fills most of it (96% of the points of the level pass
    the test at one sampled frame, 72% of the sky).
  The carrying itself is right (a picture carried onto its own moment puts
  every point at its own distance, ratio 1.000). What is wrong is the
  premise at 7 s.
- **Only Mario is late** (`--gb-ghost`, the narrower version the owner asked
  for next): the level in the present on every console, and the Game Boy's
  Mario of 7 s ago stood up where he stood then, as a cut-out sized by
  distance and hidden by what is in front of that spot now. `each`: every
  moment's picture, shown when it was finished (it would take as many Game
  Boys as that is frames, taking turns); `live`: one Game Boy, each picture
  it finishes leaves its Mario standing in the level. The cut-out is right
  when it shows (a green Mario standing in the pool the N64's Mario is
  crossing), and it almost never shows: his spot of 7 s ago is inside the
  picture in 29 of the 1555 frames. Even his spot of half a second ago is
  inside it in only 59%, of 2 s ago in 14%.

The reason is the same for both and is not about speed alone: the game's
camera follows Mario from behind and looks where he is going. Where he was
is behind the camera. The past can only show in footage where it stays in
view: Mario circling in one place (the 29 frames are the pool in Whomp's
Fortress), or a camera that stands back and watches. The demos the game
plays by itself are runs forward. So this needs footage played for it, with
the controller script, which has not been used yet.

## What does not exist yet

- **Labels from the N64 side beyond distance** (which of its pixels are sky,
  level, which object): they need our own reading of the game's display lists.
- **Ownership per object**: the N64's objects (trees, coins, snowmen) vanish
  when the frontier passes them, because the GBA draws none.
- **A check of the N64 to GBA bridge by itself.** The depth check and the
  Game Boy check compare consoles pairwise (N64 depth against N64 colour and
  states; Game Boy against GBA); nothing yet compares the GBA's geometry with
  the N64's directly.
- **Other moments of the game.** Only the game's own demos have been run. The
  runner takes a controller script (`--keys`), not yet used to reach a level.
- **A Game Boy that keeps up**: seconds per picture today (see above). Mario
  on it is not hidden by what stands in front of him, and not lit.
- **The other stops**: renderers for the DS, NES and SNES. Each is a ROM that
  reads the same state and draws it. Rough expectations, not measured: NES
  wireframe; DS textured triangles on its 3D hardware; SNES a few hundred
  flat triangles (the Super FX chip is programmed in its own assembly, so it
  comes last).
- **Levels and objects**: the GBA draws four levels, Mario, no objects. A
  state from another level cannot be drawn yet.
- The view ROM still contains the unused movement code; a renderer-only link
  would free memory and cycles.

## Commands

    make ladder-gba ROM=your.z64 MAP=sm64/build/us/sm64.us.map   # N64 -> states -> GBA -> build/n64/gba.mp4
    make ladder-route ROM=your.z64 MAP=...                       # both consoles in one picture -> build/n64/route.mp4
    make ladder-route3                                           # after it: the Game Boy too -> build/n64/route3.mp4 (needs sdcc)
    make view            # build/demo/sm64view.gba
    make view-check      # the check above (about two minutes)
    ./build/mgba_runner build/demo/sm64demo.gba --keys demo/keys/view_check.keys --frames 2880 \
        --mail-record states.bin --mail-capture frames/      # record a state stream and its pictures
    ./build/mgba_runner build/demo/sm64view.gba --mail-play states.bin --mail-capture frames/
