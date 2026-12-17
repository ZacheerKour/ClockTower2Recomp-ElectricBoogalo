#!/usr/bin/env python3
"""Local test bench: build, drive and check the port without touching the
player's window, saves or settings.

  python tools/devtest.py build              build build/debug (has the debug server)
  python tools/devtest.py check              run the regression checks, exit 1 on a failure
  python tools/devtest.py smooth             only the checks of 60 pictures per second in gameplay
  python tools/devtest.py launcher           check Play.exe and the first-run setup with a made-up disc
  python tools/devtest.py clone [keep]       set up a clean clone as the README says and play it (about 10 minutes,
                                             downloads the toolchain); keep: leave it, or use the one left
  python tools/devtest.py play-exe           rebuild the tracked Play.exe from tools/bootstrap.cpp
  python tools/devtest.py start | stop       leave a hidden game running, to drive by hand
  python tools/devtest.py gameplay           the same, but in the first playable room (about 3 minutes
                                             the first time, then from a save state), with its frame rate
  python tools/devtest.py movie | states | wide | vulkan | fast | ai   only the check of the opening movie, of input after a
                                             save state, of widescreen or Vulkan (both need Pillow), of monitors faster than 60 Hz,
                                             or of AI Textures (needs Pillow; 4 minutes, the first time 7)
  python tools/devtest.py dump               copy the running game's RAM to build/devtest/ram.bin for exe_dis.py
  python tools/devtest.py pacing <session>   ticks and presented pictures per second from a
                                             recorded saves/diagnostics/session-* folder

Everything it writes stays in build/devtest (ignored by git): game/ is the staged
copy with its own saves and settings, shots/ the latest captures, results.log one
line per check run. The game runs in a hidden window with the sound off.
PSX_DEBUG_PORT=4371 (or any other) runs a second game beside the first.
"""
import csv
import ctypes
import json
import os
import shutil
import statistics
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from ct2drive import Driver  # noqa: E402

BUILD, WORK = ROOT / "build/debug", ROOT / "build/devtest"
PORT = os.environ.get("PSX_DEBUG_PORT", "4370")     # another port is another game beside the first, with its own folder
GAME, SHOTS = WORK / ("game" if PORT == "4370" else "game-" + PORT), WORK / "shots"
NAME = "Clock_Tower_II_-_The_Struggle_Within"
PORT_TYPE = 0x8007314A      # the game's type of port 1: 0 pad, 1 PS1 Mouse
POINTER = 0x8006F104        # title pointer: s16 x, y
TITLE_TASKS = 0x80087728    # title module: 1 once the menu with New Game is up, see docs/OPTIONS_MENU_RE.md
STATE = WORK / "gameplay.pst"       # save state in the first playable room; only loads in the build that made it
CUT_STATE = WORK / "cut.pst"         # the same, in the first cutscene, seconds before the camera cuts
SLOT = GAME / "saves/openbios/state_800157F0_slot00.pst"
FRAME_END, PAUSE_STATE = 0x8007E424, 0x800D84E0     # in-game module, see docs/FRAME_RATE_RE.md
PICTURES, SYNC_WAIT = 0x8006F350, 0x8006F368
STORY = 0x800708C8          # the story's state: +340 who hunts, +344 flags, +352 steps until they come, +364 room
GAME_POINTER = 0x800B7A5C   # gameplay pointer: s16 x, y from the middle of the picture


def disc():
    cues = sorted((ROOT / "disc").rglob("*.cue"))
    if not cues:
        sys.exit("devtest: no .cue under disc/")
    return cues[0]


def toolchain():
    for path in (os.environ.get("PSXRECOMP_TOOLCHAIN_DIR"),
                 Path.home() / ".local/share/retcomm/toolchains/cmake-clang-v1/latest",
                 *sorted((Path(os.environ.get("LOCALAPPDATA", "")) / "ClockTower2Recomp/toolchain").glob("cmake-clang-v1-*/"))):
        if path and (Path(path) / "bin").is_dir():
            return Path(path)
    return None     # use the compiler and cmake on PATH


def build():
    env, tc = dict(os.environ, PYTHONUTF8="1"), toolchain()
    if tc:
        env["PATH"] = str(tc / "bin") + os.pathsep + env["PATH"]
    WORK.mkdir(parents=True, exist_ok=True)
    log = WORK / "build.log"
    cmake = shutil.which("cmake", path=env["PATH"]) or "cmake"
    with open(log, "w", encoding="utf-8") as out:
        code = subprocess.call([sys.executable, str(ROOT / "psxrecomp/tools/title.py"), "build",
                                "--project-root", str(ROOT), "--mode", "debug", "--cmake", cmake,
                                "--cmake-arg=-DCMAKE_BUILD_TYPE=Release", "--disc", str(disc())],
                               stdout=out, stderr=subprocess.STDOUT, env=env)
    if code:
        lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
        print("\n".join([x for x in lines if "error:" in x or "FAILED" in x][:20] or lines[-20:]))
    print("build", "FAILED" if code else "ok", log)
    return code


def dev_exe():
    exe = next((p for p in (BUILD / (NAME + ".exe"), BUILD / NAME) if p.is_file()), None)
    if not exe:
        sys.exit("devtest: no dev build; run 'devtest.py build' first")
    return exe


def stage():
    """A fresh copy of the game with default settings."""
    exe = dev_exe()
    shutil.rmtree(GAME, ignore_errors=True)
    (GAME / "saves").mkdir(parents=True)
    SHOTS.mkdir(parents=True, exist_ok=True)
    for item in (exe.name, NAME + ".execution.json", "psx_game_version.txt"):
        shutil.copy2(BUILD / item, GAME)
    for item in ("assets", "bios", "mods"):
        shutil.copytree(BUILD / item, GAME / item, ignore=shutil.ignore_patterns("state.toml"))
    shutil.copy2(ROOT / "game.toml", GAME)


