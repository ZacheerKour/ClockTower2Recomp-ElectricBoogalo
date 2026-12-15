#!/usr/bin/env python3
"""Stage the title's own launcher and its font licences into a release payload.

Called from packaging/release.toml as a post_stage hook, after the shared
packager has staged the game runtime, assets, BIOS and mods.
"""
from __future__ import annotations

import shutil
import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    if len(argv) != 4:
        print("usage: stage_launcher.py <build-dir> <stage-dir> <platform>", file=sys.stderr)
        return 2
    build, stage, platform = Path(argv[1]), Path(argv[2]), argv[3]
    name = "ClockTower2.exe" if platform == "windows" else "ClockTower2"
    launcher = build / name
    if not launcher.is_file():
        print(f"stage_launcher: launcher not found: {launcher}", file=sys.stderr)
        return 1
    stage.mkdir(parents=True, exist_ok=True)
    shutil.copy2(launcher, stage / name)
    if platform == "linux":
        (stage / name).chmod(0o755)
    licenses = stage / "licenses"
    licenses.mkdir(parents=True, exist_ok=True)
    for filename in ("OFL-Cinzel.txt", "OFL-EBGaramond.txt"):
        source = build / "licenses" / filename
        if not source.is_file():
            print(f"stage_launcher: launcher licence not found: {source}", file=sys.stderr)
            return 1
        shutil.copy2(source, licenses / filename)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
