#!/usr/bin/env bash
# M1.9 task 3, stage 1, round 2: the shim experiment (docs/interop/host-bridge.md,
# "The shims"). Not part of the build. Copies the repository to <dir>, with
# JUCE and Catch2 linked (unchanged), applies experiment.patch (the plugin's
# processor taking the shims' points; the shims added to the VST3 and AU
# targets, JUCE's entry points renamed by compile definitions), builds the
# VST3 and the AU in debug, runs pluginval (strictness 10) and auval -strict
# on them, then sends parameter changes at sample offsets through two minimal
# hosts, to the shim build and to the plugin as built (build/debug, which must
# exist).
#
# usage: tests/plugin/shims/try-shims.sh <scratch dir>   (macOS only)
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: $0 <scratch dir>" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
here="$root/tests/plugin/shims"
out=$1

mkdir -p "$out"
rsync -a --delete --exclude build --exclude external --exclude .git "$root/" "$out/"
mkdir -p "$out/external"
ln -sfn "$root/external/JUCE" "$out/external/JUCE"
ln -sfn "$root/external/Catch2" "$out/external/Catch2"
(cd "$out" && patch -p1 --quiet < "$here/experiment.patch")
mkdir -p "$out/plugin/source/shims"
cp "$here/host_points.hpp" "$here/host_points.cpp" "$here/vst3_shim.cpp" "$here/au_shim.cpp" "$out/plugin/source/shims/"

(cd "$out" && cmake --preset debug >/dev/null && cmake --build --preset debug --target brutalis_VST3 brutalis_AU)
(cd "$out" && ctest --preset debug -L "pluginval|auval")

sdk="$root/external/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK"
clang++ -std=c++23 -O1 -w -I"$sdk" "$here/vst3_offsets.cpp" -framework CoreFoundation -o "$out/vst3_offsets"
clang++ -std=c++23 -O1 -w "$here/au_offsets.cpp" -framework AudioToolbox -framework CoreFoundation -o "$out/au_offsets"

shim="$out/build/debug/plugin/brutalis_artefacts/Debug"
plain="$root/build/debug/plugin/brutalis_artefacts/Debug"
for offset in 0 200 511; do
    echo "VST3, shims:    $("$out/vst3_offsets" "$shim/VST3/Brutalis.vst3" "$offset" | grep -v JUCE)"
    echo "VST3, as built: $("$out/vst3_offsets" "$plain/VST3/Brutalis.vst3" "$offset" | grep -v JUCE)"
done
for mode in set immediate ramp; do
    for offset in 0 200; do
        echo "AU, shims:      $("$out/au_offsets" "$shim/AU/Brutalis.component" BrutalisAUFactory "$offset" "$mode" | grep -v JUCE)"
        echo "AU, as built:   $("$out/au_offsets" "$plain/AU/Brutalis.component" BrutalisAUFactory "$offset" "$mode" | grep -v JUCE)"
    done
done
