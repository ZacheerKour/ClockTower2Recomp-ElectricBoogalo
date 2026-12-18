#!/usr/bin/env python3
"""A clean clone, set up and played the way the README says, run by `python tools/devtest.py clone`.

It clones the last commit into a temporary folder and runs Play.exe there with the disc, in an environment
without this PC's own tools, so the toolchain is downloaded (about 200 MB) and everything is built anew.
Then it plays the players' build, which has no debug server: buttons go in through a stand-in for Windows'
controller library (an Xbox controller to the launcher and the game), the game's memory is read from outside,
pictures come from its window and sound from SDL's file driver. The windows are on the hidden desktop.
Takes about 10 minutes. Needs Pillow and numpy. `devtest.py clone keep` leaves the folder, or uses the one left.

Not covered: keys while playing (a window on that desktop never has the focus), loudspeakers, a second PC.
"""
import ctypes
import ctypes.wintypes as wt
import mmap
import os
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import time
from pathlib import Path

import devtest
import hidden_desktop
import test_launcher
from devtest import GAME_POINTER, PAUSE_STATE, PICTURES, STORY, in_game, new_game, title_menu, u32 as word
from hidden_desktop import k32, u32
from test_launcher import NAME, ROOT, wait_for

BASE = Path(tempfile.gettempdir()) / "ct2-clean-clone"
CLONE, HOME, SOUND, PICTURE = BASE / "ClockTower2", BASE / "home", BASE / "sound.raw", devtest.SHOTS / "clone-%s.png"
QUICK = CLONE / "build/quick"
PAGE_WINDOW = 0x800B7218    # the window PC Settings is drawn in, 0 while it is closed
CLOCK = 0x8006F344          # goes up about 64 times a second: good for waiting, not for measuring
BUTTONS = {"up": 1, "down": 2, "left": 4, "right": 8, "start": 0x10, "l1": 0x100, "cross": 0x1000, "circle": 0x2000}

SHARED = 16 + 12 + 2560 * 1440 * 4     # the controller, then a picture: asked for (1, then 2 when it is there), width, height, pixels

# Our XInput1_4.dll. It also copies the picture the game is about to show: nothing outside can read an OpenGL window there.
PAD = r'''
#include <windows.h>
#include <GL/gl.h>
typedef struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT axes[4]; } State;
static const State *pad(void) {
    static const State *s;
    HANDLE m = s ? 0 : OpenFileMappingA(FILE_MAP_READ, 0, "Local\\ct2-test-pad");
    if (m) s = MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof *s);
    return s;
}
static BOOL WINAPI swap(HDC dc) {
    static volatile LONG *shot;
    HANDLE m = shot ? 0 : OpenFileMappingA(FILE_MAP_WRITE, 0, "Local\\ct2-test-pad");
    if (m) shot = (LONG *)((char *)MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0) + 16);
    if (shot && *shot == 1) {
        void (WINAPI *bind)(GLenum, GLuint) = (void *)wglGetProcAddress("glBindFramebuffer");
        GLint old;
        RECT r;
        GetClientRect(WindowFromDC(dc), &r);
        if (r.right * r.bottom <= 2560 * 1440) {
            glGetIntegerv(0x8CAA, &old);                /* GL_READ_FRAMEBUFFER_BINDING */
            bind(0x8CA8, 0);
            glReadPixels(0, 0, r.right, r.bottom, GL_RGBA, GL_UNSIGNED_BYTE, (void *)(shot + 3));
            bind(0x8CA8, old);
            shot[1] = r.right, shot[2] = r.bottom;
            InterlockedExchange(shot, 2);
        }
    }
    return SwapBuffers(dc);
}
BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *x) {
    char *exe = (char *)GetModuleHandleA(0);            /* its import table: SwapBuffers becomes ours */
    IMAGE_NT_HEADERS *nt = (void *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (void *)(exe + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    void *real = (void *)GetProcAddress(GetModuleHandleA("gdi32"), "SwapBuffers");
    DWORD old;
    if (why == DLL_PROCESS_ATTACH)
        for (; d->Name; d++)
            for (void **f = (void **)(exe + d->FirstThunk); *f; f++)
                if (*f == real && VirtualProtect(f, sizeof *f, PAGE_READWRITE, &old)) {
                    *f = (void *)swap;
                    VirtualProtect(f, sizeof *f, old, &old);
                }
    return TRUE;
}
#define PLUGGED(i) if ((i) || !pad()) return ERROR_DEVICE_NOT_CONNECTED
__declspec(dllexport) DWORD WINAPI XInputGetState(DWORD i, State *out) { PLUGGED(i); *out = *pad(); return 0; }
__declspec(dllexport) DWORD WINAPI XInputSetState(DWORD i, void *v) { PLUGGED(i); return 0; }
__declspec(dllexport) DWORD WINAPI XInputGetCapabilities(DWORD i, DWORD f, BYTE *c) {
    PLUGGED(i); ZeroMemory(c, 20); c[0] = c[1] = 1; c[4] = 0xFF; c[5] = 0xF3; return 0;
}
'''

