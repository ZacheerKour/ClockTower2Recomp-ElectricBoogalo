# Brief: Clock Tower II port

What a new session needs to pick up as the same developer. Rewrite it at each
handoff; keep it under two pages. Open work is in beads (`bd ready`), not here.

## How the port works

- `psxrecomp` translates the disc's MIPS code to C at build time and supplies the PS1
  hardware. The main executable runs as native code. The title and in-game modules are
  loaded at run time to about `0x80072000` and run in the interpreter, so every hook
  there first checks that its module is resident.
- `src/pcsettings` is our menu: hooks on the title Options and the Pause Menu, drawn
  with the game's own functions. It edits the port's settings files, never the memory
  card. Map of the files: top of `pcs.h`. Addresses: `OPTIONS_MENU_RE.md`,
  `PAUSE_MENU_RE.md`.
- `src/smooth/smooth.c` (hidden package `ct2.smooth`) watches the game draw and is meant to
  show a half-way picture between each two. Its hook sites are in `game.toml` and
  `src/smooth/gte_*_sites.inc`; the lists must stay the same. Why and how: `FRAME_RATE_RE.md`.
- Input: port 1 is a pad seat (keyboard plus any controller). `pcs_input_port_tick`
  plugs in a PS1 Mouse when the mouse moves and the pad again on a key or pad press.
  Title Options and Pause always keep the pad; our hooks drive those from the mouse.
  Everywhere else the window holds the mouse while it has the focus, whichever device
  is in port 1: scenes draw the game's own pointer, so a visible desktop cursor is a bug.
- There are two launchers. `Play.exe` (`tools/bootstrap.cpp`) runs `quick_start.ps1`
  and starts the game itself. `ClockTower2.exe` (`launcher/`) is only used by packaged
  releases or by running the script by hand.
