#!/usr/bin/env python3
"""Checks for Play.exe and tools/quick_start.ps1, run by `python tools/devtest.py launcher`.

They use a copy of both in build/devtest, in a folder with a space, with a
made-up disc and a stand-in for psxrecomp's title.py. Nothing is downloaded or built.
Play.exe runs on its own hidden Windows desktop, so no window appears on the player's.
"""
import ctypes
import ctypes.wintypes as wt
import hashlib
import os
import shutil
import subprocess
import sys
import time
import zipfile
from pathlib import Path

import hidden_desktop
from hidden_desktop import k32, u32

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / "build/devtest"
BASE = WORK / "launcher test"
REPO = BASE / "repo"
HOME = BASE / "tést 時計塔"         # the player's own folders may have any letters
NAME = "Clock_Tower_II_-_The_Struggle_Within"

STUB = r'''
import os, subprocess, sys, time
from pathlib import Path
root = Path(sys.argv[sys.argv.index("--project-root") + 1])
print("Checking disc", sys.argv[sys.argv.index("--disc") + 1])
(root / "built-with.txt").write_text(sys.argv[sys.argv.index("--disc") + 1], encoding="utf-8")
if (root / "hang").exists():
    child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    (root / "pids.tmp").write_text("%d %d" % (os.getpid(), child.pid))
    os.replace(root / "pids.tmp", root / "pids.txt")
    time.sleep(60)
for name in ("ClockTower2.exe", "NAME.exe"):
    exe = root / "build/quick" / name
    exe.exists() or exe.write_bytes(b"")        # like ninja, which leaves an unchanged exe alone
'''.replace("NAME", NAME)


def compile_play(out, toolchain):
    """The one way Play.exe is built. The same source gives the same bytes."""
    cxx = str(toolchain / "bin/clang++.exe") if toolchain else "clang++"
    subprocess.run([cxx, "-std=c++17", "-O2", "-s", "-static", "-municode", "-mwindows", "-Wall",
                    "-Wl,--no-insert-timestamp", "tools/bootstrap.cpp", "-o", str(out),
                    "-lcomdlg32", "-lgdi32", "-lshell32", "-luser32"], cwd=ROOT, check=True)


def image(serial=b"SLUS_006.95", sectors=200, size=2352, fill=0):
    """A disc image with just enough in it to be recognised."""
    sync = b"\x00" + b"\xff" * 10 + b"\x00" + b"\x00\x02\x00\x02" + b"\x00" * 8
    out = bytearray()
    for lba in range(sectors):
        user = (b"BOOT = cdrom:\\\\" + serial + b";1\r\n" if lba == 23 and serial else b"").ljust(2048, bytes([fill]))
        out += (sync + user).ljust(2352, b"\x00") if size == 2352 else user
    return bytes(out)


GOOD = image()


def write_disc(folder, data=GOOD, stem="Clock Tower II"):
    folder.mkdir(parents=True, exist_ok=True)
    (folder / (stem + ".bin")).write_bytes(data)
    cue = folder / (stem + ".cue")
    cue.write_text('FILE "%s.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n' % stem)
    return cue