def start(shown=False, keep=False, **more_env):
    """Stage a fresh copy with default settings and start it; returns (process, Driver).
    shown: in a real window, on a Windows desktop the player does not see.
    keep: the copy as the last run left it, with its settings."""
    try:
        Driver().frame()
        sys.exit("devtest: a game already answers on the debug port; run 'devtest.py stop' first")
    except OSError:
        pass
    exe = dev_exe()
    if not keep:
        stage()
    with open(GAME / "run.log", "w") as log:
        args = [str(GAME / exe.name), "--no-launcher", "--game", "game.toml", "--disc", str(disc()),
                "--memcard-dir", str(GAME / "saves"), "--debug-port", PORT]
        env = {"PSX_HOST_REFRESH_HZ": "60", **os.environ, "PSX_DEBUG_SERVER": "1", "SDL_AUDIODRIVER": "dummy", **more_env}   # not the real monitor's rate
        if shown:
            import hidden_desktop
            proc = hidden_desktop.Process(args, GAME, env, log)
        else:
            proc = subprocess.Popen(args + ["--hidden-window"], cwd=GAME, env=env, stdout=log, stderr=subprocess.STDOUT)
    for _ in range(80):
        if proc.poll() is not None:
            break
        try:
            d = Driver()
            d.frame()
            return proc, d
        except OSError:
            time.sleep(0.5)
    proc.kill()
    sys.exit("devtest: the game did not start; see " + str(GAME / "run.log"))


def stop(d=None):
    try:
        (d or Driver()).c.call("quit")
    except (OSError, ValueError):
        pass


# --- helpers for driving the game ---------------------------------------------
def u16(d, addr):
    return struct.unpack("<H", d.read("0x%08x" % addr, 2))[0]


def pcs(d):
    return json.loads(d.c.call("mod_cmd", name="pcs")["reply"])


def key(d, name, wait=8):
    d.key(name)
    d.wait(wait)


def title_menu(d):
    while d.frame() < 600:
        time.sleep(0.2)
    for _ in range(12):                                 # past the logos, the movie and the title picture
        d.press("start", frames=6)
        d.wait(90)
        if u32(d, TITLE_TASKS) == 1:                    # one more Start would choose New Game
            break
    d.wait(60)


def u32(d, addr):
    return struct.unpack("<I", d.read("0x%08x" % addr, 4))[0]


def savestate(d, op):
    before = d.c.call("savestate_status")["generation"]
    d.c.call("savestate", op=op, slot=0)
    for _ in range(100):
        s = d.c.call("savestate_status")
        if s["generation"] != before and not s["pending"]:
            return s["last_ok"] == 1
        time.sleep(0.1)
    return False


def in_game(d):
    return u32(d, FRAME_END) == 0x27BDFFC8              # addiu sp,sp,-0x38


def load(d, state):
    """Load a state kept by an earlier run; False when there is none or this build refuses it."""
    if not state.is_file():
        return False
    SLOT.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(state, SLOT)
    return savestate(d, "load")


def before_cut(d):
    """Go to the first cutscene, a few seconds before its first camera cut."""
    if load(d, CUT_STATE):
        return
    title_menu(d)
    d.press("cross", frames=6)                          # New Game
    while not smooth(d)["pictures"]:
        d.wait(10)
    while smooth(d)["pictures"] < 300:                  # the cut comes at about 455
        d.wait(10)
    if not savestate(d, "save"):
        raise TimeoutError("no save state in the cutscene")
    shutil.copy2(SLOT, CUT_STATE)


def gameplay(d):
    """Go to the entrance hall at the start of Chapter 1, with Alyssa free to move."""
    if load(d, STATE):
        d.wait(30)
        if in_game(d):
            return
    new_game(d)
    if savestate(d, "save"):
        shutil.copy2(SLOT, STATE)


def new_game(d):
    title_menu(d)
    d.press("cross", frames=6)                          # New Game
    for _ in range(40):                                 # Start does nothing in the opening scenes,
        d.wait(400)                                     # and opens the Pause Menu once they are over
        d.press("start", frames=6)
        d.wait(30)
        if in_game(d) and u32(d, PAUSE_STATE) == 2:
            d.press("start", frames=6)
            d.wait(60)
            return
    raise TimeoutError("gameplay not reached")


def send_chaser(d, who=0):
    """What the game does when its random hunt timer runs out: that enemy follows through the door Alyssa came in by.
    She must have left the door, and some rooms (the hall is one) never let an enemy in. See docs/FRAME_RATE_RE.md."""
    for offset, value in (340, who), (352, 1), (344, u32(d, STORY + 344) | 2):
        d.c.call("write_bulk", addr="0x%08x" % (STORY + offset), hex=struct.pack("<I", value).hex())


def chase(d):
    """Alyssa goes into the bathroom beside the hall and the girl with the knife comes after her."""
    gameplay(d)
    for x, y in [(145, 140)] * 2 + [(145, 130)] * 4:    # the camera turns on the way to the door
        walk(d, x, y)
        d.wait(30)
    for _ in range(60):
        if u32(d, STORY + 364) == 2 and not u32(d, STORY + 344) & 1:    # in, and no scene is playing
            break
        d.wait(10)
    else:
        raise TimeoutError("the bathroom was not reached; room %d" % u32(d, STORY + 364))
    send_chaser(d)
    for _ in range(20):
        walk(d, 180, 185)                               # away from the door; ignored while the room fades in
        for _ in range(6):
            if u32(d, STORY + 344) & 4:
                return
            d.wait(5)
    raise TimeoutError("nobody came; flags %x" % u32(d, STORY + 344))


def smooth(d, args=""):
    """src/smooth: "mode 0|1|2" or "compare"; returns its counts."""
    return json.loads(d.c.call("mod_cmd", name="smooth", args=args)["reply"])


def walk(d, x, y):
    """Point at x,y on the 512x240 picture and click there."""
    point(d, x, y)
    d.press("cross", frames=4)


