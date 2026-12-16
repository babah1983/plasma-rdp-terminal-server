#!/bin/bash
# Linux only. Build the PAM authentication frontend without installing it.
set -euo pipefail
repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
out=${1:-"$repo/build/broker"}
mkdir -p "$out"
read -r -a flags <<< "$(pkg-config --cflags --libs freerdp-server3 freerdp3 winpr3)"
"${CC:-cc}" -O2 -Wall -Wextra -Wno-deprecated-declarations \
    -fstack-protector-strong -Wl,-z,relro,-z,now \
    "$repo/runtime/broker/auth-front.c" -o "$out/plasma-rdp-auth-front" \
    "${flags[@]}" -lpam
printf 'Built %s\n' "$out/plasma-rdp-auth-front"