def write_zip(path, data=GOOD, damage=False, entry="game"):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(entry + ".cue", 'FILE "%s.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n' % entry)
        z.writestr(entry + ".bin", data)
    if damage:      # the data no longer matches its CRC, as in a bad download
        raw = bytearray(path.read_bytes())
        raw[len(raw) // 2] ^= 0xFF
        path.write_bytes(raw)


def write_chd(path, frames):
    meta = b"CHT2\x01\x00\x00\x60" + b"\0" * 8 + (b"TRACK:1 TYPE:MODE2_RAW SUBTYPE:NONE FRAMES:%d PREGAP:0" % frames).ljust(96, b"\0")
    head = b"MComprHD" + (124).to_bytes(4, "big") + (5).to_bytes(4, "big")
    path.write_bytes(head.ljust(48, b"\0") + (124).to_bytes(8, "big") + b"\0" * 68 + meta)


def hostile_zip(path):
    """Its directory is at sector 2000 and gives the last possible sector for SYSTEM.CNF."""
    def le(n):
        return n.to_bytes(4, "little")
    name = b"SYSTEM.CNF;1"
    entry = bytes([33 + len(name), 0]) + le(0xFFFFFFFF) + b"\0" * 4 + le(70) + b"\0" * 18 + bytes([len(name)]) + name
    pvd = (b"\x01CD001\x01\0" + b" " * 32 + b"CLOCK TOWER II".ljust(32)).ljust(156, b"\0") + \
          bytes([34, 0]) + le(2000) + b"\0" * 4 + le(2048) + b"\0" * 20
    data = bytearray(2048 * 2100)
    data[16 * 2048:16 * 2048 + len(pvd)] = pvd
    data[2000 * 2048:2000 * 2048 + len(entry)] = entry
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("clock tower.cue", 'FILE "clock tower.bin" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n')
        z.writestr("clock tower.bin", bytes(data))
        z.writestr("padding", bytes(1 << 20), zipfile.ZIP_STORED)      # small archives are skipped


def fixture():
    shutil.rmtree(BASE, ignore_errors=True)
    for d in ("tools", "psxrecomp/tools", "psxrecomp/lib/core", "recomp-ui", "build"):
        (REPO / d).mkdir(parents=True)
    shutil.copy(ROOT / "tools/quick_start.ps1", REPO / "tools")
    shutil.copy(ROOT / "tools/bootstrap.cpp", REPO / "tools")
    (REPO / "psxrecomp/tools/title.py").write_text(STUB)
    (REPO / "psxrecomp/lib/core/x").write_text("")
    (REPO / "recomp-ui/x").write_text("")
    (REPO / ".gitmodules").write_text('[submodule "psxrecomp"]\n\tpath = psxrecomp\n[submodule "recomp-ui"]\n\tpath = recomp-ui\n')
    (REPO / "psxrecomp/.gitmodules").write_text('[submodule "lib/core"]\n\tpath = lib/core\n')
    (REPO / "game.toml").write_text('[prepare_disc]\nknown_sizes = [%d]\nknown_sha1 = [\n  "%s",\n]\n'
                                    % (len(GOOD), hashlib.sha1(GOOD).hexdigest()))
    tc = HOME / "toolchain"
    for f in ("bin/cmake.exe", "bin/clang.exe", "deps/include/SDL3/SDL.h"):
        (tc / f).parent.mkdir(parents=True, exist_ok=True)
        (tc / f).write_bytes(b"")
    (HOME / "AppData/Local").mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if k != "PYTHONUTF8"}      # the player's PC does not set it
    return dict(env, PSXRECOMP_TOOLCHAIN_DIR=str(tc), USERPROFILE=str(HOME),
                LOCALAPPDATA=str(HOME / "AppData/Local"), PATH=str(Path(sys.executable).parent) + os.pathsep + os.environ["PATH"],
                HTTPS_PROXY="http://127.0.0.1:9", HTTP_PROXY="http://127.0.0.1:9")


def script_args(disc, repo=None):
    return ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str((repo or REPO) / "tools/quick_start.ps1"),
            "-Disc", str(disc), "-NoLaunch", "-StatusFile", str(REPO / "build/status.txt")]


def run_script(disc, env, repo=None):
    """(exit code, last status or error, disc handed to the build or '')"""
    for f in ("built-with.txt", "build/status.txt"):
        (REPO / f).unlink(missing_ok=True)
    try:
        p = subprocess.run(script_args(disc, repo), env=env, cwd=REPO, capture_output=True, timeout=40, creationflags=subprocess.CREATE_NO_WINDOW)
    except subprocess.TimeoutExpired:
        return None, "still running after 40 s", ""
    used, status = REPO / "built-with.txt", REPO / "build/status.txt"
    return (p.returncode, status.read_text(encoding="utf-8") if status.exists() else p.stdout.decode(errors="replace"),
            used.read_text(encoding="utf-8") if used.exists() else "")


def wait_for(test, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        got = test()
        if got:
            return got
        time.sleep(0.05)
    return None


k32.OpenProcess.restype = wt.HANDLE
k32.CloseHandle.argtypes = [wt.HANDLE]
u32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
u32.FindWindowExW.restype = wt.HWND
u32.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]


