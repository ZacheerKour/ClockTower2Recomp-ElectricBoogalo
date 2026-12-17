#!/usr/bin/env python3
"""Compare ways to show the game's textures in the entrance hall, in a big window. Needs Pillow and numpy.

  python tools/textures.py dump                 collect the hall's textures from the player's disc, and make a pack
                                                enlarged 4 times with a plain filter from them
  python tools/textures.py enlarge <realesrgan-ncnn-vulkan.exe> <model>
                                                a pack of that name from the textures of the last dump, enlarged 4 times by
                                                the AI program (github.com/xinntao/Real-ESRGAN, not part of this project)
  python tools/textures.py <name>[=<filter>] [<name>=<folder of a pack>] ...
                                                a picture and the frame rate of each, for example
                                                nearest xbr=xbr plain=build/devtest/textures/plain

Everything goes to build/devtest/textures/: it is art from the disc, so never commit or share it.
Each run starts with New Game (2.5 minutes): a save state does not know which textures were loaded, so after one
a pack matches nothing.
"""
import shutil
import subprocess
import sys
import time
from pathlib import Path

import devtest as t

OUT = t.WORK / "textures"
PACK = """format_version = 2

[[feature]]
package_id = "psx.enhancement.hd-textures"
id = "hd-textures"
enabled = true

[feature.values]
replacements = "%s"
dump = "%s"

[feature.resources]
pack = "%s"
"""


def new_pack(name):
    shutil.rmtree(OUT / name, ignore_errors=True)
    for part in "dumps", "replacements":
        (OUT / name / part).mkdir(parents=True)
    return OUT / name


def differ(d, name):
    """Is the picture on the screen now unlike the one kept? The pointer and the room stand still."""
    from PIL import Image, ImageChops, ImageStat
    now = OUT / "now.png"
    t.window_picture(d, now)
    d.wait(3)
    with Image.open(now) as a, Image.open(OUT / (name + ".png")) as b:
        return sum(ImageStat.Stat(ImageChops.difference(a.convert("RGB"), b.convert("RGB"))).mean) / 3 > 0.1


def run(name, texture_filter=None, pack=None, dump=False):
    t.stage()
    if pack:
        (t.GAME / "mods/state.toml").write_text(PACK % (str(not dump).lower(), str(dump).lower(), Path(pack).resolve().as_posix()), encoding="utf-8")
    (t.GAME / "settings.toml").write_text('settings_format = 2\n[video]\nwindow_width = 1920\ninternal_resolution = "8x"\n' +
                                          ('texture_filtering = "%s"\n' % texture_filter if texture_filter else ""), encoding="utf-8")
    proc, d = t.start(keep=True)
    try:
        t.new_game(d)
        d.wait(60)
        t.smooth(d, "mode 0")
        d.wait(30)
        t.window_picture(d, OUT / (name + ".png"))
        t.smooth(d, "mode 1")
        d.wait(30)
        other = sum(differ(d, name) for _ in range(12))
        new, _, frames, seconds = t.walking_rate(d)
        print("%s: %.1f pictures and %.1f vblanks per second" % (name, new, frames / seconds), end="")
        if pack and not dump:
            before = d.c.call("hd_textures")
            d.wait(300)
            after = d.c.call("hd_textures")
            drawn, used = (after[k] - before[k] for k in ("draw_queries", "applied_draws"))
            print(", the pack is in %.0f%% of what is drawn" % (100 * used / max(1, drawn)), end="")
        print(", %d of 12 pictures look different with Smooth Motion" % other, flush=True)
    finally:
        t.stop(d)
        proc.wait(40)


def enlarge(program, model, edge=8):
    """The program sees no transparency and a border that repeats the edge, or it draws frames and dark rims of its own."""
    import numpy as np
    from PIL import Image
    pack = new_pack(model)
    small, big = pack / "small", pack / "big"
    small.mkdir()
    big.mkdir()
    files = list((OUT / "found/dumps").rglob("*.png"))
    for f in files:
        data = np.array(Image.open(f).convert("RGBA"))
        colour, known = data[:, :, :3].astype(float), data[:, :, 3] > 0
        while known.any() and not known.all():          # the nearest colours grow into the transparent part
            total, count = np.zeros_like(colour), np.zeros(known.shape)
            for axis in 0, 1:
                for way in -1, 1:
                    near = np.roll(known, way, axis)
                    total += np.roll(colour, way, axis) * near[:, :, None]
                    count += near
            new = ~known & (count > 0)
            colour[new] = total[new] / count[new][:, None]
            known |= new
        padded = np.pad(colour.round().astype(np.uint8), ((edge, edge), (edge, edge), (0, 0)), "edge")
        Image.fromarray(padded).save(small / f.name)
    begun = time.time()
    subprocess.run([program, "-i", small, "-o", big, "-n", model, "-s", "4", "-f", "png"], check=True, capture_output=True)
    print("%d textures in %.1f seconds" % (len(files), time.time() - begun))
    for f in files:
        old, new = Image.open(f).convert("RGBA"), Image.open(big / f.name).convert("RGB")
        w, h = old.size
        new = new.crop((4 * edge, 4 * edge, 4 * (edge + w), 4 * (edge + h)))
        alpha = old.getchannel("A")                     # 0, 143 (half transparent in the game) or 255: no values between
        shape = np.array(alpha.point(lambda v: 255 * (v > 0)).resize(new.size, Image.BICUBIC)) >= 128
        near = np.array(alpha.resize(new.size, Image.NEAREST))
        new.putalpha(Image.fromarray(np.where(shape, np.where(near > 0, near, near.max()), 0).astype(np.uint8)))
        new.save(pack / "replacements" / f.name)


def main(args):
    from PIL import Image
    OUT.mkdir(parents=True, exist_ok=True)
    if args[0] == "enlarge":
        return enlarge(Path(args[1]).resolve(), args[2])
    for arg in args:
        name, _, value = arg.partition("=")
        if arg == "dump":
            found = new_pack("found")
            run(name, pack=found, dump=True)
            plain, files = new_pack("plain"), list((found / "dumps").rglob("*.png"))
            for f in files:
                picture = Image.open(f).convert("RGBA")
                picture.resize((picture.width * 4, picture.height * 4), Image.LANCZOS).save(plain / "replacements" / f.name)
            print(len(files), "textures in", found / "dumps")
        elif Path(value or "-").is_dir():
            run(name, pack=value)
        else:
            run(name, texture_filter=value or None)


if __name__ == "__main__":
    main(sys.argv[1:]) if len(sys.argv) > 1 else sys.exit(__doc__)
