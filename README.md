# Clock Tower II: The Struggle Within — Recompiled

A native PC port of the PlayStation game *Clock Tower II: The Struggle Within*
(USA, SLUS-00695), built with the [PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp)
static recompiler. The game's MIPS code is translated to C at build time from
**your own disc** and linked against PSXRecomp's PS1 hardware runtime.

This repository contains **no game code, no game data and no BIOS**. You need
your own copy of the game (a `.cue`/`.bin` image of SLUS-00695). Generated code
lives in the ignored `build/` folder and is never committed.

Status: early development. The game boots, plays its movies, reaches the title
screen, its menus and gameplay. Work in progress: an in-game **PC Settings**
menu drawn with the game's own menus and fonts.

## Quick start (Windows)

1. Install [Git for Windows](https://git-scm.com/downloads/win) and clone the repository with its submodules:

   ```powershell
   git clone --recurse-submodules https://github.com/ZacheerKour/ClockTower2Recomp-ElectricBoogalo
   ```

   Use a folder whose path has only English letters, such as `C:\Games`. The build tools cannot work in
   others. Your disc can be anywhere.

2. Open the cloned folder and double-click **`Play.exe`** (or run `.\Play.exe` from a terminal).
   - On the first run it asks for your own disc: a `.7z` or `.zip` containing a `.cue`/`.bin`, or a
     `.cue`/`.bin` or `.chd` directly. A 2048-byte `.iso` is refused: it has lost the movies and voices.
     You can also drag a disc file onto **`Play.exe`**, or use `.\Play.exe -Disc "C:\path\to\disc.7z"`.
   - It checks that the disc is the right one before it downloads anything. Archives are unpacked once into
     the ignored `disc\` folder. If the pinned build toolchain is not
     already cached, it downloads it to `%LOCALAPPDATA%\ClockTower2Recomp` (about 200 MB, one time).
   - It then builds the port once and opens the launcher (next section). Press **PLAY** there.
   - Later runs skip the build and go straight to the launcher. Use
     `.\Play.exe -Rebuild` to force a rebuild. The setup window's source is `tools/bootstrap.cpp`; the setup
     itself is `tools/quick_start.ps1`, which also runs on its own:
     `powershell -ExecutionPolicy Bypass -File tools\quick_start.ps1 -Disc <file> -NoLaunch`.

The repository still contains no game data or BIOS; you supply your own disc.

## Building (Linux)

```sh
sudo apt install git build-essential cmake ninja-build python3 \
    libgl-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
    libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev libasound2-dev libpulse-dev
git clone --recurse-submodules <this repository>
cd ClockTower2Recomp
python3 psxrecomp/tools/title.py build --project-root . --mode quick \
    --cmake-arg=-DCMAKE_BUILD_TYPE=Release \
    --disc "/path/to/Clock Tower II - The Struggle Within (USA).cue"
```

`-DCMAKE_BUILD_TYPE=Release` builds optimized code; leave it out for a debug
build (10-15% slower). PSXRecomp's `--mode release` also needs your own
retail BIOS image.

Windows and macOS follow PSXRecomp's
[getting started guide](psxrecomp/docs/GETTING_STARTED.md).

## Playing: the launcher

On Windows, `Play.exe` above opens it. It is `build/quick/ClockTower2`, the same one that comes with
packaged releases, and the one to start on Linux. It shows a picture from your own disc, looks
for your copy of the game and starts it. If the game stops with an error, it comes back and says so.

* **Where it looks:** the game's `disc` folder, the folder you last played from,
  Downloads, Desktop, Documents, and `Games`, `ROMs`, `PSX` and `Emulation` in
  your home folder. To look somewhere else, use **BROWSE** or drag the file onto
  the window.
* **What it opens:** `.cue`/`.bin`, `.chd`, `.zip` (with a cue/bin or chd inside)
  and `.iso`/`.img`. A zip is unpacked once into the game's `disc` folder (you
  need about 450 MB free). Your zip is left as it is.
* **What it checks:** the disc's serial must be SLUS-00695. A cue/bin or chd
  that matches the known good dump is marked **VERIFIED**. Other versions of the
  game (Japanese, European) are listed but can't be played. Other games are
  never listed. A 2048-byte `.iso` has lost the movies and voices: the launcher
  warns you before playing it.
* **Controls:** keyboard (arrows, Enter, Esc), mouse (left click selects,
  right click goes back) or controller. The prompts at the bottom follow what you
  last used. Alt+Enter or F11 switches fullscreen.
* It remembers your disc and fullscreen choice in `launcher.ini` next to it.
* **Memory cards:** before each start it copies both cards, if they changed, to
  `saves/backup/<date>` and keeps the last ten (`saves` is in this repository's folder, or beside the game
  in a packaged release). To go back, copy the files of one
  of them over those in `saves` while the game is closed.

In the game, the keyboard, any controller and the mouse all work from the
start. Move the mouse and the game's own **PlayStation Mouse** support takes
over: left click to interact/confirm, right click to open the Pause Menu or go
back. Press a bound key or a controller button and the pad is back. Mouse speed
and pointer capture are under **PC Settings > Controls** and apply at once.
Ctrl+F10 takes the mouse away from the game, or gives it back.

From a terminal: `ClockTower2 --play` starts the game without waiting for **PLAY**,
`--list` prints what it finds, `--search <folder>`
adds a folder (`--no-default-search` skips the usual ones), and anything after
`--` is passed to the game. To skip the launcher, start the game directly with
`--disc <file>`.

Screenshots: [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md#launcher).

## Performance

The game shows **60 different pictures a second**. In gameplay and real-time cutscenes
the original draws 30; the port draws one half-way between each two, and the game still
runs at its own speed. Turn it off under **PC Settings > Performance > Smooth Motion**.
It needs the OpenGL renderer; movies keep the game's own rate.
The render thread is on by default. If your GPU can't
hold 60 fps at the default 4x render scale, set **PC Settings > Graphics >
Render Scale** to **Automatic**. It draws at your screen's resolution and
lowers the scale, down to the original 1x, whenever a frame would be late.
Measurements and details: [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Sharper textures

**PC Settings > Graphics > Texture Filter > xBR** smooths stair-steps on slanted edges as the game draws, with
nothing to download and Smooth Motion still on.

**AI Textures** (same page, Windows, OpenGL renderer) gives the game's own textures 4 times the detail. It is
off at first, and nothing comes with this port: your PC makes them from your disc.

1. Turn it on and restart. The game then collects each texture it draws, into
   `mods/texture-packs/SLUS-00695/dumps` beside the game.
2. At the next **PLAY** the launcher asks once to download
   [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (45 MB, version 0.2.5.0, checked by its SHA-256) into
   `upscaler` beside the game. Then, at each start, it enlarges the textures that have no enlarged version yet,
   into `replacements` (about 3 seconds for one room's 118 on an RTX 4070 SUPER). Esc starts the game without waiting.
   **PLAY WITHOUT IT**, a failed download or anything else that goes wrong also start the game, as it was.
3. Smooth Motion is off while enlarged textures are on the screen (30 pictures a second): its half-way pictures
   would show the old textures every other time, which flickers. Its row says so, and your own choice comes back
   when you turn AI Textures off.

Text in menus is not among them and stays as it is. To start again, delete the `texture-packs` folder.

## Development tools

* `tools/devtest.py build`, then `check`, builds a development copy and runs the
  regression checks in a hidden window with its own saves. Output: `build/devtest/`.
* `tools/devtest.py launcher` checks `Play.exe` and the first-run setup with a made-up disc, on a hidden
  desktop. After a change to `tools/bootstrap.cpp`, run `tools/devtest.py play-exe` to rebuild `Play.exe`.
* `tools/run_dev.sh <disc.cue> <work-dir>` starts a development build headless with
  the TCP debug server. Keep `<work-dir>` a scratch folder or a copy of your saves.
* `tools/psxctl.py` sends one debug-server command (`ping`, `screenshot`, `read_ram`, ...).
* `tools/ct2drive.py` drives the game: named button presses, waits, screenshots.
* `CT2_LAUNCHER_TEST_PAD=ps` (or `xbox`) makes the launcher plug in a virtual
  controller, to check its controller prompts on a machine without one.

* `tools/devtest.py clone` sets up a clean clone the way this page says, on a hidden desktop, and plays it: new
  game, save, a changed key and button, load. It downloads the toolchain again and takes about 20 minutes.

Testing the game as a player: [docs/PLAYTEST.md](docs/PLAYTEST.md).
Reverse-engineering notes: [docs/OPTIONS_MENU_RE.md](docs/OPTIONS_MENU_RE.md),
[docs/PAUSE_MENU_RE.md](docs/PAUSE_MENU_RE.md).
Screenshots of the PC Settings menu: [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md).

## Legal

Clock Tower is a trademark of its owners. This project is not affiliated with or
endorsed by them or by Sony. It is free, non-commercial and for people who own the
game. Our own code in this repository is MIT licensed (see `LICENSE`).
The launcher's fonts, Cinzel and EB Garamond, are under the SIL Open Font
License 1.1 (`launcher/fonts/OFL-*.txt`); `launcher/third_party/stb_truetype.h`
is public domain or MIT, as you choose.
Parts by other people and their licences: [THIRD_PARTY.md](THIRD_PARTY.md).
PSXRecomp is licensed under the PolyForm Noncommercial License 1.0.0 with
additional free-access permissions (see `psxrecomp/LICENSE` and
`psxrecomp/PERMISSIONS.md`).
