# Widescreen: what was found, and the design to build

Notes for `ct2-33k.9`. Addresses are guest (PS1) addresses, USA disc. "Measured" was seen in a
running game, "read" is from the code only. **Nothing here is built yet.**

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
  the screen positions from the GTE. Its own `screen()` does not know the squeeze yet: multiply the X
  part by it.
- The private target is 1024 columns; squash always needs 512, so 32:9 fits.
- The game's own screen-edge tests and projected click areas stay in step with the picture.
- Cost: fewer pixels across at low render scales.

## Design

1. `game.toml`: `[widescreen] native_wide = false`, `full_2d = true` (every frame counts as gameplay), and
   from the plugin `gpu_ws_set_native_scene_predicate(fn)`: 1 = show 4:3. Say 1 unless the in-game module
   is resident (`0x8007E424` holds `0x27BDFFC8`). Movies stay 4:3 by themselves. Not tried: the predicate,
   and what loading screens do.
2. Shape: `psx_mod_set_fixed_display_aspect(w, h)` or `psx_mod_set_adaptive_display_aspect(0, 0)`. Not checked
   whether the first one takes effect while the game runs; the debug command `display_aspect num= den=` does.
3. Flat pieces (text, score, pointer, windows) come out stretched. In the DrawOTag hook, before the GPU
   reads the list, call `gpu_ws_tag_screen_prim(packet, anchor)` (`gpu.h`) with the middle of the picture as
   anchor for every packet that `move_back()` would call flat. Leave out full-width pieces (fades). The
   engine then scales them with whole-pixel rounding; `smooth.c` must scale its copy with the same rounding
   (`ws_scale_about` in `gpu.c`) or text shimmers. At 16:9 an 8 pixel letter becomes exactly 6; at 21:9 letters
   will be 4 or 5 wide, so look at that. Vertices are only recorded while Smooth Motion is on
   (`s_mode`): widescreen needs them with it off too.
4. Pointer (`0x800B7A5C`, origin in the middle). Keep it in undistorted units, so at 16:9 it runs over
   about -341 to 341: windows, the item bar and the drawing then need no change.
   - Update `0x800A1FD0` clamps to min `0x800B7890` and max `0x800B7888` (s16 x, y). Full screen is
     -256,-116 to 248,112; menus set their own. Wrap it and widen only the full-screen values.
   - Room tests need the projected areas turned back (x and width divided by the squeeze):
     - `0x80083B14(scene, pointer, mask)`: 12-byte areas (x, y, w, h first) at `[scene+28]`, count at
       `[[scene]+12]`. The writer was not found. With no area they hold 32767.
     - `0x80083CD8(scene, pointer, 1)`: nearest of the projected points (4 bytes each) at `[scene+16]`,
       count at `[[scene]+10]`. Writer not found.
     - `0x8008B224` projects the 8-byte areas that `0x8008B480` tests.
   - `0x800A1FD0` also pulls a still pointer to the area it is given, so turn the areas back
     rather than the pointer.
   - Wrap with `psx_mod_register_function_override` and `func_override_call_original`.
5. Aspect row in both menus: 4:3, 16:9, 21:9, 32:9 and fit to window; saved as a package option like Smooth
   Motion. Keep 4:3 the default until the owner says otherwise.
6. Checks for `devtest.py`: at 16:9 a letter and the pointer keep their shape, a click on a door at the new
   edge works, 60 pictures per second, menus and movies 4:3, and 4:3 unchanged.

The main draw list starts at the table in `[0x800D9A3C]`; the window, text and fade lists follow it.
