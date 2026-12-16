#!/bin/bash
# Build and stage the pinned Guacamole daemon/RDP plugin. No live installation.
set -euo pipefail
repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
sources=${1:-"$repo/build/sources"}
stage=${2:-"$repo/build/guacamole-stage"}
source_dir="$sources/guacamole-server-1.6.0"
test -f "$sources/applied-series.json"
test ! -e "$stage" || { echo 'Choose a fresh staging directory.' >&2; exit 2; }
stage=$(realpath -m -- "$stage")
cd "$source_dir"
autoreconf -fi
# New FreeRDP headers deprecate declarations inside the headers themselves.
# configure uses -Werror for API probes: keep only deprecations non-fatal so
# existing APIs are detected accurately, while type/ABI mismatches still fail.
export CFLAGS="${CFLAGS:--O2 -g} -Wno-error=deprecated-declarations"
./configure --prefix=/opt/plasma-rdp-guacamole \
    --with-rdp --with-ssl --without-vnc --without-ssh --without-telnet \
    --without-terminal --without-pango --without-pulse --without-vorbis \
    --without-webp --without-websockets --disable-kubernetes \
    --without-libavcodec --without-libavformat --without-libavutil \
    --without-libswscale --disable-guacenc --disable-guaclog
make -j"${JOBS:-2}"
mkdir -p "$stage"
make DESTDIR="$stage" install
printf 'Staged Guacamole in %s\n' "$stage"
