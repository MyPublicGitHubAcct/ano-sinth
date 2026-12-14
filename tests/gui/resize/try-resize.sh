#!/usr/bin/env bash
# M1.11 task 3, stage 1: the resize probe (docs/gui/resizing.md, "Through each
# format's wrapper"). Not part of the build. Builds the probe plugin (VST3, AU,
# Standalone, with codes of its own) and its host in <scratch dir> (release,
# JUCE unchanged), then prints one table: the host resizing each candidate's
# VST3 and AU editor and the plugin asking for a size, and the Standalone
# driving itself. Nothing is installed: the host registers the AU in its own
# process.
#
# usage: tests/gui/resize/try-resize.sh <scratch dir>   (macOS only)
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <scratch dir>" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
out=$1

cmake -S "$root/tests/gui/resize" -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBRUTALIS_ROOT="$root" >/dev/null
cmake --build "$out" --target resize_probe_VST3 resize_probe_AU resize_probe_Standalone resize_host >/dev/null

vst3=$(find "$out" -type d -name "Resize Probe.vst3" | head -n 1)
component=$(find "$out" -type d -name "Resize Probe.component" | head -n 1)
app=$(find "$out" -type d -name "Resize Probe.app" | head -n 1)
host=$(find "$out" -type f -name resize_host -perm -u+x | head -n 1)

"$host" "$vst3" "$component" ResizeProbeAUFactory
for mode in transform-free transform-aspect transform-steps reflow-free reflow-aspect reflow-steps; do
    RESIZE_PROBE_MODE=$mode RESIZE_PROBE_SCRIPT=1 "$app/Contents/MacOS/Resize Probe" 2>/dev/null | grep '^| Standalone'
done
