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
  On a monitor above 60 Hz it fills in more, and shows everything one vblank (17 ms) later; this needs the
  Present Thread (off by default, see Next step) and no Shader. The choice is an option of the package in `mods/state.toml`. Its hook sites are in `game.toml` and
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

## Goals (2026-12-17)

| Goal | Status | Next gap |
|---|---|---|
| G1 60 fps | Partial: 60 different pictures per second, game still 30 steps at 1:1, in the opening cutscenes, pause and three rooms, two chases, also at 16:9 and with Wobble Fix while walking (`film.py explore`, no odd picture); the pointer too; the opening movie keeps its own even 30. With Present Thread on, 100 and 144 on a monitor of that rate (`devtest.py fast`, the engine only told so); not under a heavy graphics load. Scripted input, RTX 4070 SUPER | a person looking at a fast monitor; later chapters |
| G2 Settings menu | Partial: part of `devtest.py check`, with Alt+Enter in a shown window | Aspect Ratio and Shader rows done; Ctrl+F10 confirmed by the owner on 2026-12-17; Vulkan stays off the menu, see Next step |
| G3 Launcher | Partial: `devtest.py launcher` 33/33; clean clone built from a zipped disc, second start 1 s (game not started there) | `ct2-7zx.8`: game art, DPI, pad and keyboard |
| G4 Playtest-ready | Partial | `docs/PLAYTEST.md` (the bug template links to it), clean clone, saves, sound |
| G5 GitHub-ready | Partial: CI, guard, issue templates and `THIRD_PARTY.md` written; guard clean except `Play.exe` | the first CI run (`f0558b3`) passed; texts for the release |

## Decisions by the owner

- The mouse must work in gameplay and the game's own menus by default.
- Sessions keep going on their own and chain; testing is local and repeatable.
- 2026-12-16 (relayed by the session that plans the work): offer widescreen. The port must support all
  modern resolutions and monitor types, and old ones, with native or AI-assisted upscaling and
  modern shaders. Installing the Vulkan SDK is fine.
- 2026-12-16: the owner approved pushing `fix/input-and-settings` as it was, known bugs included. Ask again before
  later pushes, a pull request or a merge to `main`.

## Testing

- `python tools/devtest.py build`, then `check`. Results build up in
  `build/devtest/results.log`; captures and logs are beside it. It uses its own saves.
- `python tools/devtest.py launcher` checks `Play.exe` and the setup script with a made-up
  disc and a stand-in for the toolkit. Nothing is downloaded.
- Both run real windows on a Windows desktop of their own (`tools/hidden_desktop.py`), so
  the owner sees nothing. `devtest.start(shown=True)` gives such a game to drive.
- `pacing <session folder>` reads a recorded play session. Count pictures, not ticks.
- `devtest.py smooth`, `movie`, `states`, `wide`, `vulkan` and `fast` run one part of the check each (`wide` needs Pillow). `tools/film.py` (numpy,
  Pillow) does the long runs: `explore <seconds> <seed> [option] [state]` clicks about, films and flags
  any picture unlike both its neighbours; `options` compares render options in a still room. Output:
  `build/devtest/film/`. `PSX_DEBUG_PORT=4371` (or another) runs a second game beside the first.
- `present_seq` (`shown()`) holds at most 32 pictures, leaves out ones that did not change, and sees
  no movies. For movies start the game with `PSX_DISPLAY_RING=1` and read `display_ring_get` by frame.
- Gameplay is point and click: the pad moves the pointer, Cross sends Alyssa there
  (`devtest.walk(d, 110, 130)` crosses the hall with a panning camera).
- `python tools/devtest.py gameplay` starts a hidden game in the first playable room: 2.5
  minutes the first time, then 9 seconds from a save state in `build/devtest/gameplay.pst`.
  It also loaded in later builds on 2026-12-16; if one refuses it, the bench drives there again.
- `devtest.chase(d)` brings the girl with the knife into the bathroom, `send_chaser(d, who)` an enemy into most
  rooms: `FRAME_RATE_RE.md`, "Reaching a chase". States: `build/devtest/chase/sb0.pst` (girl), `ss4.pst` (zombie).
  A chase is over in seconds, so film it with `explore <s> <seed> <option> <state> 6`: loads it again every 6 clips.
- `present_seq` is taken before the shaders run. To see a shader use `window_picture` (`present_shot`).
- `python tools/exe_dis.py` reads code in the main executable; with `--ram` it reads a
  `devtest.py dump`, which has the in-game module too. The debug server's write trace
  (`wtrace_*`) shows which code wrote an address; its function trace is empty in this build.
