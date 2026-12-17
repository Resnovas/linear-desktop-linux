#!/bin/sh
# Compiles the Linux @linear/desktop-peer-signature module on this machine (its
# architecture), from src/native/peer-signature. Linear's local coding agents
# need it to connect to the local worker and check that the worker runs as the
# same user; Linear's Windows build doesn't include it. It uses Node-API only,
# so one build works with every Electron version.
#
#   scripts/build-peer-signature.sh
#
# Writes vendor/peer-signature-linux-<arch>/ (package.json, index.js,
# build/Release/peer_signature.node). Needs Node.js (for its node_api.h) and a
# C compiler; downloads nothing.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
src="$root/src/native/peer-signature"
arch=$(node -p process.arch)
out="$root/vendor/peer-signature-linux-$arch"
include=$(node -p "require('node:path').resolve(process.execPath, '../../include/node')")
[ -f "$include/node_api.h" ] || include=/usr/include/node
[ -f "$include/node_api.h" ] || { echo "node_api.h not found (install Node.js headers)" >&2; exit 1; }
cc=${CC:-cc}

rm -rf "$out.partial"
mkdir -p "$out.partial/build/Release"
# -fvisibility=hidden: only the Node-API module entry point is exported.
"$cc" -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden \
  -D_FORTIFY_SOURCE=2 -fstack-protector-strong -I"$include" \
  -shared -Wl,-z,relro,-z,now -Wl,-z,noexecstack \
  -o "$out.partial/build/Release/peer_signature.node" "$src/peer_signature.c"
strip --strip-unneeded "$out.partial/build/Release/peer_signature.node"
cp "$src/package.json" "$src/index.js" "$out.partial/"
rm -rf "$out"
mv "$out.partial" "$out"
echo "$out"
