#!/usr/bin/env bash
# M1.11 task 1, stage 1: native components against a WebView editor
# (docs/gui/editor.md, "Native or WebView"). Not part of the build. Builds the
# probe in <scratch dir> (release, JUCE unchanged, JUCE_WEB_BROWSER on for this
# probe alone), twice: as JUCE is, and with
# JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS. Runs each editor <runs>
# times in a fresh process, printing one line of measurements per run.
#
# usage: tests/gui/webview/try-webview.sh <scratch dir> [runs]   (macOS only)
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <scratch dir> [runs]" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
out=$1
runs=${2:-3}

build() {
    cmake -S "$root/tests/gui/webview" -B "$1" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DBRUTALIS_ROOT="$root" -DPROBE_MULTIPLE_PAINT_CALLS="$2" >/dev/null
    cmake --build "$1" --target webview_probe >/dev/null
    find "$1" -type f -name webview_probe -perm -u+x | head -n 1
}
# JUCE as it is, and with each dirty area drawn on its own.
probe=$(build "$out/default" OFF)
multiple=$(build "$out/multiple" ON)
for ((i = 1; i <= runs; i++)); do
    for mode in native native-gathered native-limited native-cached native-gathered-cached native-limited-cached; do
        "$probe" "$mode"
        "$multiple" "$mode"
    done
    "$probe" native-software
    "$probe" web
done