- Played by the owner on 2026-12-16 (recording): one pointer in scenes, mouse play in
  two rooms, Alt+Tab. Confirmed on 2026-12-17: Ctrl+F10 in a real window. Needs a person:
  exclusive fullscreen, saves, how it feels.

- One working copy: this one. An older clone went to the Recycle Bin on 2026-12-16. Make
  clean-clone tests in a temporary folder and remove them afterwards.
- Texture upscaling (`ct2-8b6`) waits until the bugs are fixed.
- The Vulkan SDK is unpacked in `C:/VulkanSDK/1.4.363.0` (copy only); set `VULKAN_SDK` to it to build that
  renderer. Players' own builds do not have it.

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
- `press` on the bench while the PS1 Mouse is in port 1: it goes out as a mouse packet, which has no Start. Send `host_key` first.
- Held `host_key` in a hidden window: the pad never sees it, only our own menus and the change of device do.
- A slow second now and then in a long run: it also happens without our changes while the owner plays another game on
  this PC. Compare with a run on `PSX_HOST_REFRESH_HZ=60 PSX_PRESENT_THREAD=0` before looking for a cause.
- Drawing a display-rate picture in its own buffer: the engine reads it from the buffer on the screen (empty pictures).
- Filling in right after the flip without the later vblank: the next picture is not drawn yet and the engine asks only once.
- Timing checks while another project compiles: 23 vblanks per second, four false failures. Look at the processor first.
- Stepped mouse moves in tests: the game snaps its pointer on any frame without motion.

- Finding cuts by one object's movement on the screen: near the camera it passes 60 pixels in every
  picture. Use the median of all vertices, and movement in the room for one object.
- Calling a picture odd at 0.8 of the step over two: a fast pan past stripes reaches 0.83. The limit is 0.9.
- Clicking again and again on the same spot to walk Alyssa: she stops when a click lands on her.
- Timing a movie by polling screenshots or `video_info`: it misses flips and looks uneven.
- Dithering off: the half-way picture differs by 1 of 255 in one small patch. Not visible, left as it is.
- Filming with `mode 2`: half-way pictures are not shown in it, so a flicker check passes whatever happens.

## Next step

1. `ct2-aww.7`, open: the code is in, behind Present Thread. Off by default because with another game using up to 77% of the
   graphics card it fell to 75-81 pictures at 100 and 144 Hz and lost half-way pictures, while the old way kept its 60. At other
   times (load not measured) it gave 100/120/144 and no odd picture (rooms, a chase, 16:9, Wobble Fix). The full check was
   53/60 under that load, so run it again with the card free, compare old and new under load (where are pictures lost:
   `render_thread`, `timed_skipped`), then decide the default: `present_thread = true` in game.toml and
   `PRESENT_THREAD TOGGLE(1, ...)` in `pcs_settings.cpp`, README and `PERFORMANCE.md`. Probes: `build/devtest/vk/` (`fast.py`, `soak.py`).
2. `ct2-7zx.8`, the launcher. Read, nothing written yet. Plan: `ClockTower2.exe` (SDL; pad, keyboard, mouse, DPI, title
   style) is already built into `build/quick`, so `Play.exe` stays the setup window only and opens it when setup succeeds
   (`OnPrepFinished` -> `--no-default-search --disc <path>`, as the last lines of `quick_start.ps1` do), then closes; its
   PLAY button and Ready state go. Also Enter = Browse, and per-monitor DPI (`WM_DPICHANGED`). In `launcher/src/main.cpp`:
   wait for the game hidden and come back with a message when it ends with an error (SDL gives no exit code for a process
   started with the BACKGROUND property; the engine writes `psx_last_run_report.json` in the game folder), copy the memory
   cards before each start, a picture from the player's own disc behind the menu (which file on the disc: not looked for).
   Then `devtest.py play-exe`, `devtest.py launcher`, commit `Play.exe`.
3. `ct2-0jq`: `docs/PLAYTEST.md`, a clean clone that reaches gameplay. Then `ct2-8b6`: textures.

Vulkan is measured (60 pictures, `devtest.py vulkan`) and stays off the menu: no Shader, no Render Thread, no more than
60 there, and players' builds do not contain it. `offer_vulkan = true` in game.toml turns it on for a build that has it.
Shader row (Display page): Off, Sharp, Vivid, Film; files in `mods/preloaded/packages/ct2.pc-settings/1.0.0/shaders`.
HDR: the engine has none (`ct2-pn3.2`). High DPI: the game window asks Windows for it, not tried on such a screen.
On Game Over the pointer moves 30 times per second: that screen is flat and gets no half-way picture.
`ct2-33k.8`: our own saves of settings.toml are atomic; the engine's (`psx_video_apply_live`) need an upstream fix.
