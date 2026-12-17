# How Clock Tower II paces and draws gameplay

Reverse-engineering notes for the USA disc (SLUS-00695). Addresses are guest (PS1)
addresses. "Measured" means seen at run time with `devtest.py gameplay` (entrance hall,
Chapter 1); "read" means from the code only. No game data is stored in this repository.

## Why gameplay is 30 pictures per second

- The frame sync is `0x80045B14` (main executable). It calls `VSync(n)` at `0x80045BB4` with
  n from `0x8006F368`. In gameplay n is **2**, and the picture counter `0x8006F350` goes up
  30 times per 60 vblanks (measured).
- n = 1 means "do not wait": the loop then ran 109 times per 60 vblanks (measured), so one
  game step costs about 0.55 vblank in this room. n = 0 would be one picture per vblank.
- Scripts, animation and movement step once per loop (read), so lowering n speeds the game
  up. That is why it is not the fix.

## One frame (in-game module)

| Step | Address |
|---|---|
| Main loop | about `0x8007F810` to `0x8007FBB8`; pause and others have their own loops |
| FrameBegin: pick buffer, set the camera, clear the ordering tables | `0x8007E2AC` |
| Camera (GsRVIEW2) / view matrix | `0x800D8580` / `0x8006F7E8` |
| Scripts, player, characters and objects | `0x80092134`, `0x8008A58C`, `0x8007D968` per object |
| FrameEnd: sync, flip, sort clear, draw lists | `0x8007E424` (first word `0x27BDFFC8`) |
| Vblank task that can flip late | `0x8007E818` |
| DrawOTag | `0x8001DC0C`: called for the main list, the window/text list and the fade |

Timeline, measured (T = the vblank a FrameEnd wakes on): picture k is fully drawn about 8 %
of a vblank after T, into the hidden buffer. Picture k-1 is presented at T+1 and **again at
T+2**. k is first presented at T+3. So the half-way picture between k-1 and k can replace the
repeat at T+2 with no added delay and no change to the game.

## Models

The game uses Sony's HMD library. `GsSortUnit(unit, ot, scratch)` = `0x80023CCC`; gameplay
calls it from `0x8007E1B8` (51 units per picture in the hall, measured) and also `0x8007DA2C`,
`0x8007DE28`. A unit is `{coord*, primitives*}`.

- Before each call the game loads the unit's full view matrix into the GTE
  (`0x800242EC`, then `0x80022DF8`). One unit, one matrix.
- The next free packet address is at `0x8006F110`, so its value at two calls in a row gives
  the packets of the first.
- Skin between body parts: driver `0x80035F0C` runs inside each bone's unit. At its entry
  `a0` is the argument block: `p = [a0]`, count `[p+4]`, first output `[a0+28] + 8*[p+12]`,
  8 bytes each, screen XY first. The character's last unit has coord 0 and draws the skin
  from those words (drivers `0x800362AC`, `0x800364DC`, `0x8003692C`), with no matrix of its own.

## Chosen route: draw the half-way picture ourselves

In `src/smooth/smooth.c`, all host side; the game's code, memory and timing stay as they
are. See `docs/BRIEF.md` for how far it is.

1. Every projection in the game is one of 120 `RTPS`/`RTPT` instructions in the main
   executable (read: the in-game module has none with those exact words). An instruction
   hook on each (`game.toml`, `mod_instruction_sites`) notes the vertices and the GTE matrix.
   The hook runs before the instruction, so its results are read at the next hook.
2. Entry hooks: `0x80023CCC` starts a unit (and gives the packet address), `0x8007E424`
   starts FrameEnd, `0x8001DC0C` gives the draw lists, `0x8007E2AC` ends the picture.
3. At FrameBegin the lists are walked. A packet belongs to the unit whose packet range it is
   in; its vertices are found among that unit's by their stored screen position. The skin
   unit (coord 0) looks among the vertices projected at `0x80035F58` since the last skin
   unit. Two vertices on one pixel: the choice that makes the smallest polygon wins.
4. Half-way = average, in view space, of the vertex under both pictures' matrices (same unit,
   same nth use, same nth matrix). Drawn position = the game's own position plus (projected
   half - projected now), which keeps the PS1's rounding. 2D packets are used as they are.
5. `psx_presentation_gpu_snapshot_async`, then `psx_presentation_gpu_render` in its callback.
   The provider returns that picture only when the older picture's buffer repeats.
6. Any picture with a polyline or a real VRAM copy in its lists, or too much geometry, is left
   alone. Every list ends with a 2x512 copy of (0,0) onto itself, which does nothing (measured).
7. The black bars are a clip area, not a drawing: FrameEnd calls PutDrawEnv (`0x8001DC7C`) between
   the lists, so its DRAWENV is followed too.
