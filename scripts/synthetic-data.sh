#!/usr/bin/env bash
# Fills the website's data folder with a made-up catalogue, for working offline
# and for tests. Usage: synthetic-data.sh <output folder> [number of objects]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:?usage: synthetic-data.sh <output folder> [objects]}"
screener="${PERIGEE:-$root/build/perigee}"
mkdir -p "$out"
"$screener" synth --objects "${2:-10000}" >"$out/catalog.csv"
"$screener" screen "$out/catalog.csv" --hours 6 --json "$out/conjunctions.json" --top 3
printf '{"fetchedAt":"%s","source":"synthetic"}\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)" >"$out/info.json"
