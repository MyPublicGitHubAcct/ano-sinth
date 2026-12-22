#!/usr/bin/env bash
# Sends one command to the command server (run.sh serve) and prints its output.
#
#   tools/host-checks/reaper/cmd.sh <file.lua | -> [timeout_s]
#
# The command is Lua, run in REAPER with `L` (lib.lua), `G` (a table kept
# between commands) and `reaper`. It writes results with L.put(key, value).
# If it returns a number, the server waits that many seconds (REAPER keeps
# running: playback, the editor's timer) and then runs G.after, if set.
# `G.quit = true` saves the project into the work folder and quits REAPER.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
dir="${HOST_CHECKS_DIR:-$repo/build/host-checks/reaper}/work/cmd"
[[ -d "$dir" ]] || { echo "cmd.sh: no server (no $dir); start run.sh serve" >&2; exit 2; }
n=1
while [[ -f "$dir/$n.lua" ]]; do n=$((n + 1)); done
if [[ "${1:--}" == "-" ]]; then cat > "$dir/$n.lua.tmp"; else cp "$1" "$dir/$n.lua.tmp"; fi
mv "$dir/$n.lua.tmp" "$dir/$n.lua"
for ((i = 0; i < ${2:-120} * 10; i++)); do
  [[ -f "$dir/$n.out" ]] && break
  sleep 0.1
done
if [[ -f "$dir/$n.out" ]]; then cat "$dir/$n.out"; else echo "cmd.sh: no answer to command $n" >&2; exit 3; fi
