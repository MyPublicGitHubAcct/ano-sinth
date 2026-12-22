#!/usr/bin/env bash
# Runs a ReaScript (Lua) in REAPER with a resource folder of its own, never the
# user's, and waits for REAPER to quit. See docs/plugin/host-checks.md,
# "Running REAPER by script".
#
#   tools/host-checks/reaper/run.sh <script.lua> [project.rpp] [timeout_s]
#   tools/host-checks/reaper/run.sh serve [timeout_s]      # the command server
#
# Environment:
#   HOST_CHECKS_DIR  where REAPER's resource folder and the work go
#                    (default build/host-checks/reaper; keep it under build/:
#                    REAPER's plug-in cache and project files hold the
#                    plug-in's identity codes)
#   HOST_CHECKS_VST3 the folder REAPER scans for VST3s (default the
#                    relwithdebinfo build's VST3 folder). An AU is found only
#                    where macOS finds it: install it to test it.
#   BRUTALIS_KIND    VST3 or AU, read by lib.lua's M.kind (default VST3)
#   REAPER_APP       REAPER's executable (default /Applications/REAPER.app/...)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
dir="${HOST_CHECKS_DIR:-$repo/build/host-checks/reaper}"
vst3="${HOST_CHECKS_VST3:-$repo/build/relwithdebinfo/plugin/brutalis_artefacts/RelWithDebInfo/VST3}"
app="${REAPER_APP:-/Applications/REAPER.app/Contents/MacOS/REAPER}"
user_res="$HOME/Library/Application Support/REAPER"

if [[ $# -lt 1 ]]; then
  sed -n '2,20p' "$0" >&2
  exit 2
fi
if [[ "$1" == "serve" ]]; then
  script="$here/serve.lua"
  project=""
  timeout_s="${2:-86400}"
else
  script="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
  project="${2:-}"
  timeout_s="${3:-300}"
fi
[[ -x "$app" ]] || { echo "run.sh: no REAPER at $app" >&2; exit 2; }

res="$dir/res"
mkdir -p "$res" "$dir/work"
# The user's licence, if any, so REAPER starts without its evaluation screen.
if [[ ! -f "$res/reaper-reginfo2.ini" && -f "$user_res/reaper-reginfo2.ini" ]]; then
  cp "$user_res/reaper-reginfo2.ini" "$res/"
fi
if [[ ! -f "$res/reaper.ini" ]]; then
  {
    printf '[REAPER]\nrenderclosewhendone=1\nsplashscreen=0\nverchk=0\nvstpath=%s\nvstpath_arm64=%s\n' "$vst3" "$vst3"
    # The user's audio device, so no first-run dialog asks for one.
    if [[ -f "$user_res/reaper.ini" ]]; then grep -E '^coreaudio' "$user_res/reaper.ini" || true; fi
  } > "$res/reaper.ini"
fi

# For the script: where to write, and where lib.lua is
# (local L = dofile(os.getenv("HOST_CHECKS_LIB") .. "/lib.lua")).
export HOST_CHECKS_WORK="$dir/work"
export HOST_CHECKS_LIB="$here"
args=(-newinst -nosplash -ignoreerrors -cfgfile "$res/reaper.ini")
if [[ -n "$project" ]]; then args+=("$project"); else args+=(-new); fi
args+=("$script")
"$app" "${args[@]}" > "$dir/work/reaper-stdout.txt" 2>&1 &
pid=$!
echo "run.sh: REAPER pid $pid, work in $dir/work"
for ((i = 0; i < timeout_s; i++)); do
  kill -0 "$pid" 2>/dev/null || break
  sleep 1
done
if kill -0 "$pid" 2>/dev/null; then
  echo "run.sh: REAPER still running after ${timeout_s}s (pid $pid)" >&2
  exit 3
fi
wait "$pid" || true
echo "run.sh: REAPER exited"
