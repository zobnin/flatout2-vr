#!/usr/bin/env bash
# Install a local APK and only the specified original game files. Never sync Savegame.
set -euo pipefail
cd "$(dirname "$0")/../.."
serial=${1:?Usage: quest/tools/install.sh DEVICE_SERIAL}
device=(adb -s "$serial")
package=io.github.flatout2.quest
dir="/sdcard/Android/data/$package/files/gamedata"
files=(FlatOut2.exe d3dx9_30.dll filesystem)
if grep -qi '^data\.bfs' work/gamedata/filesystem; then
    files+=(data.bfs zoom_platform.bfs)
else
    files+=(fo2a.bfs fo2b.bfs fo2c.bfs)
    if [[ -f work/gamedata/patch ]]; then files+=(patch patch1.bfs); fi
fi
for file in "${files[@]}"; do
    test -s "work/gamedata/$file" || { echo "Missing work/gamedata/$file" >&2; exit 1; }
done
"${device[@]}" install -r quest/app/build/outputs/apk/debug/app-debug.apk
# Let the app create its writable directories with the package UID. On Quest
# a directory created by adb before installation can stay owned by shell.
if ! "${device[@]}" shell test -d "$dir/Savegame"; then
    "${device[@]}" shell am start -W -n "$package/.InstallerActivity" --ez showInstaller true
    "${device[@]}" shell "for i in 1 2 3 4 5 6 7 8 9 10; do test -d $dir/Savegame && exit 0; sleep 1; done; exit 1"
    "${device[@]}" shell am force-stop "$package"
fi
if "${device[@]}" shell test -f "$dir/filesystem" &&
   ! "${device[@]}" exec-out cat "$dir/filesystem" | cmp -s work/gamedata/filesystem -; then
    echo "To change editions, use the headset installer. It removes obsolete archives safely." >&2
    exit 1
fi
cd work/gamedata
"${device[@]}" push --sync "${files[@]}" "$dir/"
"${device[@]}" shell "cd $dir && sha256sum ${files[*]}" | tr -d '\r' | sha256sum -c -
"${device[@]}" shell am start -W -n "$package/.GameActivity"