def exits(process):
    return wait_for(lambda: process.poll() is not None, 5)


def window(cls="ClockTower2PlayUI"):
    return u32.FindWindowExW(None, None, cls, None)


def message_text():
    """The text of the message box that is up, or ''."""
    box, text = window("#32770"), []
    child = u32.FindWindowExW(box, None, "Static", None) if box else None
    while child:
        buf = ctypes.create_unicode_buffer(4096)
        u32.GetWindowTextW(wt.HWND(child), buf, 4096) or u32.SendMessageW(wt.HWND(child), 0x0D, 4096, buf)
        text.append(buf.value)
        child = u32.FindWindowExW(box, child, "Static", None)
    return "".join(text)


def answer(button):
    """Press a button of the message box: 1 OK, 6 Yes, 7 No."""
    box = wait_for(lambda: window("#32770"), 5)
    if box:
        u32.PostMessageW(box, 0x0111, button, 0)
        wait_for(lambda: not window("#32770"), 5)
    return bool(box)


def alive(pid):
    h = k32.OpenProcess(0x00100000, False, pid)
    if not h:
        return False
    running = k32.WaitForSingleObject(h, 0) != 0
    k32.CloseHandle(h)
    return running


GAME_STUB = r'''
#include <windows.h>
#include <stdlib.h>
int main(int argc, char **argv) {       /* "plays" for a second, then ends with the code it was given */
    CloseHandle(CreateFileA("played.txt", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0));
    Sleep(1000);
    if (atoi(argv[argc - 1]) == 3)
        CloseHandle(CreateFileA("psx_last_run_report.json", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0));
    return atoi(argv[argc - 1]);
}
'''


UPSCALER_STUB = r'''
#include <windows.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {       /* "enlarges" by copying the answers the test prepared; notes what it was given */
    char in[600] = "", out[600] = "", home[600], a[1300], b[1300];
    WIN32_FIND_DATAA f;
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "-i")) strcpy(in, argv[i + 1]);
        if (!strcmp(argv[i], "-o")) strcpy(out, argv[i + 1]);
    }
    GetModuleFileNameA(0, home, sizeof home);
    strcpy(strrchr(home, '\\'), "");
    snprintf(a, sizeof a, "%s\\ran.txt", home);
    FILE *ran = fopen(a, "w");
    fprintf(ran, "%lu %d", GetCurrentProcessId(), GetConsoleWindow() != 0);
    fclose(ran);
    snprintf(a, sizeof a, "%s\\slow", home);
    if (GetFileAttributesA(a) != INVALID_FILE_ATTRIBUTES) Sleep(30000);
    snprintf(a, sizeof a, "%s\\*.png", in);
    HANDLE h = FindFirstFileA(a, &f);
    do {
        snprintf(a, sizeof a, "%s\\%s", in, f.cFileName);
        snprintf(b, sizeof b, "%s\\seen\\%s", home, f.cFileName);
        CopyFileA(a, b, 0);
        snprintf(a, sizeof a, "%s\\answers\\%s", home, f.cFileName);
        snprintf(b, sizeof b, "%s\\%s", out, f.cFileName);
        CopyFileA(a, b, 0);
    } while (FindNextFileA(h, &f));
    return 0;
}
'''