8. Objects can share a model (`0x8007DA2C`, `0x8007DE28` put their own coord in it before each
   call), so a unit is matched by its address and coord.
9. Cuts and jumps: when more than half the vertices would move over 14 pixels, the camera has
   cut, and the newer picture is used unmoved. One object that moves over 200 units in the room
   (camera taken out, `0x8006F7E8`) was put elsewhere and is left unmoved by itself.
10. Lines: above 1x the renderer covers both end pixels, at 1x it leaves out the last one.
11. With Wobble Fix or perspective texturing on, vertices lie between pixels. Their exact position
   and depth are asked by packet address (`pgxp_get_precise_vertex`, `gte_precision_load_word`)
   right after the game's own draw. Mipmaps together with Wobble Fix are not copied: the
   presentation API has no mipmap filter.
12. The pointer is flat, so it has its own rule. `0x800A2700` draws all of it (and only it), first in
   each picture; the main loop then calls `0x8007FF1C`. Position `0x800B7A5C`; the last 32 in a ring
   at `0x800D7AF8` (next one at `0x800B663C`), from which the fading trail is drawn.

13. A monitor faster than 60 Hz (`provide_late` and `more` in `smooth.c`): with Present Thread on (off by default), the
   engine asks for pictures at the monitor's own moments between two vblanks (display-rate slots,
   `psxrecomp/docs/FRAME_GENERATION.md`). It asks right after a vblank and does not ask again, and at the
   flip the game has not drawn the next picture yet. So there everything is one vblank later: the
   half-way picture at the flip, the game's own at the repeat. The engine reads such a picture from
   the buffer on the screen, so it is drawn there. With a shader on the engine does not ask, and the
   60 Hz way is used. Check: `devtest.py fast`; `PSX_HOST_REFRESH_HZ=144` pretends to be such a monitor.

Movies keep their own rate: a new picture every second vblank, exactly (measured at four points of
the opening movie, `devtest.py movie`). Nothing of ours is shown in them.

Measured over the opening cutscenes (6726 pictures): at the 12 cuts half the vertices move 20
pixels or more, at all others under 12. Objects that run cover up to 76 units per picture; the
only real jump is 468.

Measured at 1x in the hall: the redraw of the game's own picture has 0 of 50803 lit pixels more
than two colour steps off. At 4x they differ only because the two are scaled down differently.

Two things the headers suggest but which are **not** true here (read in the runtime source):

- `pgxp_load_projection` needs Wobble Fix on (`projection_read` tests `s_enabled`), whatever
  the header comment says.
- `pgxp_tag_word_source` tags do not reach the packets: this build does not set `PSX_PGXP=1`,
  so the translated code has no tracking in it. Turning it on slows every load and store.

Checks: the debug command `mod_cmd name=smooth` reports counts; `args="mode 2"` redraws the
game's own picture unchanged, and `args=compare` compares the next one pixel by pixel
(`smooth-compare.rgb`, 1024x240, the game's on the left). The debug server's `present_seq`
captures the pictures really shown, in order: use it to prove 60 different pictures.

## Reaching a chase for a test

The story's state is at `0x800708C8` (in-game module). Read in the code and tried in two places:

| Offset | Meaning |
|---|---|
| +340 | who hunts Alyssa: 0 to 2 in the story (one per location), 4 or 5 in the SCORE game |
| +344 | flags: bit 0 a scene is playing, bit 1 the enemy is on the way, bit 2 the enemy is in the room |
| +352 | game steps until the enemy comes through the door |
| +356 | game steps until the next random hunt |
| +360, +364 | location (0 the house, 1, 2) and room |
| +376 | the door Alyssa came in by |

`0x80092480` starts a hunt when +356 runs out: it sets +340 and +352 and bit 1. Nobody comes while Alyssa
stands near the door (`0x80093A8C`) or in the rooms listed at `0x800973F0` (the hall, 0, is one). Event
command 9 of a room script does the same. `devtest.send_chaser` sets the three values, and `devtest.chase`
goes to the bathroom (room 2) first: the girl comes in. Characters: 4 slots of 132 bytes at `0x800D95F8`.

## Routes not taken

| Route | Why not |
|---|---|
| Wait of 1 vblank (`0x8006F368` = 0) | The game steps once per loop, so it would run at double speed |
| Halve the step of every system | Scripts, animation, movement and timers all count loops; each needs its own change |
| Re-run the game's draw code for a second view | Temporal replay was removed from the engine (`psxrecomp/docs/RENDER_PASSES.md`) |
| `0x8006F49C` and `SetRate` (`0x8001573C`) | Stays 60 in gameplay while pictures are 30, so it is not the limit |
