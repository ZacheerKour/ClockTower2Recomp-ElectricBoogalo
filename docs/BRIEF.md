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
- `src/smooth/smooth.c` (hidden package `ct2.smooth`) watches the game draw and shows a
  half-way picture between each two. The Smooth Motion row (Performance page) turns it off;
  the choice is an option of the package in `mods/state.toml`. Its hook sites are in `game.toml` and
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
| G1 60 fps | Partial: 60 different pictures per second while walking in the entrance hall, game still at 30 steps and 1:1 (`devtest.py smooth`, 5/5). Scripted input, RTX 4070 SUPER | `ct2-aww.3`: cuts, cutscenes, chases, loads |
| G2 Settings menu | Partial: `devtest.py check` 26/26, with Alt+Enter in a shown window | aspect row (owner), Vulkan row, atomic save |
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
- `python tools/devtest.py smooth` checks only the 60 fps part. `present_seq` holds at most 32
  pictures and leaves out ones that did not change, so count new pictures per second by time.
- Gameplay is point and click: the pad moves the pointer, Cross sends Alyssa there
  (`devtest.walk(d, 110, 130)` crosses the hall with a panning camera).
- `python tools/devtest.py gameplay` starts a hidden game in the first playable room: 2.5
  minutes the first time, then 9 seconds from a save state in `build/devtest/gameplay.pst`.
  It also loaded in later builds on 2026-12-16; if one refuses it, the bench drives there again.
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
- Saving Smooth Motion in settings.toml: the engine writes `frame_interpolation` and
  `frame_generation` itself, and its loader drops `frame_interpolation_fps` below 90.
- A game folder with accents or Japanese: the toolkit's `check_generated_sources.cmake`
  drops those letters, so the script refuses it. Disc folders with them work.
- 60 fast Alt+Enter presses on the old code did not crash here; the sync was added because
  the same race did crash window resizing (d463c65).
- Stepped mouse moves in tests: the game snaps its pointer on any frame without motion.

## Next step

`ct2-aww.3` (claimed): 60 fps in every scene type. `ct2-aww.1` and `.2` are closed.

1. Camera cuts and objects that jump are **not handled**: between two unrelated pictures the
   half-way one is wrong. Measured over the opening cutscenes (6698 pictures): at 12 pictures the
   median half movement is 20 to 255 pixels, at all others under 12. So show the game's newer
   picture unmoved when the median is over about 14, and leave one polygon unmoved when it alone
   jumps. `build/devtest/intro.py 14000` (5 minutes) made the data in `build/devtest/intro/`:
   `sheet*.png` are the scenes, `log.json` the numbers. To run it again, apply the logging in
   `build/devtest/movement-log.patch`, which is not in the tree.
2. Look at the in-between pictures at cuts (`present_seq`; `build/devtest/seq.py`, `close.py` and
   `track.py` capture, enlarge and measure). Then chases, loads, movies, other rooms. Update the
   frame rate text in `README.md` and `docs/PERFORMANCE.md`, which still says 30.
3. Wobble Fix and perspective texturing on: `smooth.c` redraws with whole-pixel positions. Untested.

`ct2-aww.4`: Vulkan cannot be tested on this PC as it is. The build log says the Vulkan SDK
(headers, glslc) is missing, so that renderer is a stub. Installing it is the owner's choice.
The same holds for `ct2-33k.7`; its blank Renderer row comes from a saved `vulkan` while the menu
offers two choices (`pcs_setting_info`).

`ct2-33k.8`: our own saves of settings.toml are now atomic; the engine's own writes
(`psx_video_apply_live`) are not and need an upstream fix.

After that: `ct2-aww.5`, then `ct2-7zx.8`, then G4 and G5 (playtest guide, issue templates, CI,
third-party licences). For `ct2-7zx.8`: `Play.exe` is plain Win32 with no keyboard or pad control
and closes when the game starts; `launcher/` (SDL) already has both, and DPI.
