#!/usr/bin/env python3
"""Checks for Play.exe and tools/quick_start.ps1, run by `python tools/devtest.py launcher`.

They use a copy of both in build/devtest, in a folder with a space, an accent and Japanese, with a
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

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / "build/devtest"
BASE = WORK / "launcher t\u00e9st \u6642\u8a08\u5854"
REPO = BASE / "repo"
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
    tc = BASE / "toolchain"
    for f in ("bin/cmake.exe", "bin/clang.exe", "deps/include/SDL3/SDL.h"):
        (tc / f).parent.mkdir(parents=True, exist_ok=True)
        (tc / f).write_bytes(b"")
    (BASE / "home/AppData/Local").mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if k != "PYTHONUTF8"}      # the player's PC does not set it
    return dict(env, PSXRECOMP_TOOLCHAIN_DIR=str(tc), USERPROFILE=str(BASE / "home"),
                LOCALAPPDATA=str(BASE / "home/AppData/Local"), PATH=str(Path(sys.executable).parent) + os.pathsep + os.environ["PATH"],
                HTTPS_PROXY="http://127.0.0.1:9", HTTP_PROXY="http://127.0.0.1:9")


def script_args(disc, *more):
    return ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(REPO / "tools/quick_start.ps1"),
            "-Disc", str(disc), "-NoLaunch", "-StatusFile", str(REPO / "build/status.txt"), *more]


def run_script(disc, env):
    """(exit code, last status or error, disc handed to the build or '')"""
    for f in ("built-with.txt", "build/status.txt"):
        (REPO / f).unlink(missing_ok=True)
    try:
        p = subprocess.run(script_args(disc), env=env, cwd=REPO, capture_output=True, timeout=40, creationflags=subprocess.CREATE_NO_WINDOW)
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


k32, u32 = ctypes.WinDLL("kernel32", use_last_error=True), ctypes.WinDLL("user32", use_last_error=True)
k32.OpenProcess.restype = k32.CreateJobObjectW.restype = wt.HANDLE
u32.CreateDesktopW.restype = wt.HANDLE
u32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
u32.SetThreadDesktop.argtypes = [wt.HANDLE]
u32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
u32.FindWindowExW.restype = wt.HWND
u32.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]
for f in (k32.WaitForSingleObject, k32.TerminateProcess, k32.CloseHandle, k32.GetExitCodeProcess):
    f.argtypes = [wt.HANDLE] + {"WaitForSingleObject": [wt.DWORD], "TerminateProcess": [wt.UINT],
                                "GetExitCodeProcess": [ctypes.c_void_p]}.get(f.__name__, [])


class Startup(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("r", wt.LPWSTR), ("desktop", wt.LPWSTR), ("title", wt.LPWSTR)] + \
               [(n, wt.DWORD) for n in ("x", "y", "cx", "cy", "cxc", "cyc", "fill", "flags")] + \
               [("show", wt.WORD), ("r2n", wt.WORD), ("r2", ctypes.c_void_p), ("i", wt.HANDLE), ("o", wt.HANDLE), ("e", wt.HANDLE)]


class ProcInfo(ctypes.Structure):
    _fields_ = [("process", wt.HANDLE), ("thread", wt.HANDLE), ("pid", wt.DWORD), ("tid", wt.DWORD)]


class Play:
    """One Play.exe on the hidden desktop."""
    DESKTOP = "ct2-launcher-test"

    def __init__(self, env, *args):
        block = ctypes.create_unicode_buffer("".join("%s=%s\0" % kv for kv in sorted(env.items(), key=lambda kv: kv[0].upper())) + "\0")
        si, self.p = Startup(desktop=self.DESKTOP), ProcInfo()
        si.cb = ctypes.sizeof(si)
        cmd = ctypes.create_unicode_buffer(subprocess.list2cmdline([str(REPO / "Play.exe"), *map(str, args)]))
        if not k32.CreateProcessW(None, cmd, None, None, False, 0x400, block, str(REPO), ctypes.byref(si), ctypes.byref(self.p)):
            raise ctypes.WinError(ctypes.get_last_error())

    def exited(self, seconds=0.0):
        return k32.WaitForSingleObject(self.p.process, int(seconds * 1000)) == 0

    def kill(self):
        k32.TerminateProcess(self.p.process, 1)
        self.exited(5)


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


def check(toolchain):
    results = []

    def expect(name, ok, seen=""):
        results.append((name, bool(ok)))
        print("PASS" if ok else "FAIL", name, "" if ok else "saw: %r" % (seen,), flush=True)

    env = fixture()
    down = BASE / "downloads"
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
    desk = u32.CreateDesktopW(Play.DESKTOP, None, None, 0, 0x10000000, None)
    if not desk or not u32.SetThreadDesktop(desk):
        raise ctypes.WinError(ctypes.get_last_error())
    plays = []

    def play(*args):
        plays.append(Play(env, *args))
        return plays[-1]

    try:
        fresh()
        p = play("-Disc", good)
        running = wait_for(pids) or []
        expect("Play.exe starts the build", len(running) == 2, running)
        second = play()
        expect("a second Play.exe closes itself", second.exited(5))
        second.kill()
        u32.PostMessageW(wait_for(window, 5), 0x0100, 0x1B, 0)     # Esc
        asked = answer(7)
        expect("Esc asks first, and No keeps the build going", asked and not p.exited(0.5) and all(map(alive, running)))
        u32.PostMessageW(window(), 0x0010, 0, 0)                   # the close button
        answer(6)
        expect("closing Play.exe ends it", p.exited(5))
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
