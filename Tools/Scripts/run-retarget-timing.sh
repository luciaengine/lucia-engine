#!/usr/bin/env bash
# Run the full Release suite against this runner's recorded baseline.
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 <Release build tree> <output directory>" >&2
    exit 2
fi

build="$(cd "$1" && pwd)"
mkdir -p "$2"
out="$(cd "$2" && pwd)"
if [[ -z "${GE_RETARGET_BASELINE:-}" && "$(uname -s)" == Darwin && "$(uname -m)" == arm64 ]]; then
    GE_RETARGET_BASELINE="$HOME/Library/Application Support/Lucia Engine/Benchmarks/Retarget/mac-arm64.json"
fi
if [[ "${GE_RETARGET_BASELINE:-}" != /* || ! -s "$GE_RETARGET_BASELINE" ]]; then
    echo "Set GE_RETARGET_BASELINE to the absolute path of this machine's recorded baseline." >&2
    exit 2
fi
if ! grep -Eq '^CMAKE_BUILD_TYPE:STRING=Release$' "$build/CMakeCache.txt"; then
    echo "The timing runner requires a single-configuration Release build tree." >&2
    exit 2
fi

export GE_RETARGET_BASELINE
cd "$build"
./bin/Release/Tests/HumanoidRetargetCrowdBench "--gtest_output=xml:$out/retarget.xml" 2>&1 | tee "$out/retarget.log"
grep -q '^\[PERF-GATE\] median=' "$out/retarget.log"
