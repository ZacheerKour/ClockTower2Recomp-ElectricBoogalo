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

## Goals (2026-12-17)

| Goal | Status | Next gap |
|---|---|---|
| G1 60 fps | Partial: 60 different pictures per second, game still 30 steps at 1:1, in the opening cutscenes, pause and three rooms, two chases, also at 16:9 and with Wobble Fix while walking (`film.py explore`, no odd picture); the pointer too; the opening movie keeps its own even 30. Scripted input, RTX 4070 SUPER | `ct2-aww.7`: fast monitors; `ct2-aww.4`: Vulkan |
| G2 Settings menu | Partial: part of `devtest.py check`, with Alt+Enter in a shown window | Aspect Ratio and Shader rows done; Ctrl+F10 (`ct2-33k.11`), Vulkan |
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
- `devtest.py smooth`, `movie`, `states` and `wide` run one part of the check each (`wide` needs Pillow). `tools/film.py` (numpy,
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
  two rooms, Alt+Tab. Needs a person: Ctrl+F10 again, exclusive fullscreen, saves, how
  it feels.

- One working copy: this one. An older clone went to the Recycle Bin on 2026-12-16. Make
  clean-clone tests in a temporary folder and remove them afterwards.
- Texture upscaling (`ct2-8b6`) waits until the bugs are fixed.
- The Vulkan SDK is unpacked in `C:/VulkanSDK/1.4.363.0` (copy only); set `VULKAN_SDK` to it to build that
  renderer. Players' own builds do not have it.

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
- `press` on the bench while the PS1 Mouse is in port 1: it goes out as a mouse packet, which has no Start. Send `host_key` first.
- Held `host_key` in a hidden window: the pad never sees it, only our own menus and the change of device do.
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

1. `ct2-aww.4`: 60 pictures on Vulkan, not measured. `build/debug` has it; the engine refuses it until game.toml says
   `[video] offer_vulkan = true`. It drew the right picture at every shape; its window cannot be captured.
2. `ct2-aww.7`: pictures at the monitor's own rate. The owner's monitor is 100 Hz (engine log), where 60 do not divide
   evenly. The engine has display-rate slots (`psxrecomp/docs/FRAME_GENERATION.md`); `smooth.c` passes no prepare callback.
   `PSX_HOST_REFRESH_HZ=144` pretends to be such a monitor. Post effects are not armed there.
3. `ct2-7zx.8`: `Play.exe` is plain Win32 with no keyboard or pad control or DPI and closes when the game starts;
   `launcher/` (SDL) has all three.
4. `ct2-0jq`: `docs/PLAYTEST.md`, a clean clone that reaches gameplay. Then `ct2-8b6`: textures.

Shader row (Display page): Off, Sharp, Vivid, Film; files in `mods/preloaded/packages/ct2.pc-settings/1.0.0/shaders`.
HDR: the engine has none (`ct2-pn3.2`). High DPI: the game window asks Windows for it, not tried on such a screen.
On Game Over the pointer moves 30 times per second: that screen is flat and gets no half-way picture.
`ct2-33k.8`: our own saves of settings.toml are atomic; the engine's (`psx_video_apply_live`) need an upstream fix.
