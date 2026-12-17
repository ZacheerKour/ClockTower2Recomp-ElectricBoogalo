"""Start a program on a Windows desktop of its own: its windows are real and shown, but
never on the player's screen. Windows only."""
import ctypes
import ctypes.wintypes as wt
import msvcrt
import os
import subprocess

k32, u32 = ctypes.WinDLL("kernel32", use_last_error=True), ctypes.WinDLL("user32", use_last_error=True)
u32.CreateDesktopW.restype = wt.HANDLE
u32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
u32.SetThreadDesktop.argtypes = [wt.HANDLE]
k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
k32.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]
k32.GetExitCodeProcess.argtypes = [wt.HANDLE, ctypes.c_void_p]

DESKTOP = "ct2-test"


class Startup(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("r", wt.LPWSTR), ("desktop", wt.LPWSTR), ("title", wt.LPWSTR)] + \
               [(n, wt.DWORD) for n in ("x", "y", "cx", "cy", "cxc", "cyc", "fill", "flags")] + \
               [("show", wt.WORD), ("r2n", wt.WORD), ("r2", ctypes.c_void_p), ("i", wt.HANDLE), ("o", wt.HANDLE), ("e", wt.HANDLE)]


class ProcInfo(ctypes.Structure):
    _fields_ = [("process", wt.HANDLE), ("thread", wt.HANDLE), ("pid", wt.DWORD), ("tid", wt.DWORD)]


def open_desktop():
    desk = u32.CreateDesktopW(DESKTOP, None, None, 0, 0x10000000, None)
    if not desk:
        raise ctypes.WinError(ctypes.get_last_error())
    return desk


def move_thread_there():
    """After this the calling thread can find the windows and post messages to them."""
    if not u32.SetThreadDesktop(open_desktop()):
        raise ctypes.WinError(ctypes.get_last_error())


def picture(window):
    """What a window there shows, as a Pillow image."""
    from PIL import Image
    g, r, head = ctypes.WinDLL("gdi32"), wt.RECT(), (wt.DWORD * 10)()
    for f in (u32.GetDC, g.CreateCompatibleDC, g.CreateCompatibleBitmap):
        f.restype = ctypes.c_void_p
    h = ctypes.c_void_p(window)
    u32.GetClientRect(h, ctypes.byref(r))
    screen = ctypes.c_void_p(u32.GetDC(h))
    dc = ctypes.c_void_p(g.CreateCompatibleDC(screen))
    bitmap = ctypes.c_void_p(g.CreateCompatibleBitmap(screen, r.right, r.bottom))
    g.SelectObject(dc, bitmap)
    data = ctypes.create_string_buffer(r.right * r.bottom * 4)
    u32.PrintWindow(h, dc, 3)                                   # the client area; black for OpenGL windows, so for the game
    head[0], head[1], head[2], head[3] = 40, r.right, 0x100000000 - r.bottom, 1 | 32 << 16
    g.GetDIBits(dc, bitmap, 0, r.bottom, data, head, 0)
    g.DeleteObject(bitmap)
    g.DeleteDC(dc)
    u32.ReleaseDC(h, screen)
    return Image.frombuffer("RGBA", (r.right, r.bottom), data, "raw", "BGRA", 0, 1).convert("RGB")


class Process:
    """The part of subprocess.Popen that the tests need."""

    def __init__(self, args, cwd, env, stdout=None):
        self.desk = open_desktop()
        block = "".join("%s=%s\0" % kv for kv in sorted(env.items(), key=lambda kv: kv[0].upper())) + "\0"
        si, pi = Startup(desktop=DESKTOP), ProcInfo()
        si.cb = ctypes.sizeof(si)
        if stdout:
            si.o = si.e = msvcrt.get_osfhandle(stdout.fileno())
            os.set_handle_inheritable(si.o, True)
            si.flags = 0x100                                    # STARTF_USESTDHANDLES
        flags = 0x400 | 0x08000000                              # Unicode environment, no console window
        if not k32.CreateProcessW(None, ctypes.create_unicode_buffer(subprocess.list2cmdline(map(str, args))), None, None,
                                  bool(stdout), flags, ctypes.create_unicode_buffer(block), str(cwd),
                                  ctypes.byref(si), ctypes.byref(pi)):
            raise ctypes.WinError(ctypes.get_last_error())
        self.handle, self.pid = pi.process, pi.pid

    def poll(self):
        if k32.WaitForSingleObject(self.handle, 0):
            return None
        code = wt.DWORD()
        k32.GetExitCodeProcess(self.handle, ctypes.byref(code))
        return code.value

    def wait(self, timeout):
        if k32.WaitForSingleObject(self.handle, int(timeout * 1000)):
            raise subprocess.TimeoutExpired(str(self.pid), timeout)
        return self.poll()

    def kill(self):
        k32.TerminateProcess(self.handle, 1)
        k32.WaitForSingleObject(self.handle, 5000)