def point(d, x, y):
    """Move the gameplay pointer to x,y with the pad."""
    for _ in range(200):            # a short press moves it 0 to 3 steps: the game reads the pad every second vblank
        px, py = struct.unpack("<hh", d.read("0x%08x" % GAME_POINTER, 4))
        dx, dy = x - 256 - px, y - 120 - py
        keys = ["left" if dx < 0 else "right"] * (abs(dx) > 8) + ["up" if dy < 0 else "down"] * (abs(dy) > 8)
        if not keys:
            return
        d.press(*keys, frames=2)
    raise TimeoutError("the pointer did not reach %d,%d; it is at %d,%d, in game: %s" % (x, y, px + 256, py + 120, in_game(d)))


def shown(d, n=32, seconds=10):
    """The next n pictures the player sees (at most 32): [(width, height, time in ns, RGBA hex)].
    Fewer when nothing on the screen changes for that many seconds."""
    d.c.call("present_seq", start=n)
    for _ in range(int(seconds * 20)):
        if d.c.call("present_seq")["count"] >= n:
            break
        time.sleep(0.05)
    got = [d.c.call("present_seq", get=i) for i in range(min(n, d.c.call("present_seq")["count"]))]
    return [(g["w"], g["h"], g["t"], g["rgba"]) for g in got]


def apart(a, b, ignore=0):
    """How different two pictures from shown() are: 0 the same, 255 black against white.
    ignore: leave out colours that differ by no more than this."""
    a, b = bytes.fromhex(a[3]), bytes.fromhex(b[3])
    return sum(x for x in (abs(x - y) for x, y in zip(a[::7], b[::7])) if x > ignore) / len(a[::7])  # 7: all columns, all colours


def top_of_white(picture, columns=37):
    """The highest row with a near white pixel in the leftmost columns, in the game's own rows; -1 for none."""
    w, h, _, rgba = picture
    rgba, scale = bytes.fromhex(rgba), h // 240
    for y in range(h):
        line = rgba[y * w * 4:y * w * 4 + columns * scale * 4]
        if any(min(line[x:x + 3]) > 180 for x in range(0, len(line), 4)):
            return y / scale
    return -1


def game_rate(d, vblanks=240):
    """Pictures the game finishes per 60 vblanks."""
    n, f = u32(d, PICTURES), d.frame()
    d.wait(vblanks)
    return (u32(d, PICTURES) - n) * 60 / (d.frame() - f)


def move(d, x, y):
    """PS1 Mouse motion to x,y. The game pulls its pointer to the selected row
    on any frame without motion, so this moves every frame until it is there."""
    for _ in range(80):
        px, py = struct.unpack("<hh", d.read("0x%08x" % POINTER, 4))
        dx, dy = (x - px) // 2, y - py
        if abs(dx) < 3 and abs(dy) < 3:
            return
        d.c.call("mod_cmd", name="pcs_rel", args="%d %d 0" % (max(-60, min(60, dx)), max(-60, min(60, dy))))
        d.wait(1)


def click(d, wait=150):
    d.c.call("mod_cmd", name="pcs_rel", args="0 0 1")
    d.wait(4)
    d.c.call("mod_cmd", name="pcs_rel", args="0 0 0")
    d.wait(wait)


def row(d, target):
    for _ in range(40):
        at = pcs(d)["row"]
        if at == target:
            return
        key(d, "Down" if at < target else "Up", 4)


def open_settings(d, page):
    """From the title: Options, PC Settings, a page."""
    title_menu(d)
    move(d, 256, 120)
    click(d)
    for what in ("move", "left"):
        d.c.call("mod_cmd", name="pcs_mouse", args="256 164 " + what)
        d.wait(4)
    d.wait(40)
    row(d, page)
    key(d, "Return", 12)


def window_picture(d, name):
    """What the window shows, bars included: (its width, its height, the box of everything lit in it). Needs Pillow."""
    from PIL import Image
    path, before = SHOTS / name, d.c.call("present_shot_seq")["seq"]
    d.c.call("present_shot", path=str(path))
    for _ in range(100):
        if d.c.call("present_shot_seq")["seq"] != before:
            break
        time.sleep(0.05)
    picture = Image.open(path).convert("L").point(lambda v: 255 * (v > 24))
    return picture.width, picture.height, picture.getbbox()


def not_narrow(d, name):
    """None when the picture keeps to the middle 4:3 part of a wide window and fills most of it, else what was seen."""
    w, h, box = window_picture(d, name)
    side = (w - h * 4 / 3) / 2
    ok = side > 0 and box and box[0] >= side - 2 and box[2] <= w - side + 2 and box[2] - box[0] > 0.8 * (w - 2 * side)
    return None if ok else (w, h, box)


def walking_rate(d, pictures=None):
    """Alyssa walks through the hall: (different pictures per second, the game's own pictures, vblanks, seconds).
    pictures: a list that gets what was shown."""
    walk(d, 110, 130)
    d.wait(60)
    first, at, begun = u32(d, PICTURES), d.frame(), time.time()
    seen = shown(d)
    if pictures is not None:
        pictures += seen
    new = sum(a[3] != b[3] for a, b in zip(seen, seen[1:])) * 1e9 / (seen[-1][2] - seen[0][2])
    return new, u32(d, PICTURES) - first, d.frame() - at, time.time() - begun


def expecter(results):
    def expect(name, ok, seen=""):
        results.append((name, bool(ok)))
        print("PASS" if ok else "FAIL", name, "" if ok else "saw: %s" % (seen,), flush=True)
    return expect


def one(part):
    results = []
    part(expecter(results))
    return results


