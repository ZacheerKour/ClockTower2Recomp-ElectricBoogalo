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
  Present Thread (on by default since 2026-12-17) and no Shader. The choice is an option of the package in `mods/state.toml`. Its hook sites are in `game.toml` and
  `src/smooth/gte_*_sites.inc`; the lists must stay the same. Why and how: `FRAME_RATE_RE.md`.
- Input: port 1 is a pad seat (keyboard plus any controller). `pcs_input_port_tick`
  plugs in a PS1 Mouse when the mouse moves and the pad again on a key or pad press.
  Title Options and Pause always keep the pad; our hooks drive those from the mouse.
  Everywhere else the window holds the mouse while it has the focus, whichever device
  is in port 1: scenes draw the game's own pointer, so a visible desktop cursor is a bug.
- `Play.exe` (`tools/bootstrap.cpp`) is the setup window: it runs `quick_start.ps1`, then opens the launcher
  `build/quick/ClockTower2.exe` (`launcher/`, SDL; also the one in packaged releases) and closes. The launcher copies the
  memory cards to `saves/backup/` (the last ten that differ), hides while the game runs, and comes back with a message
  if the game ends with an error. Its picture is movie frame 2002 of `FC.FC`, decoded from the player's disc at each
  start by `launcher/src/movie_frame.cpp`; nothing is stored.
