# How Clock Tower II builds its Options menus

Reverse-engineering notes for **Clock Tower II: The Struggle Within (USA, SLUS-00695)**.
Addresses are guest (PS1) addresses in the recompiled build. Everything here was
found on a running development build through the TCP debug server
(`tools/psxctl.py`, `tools/ct2drive.py`) and from RAM/VRAM dumps; no game data
is stored in this repository.

## Program layout

| Piece | Where it comes from | Address range |
|---|---|---|
| Boot executable `SLUS_006.95` | disc, plain PS-X EXE | `0x80010000`–`0x80066000` (about 1,200 functions, PsyQ libraries included) |
| Title module (title screen, main menu, Options, Pamphlet, Extra) | decompressed into RAM at runtime (EXS-compressed file, see below) | code and data about `0x80072000`–`0x80088000` |
| In-game module (gameplay, Pause Menu, memory-card screens) | same mechanism, different file | loads over the same area |

Runtime-loaded code currently runs through PSXRecomp's dirty-RAM interpreter.
Compiling it ahead of time is tracked separately (see `psxrecomp/docs/AOT_SHARDING.md`).

Disc formats seen so far:

* `FLV1` archives (`FL_SB/SC/SH/SS/ST.BIN`, `TITLE.IT`, `TITLE.MTM`, `3RDREAL.669`):
  a header word, `FLV1`, 8 bytes, then 16-byte records `(offset, size, 0, id)`.
  Records can point at sub-tables (a tree).
* `EXS\x01` compressed files (`TITLE.S3M`, `GAME.XM`, `ENDING.STM`): `u32` unpacked
  size then an LZ stream with literal/reference flag bytes. These hold the modules
  and their text. The music-tracker file extensions are disguises; they are not music.
* `ASC.ASC`, `FC.FC`, `YAMA.P`: STR movies (MDEC), streamed.

## Title-screen Options (big caps font)

Screen: `OPTIONS` header; `EVENT CUT/ON|OFF`; `VIBRATION/ON|OFF`; `???` (becomes
`SOUND TEST` when unlocked); `EXIT`.

| What | Address | Notes |
|---|---|---|
| String table | `0x80087610` | 16 pointers: 0 NEW GAME, 1 DATA LOAD, 2 OPTIONS, 3 PAMPHLET, 4 EXTRA, 5 EVENT CUT/, 6 VIBRATION/, 7 CARIBRATION (mouse calibration, sic), 8 SOUND TEST, 9 EXIT, 10 OFF, 11 ON, 12 ENDING LIST, 13 HINT LIST, 14 ???, 15 GUIDE |
| Per-screen function table | `0x80087650` | one entry per title screen (main menu, Options, Pamphlet, ...) |
| Options **input** handler | `0x80080024` | runs each frame while Options is open |
| Options **draw** function | `0x80085224` | builds the screen every frame |
| Title menu state | `0x800877a8` | `+0x08` Options cursor, `+0x98` previous Options cursor, `+0x14`/`+0xa4` the same for Pamphlet |
| Cursor-to-row map | `0x8007368c` | 5 words |
| Confirm-to-screen map | `0x80073570` | next screen id for each Options row |
| Row records | `0x80086d7c` | 20 bytes each: `+0x04` y position, `+0x10` RGB + GPU code (the highlight colour) |
| Fade tasks | `0x80087728` | 8 slots of 16 bytes; started by `0x800773b8(callback, row | level<<16, 0)` with brighten `0x80077670` / dim `0x800776ec` |

### Drawing

`draw_text(const char *s, int x, int y, u32 rgba)` at `0x800829b0` emits one
`SPRT` per character into the primitive buffer. `x = -1` centres the string on a
**512-pixel-wide** screen (the title screens run at 512x240). The menu font is a
4-bpp texture page at VRAM (768, 256), palettes `0x4833` (letters) and `0x4873`
(digits) at VRAM (816, 288/289). Cells are 22 pixels wide (16 or 19 tall).

**Glyph coverage of the big menu font**: `A`–`P`, `R`–`Y`, `0`–`9`, `/`, `?`, `:`,
`-`, space. There is **no `Q`, no `Z`, no lower case and no other punctuation**;
an unsupported character makes `draw_text` re-use the previous sprite (garbage).
Every label drawn with this font must be checked against this set
(see the PC Settings label validator).

### Input

* Newly pressed buttons: `u16` at `0x8006f0c4`, PsyQ pad layout (`0x0840` Start/Cross
  = confirm, `0x00a0` Circle/Square = back, `0xa840` toggles a value).
* Up/down delta helper: `0x80081f88` (returns -1/0/+1).
* **PlayStation Mouse support is built in**: when the mouse flag at `0x8007314a` is
  set, `0x8007c888` hit-tests the pointer and returns the row under it. The port
  plugs a PS1 Mouse into port 1 when the host mouse moves and the pad back in on
  a key or pad press (`pcs_input_port_tick`). The game reads the type of port 1
  (`0x8007314a`) on every poll; port 2's (`0x8007314c`) does not move the pointer.
  This Options screen always gets the pad, and our hook drives it from the mouse.
* Sound effects: `0x8004ceb4(sound, 0, 0x3f, 0x3f)` with separate sounds for
  toggle, confirm and back.

### Where the values live

`EVENT CUT` and `VIBRATION` are bits 0 and 1 of the byte at `0x8006f090`
(`0x8006f068 + 0x28`), part of the game's common data that goes to the memory
card. **PC settings must never be stored there**: they live in the port's own
settings file.

## In-game Pause Menu (Start during play)

Window boxes with cyan borders, an underlined coloured title (`Pause Menu`), a red
highlight bar on the selected row, greyed rows (dark blue, for example Save/Load
while the card is being checked), a game-drawn mouse pointer, a `Play Time` box and a
`Memory Card` status box. Rows: Return To Game, Save Game, Load Game, Screen
Adjust, Event Cut/ ON|OFF, Vibration/ ON|OFF, Reset.

Text goes through a formatter with its own markup (strings near `0x800736b0`):

* `%s` slots are filled with colour/state codes.
* Bytes `0xe0`–`0xef` switch colour, underline (`0xea` on, `0xeb` off) and style;
  `0xf0`+ adjust spacing.
* Shift-JIS `0x817E` is the **×** button glyph and `0x819B` the **○** glyph.
* `0x1d` selects between two versions of a prompt: controller
  ("× - Overwrite  ○ - Cancel") and mouse ("Left - Overwrite  Right - Cancel").
  The game already switches its button prompts between pad and mouse.

This mixed-case font covers letters, digits and normal punctuation, so it is the
better fit for long PC Settings pages.
