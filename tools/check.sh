#!/usr/bin/env bash
# The local gate: run this before every commit (macOS, for now).
# It configures, builds, and runs all tests (including pluginval on the built
# VST3, auval on the AU, which is installed temporarily, the hosts, and the
# editor in windows it opens on this desktop), then runs clang-tidy, the format
# check, the identity-leak check, the no-published-builds check, and the search
# for library parts GCC 12 lacks.
# It stops at the first failure.
#
#   tools/check.sh          debug build + tests, tidy, format, leak check, publish check
#   tools/check.sh --asan   also run the ASan/UBSan build and tests
#   tools/check.sh --tsan   also run the ThreadSanitizer build and the interop
#                           and plugin tests (the parameter layer's threads)
#   (both flags may be given)
#
# CI on GitHub runs only for major/minor version tags (vX.Y.0), so this script
# is what keeps main green day to day.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

step() { printf '\n==> %s\n' "$*"; }

step "Debug: configure, build, test"
cmake --workflow --preset debug

asan=false
tsan=false
for arg in "$@"; do
    case "$arg" in
        --asan) asan=true ;;
        --tsan) tsan=true ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

if $asan; then
    step "ASan/UBSan: configure, build, test"
    cmake --workflow --preset asan
fi

if $tsan; then
    step "ThreadSanitizer: configure, build, interop and plugin tests"
    cmake --workflow --preset tsan
fi

step "clang-tidy"
tools/tidy.sh build/debug

step "Format check"
tools/format.sh --check

step "Identity leak check"
tools/check-identity-leak.sh

step "No published builds"
tools/check-no-published-builds.sh

step "Portability: library parts GCC 12 lacks"
tools/check-portability.sh

printf '\nAll checks passed.\n'