- First run: the script takes a lock in `build/`, checks the folder path, submodules and
  disc (game.toml's hash) before any download, unpacks in `build/unpack.partial` and moves
  the result to `disc/<name size-date>`. Its last status line starts with `ERROR: ` on
  failure and `Play.exe` shows that text. `Play.exe` runs it in a kill-on-close job.
- After changing `tools/bootstrap.cpp`, run `devtest.py play-exe` and commit `Play.exe`.

## Goals (2026-12-16)

| Goal | Status | Next gap |
|---|---|---|
| G1 60 fps | Fail: 30.1 pictures per 60 vblanks in the first room (`devtest.py gameplay`). `src/smooth` is written and builds; it shows nothing yet | `ct2-aww.1`: see Next step |
| G2 Settings menu | Partial: `devtest.py check` 18/18, with Alt+Enter in a shown window | aspect row (owner), Vulkan row, atomic save |
| G3 Launcher | Partial: `devtest.py launcher` 33/33; clean clone built from a zipped disc, second start 1 s (game not started there) | `ct2-7zx.8`: game art, DPI, pad and keyboard |
| G4 Playtest-ready | Partial | playtest guide, clean clone, saves, sound |
| G5 GitHub-ready | Partial: guard found only `Play.exe` (no game data) | CI, third-party licences |

## Decisions by the owner

- The mouse must work in gameplay and the game's own menus by default.
- Sessions keep going on their own and chain; testing is local and repeatable.
- Waiting for an answer: pushing to GitHub, whether to offer widescreen.

## Testing

- `python tools/devtest.py build`, then `check`. Results build up in
  `build/devtest/results.log`; captures and logs are beside it. It uses its own saves.
- `python tools/devtest.py launcher` checks `Play.exe` and the setup script with a made-up
  disc and a stand-in for the toolkit. Nothing is downloaded.
- Both run real windows on a Windows desktop of their own (`tools/hidden_desktop.py`), so
  the owner sees nothing. `devtest.start(shown=True)` gives such a game to drive.
- `pacing <session folder>` reads a recorded play session. Count pictures, not ticks.
- `python tools/devtest.py gameplay` starts a hidden game in the first playable room: 2.5
  minutes the first time, then 9 seconds from a save state in `build/devtest/gameplay.pst`.
  A state only loads in the build that made it; after a rebuild it drives there again.
- `python tools/exe_dis.py` reads code in the main executable; with `--ram` it reads a
  `devtest.py dump`, which has the in-game module too. The debug server's write trace
  (`wtrace_*`) shows which code wrote an address; its function trace is empty in this build.
- Played by the owner on 2026-12-16 (recording): one pointer in scenes, mouse play in
  two rooms, Alt+Tab. Needs a person: Ctrl+F10 again, exclusive fullscreen, saves, how
  it feels.

- One working copy: this one. An older clone went to the Recycle Bin on 2026-12-16. Make
  clean-clone tests in a temporary folder and remove them afterwards.
- Texture upscaling (`ct2-8b6`) waits until the bugs are fixed.

## Open question

Ctrl+F10 did nothing the owner could see on 2026-12-16. The key arrives on the bench, but
it only freed the desktop cursor. It now also stops the mouse driving the game and shows
a message. If the message does not appear, the key is not reaching the window.

## Dead ends

- Mouse in port 2: the game's pointer reads port 1's type only.
- `p1_device = "mouse"`: the engine then ignores keyboard and pads, so those players
  cannot leave the title screen.
- `0x8006F49C` as the frame limiter: it stays 60 in 30 fps cutscenes and gameplay.
- The debug server's `turbo`: it does not speed the hidden game up (59.9 frames per second).
- The engine's old interpolation switches: rejected at this commit. See
  `psxrecomp/docs/FRAME_GENERATION.md`; it needs scene data written for this title.
- Engine vertex tracking (`pgxp_load_projection`, `pgxp_tag_word_source`) for the half-way
  picture: the first needs Wobble Fix on, the second needs a `PSX_PGXP=1` build.
- A game folder with accents or Japanese: the toolkit's `check_generated_sources.cmake`
  drops those letters, so the script refuses it. Disc folders with them work.
- 60 fast Alt+Enter presses on the old code did not crash here; the sync was added because
  the same race did crash window resizing (d463c65).
- Stepped mouse moves in tests: the game snaps its pointer on any frame without motion.

## Next step

`ct2-aww.1`, 60 fps. Read `docs/FRAME_RATE_RE.md`, then `src/smooth/smooth.c`.

Measured in the entrance hall on 2026-12-16 (`devtest.py gameplay`, then `mod_cmd name=smooth`):
51 units, 35 matrices, 2869 vertices; 553 of 554 polygons found all their vertices and the
previous picture's matrix, 61 of them by the smallest-polygon rule. The game still draws 30.2
pictures per 60 vblanks. **No picture has been redrawn yet**: all 172 were skipped with "copy in
the list", because every draw list has a VRAM copy or upload command and `command()` gives up.

1. Find that command (opcode 0x80 to 0xDF, its rectangles, and where in the list it is). If it
   does not touch the picture or a texture drawn before it, skip over it instead of giving up.
   If a texture depends on it, the snapshot after the list may already be right.
2. `smooth` with `args="mode 2"`, then `args=compare`: the result is the number of differing
   pixels out of 122880 (`compare`), with `smooth-compare.rgb` to look at. Fix what differs.
   Make it a check in `devtest.py`.
3. `args="mode 1"`: prove 60 different pictures per 60 vblanks while something moves with
   `present_seq`, the game still at 30 and 1:1 speed. Look at the pictures, not only counts.

Not handled yet in `smooth.c`: camera cuts, objects that jump, Wobble Fix and perspective
texturing on (it redraws with whole-pixel positions), Vulkan and Software.

After that: the other `ct2-aww` beads, then `ct2-7zx.8`, `ct2-33k.8`, `ct2-33k.7`, then G4
and G5 (playtest guide, issue templates, CI, third-party licences).
