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

## Performance

The game runs at 60 fps. The render thread is on by default. If your GPU can't
hold 60 fps at the default 4x render scale, set **PC Settings > Graphics >
Render Scale** to **Automatic**. It draws at your screen's resolution and
lowers the scale, down to the original 1x, whenever a frame would be late.
Measurements and details: [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Development tools

* `tools/run_dev.sh <disc.cue> <work-dir>` starts a development build headless with
  the TCP debug server. Keep `<work-dir>` a scratch folder or a copy of your saves.
* `tools/psxctl.py` sends one debug-server command (`ping`, `screenshot`, `read_ram`, ...).
* `tools/ct2drive.py` drives the game: named button presses, waits, screenshots.

Reverse-engineering notes: [docs/OPTIONS_MENU_RE.md](docs/OPTIONS_MENU_RE.md),
[docs/PAUSE_MENU_RE.md](docs/PAUSE_MENU_RE.md).
Screenshots of the PC Settings menu: [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md).

## Legal

Clock Tower is a trademark of its owners. This project is not affiliated with or
endorsed by them or by Sony. It is free, non-commercial and for people who own the
game. Our own code in this repository is MIT licensed (see `LICENSE`).
PSXRecomp is licensed under the PolyForm Noncommercial License 1.0.0 with
additional free-access permissions (see `psxrecomp/LICENSE` and
`psxrecomp/PERMISSIONS.md`).