def check():
    results = []
    expect = expecter(results)

    def saved():
        path = GAME / "settings.toml"
        return path.read_text(encoding="utf-8") if path.is_file() else ""

    proc, d = start()
    try:
        title_menu(d)
        d.shot(str(SHOTS / "title.png"))
        expect("pad is in port 1 with default settings", u16(d, PORT_TYPE) == 0)
        move(d, 256, 120)
        expect("mouse motion plugs in the PS1 Mouse", u16(d, PORT_TYPE) == 1)
        key(d, "Down")
        expect("a bound key brings the pad back", u16(d, PORT_TYPE) == 0)
        expect("the desktop cursor stays away after a key press", pcs(d)["holds_mouse"] == 1, pcs(d))
        for name, port in (("Ctrl+F10 takes the mouse away from the game", 0), ("Ctrl+F10 again gives it back", 1)):
            d.c.call("host_key", name="F10", mod=64)
            d.wait(8)
            for _ in range(5):
                d.c.call("mod_cmd", name="pcs_rel", args="20 0 0")
                d.wait(2)
            expect(name, u16(d, PORT_TYPE) == port and pcs(d)["holds_mouse"] == port, pcs(d))
        move(d, 256, 120)
        click(d)
        expect("a mouse click opens the title Options", pcs(d)["options"] == 1, pcs(d))
        expect("Options, which draws no pointer, gives the cursor back", pcs(d)["holds_mouse"] == 0, pcs(d))
        d.c.call("mod_cmd", name="pcs_mouse", args="256 164 move")
        d.wait(4)
        d.c.call("mod_cmd", name="pcs_mouse", args="256 164 left")
        d.wait(40)
        d.shot(str(SHOTS / "pc-settings.png"))
        expect("a mouse click opens PC SETTINGS", pcs(d)["open"] == 1, pcs(d))
        fonts = json.loads(d.c.call("mod_cmd", name="pcs_fontcheck")["reply"])
        expect("the game's fonts can draw every label", fonts["ok"], fonts)

        row(d, 0); key(d, "Return", 12)                       # Display
        for r in (6, 7, 8):                                   # Smoothing, TV Look, Scanlines
            row(d, r); key(d, "Right")
        d.wait(20)
        expect("Display changes are saved", "crt_filter" in saved() and "antialiasing" in saved(), saved())
        row(d, 11); key(d, "Return"); key(d, "Return", 28)    # Defaults, confirm
        expect("Display defaults are saved", "crt_filter" not in saved() and "antialiasing" not in saved(), saved())
        for name in "sharp", "vivid", "film":
            row(d, 10); key(d, "Right", 30)                   # Shader
            seen = d.c.call("post_shader")
            expect("the Shader row puts %s on at once" % name, seen["loaded"] and name in seen["path"], seen)
        key(d, "Escape", 12)
        row(d, 2); key(d, "Return", 12)                       # Performance
        row(d, 4); key(d, "Right", 12)                        # Smooth Motion: Off
        d.shot(str(SHOTS / "performance.png"))
        expect("Smooth Motion can be turned off live", smooth(d)["mode"] == 0, smooth(d))
        key(d, "Right", 12)
        expect("and on again", smooth(d)["mode"] == 1, smooth(d))
        key(d, "Right", 12)
        row(d, 1); key(d, "Right", 18); key(d, "Escape", 12)  # Renderer: Software
        row(d, 4); key(d, "Return", 12)                       # Controls
        row(d, 2); key(d, "Right", 28)                        # Deadzone
        d.shot(str(SHOTS / "controls.png"))
        expect("Deadzone leaves the input device alone", "p1_deadzone" in saved() and "p1_device" not in saved(), saved())
        expect("a pending renderer survives a Controls change", '"software"' in saved(), saved())
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()
    (GAME / "settings.toml").write_text(saved().replace('"software"', '"opengl"'), encoding="utf-8")    # shaders need it
    proc, d = start(keep=True)
    d.wait(60)
    expect("Smooth Motion is still off at the next start", smooth(d)["mode"] == 0, smooth(d))
    expect("and the shader is still on", d.c.call("post_shader")["loaded"] == 1, d.c.call("post_shader"))
    stop(d)
    proc.wait(15)
    renderer_rows(expect)
    smooth_pictures(expect)
    smooth_precise(expect)
    fast_monitor(expect)
    vulkan(expect)
    opening_movie(expect)
    state_input(expect)
    widescreen(expect)
    if os.name == "nt":
        ai_textures(expect)
    if os.name == "nt":
        screen_modes(expect, saved)
    return report(results)


def renderer_rows(expect):
    """Rows that depend on the renderer the game was started with."""
    def started(renderer, page, at):
        stage()
        (GAME / "settings.toml").write_text('settings_format = 2\n[video]\nrenderer = "%s"\n' % renderer, encoding="utf-8")
        game, d = start(keep=True)
        open_settings(d, page)
        row(d, at)
        return game, d

    for renderer, page, at, name, ok in (
            ("vulkan", 2, 1, "a saved Vulkan this build does not offer shows as OpenGL", lambda s: s["value"] == "OPENGL"),
            ("software", 1, 1, "Render Scale waits for a restart on the Software renderer", lambda s: s["restart"] == 1)):
        proc, d = started(renderer, page, at)
        try:
            if renderer == "software":
                key(d, "Right", 12)
            expect(name, ok(pcs(d)), pcs(d))
        finally:
            stop(d)
            proc.wait(15)