def ai_textures(home, toolchain, launcher, play, expect):
    """AI Textures on: the launcher asks before it downloads, enlarges what the game collected, and always starts the game."""
    from PIL import Image
    pack, tool, state = home / "mods/texture-packs/SLUS-00695", home / "upscaler", home / "mods/state.toml"
    dumps, made, said = pack / "dumps/deeper", pack / "replacements", home / "said.txt"
    dumps.mkdir(parents=True)
    plain = Image.new("RGBA", (20, 12), (200, 40, 10, 255))
    shape = Image.new("RGBA", (16, 16), (0, 0, 0, 0))           # a square, its lower half as the game draws half transparent
    shape.paste((10, 90, 200, 255), (4, 4, 12, 8))
    shape.paste((10, 90, 200, 143), (4, 8, 12, 12))
    plain.save(dumps / "plain.png")
    shape.save(dumps / "shape.png")

    def picture(path):
        with Image.open(path) as f:
            return f.convert("RGBA")

    def option(on):
        state.write_text('format_version = 2\n\n[[feature]]\npackage_id = "psx.enhancement.hd-textures"\nid = "hd-textures"\nenabled = %s\n'
                         '[feature.values]\ndump = "true"\n\n[[feature]]\npackage_id = "ct2.smooth"\nid = "smooth"\nenabled = true\n' % on)

    def start(url=None, wait=1.5):
        """The launcher, and whether the game started without being asked."""
        with open(said, "wb") as out:
            if url:
                env["CT2_LAUNCHER_TEST_UPSCALER"] = url
            p = launcher(*play, "0", stdout=out)
            env.pop("CT2_LAUNCHER_TEST_UPSCALER", None)
        return p, wait_for(played, wait)

    env, played = launcher.env, (home / "played.txt").exists

    def key(name):
        code, scan = {"Enter": (0x0D, 0x1C), "Up": (0x26, 0x148), "Esc": (0x1B, 1)}[name]
        for message, bits in (0x0100, 1), (0x0101, 0xC0000001):
            u32.PostMessageW(window("SDL_app"), message, code, ctypes.c_long(scan << 16 | bits).value)
        time.sleep(0.3)

    option("false")
    p, ran = start(wait=5)
    expect("AI Textures off starts the game as ever", ran and exits(p) and not tool.exists())
    option("true")
    p, ran = start()
    hidden_desktop.picture(window("SDL_app")).save(WORK / "shots/launcher-ask.png")
    expect("with it on and no program yet the launcher asks first", not ran and p.poll() is None)
    key("Enter")
    expect("and no starts the game without a download", wait_for(played, 5) and exits(p) and not list(home.glob("upscaler*")), list(home.glob("*")))
    p, ran = start()
    key("Esc")
    expect("Back leads to the menu", not wait_for(played, 1.5) and p.poll() is None)
    p.kill()
    (home / "wrong.zip").write_bytes(b"not it")
    for url, words, name in ((None, "did not work", "a download that fails"),
                             ((home / "wrong.zip").as_uri(), "not the expected", "a file that is not the expected one")):
        p, ran = start(url)
        key("Up")
        key("Enter")
        expect("%s is refused, and the game starts" % name, not ran and wait_for(played, 15) and exits(p) and words in said.read_text()
               and not list(home.glob("upscaler*")), (said.read_text(), list(home.glob("upscaler*"))))

    (tool / "answers").mkdir(parents=True)
    (tool / "seen").mkdir()
    (home / "upscaler.c").write_text(UPSCALER_STUB)
    subprocess.run([str(toolchain / "bin/clang.exe") if toolchain else "clang", "upscaler.c", "-o", "upscaler/realesrgan-ncnn-vulkan.exe"],
                   cwd=home, check=True)
    (tool / "slow").write_text("")
    p, ran = start()
    running = wait_for(lambda: (tool / "ran.txt").exists() and (tool / "ran.txt").read_text())
    hidden_desktop.picture(window("SDL_app")).save(WORK / "shots/launcher-enlarge.png")
    key("Esc")
    expect("a cancel stops the program and starts the game", not ran and running and wait_for(played, 5) and exits(p)
           and not alive(int(running.split()[0])) and not (pack / "work").exists(), (ran, running))
    expect("the program opens no window of its own", running and running.split()[1] == "0", running)
    (tool / "slow").unlink()
    p, ran = start(wait=10)
    expect("a program that fails does not stop the game either", ran and exits(p)
           and "could not be enlarged" in said.read_text() and not list(made.glob("*")), (ran, said.read_text()))
    Image.new("RGB", (144, 112), (201, 41, 11)).save(tool / "answers/plain.png")
    Image.new("RGB", (128, 128), (11, 91, 201)).save(tool / "answers/shape.png")
    p, ran = start(wait=10)
    expect("the collected textures are enlarged before the game starts", ran and exits(p)
           and sorted(f.name for f in made.iterdir()) == ["plain.png", "shape.png"] and not (pack / "work").exists(), said.read_text())
    given = picture(tool / "seen/shape.png")
    expect("the program gets them with a border and nothing transparent",
           given.size == (32, 32) and given.getcolors() == [(1024, (10, 90, 200, 255))], given.getcolors())
    big = picture(made / "shape.png")
    alpha = big.getchannel("A")
    expect("they come out 4 times as large with the game's own kinds of transparency",
           big.size == (64, 64) and picture(made / "plain.png").size == (80, 48) and {v for _, v in alpha.getcolors()} == {0, 143, 255}
           and [alpha.getpixel(at) for at in ((32, 24), (32, 40), (10, 10), (32, 12), (32, 19))] == [255, 143, 0, 0, 255]
           and big.getpixel((32, 24)) == (11, 91, 201, 255), alpha.getcolors())
    (tool / "ran.txt").unlink()
    p, ran = start(wait=5)
    expect("and only once", ran and exits(p) and not (tool / "ran.txt").exists())

    real = WORK / "upscaler/zip/r.zip"                          # kept from an earlier test, with the owner's yes
    if not real.exists():
        print("SKIP the real Real-ESRGAN: not in", real)
        return
    shutil.rmtree(tool)
    shutil.rmtree(made)
    p, ran = start(real.as_uri())
    key("Up")
    key("Enter")
    ran = wait_for(played, 60)
    got = {f.name: picture(f) for f in made.glob("*")}
    expect("the real program is checked, unpacked and used", ran and exits(p) and len(got) == 2 and got["plain.png"].size == (80, 48)
           and all(abs(a - b) < 12 for a, b in zip(got["plain.png"].getpixel((40, 24)), (200, 40, 10, 255))), (said.read_text(), got))


