#!/usr/bin/env bash
# Builds and verifies llvmpipe-guard (guard.c) in a Linux container with Mesa software drivers.
# Usage: install.sh <output-path-for-guard.so>
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
guard="$1"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
gcc -O2 -Wall -Werror -shared -fPIC -o "$guard" guard.c -ldl -lpthread
gcc -O2 -Wall -Werror -shared -fPIC -o "$work/probe.so" probe.c -ldl -lpthread
gcc -O2 -Wall -Werror -o "$work/scenes" scenes.c -lEGL -lGL -ldl -lpthread
export LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=4

value() { local n; n="$(sed -n "s/.*$2=\([0-9]*\).*/\1/p" <<< "$1" | tail -1)"; echo "${n:--1}"; }
fail() { echo "llvmpipe guard: $1" >&2; exit 1; }

status=0
bare="$(LD_PRELOAD="$work/probe.so" "$work/scenes" 120 held 2>&1)" || status=$?
echo "without the guard: exit $status, $bare"
(( status >= 128 || $(value "$bare" held) > 0 )) \
    || fail "Mesa freed no held fence; check whether this Mesa build already carries the fix"

guarded="$(LD_PRELOAD="$guard $work/probe.so" "$work/scenes" 120 waited 2>"$work/err")" || fail "failed with guard: $guarded $(tail -3 "$work/err")"
waited="$(grep -c '^\[llvmpipe guard\]' "$work/err" || true)"
echo "with the guard: $guarded, waited $waited times"
[[ "$(value "$guarded" held)" == 0 ]] || fail "a fence was still freed while held"
(( waited > 0 )) || fail "guard never waited; check driver library name in guard.c"

own="$(LD_PRELOAD="$guard $work/probe.so" "$work/scenes" 1 own 2>/dev/null)"
[[ "$(value "$own" held)" == 1 ]] || fail "non-Mesa held mutex was not left untouched: $own"
echo "ok: $guard"
