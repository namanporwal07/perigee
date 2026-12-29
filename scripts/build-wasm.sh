#!/usr/bin/env bash
# Compiles the C++ engine to WebAssembly and puts it where the website expects
# it. Needs the Emscripten SDK on the PATH (https://emscripten.org).
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"

emcmake cmake -S "$root/core" -B "$root/build-wasm" -DCMAKE_BUILD_TYPE=Release
cmake --build "$root/build-wasm" --parallel

mkdir -p "$root/web/src/wasm"
cp "$root/build-wasm/perigee.mjs" "$root/build-wasm/perigee.wasm" "$root/web/src/wasm/"
cp "$root/build-wasm/perigee.d.ts" "$root/web/src/wasm/perigee.d.mts"
