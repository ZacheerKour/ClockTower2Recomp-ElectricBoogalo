# Performance: full speed at any resolution

**Gameplay shows 60 pictures a second; the game itself makes 30.** The console clock
runs at 60 Hz (NTSC, 59.94 Hz), and the game draws gameplay and real-time cutscenes
every second tick. Smooth Motion draws the picture half-way between each two, with no
added delay. Measured on an RTX 4070 SUPER (Windows, OpenGL, December 2026) by script, in
the opening cutscenes and three rooms: 60 different pictures a second, 30 game steps, right
speed. Camera cuts get no half-way picture. Not measured yet: chases, later chapters, other
graphics cards. The "fps" column below counts console
ticks, so 59.9 there means full speed, not 60 new pictures a second.

The recompiled game code is
cheap: the game thread costs about 0.2 ms per frame on average in an optimized
build. What decides whether the port holds 60 fps is the **GPU**: the render
scale (how many pixels each PS1 frame is drawn at) and the size of the screen
the image is shown on.

## What to use

| Setting (PC Settings) | Default | Why |
|---|---|---|
| Graphics > Render Scale | 4x | Sharp on every screen and light for any real GPU. |
| Graphics > Render Scale = **Automatic** | | Draws at your screen's own resolution and lowers the scale, down to the original 1x if needed, whenever a frame would be late, then raises it again. Use this for a GPU that can't hold 60 fps at a fixed scale. |
| Performance > Render Thread | **On** | Rendering runs on its own thread at the same time as the game, so a frame costs the longer of the two instead of both added together. |
| Performance > Present Thread | On | Hands the final swap to another thread, about 1 ms later. On a monitor above 60 Hz, Smooth Motion then draws pictures at the monitor's own rate, one tick (17 ms) later. Measured beside made-up loads (`tools/gpu_load.py`, RTX 4070 SUPER): 100 and 144 pictures per second on a busy graphics card, 73-79 on a completely full one, where 60 Hz kept its 60. Turn it off if you want the shortest delay. |
| Display > VSync | On | |

`game.toml` ships the two values that make this work:

```toml
[video]
dynamic_resolution_min = "native"   # Automatic may step down to 1x (engine default: 720 lines, 3x)
render_thread = true
```

Turning on Automatic during play changes the scale at once. It starts stepping
up and down at the next start, because the steps are prepared when the game
starts. The menu says "RESTART TO APPLY" in that case.

## Build optimized

Build with `-DCMAKE_BUILD_TYPE=Release` (see the README). An unoptimized
(Debug) build was 10-15% slower in every case measured below. PSXRecomp's own
`--mode release` also optimizes, but it needs your own retail BIOS image.

## Measurements

Gameplay (the first room of a save state), 20 s per row (600 frames). Optimized
build, Linux, Xvfb (60 Hz).

**This machine has no GPU.** OpenGL ran on llvmpipe, Mesa's software
rasterizer, on 4 CPU cores (Xeon 2.3 GHz). These cores also run the game. That
is far slower than any real GPU, integrated ones included. So the numbers
below show how the settings compare under a very weak GPU. They are not what a
real PC gets.

| Screen / window | Render scale | Render thread | fps (mean) |
|---|---|---|---|
| 640x480 window | 1x | off | 59.9 |
| 1280x960 window | 1x | off | 60.5 |
| 1280x960 window | 2x | off | 52.1 |
| 1280x960 window | 4x | off | 27.2 |
| 1280x960 window | 4x | on | 42.2 |
| 1280x960 window | Automatic, old floor (3x) | off | 41.9 |
| 1280x960 window | Automatic, floor 1x | off | 59.9 |
| 1920x1080 borderless | 4x | off | 26.2 |
| 1920x1080 borderless | Automatic | off | 48.8 |
| 1920x1080 borderless | Automatic | **on** | **59.9** |
| 2560x1440 borderless | Automatic | off | 21.2 |
| 2560x1440 borderless | Automatic | on | 48.4 |
| 3440x1440 borderless | Automatic | off | 19.8 |
| 3440x1440 borderless | Automatic | on | 39.4 |
| 3840x2160 borderless | 1x | off | 22.3 |
| 3840x2160 borderless | Automatic | off | 13.8 |
| 3840x2160 borderless | Automatic | on | 26.0 |
| 3840x2160 borderless | Automatic | on, + present thread | 33.5 |

What this shows:

* With the 720-line floor, Automatic could not go low enough to help a slow
  GPU. With the 1x floor it holds 60 fps where fixed 4x ran at 27.
* The render thread is the biggest single gain: 1080p Automatic went from 48.8
  to 59.9 fps. It also removed the 1.7 s stalls seen at 4K and
  ultrawide without it (worst frame 74 ms and 62 ms with it).
* At 1440p and above, software rendering is limited by filling the screen
  itself. Even 1x at 4K manages only 22 fps. Every real GPU does this in a
  fraction of a millisecond, so it is not a limit of the port.

## Not measured

* A real GPU (NVIDIA, AMD, Intel, Apple), Windows and macOS.
* High-refresh screens (120/144/240 Hz). The engine's frame pacer is driven by
  the clock, not the screen's refresh, and divides high refresh rates down to
  the game's 60 fps. This container's virtual screen is 60 Hz only.
* Exclusive fullscreen mode changes. The virtual screen cannot change mode.
