#!/usr/bin/env bash
# M1.10 task 2: the program list's validator experiment
# (docs/interop/banks.md, "The validators"). Not part of the build. Copies the
# repository to <dir>, with JUCE and Catch2 linked (unchanged), applies
# programs.patch (the processor given BRUTALIS_TRY_PROGRAMS programs, each a
# distinct whole patch through load(), the host told with
# withProgramChanged()), and for each count builds the VST3 and the AU in
# debug and runs pluginval (strictness 10) and auval -strict on them, as the
# plugin's own tests do. Each run's log is kept in <dir>/logs/<count>.log.
#
# usage: tests/plugin/banks/try-programs.sh <scratch dir> [count...]   (macOS only)
#        the counts default to 1 128 512
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <scratch dir> [count...]" >&2
    exit 2
fi
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
here="$root/tests/plugin/banks"
out=$1
shift
counts=("$@")
if [[ ${#counts[@]} -eq 0 ]]; then
    counts=(1 128 512)
fi

mkdir -p "$out"
rsync -a --delete --exclude build --exclude external --exclude .git --exclude .cache --exclude logs "$root/" "$out/"
# The downloaded pluginval, shared.
ln -sfn "$root/.cache" "$out/.cache"
mkdir -p "$out/external" "$out/logs"
ln -sfn "$root/external/JUCE" "$out/external/JUCE"
ln -sfn "$root/external/Catch2" "$out/external/Catch2"
(cd "$out" && patch -p1 --quiet < "$here/programs.patch")

(cd "$out" && cmake --preset debug >/dev/null)
for n in "${counts[@]}"; do
    sed -i '' -E "s/^#define BRUTALIS_TRY_PROGRAMS [0-9]+$/#define BRUTALIS_TRY_PROGRAMS $n/" \
        "$out/plugin/source/plugin_processor.cpp"
    (cd "$out" && cmake --build --preset debug --target brutalis_VST3 brutalis_AU >/dev/null)
    echo "== $n programs"
    (cd "$out" && ctest --preset debug -L "pluginval|auval" -V > "logs/$n.log" 2>&1) && echo "passed" || echo "FAILED"
    grep -E "Test +#|Passed|Failed|Total Test time" "$out/logs/$n.log" || true
done
