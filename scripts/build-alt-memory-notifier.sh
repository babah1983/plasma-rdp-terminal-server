#!/bin/bash
# Linux/ALT: build only the notifier module; does not install or reload anything.
set -euo pipefail
repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
out=${1:-"$repo/build/alt-memory-notifier"}
(cd "$repo/upstream/alt-freememorynotifier" && sha256sum -c "$repo/runtime/alt-freememorynotifier/upstream.sha256" >/dev/null)
[[ ! -e $out/source ]] || { echo 'Choose a fresh build output directory.' >&2; exit 2; }
export TMPDIR=${TMPDIR:-"$HOME/.cache/plasma-rdp-build-tmp"}
# Some sudo/runuser environments inherit root-only TMPDIR.
if [[ ! -d $TMPDIR || ! -w $TMPDIR ]]; then TMPDIR="$HOME/.cache/plasma-rdp-build-tmp"; fi
mkdir -p "$TMPDIR" "$out"
cp -a "$repo/upstream/alt-freememorynotifier" "$out/source"
patch --batch -d "$out/source" -p1 -i "$repo/patches/alt-freememorynotifier-container.patch"
cp "$repo/runtime/alt-freememorynotifier/"{CMakeLists.txt,memorysnapshot.h} "$out/source/"
cmake -S "$out/source" -B "$out/build" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build "$out/build" --parallel "${BUILD_JOBS:-2}"
