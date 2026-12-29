#!/usr/bin/env bash
# Downloads the current catalogue from CelesTrak and searches it for close
# approaches. Usage: update-data.sh <output folder> [hours to search]
#
# CelesTrak is a free service run by one person. Its rules are to fetch each
# file at most once per two-hour update, and to stop at the first error, so this
# makes six requests a run and never retries. If SITE_URL is set, the data already
# on the live site is reused when it is under two hours old or a download fails.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:?usage: update-data.sh <output folder> [hours]}"
hours="${2:-48}"
screener="${PERIGEE:-$root/build/perigee}"
mkdir -p "$out"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

fetch_celestrak() {
  # Every working satellite, the brightest objects (which include old rocket
  # bodies), and the debris from the four worst break-ups.
  local group first=1
  for group in active visual fengyun-1c-debris cosmos-2251-debris iridium-33-debris cosmos-1408-debris; do
    ((first)) || sleep 2
    curl --fail --silent --show-error --compressed --max-time 120 \
      "https://celestrak.org/NORAD/elements/gp.php?GROUP=$group&FORMAT=csv" -o "$work/$group.csv" || return 1
    head -1 "$work/$group.csv" | grep -q '^OBJECT_NAME,' || {
      echo "unexpected reply for $group: $(head -c 200 "$work/$group.csv")" >&2
      return 1
    }
    # Some objects are in more than one group, so keep the first of each. The
    # catalogue number is counted from the end, as names may contain commas.
    if ((first)); then head -1 "$work/$group.csv" >"$work/catalog.csv"; fi
    tail -n +2 "$work/$group.csv" >>"$work/rows.csv"
    first=0
  done
  tr -d '\r' <"$work/rows.csv" | awk -F, 'NF > 5 && !seen[$(NF - 5)]++' >>"$work/catalog.csv"
  printf '{"fetchedAt":"%s","source":"celestrak"}\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)" >"$work/info.json"
}

live_site_is_fresh() {
  [[ -n "${SITE_URL:-}" ]] || return 1
  local fetched
  fetched="$(curl --fail --silent "$SITE_URL/data/info.json" | sed -n 's/.*"fetchedAt":"\([^"]*\)".*/\1/p')"
  [[ -n "$fetched" ]] && (($(date +%s) - $(date -d "$fetched" +%s) < 7200))
}

reuse_live_site() {
  [[ -n "${SITE_URL:-}" ]] || return 1
  echo "Using the data already on $SITE_URL" >&2
  curl --fail --silent --show-error --compressed "$SITE_URL/data/catalog.csv" -o "$work/catalog.csv" &&
    curl --fail --silent --show-error "$SITE_URL/data/info.json" -o "$work/info.json"
}

if live_site_is_fresh; then
  reuse_live_site
else
  fetch_celestrak || reuse_live_site
fi
cp "$work/catalog.csv" "$work/info.json" "$out/"
"$screener" screen "$out/catalog.csv" --hours "$hours" --json "$out/conjunctions.json"