def readable(data):
    """The same image with a file list, which the launcher reads: SYSTEM.CNF, at sector 23."""
    def entry(lba, size, name):
        e = bytearray(33 + len(name) + (len(name) + 1) % 2)
        e[0], e[2:6], e[10:14], e[32], e[33:33 + len(name)] = len(e), lba.to_bytes(4, "little"), size.to_bytes(4, "little"), len(name), name
        return bytes(e)
    out = bytearray(data)
    for lba, user in (16, (b"\x01CD001".ljust(156, b"\0") + entry(18, 2048, b"\0"))), (18, entry(23, 40, b"SYSTEM.CNF;1")):
        out[lba * 2352 + 24:lba * 2352 + 24 + len(user)] = user
    return bytes(out)


def own_launcher(exe, toolchain, env, expect):
    """ClockTower2.exe itself: it waits for the game, copies the memory cards and shows the disc's picture."""
    home = BASE / "launcher"
    good = write_disc(home / "disc", readable(GOOD))
    (home / "saves").mkdir(parents=True)
    shutil.copy(exe, home)
    (home / "game.c").write_text(GAME_STUB)
    subprocess.run([str(toolchain / "bin/clang.exe") if toolchain else "clang", "game.c", "-o", "game.exe"], cwd=home, check=True)
    card, copies = home / "saves/card1.mcd", lambda: sorted((home / "saves/backup").glob("*/card1.mcd"))
    started = []

    def launcher(*args, stdout=None):
        (home / "played.txt").unlink(missing_ok=True)
        started.append(hidden_desktop.Process([home / "ClockTower2.exe", "--no-default-search", *args], home, env, stdout))
        return started[-1]

    launcher.env = env

    def shown():
        return bool(u32.IsWindowVisible(window("SDL_app") or 0))

    play = ("--disc", good, "--game", home / "game.exe", "--play", "--")
    try:
        card.write_bytes(b"one")
        p = launcher(*play, "0")
        ran = wait_for((home / "played.txt").exists)
        expect("the launcher starts the game and hides", ran and wait_for(lambda: not shown(), 0.9) and p.poll() is None)
        expect("and closes when the game ends well", exits(p) and p.poll() == 0, p.poll())
        expect("the memory card is copied before the start", [c.read_bytes() for c in copies()] == [b"one"], copies())
        for code, named in (3, True), (4, False):               # the made-up game writes a report only with 3
            with open(home / "said.txt", "wb") as out:
                p = launcher(*play, str(code), stdout=out)
            ran = wait_for((home / "played.txt").exists)
            back = wait_for(lambda: not shown(), 0.9) and wait_for(shown, 5)
            expect("after error %d in the game the launcher comes back" % code, ran and back and p.poll() is None, (ran, back))
            wait_for(lambda: b"stopped" in (home / "said.txt").read_bytes(), 3)
            said = (home / "said.txt").read_text(errors="replace")
            expect("its message %s" % ("names the report" if named else "does not name an old report"),
                   "0x%08X" % code in said and ("psx_last_run_report.json" in said) == named, said)
            p.kill()
        expect("an unchanged card is not copied again", len(copies()) == 1, copies())
        for i in range(12):
            (home / "saves/backup" / ("2001-01-%02d" % i)).mkdir()
        card.write_bytes(b"two")
        launcher(*play, "0").wait(20)
        kept = sorted((home / "saves/backup").iterdir())
        repo = BASE / "source"                          # a build from source keeps the cards beside the repository's game.toml
        (repo / "psxrecomp").mkdir(parents=True)
        (repo / "saves").mkdir()
        (repo / "game.toml").write_text("")
        (repo / "saves/card1.mcd").write_bytes(b"mine")
        shutil.copytree(home, repo / "build/quick")
        started.append(hidden_desktop.Process([repo / "build/quick/ClockTower2.exe", "--no-default-search", *play, "0"], repo / "build/quick", env))
        started[-1].wait(20)
        expect("in a build from source it copies the repository's cards",
               [c.read_bytes() for c in (repo / "saves/backup").glob("*/card1.mcd")] == [b"mine"])
        expect("a changed card is, and ten copies are kept", copies() and copies()[-1].read_bytes() == b"two" and len(kept) == 10, kept)

        ai_textures(home, toolchain, launcher, play, expect)

        def light(disc):
            """Share of the menu's picture that is clearly blue, which is the mask's light; the text is only thin lines."""
            launcher("--disc", disc, "--shot", home / "menu.bmp").wait(20)
            bmp = (home / "menu.bmp").read_bytes()
            at, deep = int.from_bytes(bmp[10:14], "little"), bmp[28] // 8
            blue, green, red = (bmp[at + i::deep * 97] for i in range(3))
            return sum(b > 40 and b > 2 * r and b > 2 * g for b, g, r in zip(blue, green, red)) / len(blue)
        expect("a disc without the movie gets a plain menu", light(good) < 0.03, light(good))
        mine = next((ROOT / "disc").rglob("*.cue"), None)
        if mine:
            seen = [light(mine) for _ in range(5)]      # 7 of 200 starts missed it until 2026-12-17
            expect("the player's disc gives the menu its picture every time", min(seen) > 0.06, seen)
        else:
            print("SKIP the menu's picture: no disc in disc/")
    finally:
        for p in started:
            p.kill()


