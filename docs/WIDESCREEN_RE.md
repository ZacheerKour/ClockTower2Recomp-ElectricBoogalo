# Widescreen: what was found, what is built, what is left

Notes for `ct2-33k.9`. Addresses are guest (PS1) addresses, USA disc. "Measured" was seen in a
running game, "read" is from the code only. **Built: steps 1 and 3. Not built: the pointer (4), the
menu row (5) and the checks (6).** Until step 5 only the debug command
`display_aspect num=16 den=9` turns it on; the game starts at 4:3.

## Does the game have more to show? Yes, in most rooms (measured)

Eight scenes were compared at 4:3 and 21:9. The corridors, hospital room, archive, lobby and dining
room show real extra room on one or both sides. Some sets end early: the entrance hall has flat
black panels at its sides and nothing modelled behind them, so it only gets wider black edges.

## Use the engine's squash mode, not native-wide

`[widescreen] native_wide = false`: the GTE squeezes X, the picture is drawn 512 wide and presented
stretched to the chosen shape. Reasons:

- In native-wide the engine ignores what our `provide()` returns (`presentation_gpu_wide_source` in
  `presentation_gpu.inc`), so the half-way picture would never replace a repeated one (read).
- With squash the half-way pictures were still shown at 16:9 (425 of 426, measured). `smooth.c` takes
  the screen positions from the GTE, and its own `screen()` now has the squeeze.
- The private target is 1024 columns; squash always needs 512, so 32:9 fits.
- The game's own screen-edge tests and projected click areas stay in step with the picture.
- Cost: fewer pixels across at low render scales.

## Design

1. Built. `game.toml`: `[widescreen] native_wide = false`, `full_2d = true`. `outside_gameplay()` in `smooth.c`
   is the engine's scene predicate: 4:3 unless the in-game module is resident (`0x8007E424` holds
   `0x27BDFFC8`). Movies should stay 4:3 by themselves (read). Not looked at in a wide game yet: the title,
   a movie, loading screens, and changes between them.
2. Shape: `psx_mod_set_fixed_display_aspect(w, h)` or `psx_mod_set_adaptive_display_aspect(0, 0)`. Both can be
   called while the game runs: the engine compares the aspect with the projection's at every vblank and
   follows it (read: `refresh_widescreen_projection`, `update_adaptive_widescreen` in `main.cpp`).
3. Built. Flat pieces keep their shape.
   - FrameEnd sends the scene through GsDrawOt, so DrawOTag returns to `0x80023890` for it. Every other
     list is flat: subtitles (quads), pointer, score, window text (sprites), windows (rectangles), their
     borders (lines), the fade (a quad 512 wide). Measured in 9 save states, in the room and paused.
   - Flat-looking quads in the scene's own list are shadows and the purple glow round Alyssa in SS. Their
     place comes from the GTE, so they are left alone. Not checked: whether the glow's width is squeezed.
   - `tag_flat()` tells the engine (`gpu_ws_tag_screen_prim`, anchor 0 = the middle). The engine ignores
     tags on lines, so their packets are changed in RAM; the game makes new packets for every picture (the borders stayed put while paused).
     Pieces 512 or wider keep their width.
   - `smooth.c` squeezes its copy with the engine's rounding. Measured at 16:9: 0 pixels of the redraw
     differ from the game's own picture in the hall, SC and SS, in the room and after Start.
   - Looked at 16:9 and 21:9 at 4x: letters, windows and pointer have their right shape. At 21:9 letters are
     a little uneven (4 or 5 wide). At 1x they lose columns at both shapes. 32:9 was not looked at.
4. Pointer (`0x800B7A5C`, origin in the middle). Keep it in undistorted units, so at 16:9 it runs over
   about -341 to 341: windows, the item bar and the drawing then need no change.
   **As it is now, clicks in a wide game miss:** the pointer is drawn nearer the middle than the game tests it.
   - Update `0x800A1FD0` clamps to min `0x800B7890` and max `0x800B7888` (s16 x, y). Full screen is
     -256,-116 to 248,112; menus set their own. Wrap it and widen only the full-screen values.
   - Room tests need the projected areas turned back (x and width divided by the squeeze):
     - `0x80083B14(scene, pointer, mask)`: 12-byte areas (x, y, w, h first) at `[scene+28]`, count at
       `[[scene]+12]`. The writer was not found. With no area they hold 32767.
     - `0x80083CD8(scene, pointer, 1)`: nearest of the projected points (4 bytes each) at `[scene+16]`,
       count at `[[scene]+10]`. Writer not found.
     - `0x8008B224` projects the 8-byte areas that `0x8008B480` tests.
   - What feeds these tests (read): the main loop calls `0x80083B14([0x800D9A0C], 0x800B7A5C, mask)` at
     `0x800803DC` and gives the area it found, `[scene+28] + 12*i`, to `0x800A1FD0` at `0x8008047C`. So the stored
     areas must be turned back, not only the copy a test sees: `0x800A1FD0` pulls a still pointer to
     the middle of that area (`0x800A2468`). Only 3 calls of `0x80083B14` and 2 of `0x80083CD8` exist.
   - Next: arm the debug server's `wtrace_arm lo= hi=` on `[scene+28]` and `[scene+16]` in the hall to find the writer,
     and turn the values back right after it. For `0x8008B224` (5 areas at its first argument, 16 by 24
     round a projected point): new x = (x + 8) / squeeze - 8, width stays 16.
   - Wrap with `psx_mod_register_function_override` and `func_override_call_original`.
5. Aspect row in both menus: 4:3, 16:9, 21:9, 32:9 and fit to window; saved as a package option like Smooth
   Motion. Keep 4:3 the default until the owner says otherwise.
6. Checks for `devtest.py`: at 16:9 a letter and the pointer keep their shape, a click on a door at the new
   edge works, 60 pictures per second, menus and movies 4:3, and 4:3 unchanged.

The main draw list starts at the table in `[0x800D9A3C]`; the window, text and fade lists follow it.
