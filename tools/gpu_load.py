#!/usr/bin/env python3
"""Keep the graphics card busy like another game would, to test our pictures beside it (Windows, OpenGL).

  python tools/gpu_load.py <percent> [seconds] [pictures per second]

Draws that many pictures per second (60 unless given) into a texture of its own; each takes the
share of the time asked for, measured once at the start, so start it before the game under test.
Prints "ready" when the load is on. No window is shown.
"""
import ctypes
import sys
import time
from ctypes import wintypes

SHADER = b"""#version 120
uniform int work;
void main() {
    float x = gl_FragCoord.x * 0.001, y = gl_FragCoord.y * 0.001;
    for (int i = 0; i < work; i++) { x = sin(x * 1.7 + y); y = cos(y * 1.3 - x); }
    gl_FragColor = vec4(x, y, 0.0, 1.0);
}"""
SIZE, STRIPS = 1024, 16     # strips: a game sends many small draws, not one long one


class PixelFormat(ctypes.Structure):
    _fields_ = [("size", wintypes.WORD), ("version", wintypes.WORD), ("flags", wintypes.DWORD), ("type", ctypes.c_byte),
                ("bits", ctypes.c_byte), ("rest", ctypes.c_byte * 30)]


def context():
    """An OpenGL context on a window that is never shown; returns what finds the newer functions."""
    user, gdi, gl = ctypes.WinDLL("user32"), ctypes.WinDLL("gdi32"), ctypes.WinDLL("opengl32")
    user.CreateWindowExW.restype = user.GetDC.restype = ctypes.c_void_p
    user.CreateWindowExW.argtypes = [wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD] + [ctypes.c_int] * 4 + [ctypes.c_void_p] * 4
    user.GetDC.argtypes = [ctypes.c_void_p]
    gdi.ChoosePixelFormat.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    gdi.SetPixelFormat.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]
    gl.wglCreateContext.restype = gl.wglGetProcAddress.restype = ctypes.c_void_p
    gl.wglCreateContext.argtypes, gl.wglMakeCurrent.argtypes = [ctypes.c_void_p], [ctypes.c_void_p, ctypes.c_void_p]
    gl.wglGetProcAddress.argtypes = [ctypes.c_char_p]
    dc = user.GetDC(user.CreateWindowExW(0, "STATIC", "load", 0, 0, 0, 64, 64, None, None, None, None))
    form = PixelFormat(ctypes.sizeof(PixelFormat), 1, 0x24, 0, 32)      # draw to window, OpenGL
    if not gdi.SetPixelFormat(dc, gdi.ChoosePixelFormat(dc, ctypes.byref(form)), ctypes.byref(form)):
        sys.exit("gpu_load: no pixel format")
    if not gl.wglMakeCurrent(dc, gl.wglCreateContext(dc)):
        sys.exit("gpu_load: no OpenGL")

    def newer(name, *args, result=None):
        return ctypes.WINFUNCTYPE(result, *args)(gl.wglGetProcAddress(name))
    return gl, newer


def main(percent, seconds=3600.0, rate=60.0):
    gl, newer = context()
    I, U, P = ctypes.c_int, ctypes.c_uint, ctypes.c_void_p
    shader = newer(b"glCreateShader", U, result=U)(0x8B30)
    newer(b"glShaderSource", U, I, P, P)(shader, 1, ctypes.byref(ctypes.c_char_p(SHADER)), None)
    newer(b"glCompileShader", U)(shader)
    program = newer(b"glCreateProgram", result=U)()
    newer(b"glAttachShader", U, U)(program, shader)
    newer(b"glLinkProgram", U)(program)
    newer(b"glUseProgram", U)(program)
    work = newer(b"glGetUniformLocation", U, ctypes.c_char_p, result=I)(program, b"work")
    if work < 0:
        sys.exit("gpu_load: the shader did not build")
    texture, frame = U(), U()
    gl.glGenTextures(1, ctypes.byref(texture))
    gl.glBindTexture(0x0DE1, texture)
    gl.glTexImage2D(0x0DE1, 0, 0x8058, SIZE, SIZE, 0, 0x1908, 0x1401, None)
    newer(b"glGenFramebuffers", I, P)(1, ctypes.byref(frame))
    newer(b"glBindFramebuffer", U, U)(0x8D40, frame)
    newer(b"glFramebufferTexture2D", U, U, U, U, I)(0x8D40, 0x8CE0, 0x0DE1, texture, 0)
    gl.glViewport(0, 0, SIZE, SIZE)
    gl.glEnable(0x0C11)                                                 # scissor test
    set_work = newer(b"glUniform1i", I, I)

    def picture(n):
        set_work(work, int(n))
        began = time.perf_counter()
        for i in range(STRIPS):
            gl.glScissor(0, i * SIZE // STRIPS, SIZE, SIZE // STRIPS)
            gl.glRecti(-1, -1, 1, 1)
        gl.glFinish()
        return time.perf_counter() - began

    n, want = 64.0, percent / 100 / rate
    for _ in range(60):                                                 # also wakes the card's clock up
        took = picture(n)
        n = min(max(8.0, n * min(2.0, max(0.5, want / took))), 200000.0)
    print("ready, %d steps" % n, flush=True)
    end = due = time.perf_counter()
    end += seconds
    while due < end:
        picture(n)
        due = max(due + 1 / rate, time.perf_counter())
        time.sleep(max(0, due - time.perf_counter()))


if __name__ == "__main__":
    if not 2 <= len(sys.argv) <= 4:
        sys.exit(__doc__)
    main(*map(float, sys.argv[1:]))
