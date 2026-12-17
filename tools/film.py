#!/usr/bin/env python3
"""Films what the player sees and looks for half-way pictures that are wrong.
Longer runs than "devtest.py check", for after a change to src/smooth. Needs numpy and Pillow.

  python tools/film.py explore <seconds> <seed> [option] [state.pst] [clips]
      Click about in the rooms, open and close the Pause Menu, and film every step.
      ODD = a picture unlike both its neighbours, which is how a wrong half-way picture looks.
      With a number of clips the state is loaded again after that many, still ones included: a chase is over in seconds.
  python tools/film.py options [option...]
      For each render option, how far the half-way picture of a still room is from the game's own.

Options: see OPTIONS below. A state is a save state from this or an earlier run. Pictures, logs and
save states go to build/devtest/film/. PSX_DEBUG_PORT=4371 runs beside another test.
"""
import random
import shutil
import struct
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import devtest as t  # noqa: E402

OPTIONS = {
    "default": "", "wobble": "geometry_correction = true",
    "perspective": "geometry_correction = true\nperspective_texturing = true",
    "bilinear": 'texture_filtering = "bilinear"', "stable": 'texture_filtering = "stable"',
    "xbr": 'texture_filtering = "xbr"', "dither_off": 'dithering = "off"', "dither_fine": 'dithering = "fine"',
    "fxaa": 'antialiasing_mode = "fxaa"', "fxaa_hq": 'antialiasing_mode = "fxaa_hq"',
    "mipmap": 'texture_lod = "mipmap"', "aniso": 'texture_lod = "mipmap"\nanisotropic_filtering = 8',
    "blend_off": "accurate_blending = false", "bloom": "bloom = 1.0", "ss2": "supersample = 2",
    "auto": "dynamic_resolution = true", "wide": 'aspect_ratio = "16:9"',
}
OUT = t.WORK / "film"


def start(option):
    """A game with one render option, set before it starts: some apply only then."""
    t.stage()
    (t.GAME / "settings.toml").write_text("settings_format = 2\n[video]\n" + OPTIONS[option] + "\n", encoding="utf-8")
    return t.start(keep=True)


def finish(proc, d):
    t.stop(d)
    try:
        proc.wait(15)
    except Exception:
        proc.kill()


def film(d, n=32):
    """(pictures as arrays, times in seconds)."""
    seen = t.shown(d, n, 2)
    return ([np.frombuffer(bytes.fromhex(s[3]), np.uint8).reshape(s[1], s[0], 4)[:, :, :3].astype(np.int16)
             for s in seen], [s[2] / 1e9 for s in seen])