def check(toolchain):
    results = []

    def expect(name, ok, seen=""):
        results.append((name, bool(ok)))
        print("PASS" if ok else "FAIL", name, "" if ok else "saw: %r" % (seen,), flush=True)

    env = fixture()
    down = HOME / "downloads"
    down.mkdir()

    # Unpacking
    arc = down / "Clock Tower II.zip"
    write_zip(arc, damage=True)
    r = run_script(arc, env)
    expect("a damaged archive stops the setup", r[0] == 1 and not r[2], r)
    expect("a failed unpack leaves nothing in disc/", not list((REPO / "disc").glob("*")), list((REPO / "disc").glob("*")))
    write_zip(arc)
    r = run_script(arc, env)
    expect("a good archive of the same name then works", r[0] == 0 and r[2] and Path(r[2]).with_suffix(".bin").read_bytes() == GOOD, r)
    first = Path(r[2] or REPO / "none.cue")
    again = run_script(arc, env)
    expect("the same archive is unpacked once", again[0] == 0 and not again[2], again)
    if first.with_suffix(".bin").exists():
        first.with_suffix(".bin").write_bytes(GOOD[:5000])
    (REPO / "build/quick/ClockTower2.exe").unlink(missing_ok=True)
    r = run_script(arc, env)
    expect("a damaged unpack is not reused", r[0] == 0 and r[2] and Path(r[2]).with_suffix(".bin").read_bytes() == GOOD, r)
    arc3 = down / "\u6642\u8a08\u5854.zip"
    write_zip(arc3, entry="\u6642\u8a08")
    r = run_script(arc3, env)
    expect("Japanese archive and file names work", r[0] == 0 and r[2] and Path(r[2]).name == "\u6642\u8a08.cue", r)
    (REPO / "build/unpack.partial").mkdir(exist_ok=True)
    (REPO / "build/unpack.partial/old.cue").write_text("left by a killed setup")
    (down / "other").mkdir()
    arc2 = down / "other" / arc.name
    write_zip(arc2, image(fill=7))
    r = run_script(arc2, env)
    expect("another archive of the same name is not mistaken for the first", r[0] == 1 and not r[2], r)
    expect("no half-unpacked folder or link stays behind", not list((REPO / "build").glob("unpack.*")), list((REPO / "build").glob("unpack.*")))

    # Wrong discs and missing source: refused in plain words, before any download
    bare = dict(env, PSXRECOMP_TOOLCHAIN_DIR="")
    cases = [
        ("another game", write_disc(down / "a", image(b"SCUS_941.63")), "SCUS-94163"),
        ("an incomplete image", write_disc(down / "b", GOOD[:len(GOOD) // 2]), "incomplete"),
        ("a different dump", write_disc(down / "c", image(fill=1)), "different"),
        ("a file that is no disc", write_disc(down / "d", b"hello" * 1000), "PlayStation"),
    ]
    (down / "e.iso").write_bytes(image(size=2048))
    cases.append(("an .iso without movies and voices", down / "e.iso", "movies"))
    cue = write_disc(down / "f")
    cue.with_suffix(".bin").unlink()
    cases.append(("a cue without its bin", cue, "missing"))
    write_chd(down / "g.chd", 12345)
    cases.append(("a chd of another game", down / "g.chd", "SLUS-00695"))
    for name, path, word in cases:
        r = run_script(path, bare)
        expect("refuses %s before downloading" % name, r[0] == 1 and word in r[1] and "ownload" not in r[1].split("ERROR")[0] and not r[2], r)
    write_chd(down / "h.chd", 200)
    r = run_script(down / "h.chd", env)
    expect("a chd of the right length reaches the build", r[0] == 0 and r[2].endswith("h.chd"), r)
    good = write_disc(down / "good")
    (REPO / "psxrecomp/lib/core/x").unlink()
    r = run_script(good, bare)
    expect("names a missing submodule before downloading", r[0] == 1 and "core" in r[1] and "--recurs" in r[1], r)
    (REPO / "psxrecomp/lib/core/x").write_text("")
    system = Path(os.environ["SystemRoot"])
    r = run_script(good, dict(bare, PATH="%s;%s" % (system / "System32", system / "System32/WindowsPowerShell/v1.0")))
    expect("asks for Git before downloading", r[0] == 1 and "git-scm.com" in r[1] and not r[2], r)

    # Rebuilding
    run_script(good, env)
    for f in ("seeds/ghidra_funcs.txt", "recomp-ui/src/new.cpp", "psxrecomp/runtime/shaders/new.glsl", "launcher/src/main.cpp"):
        (REPO / f).parent.mkdir(parents=True, exist_ok=True)
        (REPO / f).write_text("")
        r, again = run_script(good, env), run_script(good, env)
        expect("a change in %s builds once" % f.split("/")[0], r[2] and again[0] == 0 and not again[2], (r, again))

    # The launcher's disc list, on an image made to send it out of bounds
    (down / "hostile").mkdir()
    hostile_zip(down / "hostile/clock tower.zip")
    exe = max((ROOT / "build" / b / "ClockTower2.exe" for b in ("quick", "debug")),
              key=lambda p: p.stat().st_mtime if p.exists() else 0)
    if exe.exists():
        p = subprocess.run([str(exe), "--list", "--no-default-search", "--search", str(down / "hostile")],
                           env=env, cwd=BASE, capture_output=True, timeout=40)
        expect("a hostile image does not crash the disc list", p.returncode in (0, 1) and b"clock tower.zip" in p.stdout, (hex(p.returncode), p.stdout))
    else:
        print("SKIP the disc list: ClockTower2.exe is not built")

    other = HOME / "repo"
    shutil.copytree(REPO, other, ignore=shutil.ignore_patterns("disc", "build"))
    r = run_script(good, bare, other)
    expect("refuses a game folder the build tools cannot work in", r[0] == 1 and "Move the folder" in r[1], r)

    # Closing and second copies
    (REPO / "hang").write_text("")
    pids_file = REPO / "pids.txt"

    def pids():
        return [int(p) for p in pids_file.read_text().split()] if pids_file.exists() else None

    def fresh():
        shutil.rmtree(REPO / "build/quick", ignore_errors=True)
        pids_file.unlink(missing_ok=True)

    fresh()
    one = subprocess.Popen(script_args(good), env=env, cwd=REPO, stdout=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)
    running = wait_for(pids)
    r = run_script(good, env)
    expect("a second setup in the folder refuses to run", running and r[0] == 1 and "already" in r[1] and not r[2], r)
    for pid in (one.pid, *(running or [])):
        subprocess.run(["taskkill", "/f", "/pid", str(pid)], capture_output=True)
    one.wait()

    compile_play(REPO / "Play.exe", toolchain)
    hidden_desktop.move_thread_there()
    plays = []

    def play(*args):
        plays.append(hidden_desktop.Process([REPO / "Play.exe", *args], REPO, env))
        return plays[-1]

    try:
        fresh()
        p = play("-Disc", good)
        running = wait_for(pids) or []
        expect("Play.exe starts the build", len(running) == 2, running)
        second = play()
        expect("a second Play.exe closes itself", exits(second))
        second.kill()
        u32.PostMessageW(wait_for(window, 5), 0x0100, 0x1B, 0)     # Esc
        asked = answer(7)
        expect("Esc asks first, and No keeps the build going", asked and p.poll() is None and all(map(alive, running)))
        u32.PostMessageW(window(), 0x0010, 0, 0)                   # the close button
        answer(6)
        expect("closing Play.exe ends it", exits(p))
        expect("closing Play.exe stops every build process", wait_for(lambda: not any(map(alive, running)), 5), running)
        p.kill()
        fresh()
        p = play("-Disc", good)
        running = wait_for(pids) or []
        p.kill()
        expect("so does ending it in Task Manager", running and wait_for(lambda: not any(map(alive, running)), 5), running)
        fresh()
        (REPO / "hang").unlink()
        run_script(good, env)
        (REPO / "built-with.txt").unlink()
        p = play("-Disc", good, "-Rebuild")
        expect("Play.exe -Rebuild builds again", wait_for((REPO / "built-with.txt").exists, 10))
        p.kill()
        if exe.exists():
            shutil.copy(exe, REPO / "build/quick/ClockTower2.exe")
            p = play("-Disc", good)
            expect("Play.exe opens the launcher when all is ready, and closes", wait_for(lambda: window("SDL_app")) and exits(p), p.poll())
            opened = wt.DWORD()
            u32.GetWindowThreadProcessId(wt.HWND(window("SDL_app")), ctypes.byref(opened))
            if opened.value:
                subprocess.run(["taskkill", "/f", "/pid", str(opened.value)], capture_output=True)
            own_launcher(exe, toolchain, env, expect)
        p = play("-Disc", cases[0][1])
        text = wait_for(message_text) or ""
        expect("Play.exe shows the reason for a wrong disc", "SCUS-94163" in text and "exit 1" not in text and "==>" not in text, text)
        answer(1)
    finally:
        for p in plays:
            p.kill()
        for pid in pids() or []:
            if alive(pid):
                subprocess.run(["taskkill", "/f", "/pid", str(pid)], capture_output=True)
    expect("the tracked Play.exe is built from this source", (ROOT / "Play.exe").read_bytes() == (REPO / "Play.exe").read_bytes())
    return results
