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
| G1 60 fps | Fail: 30.1 pictures per 60 vblanks in the first room (`devtest.py gameplay`). Cause found, route chosen, nothing built | `ct2-aww.1`: see Next step |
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
- A game folder with accents or Japanese: the toolkit's `check_generated_sources.cmake`
  drops those letters, so the script refuses it. Disc folders with them work.
- 60 fast Alt+Enter presses on the old code did not crash here; the sync was added because
  the same race did crash window resizing (d463c65).
- Stepped mouse moves in tests: the game snaps its pointer on any frame without motion.

## Next step

`ct2-aww.1`, 60 fps. Read `docs/FRAME_RATE_RE.md` first: it has the cause, the timeline, the
model format and the route in six steps. In short: the game waits 2 vblanks per picture and
steps its logic once per picture, so the port must draw the half-way picture itself. Each
picture is finished long before it is shown, and every model part has one known matrix, so
this needs no added delay and no change to the game.

Build it as new files (for example `src/smooth/`, added to `hook_globs` in `title.toml`),
with `mod_function_entry_funcs` in `game.toml`. Start with the check that rebuilds the game's
own picture without interpolation and compares the two.

After that: the other `ct2-aww` beads, then `ct2-7zx.8`, `ct2-33k.8`, `ct2-33k.7`, then G4
and G5 (playtest guide, issue templates, CI, third-party licences).