def mouse_to(d, x, y):
    for _ in range(25):
        px, py = struct.unpack("<hh", d.read("0x%08x" % t.GAME_POINTER, 4))
        dx, dy = x - 256 - px, y - 120 - py
        if abs(dx) < 5 and abs(dy) < 5:
            return
        d.c.call("mod_cmd", name="pcs_rel", args="%d %d 0" % (max(-60, min(60, dx // 2 or dx)), max(-60, min(60, dy))))
        d.wait(2)


def sheet(path, thumbs):
    page = Image.new("RGB", (2048, 1152))
    for i, im in enumerate(thumbs):
        page.paste(im, (i % 8 * 256, i // 8 * 144))
    page.save(path)


def explore(seconds, seed, option="default", state=None, again=0):
    out, pick = OUT / ("explore-%s-%d" % (option, seed)), random.Random(seed)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    proc, d = start(option)
    thumbs, clips, bad, slow, tries = [], 0, 0, 0, 0
    try:
        if not state or not t.load(d, Path(state)):
            if state:
                print("the state was refused, starting in the entrance hall")
            t.gameplay(d)
        log, end = open(out / "log.txt", "w", encoding="utf-8"), time.time() + seconds
        while time.time() < end:
            if again and tries and tries % again == 0:
                t.load(d, Path(state))
            tries += 1
            if pick.random() < .15:                     # the Pause Menu; a click there closes or opens something
                d.press("start", frames=4)
                d.wait(pick.randrange(5, 60))
            else:
                mouse_to(d, pick.choice([80, 120, 144, 170, 250, 300, 400, 470, pick.randrange(30, 480)]),
                         pick.choice([100, 120, 130, pick.randrange(40, 200)]))
                t.click(d, 2)
            d.wait(pick.choice([0, 0, 30, 60] if again else [0, 0, 60, 180, 300]))
            before, made, at = t.smooth(d), t.u32(d, t.PICTURES), d.frame()
            ims, times = film(d)
            s, made, ticks = t.smooth(d), t.u32(d, t.PICTURES) - made, max(1, d.frame() - at)
            if len({im.shape for im in ims}) != 1 or len(ims) < 3:
                continue                                # nothing moved, or the screen mode changed on the way
            step = [float(np.abs(a - b).mean()) for a, b in zip(ims, ims[1:])]
            skip = [float(np.abs(a - b).mean()) for a, b in zip(ims, ims[2:])]
            # a fast pan over stripes reaches .83 of the step over two; two pictures in the wrong order .94 and more
            odd = [i + 1 for i, over in enumerate(skip) if min(step[i], step[i + 1]) > max(.8, .9 * over)]
            rate = sum(x > 0 for x in step) / max(1e-9, times[-1] - times[0])
            game = made * 60 / ticks
            bad += bool(odd)
            slow += t.in_game(d) and abs(game - 30) > 2
            print("%3d %2.0f new/s, game %2.0f per 60 vblanks, largest step %.1f%s; cuts %d jumps %d skipped %d late %d units %d %s" % (
                clips, rate, game, max(step), ", ODD %s" % odd if odd else "", s["cuts"], s["jumps"],
                s["skipped"] - before["skipped"], s["not_ready"] - before["not_ready"], s["last"]["units"], s["why"]),
                file=log, flush=True)
            thumb = Image.fromarray(ims[0].astype("uint8")).resize((256, 144))
            ImageDraw.Draw(thumb).text((3, 2), "%d %.0f%s" % (clips, rate, " ODD" if odd else ""), fill=(255, 255, 0))
            thumbs.append(thumb)
            for i in odd[:2]:
                strip = Image.new("RGB", (512 * 3, 288))
                for k in range(3):
                    strip.paste(Image.fromarray(ims[i - 1 + k].astype("uint8")).resize((512, 288)), (k * 512, 0))
                strip.save(out / ("odd%d_%d.png" % (clips, i)))
            clips += 1
            if clips % 64 == 0:
                sheet(out / ("sheet%d.png" % (clips // 64)), thumbs)
                thumbs = []
            if clips % 20 == 0 and t.savestate(d, "save"):
                shutil.copy2(t.SLOT, out / ("s%d.pst" % clips))
    finally:
        if thumbs:
            sheet(out / "sheet-last.png", thumbs)
        finish(proc, d)
    print("%s seed %d: %d clips, %d with an odd picture, %d where the game was not at 30; %s" % (
        option, seed, clips, bad, slow, out))
    return 1 if bad or slow or not clips else 0


def options(names):
    OUT.mkdir(parents=True, exist_ok=True)
    for name in names or OPTIONS:
        proc, d = start(name)
        try:
            t.gameplay(d)
            d.wait(60)
            ims, _ = film(d, 12)
            if len({im.shape for im in ims}) != 1:
                print(name, "the picture size changed, or nothing moved")
                continue
            off = [np.abs(a - b).max(2) for a, b in zip(ims, ims[1:])]
            s, worst = t.smooth(d), max(off, key=lambda x: (x > 8).sum())
            print("%-12s %dx%d: %d pixels change, %d by more than 8, %d by more than 40; shown %d refused %d" % (
                name, *ims[0].shape[1::-1], max((x > 0).sum() for x in off), (worst > 8).sum(), (worst > 40).sum(),
                s["shown"], s["refused"]), flush=True)
            Image.fromarray(np.minimum(worst * 5, 255).astype("uint8")).save(OUT / ("option-%s.png" % name))
        finally:
            finish(proc, d)
    return 0


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[:1] == ["explore"] and len(args) in (3, 4, 5, 6) and (len(args) < 4 or args[3] in OPTIONS):
        sys.exit(explore(int(args[1]), int(args[2]), *args[3:5], again=int((args[5:] or [0])[0])))
    if args[:1] == ["options"] and set(args[1:]) <= set(OPTIONS):
        sys.exit(options(args[1:]))
    sys.exit(__doc__)
