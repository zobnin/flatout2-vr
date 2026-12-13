#!/usr/bin/env bash
# Fetch only build dependencies. The caller supplies work/gamedata separately.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"
mkdir -p work
checkout() {
    local dir=$1 url=$2 commit=$3
    if [ ! -d "$dir" ]; then
        git init -q "$dir"
        git -C "$dir" fetch --depth 1 "$url" "$commit"
        git -C "$dir" checkout -q --detach FETCH_HEAD
    fi
    if [ "$(git -C "$dir" rev-parse HEAD)" != "$commit" ]; then
        echo "Unexpected dependency in $dir, expected $commit" >&2
        exit 1
    fi
}
checkout work/nfsu2 https://github.com/manuelpllull/nfsu2-recompiled-r36s.git 50a2fe4b8037719c8ce577fbb4a471d5f2084d6b
checkout work/lifter https://github.com/sp00nznet/pcrecomp.git 35548b8d0fd8aa853da67edcf7cd6134f6b9cdc7
# The generic lifter lacks the port's hooks, local registers and SSE emitter.
if ! git -C work/lifter apply --reverse --check "$root/quest/tools/flatout-x87.patch" 2>/dev/null; then
    git -C work/lifter apply --whitespace=nowarn "$root"/work/nfsu2/patches/pcrecomp/*.patch
    git -C work/lifter apply "$root/quest/tools/flatout-x87.patch"
fi
if [ ! -f work/openxr.aar ]; then
    curl -fL https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.43/openxr_loader_for_android-1.1.43.aar -o work/openxr.aar
fi
echo '7e1b36141f9a4f1fa4a7e061936344fd9fcd36bce6c47eae2ad09812736167b6  work/openxr.aar' | sha256sum -c -
unzip -qo work/openxr.aar 'prefab/*' -d work/openxr
if [ ! -e work/venv/bin/python ]; then python3 -m venv work/venv; fi
work/venv/bin/python -m pip install --disable-pip-version-check capstone==5.0.9 pefile==2024.8.26
