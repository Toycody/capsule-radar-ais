#!/usr/bin/env bash
# Host-side tests. No hardware, no PlatformIO — just a C++17 compiler.
#   ./tests/run_host_tests.sh
set -uo pipefail
cd "$(dirname "$0")/.."

OUT="${TMPDIR:-/tmp}/capsule-marine-tests"
mkdir -p "$OUT"
rc=0

run() {  # run <name> <compiler args...>
    local name="$1"; shift
    printf '\n=== %s ===\n' "$name"
    if ! g++ -std=gnu++17 -O1 -Wall -o "$OUT/$name.exe" "$@"; then
        echo "  BUILD FAILED"; rc=1; return
    fi
    "$OUT/$name.exe" || rc=1
}

run trail_path -Isrc tests/trail_path_test.cpp
run wifi_roam -Isrc tests/wifi_roam_test.cpp

printf '\n%s\n' "$([ $rc -eq 0 ] && echo 'ALL HOST TESTS PASSED' || echo 'HOST TESTS FAILED')"
exit $rc
