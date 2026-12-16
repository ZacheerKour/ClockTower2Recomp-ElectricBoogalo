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

Not built yet. All of it is host side; the game's code, memory and timing stay as they are.

1. Entry hooks that only watch (return without finishing the function): `0x80023CCC`,
   `0x80035F0C`, `0x8001DC0C` (main executable: list them in `game.toml`
   `[recompiler] mod_function_entry_funcs`, then regenerate), `0x8007E424` and `0x8007E2AC`
   (module: check the first word). Register with `psx_mod_register_function_entry_plugin`.
2. At each `GsSortUnit`, store unit pointer (and its nth use this frame), GTE rotation,
   translation, H, OFX, OFY (`cpu->gte_ctrl`), and the packet address. After a unit with
   `0x80035F0C`, tag its output words with the matrix number (`pgxp_tag_word_source`).
3. Turn on `pgxp_set_projection_tracking(1)` and `pgxp_set_source_tracking(1)`: every packet
   vertex then keeps its exact projection (`pgxp_load_projection`), and copied skin vertices
   keep their tag (`pgxp_load_source`). Works with Wobble Fix off, by its header comment.
4. At the next FrameBegin, walk the lists passed to DrawOTag and turn every packet into
   `PsxPresentationTriangle`s. For a 3D vertex V in picture k with matrices M(k), M(k-1):
   old = M(k-1) * M(k)^-1 * V, half = average of the two in view space, and the drawn position is
   the **native** position in k plus (projected half - projected V). Adding the difference
   to the native position keeps the PS1's own rounding, so the picture does not shimmer.
   2D packets are used as they are.
5. `psx_presentation_gpu_snapshot_async`, and in its callback `psx_presentation_gpu_render`.
   A provider (`psx_presentation_gpu_set_provider`) returns that picture only when the same
   buffer repeats, and at most twice in a row.
6. Give up on a pair (the game's own picture stays) on a camera cut (large mean movement on
   screen), a missing matrix, a VRAM copy or upload inside the list, or a movie.

First check to write: build the picture with the pair's newer end only (no interpolation) and
compare it with the game's own. Only then look at half-way pictures.

## Routes not taken

| Route | Why not |
|---|---|
| Wait of 1 vblank (`0x8006F368` = 0) | The game steps once per loop, so it would run at double speed |
| Halve the step of every system | Scripts, animation, movement and timers all count loops; each needs its own change |
| Re-run the game's draw code for a second view | Temporal replay was removed from the engine (`psxrecomp/docs/RENDER_PASSES.md`) |
| `0x8006F49C` and `SetRate` (`0x8001573C`) | Stays 60 in gameplay while pictures are 30, so it is not the limit |