def smooth_pictures(expect):
    """60 pictures per second in gameplay: the redraw, then what is shown while Alyssa walks."""
    proc, d = start()
    try:
        gameplay(d)
        d.press("start", frames=4)                      # the Pause Menu: lines, text and the room behind them
        d.wait(60)
        seen = shown(d, 8)
        flicker = max(apart(a, b, 40) for a, b in zip(seen, seen[1:]))
        expect("a still Pause Menu does not flicker at 4x", u32(d, PAUSE_STATE) == 2 and flicker == 0, flicker)
        smooth(d, "mode 2")
        d.c.call("video_set", internal_resolution=1, supersample=1000)      # the game's own pixels, to compare with
        for what in ("Pause Menu", "room"):
            d.wait(60)
            smooth(d, "compare")
            d.wait(20)
            s = smooth(d)
            expect("the redrawn %s is the game's own" % what, 0 <= s["compare"] < 5 and s["compare_seen"] > 20000, s)
            gameplay(d)                                 # out of the menu
        for mode, name, want in ((0, "without smoothing walking shows 30 different pictures per second", 30),
                                 (1, "with it, 60", 60)):
            gameplay(d)
            smooth(d, "mode %d" % mode)
            new, made, ticks, took = walking_rate(d)
            expect(name, abs(new - want) < 2, (new, smooth(d)))
            expect("the game itself still makes 30 at the right speed",
                   abs(made * 2 - ticks) < 0.05 * ticks and 58 < ticks / took < 62, (made, ticks, took))
        gameplay(d)
        point(d, 20, 50)                                # over the dark edge, where nothing else is bright
        d.hold("down")
        d.wait(16)
        tops = [top_of_white(p) for p in shown(d, 16)]
        d.release()
        expect("the pointer moves in every picture", all(a < b for a, b in zip(tops, tops[1:])), tops)
        chase(d)
        made, at = u32(d, PICTURES), d.frame()
        seen = shown(d)
        made, ticks = u32(d, PICTURES) - made, d.frame() - at
        steps = [apart(a, b) for a, b in zip(seen, seen[1:])]
        new = sum(x > 0 for x in steps) * 1e9 / (seen[-1][2] - seen[0][2])
        odd = [i + 1 for i, (a, b) in enumerate(zip(seen, seen[2:]))    # as in film.py; the door is dark
               if min(steps[i], steps[i + 1]) > max(0.2, 0.9 * apart(a, b))]
        d.shot(str(SHOTS / "chase.png"))
        expect("60 different pictures per second while an enemy comes in, the game at 30 and no odd picture",
               abs(new - 60) < 2 and abs(made * 2 - ticks) < 0.05 * ticks + 2 and not odd, (new, made, ticks, odd))
        before_cut(d)                                   # twice: find the cut, then film it
        begin, cuts = u32(d, PICTURES), smooth(d)["cuts"]
        for _ in range(400):
            if smooth(d)["cuts"] > cuts:
                break
            d.wait(1)
        at = u32(d, PICTURES) - begin
        before_cut(d)
        while u32(d, PICTURES) - begin < at - 8:
            d.wait(1)
        seen = shown(d)
        steps = [apart(a, b) for a, b in zip(seen, seen[1:])]
        cut = max(steps)
        lone = max(min(a, b) for a, b in zip(steps, steps[1:]))     # a picture unlike both its neighbours
        expect("a camera cut goes straight from one shot to the next", cut > 4 and lone < cut / 4,
               ["%.1f" % x for x in steps])
    except (OSError, ValueError, TimeoutError) as e:
        expect("the smoothing checks run to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()


def fast_monitor(expect):
    """Pictures at the rate of a monitor faster than 60 Hz; the engine is only told it has one."""
    for hz in 100, 144:
        proc, d = start(PSX_HOST_REFRESH_HZ=str(hz), PSX_PRESENT_THREAD="1")
        try:
            gameplay(d)
            walk(d, 110, 130)
            d.wait(60)
            extra, made, at, begun = smooth(d)["extra"], u32(d, PICTURES), d.frame(), time.time()
            d.wait(240)
            extra, made, ticks = smooth(d)["extra"] - extra, u32(d, PICTURES) - made, d.frame() - at
            rate = (ticks + extra) / (time.time() - begun)
            expect("a %d Hz monitor gets %d pictures per second, the game stays at 30" % (hz, hz),
                   abs(rate - hz) < 0.04 * hz and abs(made * 2 - ticks) < 0.05 * ticks, (rate, made, ticks))
            gameplay(d)
            point(d, 20, 50)
            d.hold("down")
            d.wait(16)
            tops = [top_of_white(p) for p in shown(d, 24)]
            d.release()
            expect("and the pointer moves on in every one of them", all(a < b for a, b in zip(tops, tops[1:])), tops)
        finally:
            stop(d)
            proc.wait(15)


def vulkan(expect):
    """60 pictures per second on Vulkan, which game.toml does not offer: the engine's counters, as its window cannot be read."""
    stage()
    (GAME / "settings.toml").write_text('settings_format = 2\n[video]\nrenderer = "vulkan"\n', encoding="utf-8")
    toml = GAME / "game.toml"
    toml.write_text(toml.read_text(encoding="utf-8").replace("[video]\n", "[video]\noffer_vulkan = true\n", 1), encoding="utf-8")
    proc, d = start(keep=True)
    try:
        if d.c.call("video_info")["backend"] != "vulkan":
            print("SKIP Vulkan: not in this build (it needs the Vulkan SDK)")
            return
        gameplay(d)
        walk(d, 110, 130)
        d.wait(40)
        old, made, at, begun = smooth(d), u32(d, PICTURES), d.frame(), time.time()
        d.wait(240)
        new, made, ticks, took = smooth(d), u32(d, PICTURES) - made, d.frame() - at, time.time() - begun
        half = new["shown"] - old["shown"]
        expect("Vulkan shows a half-way picture for each of the game's, at the right speed",
               abs(half - made) <= 3 and abs(made * 2 - ticks) < 0.05 * ticks and 58 < ticks / took < 62, (half, made, ticks, took))
        gameplay(d)
        d.press("start", frames=4)
        d.c.call("video_set", internal_resolution=1, supersample=1000)
        d.wait(60)
        from PIL import Image
        off = []
        for _ in range(16):                             # it is drawn in the place of one buffer, then the other
            own = Image.open(d.shot(str(SHOTS / "vulkan.png"))).convert("RGB")     # each time, as the menu itself changes a little
            for y in (0, 240):
                r = d.c.call("presentation_peek", x=0, y=y, w=own.width, h=own.height)
                half = Image.frombytes("RGBA", own.size, bytes.fromhex(r["rgba"])).convert("RGB")
                off.append(sum(abs(a - b) > 16 for a, b in zip(half.tobytes(), own.tobytes())))
            d.wait(3)
        expect("and in the still Pause Menu it is the game's own picture", min(off) < 50, off)
    finally:
        stop(d)
        proc.wait(15)


def widescreen(expect):
    """The Aspect row, kept for the next start; in a wide room the click areas and the redraw stay the game's own."""
    def areas():
        scene = u32(d, 0x800D9A0C)
        head = u32(d, scene)
        return d.read("0x%08x" % u32(d, scene + 28), 12 * u16(d, head + 12)), d.read("0x%08x" % u32(d, scene + 16), 4 * u16(d, head + 10))

    def edge(way):
        d.hold(way)
        d.wait(250)
        d.release()
        return struct.unpack("<h", d.read("0x%08x" % GAME_POINTER, 2))[0]

    proc, d = start()
    try:
        gameplay(d)
        narrow, ends = areas(), (edge("left"), edge("right"))
        expect("at 4:3 the pointer keeps the game's own limits", ends == (-256, 248), ends)
        stop(d)
        proc.wait(15)
        proc, d = start()
        open_settings(d, 0)                                   # Display
        row(d, 3); key(d, "Right", 20)                        # Aspect: 16:9
        d.shot(str(SHOTS / "display.png"))
        info = d.c.call("video_info")
        expect("the Aspect row makes the window wide at once", info["window_w"] * 9 == info["window_h"] * 16, info)
        wrong = not_narrow(d, "wide-title.png")
        expect("the title's pages stay 4:3 in it", not wrong, wrong)
    except (OSError, ValueError, KeyError, TimeoutError) as e:
        expect("the Aspect row can be reached", False, (e, proc.poll()))
    finally:
        stop(d)
        proc.wait(15)
    proc, d = start(keep=True)
    try:
        info = d.c.call("video_info")
        expect("and the next start is wide too", info["window_w"] * 9 == info["window_h"] * 16, info)
        while d.frame() < 1500:
            time.sleep(0.1)
        wrong = not_narrow(d, "wide-movie.png")
        expect("the opening movie stays 4:3", not wrong, wrong)
        gameplay(d)
        new, made, ticks, took = walking_rate(d)
        expect("60 different pictures per second in a wide room, and the game at its own speed",
               abs(new - 60) < 2 and abs(made * 2 - ticks) < 0.05 * ticks and 58 < ticks / took < 62, (new, made, ticks, took))
        gameplay(d)
        d.wait(30)
        expect("in a wide room the places to click are the same", areas() == narrow)
        ends = edge("left"), edge("right")
        expect("the pointer reaches both edges of it", ends == (-341, 333), ends)
        d.shot(str(SHOTS / "wide.png"))
        smooth(d, "mode 2")
        d.c.call("video_set", internal_resolution=1, supersample=1000)
        d.wait(60)
        smooth(d, "compare")
        d.wait(20)
        s = smooth(d)
        expect("and the redrawn wide room is the game's own", 0 <= s["compare"] < 5 and s["compare_seen"] > 20000, s)
        gameplay(d)
        d.press("start", frames=4)                            # 32:9 in a 16:9 window: bars above and below
        d.wait(60)
        d.c.call("display_aspect", num=32, den=9)
        d.wait(20)
        w, h = info["window_w"], info["window_h"]
        at = json.loads(d.c.call("mod_cmd", name="pcs_mouse", args="0 0 none")["reply"])["at"]
        high = w * 9 / 32
        expect("the mouse meets the Pause Menu in a window of another shape",
               abs(at[0] - (w - high * 4 / 3) / 2) < 2 and abs(at[1] - (h - high) / 2) < 2, (at, w, h))
    except (OSError, ValueError, KeyError, TimeoutError) as e:
        expect("the widescreen checks run to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        proc.wait(15)


def ai_textures(expect):
    """The AI Textures row: what it saves, the collecting, Smooth Motion off and back, and the pack in every picture.
    The launcher makes the real pack; this one is the hall's textures in green, so a picture without it is easy to tell."""
    from PIL import Image
    pack, kept, state = GAME / "mods/texture-packs/SLUS-00695", WORK / "ai-dumps", GAME / "mods/state.toml"

    def again():
        nonlocal proc, d
        stop(d)
        proc.wait(40)
        proc, d = start(keep=True)

    def to_hall():                                      # not from a save state: after one a pack matches nothing
        new_game(d)
        seen = []
        new, made, ticks, took = walking_rate(d, seen)
        return new, abs(made * 2 - ticks) < 0.05 * ticks and 58 < ticks / took < 62, seen

    def on():
        part = [p for p in state.read_text(encoding="utf-8").split("[[feature]]") if 'package_id = "psx.enhancement.hd-textures"' in p]
        return bool(part) and "enabled = true" in part[0] and 'dump = "true"' in part[0] and 'replacements = "true"' in part[0]

    proc, d = start()
    try:
        open_settings(d, 1)                             # Graphics
        row(d, 6); key(d, "Right", 12)
        d.shot(str(SHOTS / "graphics.png"))
        expect("the AI Textures row turns on for the next start", pcs(d)["value"] == "ON" and pcs(d)["restart"] == 1 and on(), pcs(d))
        again()
        d.wait(60)
        expect("with nothing enlarged yet Smooth Motion stays on", smooth(d)["mode"] == 1 and d.c.call("hd_textures")["dump"], smooth(d))
        if not kept.is_dir():
            new, right, _ = to_hall()
            expect("collecting textures costs no pictures", abs(new - 60) < 2 and right, (new, right))
            stop(d)
            proc.wait(40)
            shutil.copytree(pack / "dumps", kept)
        files = {f.name: f for f in kept.rglob("*.png")}
        expect("the hall's textures are collected", len(files) > 80, len(files))
        (pack / "replacements").mkdir(parents=True, exist_ok=True)
        for name, f in files.items():
            with Image.open(f) as i:
                r, g, b, a = i.convert("RGBA").resize((i.width * 4, i.height * 4), Image.NEAREST).split()
            Image.merge("RGBA", (r.point(lambda v: v // 4), g.point(lambda v: 80 + v // 2), b.point(lambda v: v // 4), a)).save(pack / "replacements" / name)
        shutil.rmtree(pack / "dumps")
        again()
        open_settings(d, 2)                             # Performance
        row(d, 4); key(d, "Right", 12)                  # Smooth Motion
        seen, fonts = pcs(d), json.loads(d.c.call("mod_cmd", name="pcs_fontcheck")["reply"])
        d.shot(str(SHOTS / "ai-performance.png"))
        expect("with enlarged textures Smooth Motion is off and its row says why",
               smooth(d)["mode"] == 0 and seen["value"] == "OFF" and seen["notice"] == "OFF WITH AI TEXTURES" and fonts["ok"], (smooth(d), seen, fonts))
        again()
        new, right, seen = to_hall()
        green = []
        for w, h, _, rgba in seen:
            p = bytes.fromhex(rgba)
            green.append(sum(y > x + 25 and y > z + 25 for x, y, z in zip(p[::44], p[1::44], p[2::44])) / len(p[::44]))
        d.shot(str(SHOTS / "ai.png"))
        expect("the enlarged textures are in every picture", len(green) > 20 and min(green) > 0.25 and min(green) > 0.8 * max(green), green)
        expect("30 pictures per second, the game at the right speed", abs(new - 30) < 2 and right, (new, right))
        stop(d)
        proc.wait(40)
        got = {f.name: f for f in (pack / "dumps").rglob("*.png")}
        same = [n for n in got if n in files and got[n].read_bytes() == files[n].read_bytes()]
        expect("the game's own textures are still the ones collected", len(same) > 0.8 * len(files), (len(got), len(same), len(files)))
        proc, d = start(keep=True)
        open_settings(d, 1)
        row(d, 6); key(d, "Right", 12)
        expect("the row turns it off again", pcs(d)["value"] == "OFF" and pcs(d)["restart"] == 1 and not on(), pcs(d))
        again()
        d.wait(60)
        expect("and the player's Smooth Motion is back", smooth(d)["mode"] == 1 and not d.c.call("hd_textures")["active"], smooth(d))
    except (OSError, ValueError, KeyError, TimeoutError) as e:
        expect("the AI Textures check runs to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(40)
        except subprocess.TimeoutExpired:
            proc.kill()


def smooth_precise(expect):
    """Wobble Fix and perspective texturing draw between pixels, so the half-way picture has to as well:
    in a still room it is then the same as the game's own. Needs a game of its own, they apply at start."""
    (GAME / "settings.toml").write_text("settings_format = 2\n[video]\ngeometry_correction = true\n"
                                        "perspective_texturing = true\n", encoding="utf-8")
    proc, d = start(keep=True)
    try:
        gameplay(d)
        d.wait(60)
        before, seen = smooth(d)["shown"], shown(d, 8)
        off = max(apart(a, b, 8) for a, b in zip(seen, seen[1:]))
        expect("a still room does not shimmer with Wobble Fix and perspective texturing",
               off < 0.001 and smooth(d)["shown"] > before, (off, smooth(d)))
    except (OSError, ValueError, TimeoutError) as e:
        expect("the precise drawing check runs to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()


def state_input(expect):
    """A save state made with the mouse plugged in must not leave the game deaf after loading it."""
    def moved(act):
        before = d.read("0x%08x" % GAME_POINTER, 4)
        act()
        d.wait(10)
        return d.read("0x%08x" % GAME_POINTER, 4) != before

    def mouse():
        for _ in range(8):
            d.c.call("mod_cmd", name="pcs_rel", args="10 4 0")
            d.wait(2)

    proc, d = start()
    try:
        gameplay(d)
        mouse()
        with_mouse = u16(d, PORT_TYPE) == 1 and savestate(d, "save")
        key(d, "Down")
        expect("a save state is made with the mouse, the pad comes back", with_mouse and u16(d, PORT_TYPE) == 0, pcs(d))
        savestate(d, "load")
        d.wait(10)
        expect("after loading it the mouse moves the pointer", moved(mouse), pcs(d))
        key(d, "Down")
        expect("and so does the pad after a key press", moved(lambda: d.press("left", frames=15)), pcs(d))
        gameplay(d)
        mouse()
        click(d, 30)                                          # Alyssa walks, the mouse is in port 1
        d.c.call("host_key", name="Return")                   # brings the pad back; a hidden window gives it no held key,
        d.press("start", frames=8)                            # so the button comes from the bench
        d.wait(60)
        expect("the first Start after the mouse opens the Pause Menu", u32(d, PAUSE_STATE) == 2, pcs(d))
    except (OSError, ValueError, TimeoutError) as e:
        expect("the save state check runs to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()


def opening_movie(expect):
    """Movies keep their own rate: a new picture every second vblank, and nothing of ours between them."""
    proc, d = start(PSX_DISPLAY_RING="1")               # the runtime then keeps the last 64 vblanks
    try:
        while d.frame() < 1500:
            time.sleep(0.1)
        last, changed, path = None, [], SHOTS / "movie.png"
        newest = d.c.call("display_ring_stats")["newest_frame"]
        for f in range(newest - 56, newest):
            movie = d.c.call("display_ring_get", frame=f, path=str(path))
            if not movie["ok"]:
                raise ValueError(movie)
            picture = path.read_bytes()
            if last not in (None, picture):
                changed.append(f)
            last = picture
        gaps = [b - a for a, b in zip(changed, changed[1:])]
        expect("the opening movie shows 30 pictures per second, evenly",
               movie["depth24"] == 1 and len(gaps) > 20 and gaps.count(2) >= len(gaps) - 2, gaps)
        expect("with no half-way pictures in it", smooth(d)["shown"] == 0, smooth(d))
    except (OSError, ValueError, KeyError, TimeoutError) as e:
        expect("the movie check runs to the end", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()


def screen_modes(expect, saved):
    """Needs a window that is really shown, so it has a game of its own."""
    def width():
        return d.c.call("video_info")["window_w"]

    def full_key():
        d.c.call("host_key", name="Return", mod=0x100)        # Alt+Enter

    proc, d = start(shown=True)
    try:
        title_menu(d)
        small = width()
        full_key()
        d.wait(20)
        why = [a["reason"] for a in d.c.call("render_thread")["recent_acquires"]]
        expect("Alt+Enter fills the screen", width() > small, width())
        expect("with the render thread held meanwhile", "pcs_screen_mode" in why, why)
        expect("and the choice is saved", "fullscreen=1" in saved().replace(" ", ""), saved())
        for _ in range(41):
            full_key()
            d.wait(2)
        d.wait(20)
        expect("41 more in quick succession end in the first window", proc.poll() is None and width() == small, width())
        d.shot(str(SHOTS / "after-fullscreen.png"))
    except (OSError, ValueError, TimeoutError) as e:
        expect("the game survives screen mode changes", False, (e, proc.poll()))
    finally:
        stop(d)
        try:
            proc.wait(15)
        except subprocess.TimeoutExpired:
            proc.kill()


class Load:
    """How busy this PC is while the checks run, other programs included: timing checks fail on a busy one."""
    def __init__(self):
        WORK.mkdir(parents=True, exist_ok=True)
        self.csv, self.times, self.smi = WORK / ("load-%s.csv" % PORT), self.processor(), None
        if shutil.which("nvidia-smi"):
            with open(self.csv, "w") as out:
                self.smi = subprocess.Popen(["nvidia-smi", "--query-gpu=utilization.gpu", "--format=csv,noheader,nounits", "-l", "1"],
                                            stdout=out, stderr=subprocess.DEVNULL)

    @staticmethod
    def processor():
        t = (ctypes.c_ulonglong * 3)()      # idle, kernel (idle included), user
        if os.name == "nt":
            ctypes.windll.kernel32.GetSystemTimes(*(ctypes.byref(t, 8 * i) for i in range(3)))
        return list(t)

    def __str__(self):
        idle, kernel, user = (b - a for a, b in zip(self.times, self.processor()))
        text = "processor %d%%" % (100 - 100 * idle / (kernel + user)) if kernel + user else "processor ?"
        if self.smi:
            self.smi.kill()
            self.smi.wait()
            card = [int(x) for x in self.csv.read_text().split() if x.isdigit()]
            if card:
                text += ", graphics %d%% (most %d%%)" % (statistics.median(card), max(card))
        return text


def report(results):
    busy = str(LOAD)
    bad = [n for n, ok in results if not ok]
    commit = subprocess.run(["git", "describe", "--always", "--dirty"], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    with open(WORK / "results.log", "a", encoding="utf-8") as log:
        log.write("%s %s %d/%d passed, %s%s\n" % (time.strftime("%Y-%m-%d %H:%M"), commit, len(results) - len(bad),
                                                 len(results), busy, "; FAILED: " + "; ".join(bad) if bad else ""))
    print("%d/%d passed, %s" % (len(results) - len(bad), len(results), busy))
    return 1 if bad else 0


def pacing(folder):
    with open(Path(folder) / "telemetry.csv", newline="") as f:
        rows = [(int(r["host_elapsed_us"]) / 1e6, int(r["host_presents"])) for r in csv.DictReader(f)]
    first = 0
    for i, (t, presents) in enumerate(rows):
        t0, p0 = rows[first]
        if t - t0 >= 10:
            print("%5.0f s  %5.1f ticks/s  %5.1f pictures/s" % (t0, (i - first) / (t - t0), (presents - p0) / (t - t0)))
            first = i
    return 0


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    LOAD = Load() if cmd in ("check", "smooth", "movie", "states", "wide", "vulkan", "fast", "ai", "launcher", "clone") else None
    if cmd == "build":
        sys.exit(build())
    if cmd == "check":
        sys.exit(check())
    if cmd == "smooth":
        sys.exit(report(one(smooth_pictures) + one(smooth_precise)))
    if cmd in ("movie", "states", "wide", "vulkan", "fast", "ai"):
        sys.exit(report(one({"movie": opening_movie, "states": state_input, "wide": widescreen, "vulkan": vulkan,
                             "fast": fast_monitor, "ai": ai_textures}[cmd])))
    if cmd == "clone":
        import test_clone
        sys.exit(report(test_clone.check(sys.argv[2:] == ["keep"])))
    if cmd in ("launcher", "play-exe"):
        import test_launcher
        if cmd == "launcher":
            sys.exit(report(test_launcher.check(toolchain())))
        sys.exit(test_launcher.compile_play(ROOT / "Play.exe", toolchain()))
    if cmd == "start":
        print("running, pid", start()[0].pid)
    elif cmd == "gameplay":
        game, drv = start()
        gameplay(drv)
        drv.shot(str(SHOTS / "gameplay.png"))
        print("in gameplay, pid %d: waits %d vblanks per picture, %.1f pictures per 60 vblanks" % (
            game.pid, u32(drv, SYNC_WAIT), game_rate(drv)))
    elif cmd == "dump":
        (WORK / "ram.bin").write_bytes(Driver().read("0x80000000", 0x200000))
    elif cmd == "stop":
        stop()
    elif cmd == "pacing" and len(sys.argv) == 3:
        sys.exit(pacing(sys.argv[2]))
    else:
        sys.exit(__doc__)
