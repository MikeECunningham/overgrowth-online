#!/usr/bin/env bash
# Run from a source checkout, with the game's installed content left in place.
set -eu
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
build=$(realpath -m -- "${OG_BUILD_DIR:-$root/Build}")
game=${OVERGROWTH_DATA:-}
if [[ -z "$game" ]]; then
    for steam in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
        if [[ -d "$steam/steamapps/common/Overgrowth/Data/Levels" ]]; then
            game="$steam/steamapps/common/Overgrowth"
            break
        fi
    done
fi
if [[ -z "$game" || ! -d "$game/Data/Levels" ]]; then
    echo 'Set OVERGROWTH_DATA to the installed Overgrowth folder containing Data/.' >&2
    exit 1
fi
exe="$build/OvergrowthOnline.bin.x86_64"
if [[ ! -x "$exe" ]]; then
    echo "Missing $exe. See COMPILING.md for Linux build instructions." >&2
    exit 1
fi
for dir in "$build/Dependencies/sysroot/usr/lib/$(uname -m)-linux-gnu" "$build/lib64"; do
    if [[ -d "$dir" ]]; then
        export LD_LIBRARY_PATH="$dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    fi
done
exec "$exe" --working-dir "$root/" --game-data "$(realpath -- "$game")" "$@"