- Memory cards: `memcard_dir` counts from the `game.toml` in use. A build from source uses the repository's, so the cards
  (the owner's too) are in `saves/` of the repository, not in `build/quick/saves`, where only recordings are. The launcher
  looked in the wrong one until 2026-12-17, so no card was ever copied in such a build before.
- First run: the script takes a lock in `build/`, checks the folder path, submodules and
  disc (game.toml's hash) before any download, unpacks in `build/unpack.partial` and moves
  the result to `disc/<name size-date>`. Its last status line starts with `ERROR: ` on
  failure and `Play.exe` shows that text. `Play.exe` runs it in a kill-on-close job.
- After changing `tools/bootstrap.cpp`, run `devtest.py play-exe` and commit `Play.exe`.

## Goals (2026-12-17)

| Goal | Status | Next gap |
|---|---|---|
| G1 60 fps | Partial: 60 different pictures per second, game still 30 steps at 1:1, in the opening cutscenes, pause and three rooms, two chases, also at 16:9 and with Wobble Fix while walking (`film.py explore`, no odd picture); the pointer too; the opening movie keeps its own even 30. 100 and 144 on a monitor of that rate (`devtest.py fast`, the engine only told so), 73-79 on a completely full graphics card. Scripted input, RTX 4070 SUPER | a person looking at a fast monitor; later chapters |
| G2 Settings menu | Partial: part of `devtest.py check`, with Alt+Enter in a shown window | Aspect Ratio and Shader rows done; Ctrl+F10 confirmed by the owner on 2026-12-17; Vulkan stays off the menu, see Next step |
| G3 Launcher | Partial: `devtest.py launcher` 47/47, with the disc's picture, card copies and the return after an error, which names the game's report | `Play.exe` on a second screen with another scale, never seen |
| G4 Playtest-ready | Pass by script (`devtest.py clone` 16/16 at `aad727b`, 2026-12-17): a clean clone with no tools but Git builds, opens the launcher, and with a controller reaches the first room (true picture of the window, 30 steps a second, sound), changes a key and a button, saves, and loads the save back. `docs/PLAYTEST.md` is the tester's page | a person playing |
| G5 GitHub-ready | Partial: CI, guard, issue templates and `THIRD_PARTY.md` written; guard clean except `Play.exe` | the first CI run (`f0558b3`) passed; texts for the release |

## Decisions by the owner

- The mouse must work in gameplay and the game's own menus by default.
- Sessions keep going on their own and chain; testing is local and repeatable.
- 2026-12-16 (relayed by the session that plans the work): offer widescreen. The port must support all
  modern resolutions and monitor types, and old ones, with native or AI-assisted upscaling and
  modern shaders. Installing the Vulkan SDK is fine.
- 2026-12-16: the owner approved pushing `fix/input-and-settings` as it was, known bugs included. Ask again before
  later pushes, a pull request or a merge to `main`.
- 2026-12-17: xBR is the native way to sharper textures, **and** an AI option is added. The owner knew that it turns Smooth Motion off
  (30 pictures), and that each player needs the 45 MB upscaler and makes the textures from their own disc.
- 2026-12-17 (relayed): no new launcher screenshots in the public repo, because they show a picture from the game. Do not ask again.

## Testing

- `python tools/devtest.py build`, then `check`. Results build up in
  `build/devtest/results.log`; captures and logs are beside it. It uses its own saves.
- `python tools/devtest.py launcher` checks `Play.exe` and the setup script with a made-up
  disc and a stand-in for the toolkit. Nothing is downloaded.
- Both run real windows on a Windows desktop of their own (`tools/hidden_desktop.py`), so
  the owner sees nothing. `devtest.start(shown=True)` gives such a game to drive.
- Each line in `results.log` says how busy the processor and the graphics card were. `tools/gpu_load.py <percent>` makes a
  graphics load; `build/devtest/vk/ab.py <percent> <rounds> old,new60,new100` compares the ways under it (`BURN=12` adds processor load).
  Repeat by turns: on a full card one run says nothing (60, 59, 35 and 40 pictures from the same settings).
- `devtest.py clone` (`tools/test_clone.py`, about 10 minutes) plays the players' build, which has no debug server: an
  `XInput1_4.dll` of ours beside the game is a real controller to SDL and copies the picture just before the game shows it
  (`SwapBuffers` in the game's import table), memory is read from outside, sound goes to a file. With `keep` the folder
  `%TEMP%/ct2-clean-clone` stays and is used again (it has the commit it was cloned at); without it the folder goes.
- `tools/textures.py` compares the texture filters and texture packs in the hall, in a 1856x1392 window at 8x.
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
- A save holds the game's state from the moment Alyssa came into the room, with that Play Time: the game keeps that copy itself
  (at `0x8006f4a8`, the live one is at `0x800708c8`). Two saves 20 seconds apart are the same bytes. Not a bug of ours.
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
- Refusing a half-way picture the card has not finished (`output_ready` in `provide`): on a full card it lost up to half of
  them, more with Present Thread on. OpenGL keeps the order without it; the engine's Vulkan side makes the same check itself.
- 73-79 pictures at 100 and 144 Hz on a completely full graphics card (`gpu_load.py 110`, and once beside World of Warcraft):
  the engine drops the pictures in between, the half-way ones stay, and it was never below the 60 of the old way. Not a bug of ours.
- The game's title pictures are in packed archives (`FLV1`, `EXS`), not plain TIMs; the movies are the easy source of art.
- Timing checks while another project compiles: 23 vblanks per second, four false failures. Look at the processor first.
- Pictures of the game's OpenGL window on the hidden desktop: `PrintWindow` with 1 or 3 and `BitBlt` from its DC give black,
  `PrintWindow` with 0 gives the frame with black inside, which a "something is lit" check takes for a picture.
- Keys in play on the hidden desktop: no window there has the focus, and the game reads keys only with it. Single posted
  keys do reach our menus. Do not fake the focus: the game would then hold the owner's mouse.
- `0x8006F344` as a 60 Hz clock: it goes up about 64 times a second. Pictures (`0x8006F350`) are exact.
- Trying a texture pack after loading a save state: 0 of 834,349 draws used it, because the state does not say which textures
  were loaded. Start with New Game: 83% in the hall. The Texture Filter choice Stable looks the same as Nearest in a still room.
- Judging a texture pack by one picture, or by the engine's `applied_draws`: with Smooth Motion every other picture lacks the pack while
  the count says all is well. `tools/textures.py` takes its picture without Smooth Motion and then counts the ones that differ.
- Stepped mouse moves in tests: the game snaps its pointer on any frame without motion.

- Finding cuts by one object's movement on the screen: near the camera it passes 60 pixels in every
  picture. Use the median of all vertices, and movement in the room for one object.
- Calling a picture odd at 0.8 of the step over two: a fast pan past stripes reaches 0.83. The limit is 0.9.
- Clicking again and again on the same spot to walk Alyssa: she stops when a click lands on her.
- Timing a movie by polling screenshots or `video_info`: it misses flips and looks uneven.
- Dithering off: the half-way picture differs by 1 of 255 in one small patch. Not visible, left as it is.
- Filming with `mode 2`: half-way pictures are not shown in it, so a flicker check passes whatever happens.

## Next step

1. `ct2-8b6`, textures: compared; the owner chose both. xBR (Texture Filter row, Nearest = off): stair-steps on slanted edges
   go, the same in the half-way pictures, 60 a second; it works only where a texel covers 2 or more window pixels. AI packs (the engine's
   `psx.enhancement.hd-textures` with Real-ESRGAN, downloaded with the owner's yes to `build/devtest/upscaler/`; 118 textures in 1 to
   4 seconds, 83% of what is drawn in the hall): x4plus is sharp but invents lines on walls and in pictures, animevideov3 is soft and
   true. **But with Smooth Motion a pack flickers**: the half-way pictures show the original textures, because the engine's
   `PsxPresentationMaterial` has no field for a replacement. So a pack needs Smooth Motion off (30 pictures), or a change in the engine.
   Engine limit: `ct2-2w5`. Picture: `build/devtest/textures/compare.png` (brightened 1.5 times).
   **Build the option now** (nothing of it exists yet; a plan from reading the code, not tried):
   - Row "AI Textures" Off/On under Textures (Graphics page; `pcs.h`, `pcs_ui.c`, `pcs_settings.cpp`), off by default, RESTART TO APPLY, OpenGL
     only. Saves like Smooth Motion does, in `mods/state.toml`: `psx_mod_feature_enable("psx.enhancement.hd-textures", "hd-textures", on)`,
     options `replacements` and `dump` both true (the engine's draw code handles both at once), then `psx_mod_save_selection()`.
   - While it is active this session, Smooth Motion is off and its row says why; the player's own Smooth Motion choice stays saved.
   - Folder: the engine makes `mods/texture-packs/<game-id>/{dumps,replacements}` by itself (`mod_runtime.cpp:1917`), outside
     `mods/bundled`, which builds overwrite. Textures are collected while playing and are enlarged before the next start.
   - The launcher, at PLAY with the option on: no upscaler yet = its Ask screen offers the download (name, source, 45 MB; no = play without);
     then fetch, check SHA-256 `abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d`, unpack (miniz is linked in).
     Then enlarge each dump that has no replacement, as `enlarge()` in `tools/textures.py` does: edge of 8 repeated, transparent parts filled
     from their neighbours, alpha kept at 0, 143 or 255. Model `realesr-animevideov3` (true to the art; x4plus invents lines). A failure
     or a cancel must never stop the game from starting. Linux: no tested archive, so hide the row or say so there.
   - Open: does the game read the folder if it is started without the launcher (yes, with what is there); menu text and captions in
     textures (a "Chapter" title and the HUMAN logo are in the dumps): look at them enlarged.
   - Checks: `devtest.py check` (row, saved, Smooth Motion off, pack drawn in every picture), `launcher` (with a made-up upscaler and no download).
     Then README, `docs/PLAYTEST.md`, `THIRD_PARTY.md`. No texture or upscaler in the repository or a release.
2. Nothing else is ready that does not need the owner or the engine's authors (`ct2-33k.8`, `ct2-dqg`, `ct2-pn3.2`).
3. Questions for the owner: a push of this branch; a look at their fast monitor; a play test with `docs/PLAYTEST.md`.
4. Tell the owner: their own settings.toml may still say
   `present_thread = false`: turn the row on (Performance page) and look at their 100 Hz monitor. `build/quick` is older.

Vulkan is measured (60 pictures, `devtest.py vulkan`) and stays off the menu: no Shader, no Render Thread, no more than
60 there, and players' builds do not contain it. `offer_vulkan = true` in game.toml turns it on for a build that has it.
Shader row (Display page): Off, Sharp, Vivid, Film; files in `mods/preloaded/packages/ct2.pc-settings/1.0.0/shaders`.
HDR: the engine has none (`ct2-pn3.2`). High DPI: the game window asks Windows for it, not tried on such a screen.
On Game Over the pointer moves 30 times per second: that screen is flat and gets no half-way picture.
`ct2-33k.8`: our own saves of settings.toml are atomic; the engine's (`psx_video_apply_live`) need an upstream fix.
