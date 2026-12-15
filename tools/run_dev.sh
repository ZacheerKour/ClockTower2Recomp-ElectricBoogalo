#!/usr/bin/env bash
# Launch a development build for scripted testing.
#
#   tools/run_dev.sh <disc.cue> <work-dir> [extra runtime args...]
#
# <work-dir> receives memory cards, settings and logs. Point it at a scratch
# folder (or a COPY of your saves): never at your real save folder.
# Set HEADLESS=0 to get a window instead of --headless.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
disc="$(realpath "$1")"
work="$(mkdir -p "$2" && realpath "$2")"
shift 2
exe="${PSX_EXE:-$root/build/quick/ClockTower2_Recompiled}"
[ -x "$exe" ] || exe="$root/build/quick/Clock_Tower_II_-_The_Struggle_Within"
mode=(--headless)
[ "${HEADLESS:-1}" = 0 ] && mode=()
cd "$work"
export PSX_DEBUG_SERVER=1
export PSX_NO_LAUNCHER="${PSX_NO_LAUNCHER:-1}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-$work}"
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-dummy}"
exec "$exe" "${mode[@]}" --game "$root/game.toml" --disc "$disc" \
    --memcard-dir "$work/saves" "$@"
