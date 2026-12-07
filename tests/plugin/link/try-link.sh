#!/usr/bin/env bash
# M1.9 task 7, stage 1: the AmpEnv link's validator experiment
# (docs/interop/amp-envelope-link.md, "The validators"). Not part of the
# build. Copies the repository to <dir>, with JUCE and Catch2 linked
# (unchanged), applies experiment.patch (the plugin's processor with the link
# on from construction, mirrored at each edit's source: the host's points, a
# value the host sets outside playback, a CC; a load's rows not mirrored),
# builds the VST3 and the AU in debug, and runs pluginval (strictness 10) and
# auval -strict on them, as the plugin's own tests do.
#
# usage: tests/plugin/link/try-link.sh <scratch dir>   (macOS only)
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: $0 <scratch dir>" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
here="$root/tests/plugin/link"
out=$1

mkdir -p "$out"
rsync -a --delete --exclude build --exclude external --exclude .git "$root/" "$out/"
mkdir -p "$out/external"
ln -sfn "$root/external/JUCE" "$out/external/JUCE"
ln -sfn "$root/external/Catch2" "$out/external/Catch2"
(cd "$out" && patch -p1 --quiet < "$here/experiment.patch")

(cd "$out" && cmake --preset debug >/dev/null && cmake --build --preset debug --target brutalis_VST3 brutalis_AU)
(cd "$out" && ctest --preset debug -L "pluginval|auval" --output-on-failure)
