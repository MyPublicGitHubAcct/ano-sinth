#!/usr/bin/env bash
# M1.9 task 7: the AmpEnv link's validator experiment
# (docs/interop/amp-envelope-link.md, "The validators"). Not part of the
# build. Copies the repository to <dir>, with JUCE and Catch2 linked
# (unchanged), applies a patch to the plugin's processor, builds the VST3 and
# the AU in debug, and runs pluginval (strictness 10) and auval -strict on
# them, as the plugin's own tests do.
#
# The patches:
# - link-on.patch (the default): the plugin as built (stage 2) with the link
#   on from construction, so the validators set linked rows;
# - experiment.patch: stage 1's experiment (the link on, mirrored at each
#   edit's source, the host told of a mirrored row from the timer). It
#   applies to the tree of stage 1's commit, before the link was built in.
#
# usage: tests/plugin/link/try-link.sh <scratch dir> [patch]   (macOS only)
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "usage: $0 <scratch dir> [patch]" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
here="$root/tests/plugin/link"
out=$1
patch_file=${2:-"$here/link-on.patch"}

mkdir -p "$out"
rsync -a --delete --exclude build --exclude external --exclude .git --exclude .cache "$root/" "$out/"
# The downloaded pluginval, shared.
ln -sfn "$root/.cache" "$out/.cache"
mkdir -p "$out/external"
ln -sfn "$root/external/JUCE" "$out/external/JUCE"
ln -sfn "$root/external/Catch2" "$out/external/Catch2"
(cd "$out" && patch -p1 --quiet < "$patch_file")

(cd "$out" && cmake --preset debug >/dev/null && cmake --build --preset debug --target brutalis_VST3 brutalis_AU)
(cd "$out" && ctest --preset debug -L "pluginval|auval" --output-on-failure)
