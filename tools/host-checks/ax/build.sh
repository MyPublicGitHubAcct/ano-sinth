#!/usr/bin/env bash
# Builds the accessibility tools (macOS only) into build/host-checks/ax/.
# See docs/plugin/host-checks.md, "Running REAPER by script".
#
#   tools/host-checks/ax/build.sh
#
#   axtree  <pid> <window|*> <depth>            the tree: role | title | description | value | frame
#   axpress <pid> <window|*> <title> [action|set=text|get]
#                                               act on the first element with that title or description
#   axact   <pid> <x> <y> <action|set=text> <count> <interval>
#                                               act on the element at a screen point, count times
#   axpoint <pid> <x> <y> <seconds> <interval> [ready-file]
#                                               read the element at a point repeatedly
#   keypid  <pid> <keycode>                     one key press, to that process only
#
# The terminal (or editor) that runs them needs System Settings > Privacy &
# Security > Accessibility. They read the API directly: System Events'
# values can be stale.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
out="${1:-$repo/build/host-checks/ax}"
[[ "$(uname)" == Darwin ]] || { echo "build.sh: macOS only" >&2; exit 2; }
mkdir -p "$out"
for f in axtree axpress axact axpoint keypid; do
  swiftc -O -o "$out/$f" "$here/$f.swift"
done
echo "built into $out"
