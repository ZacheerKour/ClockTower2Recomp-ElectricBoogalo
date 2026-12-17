# Widescreen: what was found, what is built, what is left

Notes for `ct2-33k.9`. Addresses are guest (PS1) addresses, USA disc. "Measured" was seen in a
running game, "read" is from the code only. All steps are built.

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
   `0x27BDFFC8`). Movies stay 4:3 by themselves.
2. Shape: `psx_mod_set_fixed_display_aspect(w, h)` or `psx_mod_set_adaptive_display_aspect(0, 0)`. Both can be
   called while the game runs: the engine compares the aspect with the projection's at every vblank and
   follows it (read: `refresh_widescreen_projection`, `update_adaptive_widescreen` in `main.cpp`).
3. Built. Flat pieces keep their shape.
   - FrameEnd sends the scene through GsDrawOt, so DrawOTag returns to `0x80023890` for it. Every other
     list is flat: subtitles (quads), pointer, score, window text (sprites), windows (rectangles), their
     borders (lines), the fade (a quad 512 wide). Measured in 9 save states, in the room and paused.
   - Flat-looking quads in the scene's own list are shadows and the purple glow round Alyssa in SS. Their
     place comes from the GTE, so they are left alone.
   - `tag_flat()` tells the engine (`gpu_ws_tag_screen_prim`, anchor 0 = the middle). The engine ignores
     tags on lines, so their packets are changed in RAM; the game makes new packets for every picture (the borders stayed put while paused).
     Pieces 512 or wider keep their width.
   - `smooth.c` squeezes its copy with the engine's rounding. Measured at 16:9: 0 pixels of the redraw
     differ from the game's own picture in the hall, SC and SS, in the room and after Start.
   - Looked at 16:9 and 21:9 at 4x: letters, windows and pointer have their right shape. At 21:9 letters are
     a little uneven (4 or 5 wide). At 1x they lose columns at both shapes. 32:9 was not looked at.
4. Built. The pointer (`0x800B7A5C`, origin in the middle) and all flat pieces stay in units of the 4:3 picture, so at
   16:9 it runs over -341 to 333. Windows, the item bar and the drawing need no change. All in `smooth.c`, table `k_wide`:
   - What the game compares with the pointer is projected without the squeeze (`gte_ws_set_suppress`, threshold 0):
     `0x8008361C(scene)` writes all room areas `[scene+28]` and points `[scene+16]`; `0x8008B224` five areas round a
     person; `0x800A0A88` and `0x800A0C70` the item that flies from Alyssa to the bar.
     Measured: areas and points are byte for byte the same at 4:3, 16:9, 21:9 and 32:9 in the hall, SC and SS.
   - `0x800A1FD0` moves the pointer and clamps it to min `0x800B7890`, max `0x800B7888` (s16 x, y). Only the full-screen
     limits (-256 to 248, set once at `0x800A1E80`) are widened, for the call. Menus set their own.
   - Effects with a size the GTE never saw are narrowed round their projected place: `0x800A4B8C` (corners),
     `0x800A4D44` (size; the purple glow), and 14 calls of GsSortPoly `0x80021CDC`. Only the glow was seen in a picture;
     the others are read only.
   - Seen at 21:9: the mouse clicked at x 400 in SS and Alyssa walked there.
5. Built. Display page, Aspect Ratio: 4:3 (default), 16:9, 21:9, 32:9, Fit Window. Option `shape` of `ct2.smooth` in
   `mods/state.toml`; `pcs_settings_start` sets it before the window opens, `pcs_settings_service` changes it live.
   A window keeps its width and gets the new height; Fit starts at 16:9 and follows the window. Window Size now goes to
   8x (2560 wide), as far as the screen allows.
6. Built. `devtest.py wide` (part of `check`): pointer limits at 4:3, the row, the next start, title pages and opening movie
   in the middle 4:3 part, 60 pictures per second, areas, pointer range, redraw at 16:9, the mouse in a window of another shape.
   Looked at on 2026-12-16: the title after a game, the movie, memory card screens, a cutscene with subtitles, the Pause Menu
   opened with the pointer outside 4:3 (the game puts it back in the middle), all five choices from the Pause Menu's own row,
   32:9 fullscreen on a 21:9 screen, OpenGL and Software. Vulkan: the drawing is right, the window itself cannot be captured.
   Found and fixed there: our menus took the mouse as if the picture filled the window, so 32:9 on another screen
   missed the rows (`pcs_input_picture`).
   "Start does not open the Pause Menu" was the bench: `press` goes out as a PS1 Mouse packet while the mouse is in port 1,
   and that has no Start. A real key brings the pad back and its first press opens the menu, at 4:3 and wide.

The main draw list starts at the table in `[0x800D9A3C]`; the window, text and fade lists follow it.
