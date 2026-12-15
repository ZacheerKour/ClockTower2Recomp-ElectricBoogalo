# How Clock Tower II builds its in-game Pause Menu

Reverse-engineering notes for **Clock Tower II: The Struggle Within (USA, SLUS-00695)**,
companion to [OPTIONS_MENU_RE.md](OPTIONS_MENU_RE.md). Addresses are guest (PS1)
addresses inside the **in-game module**, which is decompressed over the same RAM
area as the title module (about `0x80072000` and up). That code runs in the
interpreter, so every hook checks a few code words first (see
`pause_resident()` in `src/pcsettings/pcs_pause.c`). No game data is stored in
this repository.

## State machine

| What | Address | Notes |
|---|---|---|
| State word | `0x800d84e0` | 1 = open, 2 = menu, 3/5 = Save/Load, 7 = Screen Adjust, 8 = Reset, 0xb, 0xe = Command List |
| State table | `0x800af228` | one function pointer per state |
| Dispatcher | `0x80075c14` | calls the state function, then pointer update `0x800a1fd0(*0x800b71c4)`, then the side boxes `0x80078758`; its close path destroys the window slots `0x800b7204`–`0x800b721c` |
| Open (state 1) | `0x80075ed8` | creates the Play Time and Memory Card boxes, then calls `0x80076068` |
| Menu window | `0x80076068` → `0x80076070` | `0x80076068` loads the Command List flag (`0x800da0f0`) and falls into the window creation |
| Menu frame (state 2) | `0x80076194` | hover, input, text; returns -1 |

The menu window comes from a size record: `0x800af124` (x -56, y -60, 14 cols,
15 rows, text pointer), or `0x800af130` when the Command List row is present
(y -68, 17 rows). The window pointer is kept in `0x800b720c` with flag 4 set.
The Command List flag is set when Start is pressed while the halfword at
`0x8006f048` is `0x1fff` (a debug/cheat path).

### Menu frame (`0x80076194`)

* Rows sit at `y + 12 + 16*i` and are 16 px high; hovering one stores a snap
  rectangle at `0x800b71c8`. The pointer clamp is `0x800b7890` (min) and
  `0x800b7888` (max); half the window width is in `0x800da6b0`.
* Hit test `0x80079a4c` gives (col,row); the line is `(row-2)/2` when even.
* Row prefixes: selected `E7 1D`, normal `E7 1C`, disabled `1C E1`; selected
  suffix `F8 FB F2 EF`. Values are `"\tON\t"` / `"OFF"`.
* Save/Load are greyed out depending on `0x800b71fc`.
* `pressed & 0x8a0` closes the menu (`0x800767fc`); `pressed & 0x40` (Cross)
  runs the jump table at `0x80073cdc` by line (7 = Command List).
* The Pause Menu plays **no sounds**; the dispatcher only restores the master
  volume (`0x8003f700`).

## Window system

| Function | Address |
|---|---|
| Create `(x, y, cols, rows)` | `0x80078f98` (pixels = cells * 8; allocates cells * 10 + 1 bytes via `0x8004c2e8`) |
| Destroy | `0x800790cc` |
| Print `(win, fmt, ...)` | `0x8007932c` (vsprintf into 256 bytes at `0x800b7260`, appended at the write position) |
| Draw | `0x80079df4` |

Window record: x `0`, y `2`, w `4`, h `6`, cols `8`, rows `0xa`, flags `0x10`,
write position `0x14`, cells `0x18`, attributes `0x1c`–`0x20`, fade `0x21`,
buffer `0x24`, prev `0x28`, next `0x2c`. Flags: 1 = hide the text, 2 = keep the
text between frames, 4 = draw the box. Without flag 2 the text and write
position are cleared every frame, so the owner prints the whole window each
frame. Newer windows draw on top and fade in.

At the **end of every print call** the cell at the write position is
terminated and its flags cleared. A print that ends right after an opening tab
therefore loses the tab's 4 px nudge, so we send every row in one call.

## Text codes

| Byte | Meaning |
|---|---|
| `0x0a` | new line (a row exactly as wide as the window wraps, so the next `\n` leaves a spacer line) |
| `0x09` | tab box: the first moves the line +4 px, the second -4 px and takes a cell |
| `0x1c` / `0x1d` | red selection bar off / on |
| `0xe0`–`0xe7` | colour (e1 blue, e2 red, e3 purple, e4 green, e5 cyan, e6 yellow, e7 white) |
| `0xe8`–`0xff` | decorations (underline pieces, arrows) |

Font: the byte-to-glyph table is at `0x800b7360`; glyphs are 8x8 4bpp at VRAM
(256,480), CLUT (0,496). Every byte `0x20`–`0x7e` is present. SJIS pairs
`0x81` + {`7e` ×, `9b` ○, `a0` □, `a2` △, `a8` →, `a9` ←, `aa` ↑, `ab` ↓} draw as
two-cell icons. Bytes `0xba` / `0xbb` are the halves of a solid bar.

## Pointer

Position `0x800b7a5c` (origin at the screen centre). `0x800a269c(x, y)` sets it
and resets its trail. The d-pad moves it using the held word `0x8006f0ee`;
`0x8007314a` says a PlayStation mouse is in use.

## How PC Settings uses it

* `0x80076068` is wrapped so the size record temporarily gets two more rows
  (and moves up 8 px); the original then creates a taller window.
* `0x80076194` is wrapped: the original draws its rows, then we append
  `PC Settings` in the same style and handle its hover and Cross.
* Opening the pages creates a 30 x 23 cell window in slot `0x800b7218` (which
  the dispatcher's close path destroys if the game closes the menu) and hides
  the menu window with flag 1.
* `0x80075c14` is wrapped so the host mouse drives the game's pointer, with
  left click = Cross and right click = Circle, on every pause screen. When a
  native PS1 Mouse seat is configured (`p1_device = "mouse"`, the default),
  the game's mouse flag `0x8007314a` is set and this wrapper defers to the
  game's own pointer and click handling instead (including Save/Load).
* Our settings are saved only to our own files; the option byte `0x8006f090`
  and the memory card are never written by our code.
