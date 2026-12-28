#!/usr/bin/env bash
# Install a local APK and only the specified original game files. Never sync Savegame.
set -euo pipefail
variant=debug
package=io.github.flatout2.quest
if [[ ${1:-} == --race-test ]]; then
    shift
    variant=raceTest
    package+=.racetest
fi
serial=${1:?Usage: quest/tools/install.sh [--race-test] DEVICE_SERIAL [GAME_DATA]}
data=${2:+$(realpath "$2")}
cd "$(dirname "$0")/../.."
data=${data:-work/gamedata}
device=(adb -s "$serial")
dir="/sdcard/Android/data/$package/files/gamedata"
files=(FlatOut2.exe d3dx9_30.dll filesystem)
if grep -qi '^data\.bfs' "$data/filesystem"; then
    files+=(data.bfs zoom_platform.bfs)
else
    files+=(fo2a.bfs fo2b.bfs fo2c.bfs)
    if [[ -f $data/patch ]]; then files+=(patch patch1.bfs); fi
fi
for file in "${files[@]}"; do
    test -s "$data/$file" || { echo "Missing $data/$file" >&2; exit 1; }
done
"${device[@]}" install -r "quest/app/build/outputs/apk/$variant/app-$variant.apk"
# Let the app create its writable directories with the package UID. On Quest
# a directory created by adb before installation can stay owned by shell.
if ! "${device[@]}" shell test -d "$dir/Savegame"; then
    "${device[@]}" shell am start -W -n "$package/io.github.flatout2.quest.InstallerActivity" --ez showInstaller true
    "${device[@]}" shell "for i in 1 2 3 4 5 6 7 8 9 10; do test -d $dir/Savegame && exit 0; sleep 1; done; exit 1"
    "${device[@]}" shell am force-stop "$package"
fi
if "${device[@]}" shell test -f "$dir/filesystem" &&
   ! "${device[@]}" exec-out cat "$dir/filesystem" | cmp -s "$data/filesystem" -; then
    echo "To change editions, use the headset installer. It removes obsolete archives safely." >&2
    exit 1
fi
cd "$data"
"${device[@]}" push --sync "${files[@]}" "$dir/"
"${device[@]}" shell "cd $dir && sha256sum ${files[*]}" | tr -d '\r' | sha256sum -c -
if [[ $variant == debug ]]; then
    "${device[@]}" shell am start -W -n "$package/.GameActivity"
fi
