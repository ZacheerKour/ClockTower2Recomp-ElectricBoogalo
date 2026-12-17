#!/usr/bin/env python3
"""Compare ways to show the game's textures in the entrance hall, in a big window. Needs Pillow.

  python tools/textures.py dump                 collect the hall's textures from the player's disc, and make a pack
                                                enlarged 4 times with a plain filter from them
  python tools/textures.py <name>[=<filter>] [<name>=<folder of a pack>] ...
                                                a picture and the frame rate of each, for example
                                                nearest xbr=xbr plain=build/devtest/textures/plain

Everything goes to build/devtest/textures/: it is art from the disc, so never commit or share it.
Each run starts with New Game (2.5 minutes): a save state does not know which textures were loaded, so after one
a pack matches nothing.
"""
import shutil
import sys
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
        t.window_picture(d, OUT / (name + ".png"))
        new, _, frames, seconds = t.walking_rate(d)
        print("%s: %.1f pictures and %.1f vblanks per second" % (name, new, frames / seconds), end="")
        if pack and not dump:
            before = d.c.call("hd_textures")
            d.wait(300)
            after = d.c.call("hd_textures")
            drawn, used = (after[k] - before[k] for k in ("draw_queries", "applied_draws"))
            print(", the pack is in %.0f%% of what is drawn" % (100 * used / max(1, drawn)), end="")
        print(flush=True)
    finally:
        t.stop(d)
        proc.wait(40)


def main(args):
    from PIL import Image
    OUT.mkdir(parents=True, exist_ok=True)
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
