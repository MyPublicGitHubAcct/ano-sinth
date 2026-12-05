#!/usr/bin/env bash
# Runs the [!benchmark] test cases in an optimised build (relwithdebinfo) and
# prints a Markdown table: time per 512-sample block, per sample, and the share
# of one CPU core that one channel would use in real time at 48 kHz.
#
#   tools/bench.sh                    every benchmark
#   tools/bench.sh "[oversampling]"   only those that also match this Catch2 spec
#   tools/bench.sh "[engine-patches]" the engine's tracked baselines (M1.8 task 7)
#
# The benchmarks are in two test executables: anoesis_dsp_tests (the parts) and
# anoesis_render_tests (whole patches through the engine). Both are built and
# run, and their results printed as one table.
#
# How to read and record the results: docs/performance/benchmarking.md
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

spec="[!benchmark]${1:-}"
build=build/relwithdebinfo
cmake --preset relwithdebinfo >/dev/null
cmake --build --preset relwithdebinfo --target anoesis_dsp_tests anoesis_render_tests >/dev/null

# A spec may match nothing in one executable: that is not a failure.
xmls=()
for exe in dsp/anoesis_dsp_tests render/anoesis_render_tests; do
    xml="$build/benchmarks-$(basename "$exe").xml"
    "$build/tests/$exe" "$spec" --allow-running-no-tests --reporter "xml::out=$xml" \
        --benchmark-samples 100 >/dev/null
    xmls+=("$xml")
done

if [[ "$(uname)" == Darwin ]]; then
    cpu=$(sysctl -n machdep.cpu.brand_string)
else
    cpu=$(sed -nE 's/^model name\s*:\s*//p' /proc/cpuinfo | head -n1)
fi
compiler=$(sed -nE 's/^CMAKE_CXX_COMPILER:[A-Z]+=(.*)/\1/p' "$build/CMakeCache.txt")
version=$("$compiler" --version 2>/dev/null | head -n1 || true)

echo "Machine: $cpu ($(uname -sm))"
echo "Compiler: $version"
echo "Build: RelWithDebInfo, commit $(git rev-parse --short HEAD)$(git diff --quiet || echo ' (modified)')"
echo
python3 -I tools/bench_table.py "${xmls[@]}"