k32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]


class Region(ctypes.Structure):
    _fields_ = [("base", ctypes.c_size_t), ("a", ctypes.c_size_t), ("ap", wt.DWORD), ("part", wt.DWORD),
                ("size", ctypes.c_size_t), ("state", wt.DWORD), ("protect", wt.DWORD), ("type", wt.DWORD)]


def windows():
    """{program name: (window, process id)} of the launcher and the game."""
    found, at = {}, None
    while True:
        at = u32.FindWindowExW(None, at, "SDL_app", None)
        if not at:
            return found
        pid, name, size = wt.DWORD(), ctypes.create_unicode_buffer(1024), wt.DWORD(1024)
        u32.GetWindowThreadProcessId(wt.HWND(at), ctypes.byref(pid))
        h = k32.OpenProcess(0x1000, False, pid.value)
        if h:
            if k32.QueryFullProcessImageNameW(h, 0, name, ctypes.byref(size)) and Path(name.value).is_relative_to(BASE):
                found[Path(name.value).stem] = at, pid.value
            k32.CloseHandle(h)


def program_start(cue):
    """64 bytes of the game's program near its start, and their address; from the player's disc."""
    image = cue.parent / re.search(r'FILE "([^"]+)"', cue.read_text()).group(1)
    with open(image, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as disc:
        head = disc.find(b"PS-X EXE")
        start, _, load = struct.unpack_from("<3I", disc, head + 0x10)
        sector = (start - load) // 2048 + 1         # the next whole one; the header has one of its own before them
        at = head + (sector + 1) * 2352
        return disc[at:at + 64], load + sector * 2048


class Player:
    """The running players' build, with the calls of ct2drive.Driver that devtest's helpers need."""
    plugged, packet = None, 0

    def __init__(self, cue):
        self.process = k32.OpenProcess(0x0410 | 0x00100000, False, windows()[NAME][1])
        program = program_start(cue)
        self.ram = wait_for(lambda: self.find(*program), 60)
        if not self.ram:
            code = wt.DWORD()                       # 259: it still runs
            k32.GetExitCodeProcess(self.process, ctypes.byref(code))
            raise TimeoutError("the game's memory was not found, exit code %d, windows %s" % (code.value, list(windows())))

    @property
    def window(self):
        return windows()[NAME][0]                   # the game makes a new one while it starts

    def peek(self, at, size):
        data = ctypes.create_string_buffer(size)
        return data.raw if k32.ReadProcessMemory(self.process, at, data, size, None) else b""

    def find(self, code, address):
        at, r = 0, Region()
        while k32.VirtualQueryEx(self.process, at, ctypes.byref(r), ctypes.sizeof(r)):
            if r.state == 0x1000 and r.protect in (2, 4, 0x20, 0x40) and 0x80000 <= r.size <= 0x10000000:
                data = self.peek(r.base, r.size)
                hit = data.find(code)
                while hit >= 0:
                    base = r.base + hit - (address & 0x1FFFFF)
                    counts = [self.peek(base + (CLOCK & 0x1FFFFF), 4), time.sleep(0.2), self.peek(base + (CLOCK & 0x1FFFFF), 4)]
                    if counts[0] and counts[0] != counts[2]:
                        return base
                    hit = data.find(code, hit + 1)
            at = r.base + r.size
        return None

    def read(self, address, size):
        return self.peek(self.ram + (int(address, 16) & 0x1FFFFF), size)

    def frame(self):
        return word(self, CLOCK)

    def wait(self, frames):
        begun, end = self.frame(), time.time() + 30
        while self.frame() - begun < frames:
            if time.time() > end:
                raise TimeoutError("the game stands still")
            time.sleep(0.004)

    def press(self, name, frames=6):
        press(name)
        self.wait(frames)
        press()
        self.wait(4)

    def shot(self, name):
        """The picture in the game's window, bars included."""
        from PIL import Image
        self.plugged[16:20] = struct.pack("<I", 1)
        if not wait_for(lambda: self.plugged[16] == 2, 5):
            raise TimeoutError("no picture from the game")
        w, h = struct.unpack("<2I", self.plugged[20:28])
        picture = Image.frombuffer("RGBA", (w, h), self.plugged[28:28 + w * h * 4], "raw", "RGBA", 0, -1).convert("RGB")
        picture.save(str(PICTURE) % name)
        return picture

    def steer(self, y):
        """Pause Menu: the pointer to that height, from the middle of the picture."""
        for _ in range(16):
            now = struct.unpack("<hh", self.read(hex(GAME_POINTER), 4))[1]
            if abs(now - y) <= 6:
                return
            self.press("down" if now < y else "up", max(9, min(40, abs(now - y) // 2)))
            self.wait(15)
        raise TimeoutError("the pointer stays at %d, not %d" % (now, y))

    def pause(self):
        self.press("start")
        self.wait(300)                              # the menu reads the memory card first

    def close(self):
        """What the window's close button does; returns the exit code."""
        u32.PostMessageW(self.window, 0x0010, 0, 0)
        k32.WaitForSingleObject(self.process, 15000)
        code = wt.DWORD()
        k32.GetExitCodeProcess(self.process, ctypes.byref(code))
        return code.value


def press(name=None):
    Player.packet += 1
    Player.plugged[:16] = struct.pack("<IHBB4h", Player.packet, BUTTONS.get(name, 0), 0, 0, 0, 0, 0, 0)


def clean_env():
    """What a PC without our tools has, Git aside."""
    keep = ("SystemRoot", "SystemDrive", "windir", "ComSpec", "PATHEXT", "ProgramData", "ProgramFiles", "ProgramFiles(x86)",
            "CommonProgramFiles", "NUMBER_OF_PROCESSORS", "PROCESSOR_ARCHITECTURE", "OS", "USERNAME", "PUBLIC")
    env = {k: os.environ[k] for k in keep if k in os.environ}
    system, git = Path(os.environ["SystemRoot"]), Path(shutil.which("git"))     # the README asks for Git
    git = next((p / "cmd" for p in git.parents if (p / "cmd/git.exe").exists()), git.parent)
    env["PATH"] = os.pathsep.join(map(str, (system / "System32", system, system / "System32/WindowsPowerShell/v1.0",
                                            git)))
    for name, folder in (("USERPROFILE", ""), ("LOCALAPPDATA", "AppData/Local"), ("APPDATA", "AppData/Roaming"), ("TEMP", "Temp"), ("TMP", "Temp")):
        (HOME / folder).mkdir(parents=True, exist_ok=True)
        env[name] = str(HOME / folder)
    # Without the focus the launcher does not listen to a controller, and no window has it there.
    return dict(env, SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS="1", PSX_HOST_REFRESH_HZ="60", SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_OUTPUT_FILE=str(SOUND))


def remove():
    def writable(function, path, _):                # git's own files are read-only
        os.chmod(path, stat.S_IWRITE)
        function(path)
    if BASE.exists():
        shutil.rmtree(BASE, onerror=writable)


def loudness():
    """(seconds of sound, share of tenths of a second with something to hear)"""
    import numpy as np
    raw = SOUND.read_bytes()
    data = np.frombuffer(raw[:len(raw) // 8 * 8], "<f4")
    if not np.isfinite(data).all() or abs(data).max(initial=0) > 8:
        data = np.frombuffer(raw[:len(raw) // 4 * 4], "<i2") / 32768
    parts = data[:len(data) // 9600 * 9600].reshape(-1, 9600)         # 0.1 s at 48 kHz, two channels
    return len(parts) / 10, float((parts.std(axis=1) > 0.002).mean()) if len(parts) else 0.0


def check(keep=False):
    results = []
    expect = devtest.expecter(results)
    cue, fresh = devtest.disc(), not (keep and (QUICK / ".quick-start-disc").exists())
    if fresh:
        remove()
    env = clean_env()
    devtest.SHOTS.mkdir(parents=True, exist_ok=True)
    hidden_desktop.move_thread_there()
    started = []

    def play_exe(*args):
        started.append(hidden_desktop.Process([CLONE / "Play.exe", *args], CLONE, env))
        return started[-1]

    def start():
        """Play.exe, then the launcher's PLAY with the controller, as on every later day."""
        play_exe("-Disc", cue)
        window = wait_for(lambda: windows().get("ClockTower2"), 60)
        time.sleep(2)
        hidden_desktop.picture(window[0]).save(str(PICTURE) % "launcher")
        for _ in range(10):                         # it looks at the disc first, and has nothing to play until then
            press("cross")
            time.sleep(0.2)
            press()
            if wait_for(lambda: NAME in windows(), 3):
                return Player(cue)
        raise TimeoutError("PLAY did not start the game")

    def setting(file, key):
        found = re.search(r"(?m)^%s\s*=\s*(\S+)" % key, (QUICK / file).read_text(encoding="utf-8"))
        return found and found.group(1)

    try:
        if fresh:
            subprocess.run(["git", "clone", "--quiet", "--recurse-submodules", "--no-local", str(ROOT), str(CLONE)], check=True)
            p = play_exe("-Disc", cue)
            up = wait_for(lambda: windows().get("ClockTower2") or p.poll() not in (None, 0) or test_launcher.window("#32770"), 3600)
            expect("a clean clone builds itself and opens the launcher", isinstance(up, tuple),
                   test_launcher.message_text() or p.poll())
            if not isinstance(up, tuple):
                return results
            u32.PostMessageW(up[0], 0x0010, 0, 0)
            wait_for(lambda: not windows(), 10)
        (QUICK / "pad.c").write_text(PAD)
        subprocess.run([str(devtest.toolchain() / "bin/clang.exe") if devtest.toolchain() else "clang",
                        "-shared", "-O2", "pad.c", "-o", "XInput1_4.dll", "-lgdi32", "-lopengl32"], cwd=QUICK, check=True)
        Player.plugged = mmap.mmap(-1, SHARED, "Local\\ct2-test-pad")
        shutil.rmtree(CLONE / "saves", ignore_errors=True)
        for name in ("settings.toml", "input.ini", "keybinds.ini"):
            (QUICK / name).unlink(missing_ok=True)

        d = start()
        expect("the controller's A on PLAY starts the game", True)
        new_game(d)
        expect("New Game leads to the first room", in_game(d))
        d.wait(60)
        lit = d.shot("room").convert("L").point(lambda v: 255 * (v > 24)).getbbox()
        expect("the window shows it", lit and lit[2] - lit[0] > 500, lit)
        begun, pictures = time.time(), word(d, PICTURES)
        d.wait(600)
        speed = (word(d, PICTURES) - pictures) / (time.time() - begun)
        expect("at the right speed, 30 steps a second", 29.5 < speed < 30.5, speed)
        before = d.read(hex(GAME_POINTER), 4)
        d.press("right", 15)
        expect("the controller moves the pointer", d.read(hex(GAME_POINTER), 4) != before, before)

        d.pause()
        for y in (-32, -21):                        # Save Game, DATA1
            d.steer(y)
            d.press("cross")
            d.wait(120)
        for _ in range(8):                          # the question opens on YES or on NO
            if struct.unpack("<h", d.read(hex(GAME_POINTER), 2))[0] < 0:
                break
            d.press("left", 12)
            d.wait(15)
        d.press("cross")
        d.wait(400)
        d.shot("saved")
        expect("Save Game writes to the memory card", b"BASLUS-00695" in (CLONE / "saves/card1.mcd").read_bytes())

        d.steer(67)                                 # PC Settings
        opened = twice = 0
        for i in range(30):                         # one press must not choose the first page as well
            d.press("cross")
            d.wait(20 + i % 4)
            opened += word(d, PAGE_WINDOW) != 0
            d.press("circle")
            d.wait(20)
            if word(d, PAGE_WINDOW):
                twice += 1
                d.press("circle")
                d.wait(20)
        expect("one press opens PC Settings and nothing in it, 30 times", (opened, twice) == (30, 0), (opened, twice))
        d.press("cross")
        d.wait(30)
        d.shot("settings")
        for way, times in ("down", 5), ("cross", 1), ("cross", 1):      # Buttons and Keys, the first key
            for _ in range(times):
                d.press(way)
                d.wait(10)
            d.shot("page-" + way)
        for message, bits in (0x100, 0), (0x101, 0xC0000000):
            u32.PostMessageW(d.window, message, ord("I"), 1 | 0x17 << 16 | bits)
            d.wait(8)
        expect("a key can be changed", setting("keybinds.ini", "up") == "I", setting("keybinds.ini", "up"))
        for _ in range(4):                          # over the end of the page to the controller's Start
            d.press("up")
            d.wait(10)
        for name in "cross", "l1":
            d.press(name)
            d.wait(20)
        d.shot("buttons")
        expect("and a button of the controller", setting("input.ini", "start") == "leftshoulder", setting("input.ini", "start"))
        for _ in range(3):
            d.press("circle")
            d.wait(40)
        expect("the menus close again", word(d, PAUSE_STATE) == 0, word(d, PAUSE_STATE))
        d.press("l1")
        d.wait(30)
        expect("the new button opens the Pause Menu at once", word(d, PAUSE_STATE) == 2, word(d, PAUSE_STATE))
        code = d.close()
        expect("closing the window ends the game well, and the launcher with it", code == 0 and wait_for(lambda: not windows(), 10), code)
        seconds, heard = loudness()
        expect("there was sound", seconds * heard > 40, (seconds, heard))      # the menus are silent
        print("     %.0f s of sound, %.0f%% of it not silent" % (seconds, heard * 100))

        BUTTONS["start"], BUTTONS["l1"] = BUTTONS["l1"], BUTTONS["start"]       # the change is kept, so Start is on LB now
        d = start()
        expect("the card is copied before the next start", list((CLONE / "saves/backup").glob("*/card1.mcd")))
        title_menu(d)
        d.press("down")
        d.wait(30)
        d.press("cross")                            # Data Load
        d.wait(200)
        d.press("cross")                            # DATA1
        for _ in range(30):
            d.wait(60)
            if in_game(d):
                d.press("start")
                d.wait(30)
                if word(d, PAUSE_STATE) == 2:
                    break
        d.shot("loaded")
        expect("the save loads back into the game, with the new button", in_game(d) and word(d, PAUSE_STATE) == 2, word(d, STORY + 364))
        expect("and that run ends well too", d.close() == 0)
    except (OSError, TimeoutError, AttributeError, TypeError, KeyError, subprocess.CalledProcessError) as e:
        expect("the clean clone check runs to the end", False, repr(e))
    finally:
        for _, pid in windows().values():
            subprocess.run(["taskkill", "/f", "/pid", str(pid)], capture_output=True)
        for p in started:
            p.kill()
        if not keep:
            time.sleep(2)
            remove()
    return results
