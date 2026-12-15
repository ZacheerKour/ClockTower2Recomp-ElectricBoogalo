#!/usr/bin/env python3
"""Scripted driving of a running development build (TCP debug server).

  from ct2drive import Driver
  d = Driver()
  d.press("start"); d.wait(30); d.shot("title.png")

Command line:
  python tools/ct2drive.py press start [frames]
  python tools/ct2drive.py wait 60
  python tools/ct2drive.py shot out.png
  python tools/ct2drive.py seq "start,w60,down,w10,cross,w30,shot:opt.png"

Steps for host input (real SDL events): k:Return (keyboard scancode name),
b:a (gamepad button), m:X:Y:left (mouse at game-screen pixel X,Y; left, right,
wheelup, wheeldown or just move), pcs (print the PC Settings state).
Real X11 input under Xvfb (needs xdotool, DISPLAY and XAUTHORITY): x:Return,
xm:X:Y:left|right|up|down.
"""
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from psxctl import Client  # noqa: E402

# PS1 digital pad bits (the wire word is active-low: 0 = pressed).
BUTTONS = {
    "select": 0, "l3": 1, "r3": 2, "start": 3,
    "up": 4, "right": 5, "down": 6, "left": 7,
    "l2": 8, "r2": 9, "l1": 10, "r1": 11,
    "triangle": 12, "circle": 13, "cross": 14, "square": 15,
}


def pad_word(names):
    word = 0xFFFF
    for name in names:
        word &= ~(1 << BUTTONS[name])
    return word


class Driver:
    def __init__(self, port=None):
        self.c = Client(port)

    _window_id = None

    def xdo(self, *args):
        """Run xdotool against the game window (DISPLAY/XAUTHORITY of the
        Xvfb the game runs in)."""
        self.window()   # focused once; XTEST input then goes to it (SDL
                        # ignores the synthetic events of "key --window")
        subprocess.run(["xdotool"] + list(args), check=True)

    def window(self):
        if not self._window_id:
            out = subprocess.run(["xdotool", "search", "--name", "Clock Tower"],
                                 check=True, capture_output=True, text=True).stdout.split()
            self._window_id = out[0]
            subprocess.run(["xdotool", "windowfocus", "--sync", self._window_id], check=False)
        return self._window_id

    def frame(self):
        reply = self.c.call("frame")
        return reply.get("frame", reply.get("frames", 0))

    def wait(self, frames, timeout=120.0):
        start = self.frame()
        deadline = time.time() + timeout
        while self.frame() - start < frames:
            if time.time() > deadline:
                raise TimeoutError("game did not advance %d frames" % frames)
            time.sleep(0.01)

    def press(self, *names, frames=3):
        reply = self.c.call("press", buttons=pad_word(names), frames=frames)
        if not reply.get("ok"):
            raise RuntimeError(reply)
        self.wait(frames + 2)

    def hold(self, *names):
        self.c.call("set_input", buttons=pad_word(names))

    def release(self):
        self.c.call("clear_input")

    def key(self, name):
        return self.c.call("host_key", name=name)

    def mouse(self, x, y, wheel=0):
        return self.c.call("host_mouse", x=x, y=y, wheel=wheel)

    def shot(self, path, hires=False):
        path = os.path.abspath(path)
        reply = self.c.call("screenshot_hires" if hires else "screenshot", path=path)
        if not reply.get("ok"):
            raise RuntimeError(reply)
        return path

    def read(self, addr, length):
        reply = self.c.call("read_ram", addr=addr, len=length)
        return bytes.fromhex(reply.get("hex", reply.get("data", "")))

    def seq(self, script, shot_dir="."):
        """Comma-separated steps: button names (a+b for chords), wN waits N
        frames, shot:NAME saves a screenshot under shot_dir."""
        for step in filter(None, (s.strip() for s in script.split(","))):
            if step.startswith("w") and step[1:].isdigit():
                self.wait(int(step[1:]))
            elif step.startswith("k:"):        # host keyboard key (SDL scancode name)
                self.c.call("host_key", name=step[2:])
                self.wait(3)
            elif step.startswith("b:"):        # host gamepad button (SDL name)
                self.c.call("host_button", name=step[2:])
                self.wait(3)
            elif step.startswith("m:"):        # m:X:Y[:left|right|wheelup|wheeldown]
                self.c.call("mod_cmd", name="pcs_mouse", args=" ".join(step[2:].split(":")))
                self.wait(3)
            elif step.startswith("x:"):        # real X11 key via xdotool (Xvfb runs)
                # Held for 3 frames: the game polls key state once per frame,
                # so a tap shorter than a frame is never seen (by it or a player).
                self.xdo("keydown", step[2:])
                self.wait(3)
                self.xdo("keyup", step[2:])
                self.wait(3)
            elif step.startswith("xm:"):       # xm:X:Y[:left|right|up|down] real X11 mouse
                parts = step[3:].split(":")
                at = json.loads(self.c.call("mod_cmd", name="pcs_mouse",
                                            args="%s %s none" % (parts[0], parts[1]))["reply"])["at"]
                self.xdo("mousemove", "--window", self.window(), str(int(at[0])), str(int(at[1])))
                what = parts[2] if len(parts) > 2 else ""
                button = {"left": "1", "right": "3", "up": "4", "down": "5"}.get(what)
                if button in ("1", "3"):
                    self.wait(2)
                    self.xdo("mousedown", button)
                    self.wait(3)
                    self.xdo("mouseup", button)
                elif button:
                    self.wait(2)
                    self.xdo("click", button)
                self.wait(4)
            elif step == "pcs":
                print(self.c.call("mod_cmd", name="pcs").get("reply"))
            elif step.startswith("shot:"):
                print(self.shot(os.path.join(shot_dir, step[5:])))
            else:
                self.press(*step.split("+"))


def main(argv):
    d = Driver()
    cmd = argv[1] if len(argv) > 1 else "frame"
    if cmd == "press":
        d.press(*argv[2].split("+"), frames=int(argv[3]) if len(argv) > 3 else 3)
    elif cmd == "wait":
        d.wait(int(argv[2]))
    elif cmd == "shot":
        print(d.shot(argv[2], hires=len(argv) > 3))
    elif cmd == "seq":
        d.seq(argv[2], argv[3] if len(argv) > 3 else ".")
    print("frame", d.frame())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
