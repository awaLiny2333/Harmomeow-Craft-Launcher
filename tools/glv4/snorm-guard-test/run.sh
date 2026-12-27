#!/bin/sh
# Host-only mock-GL regression for the A12 SNORM guard integration.
# Builds a fake libGLv4 + fake EGL current-context, compiles the production
# meowglguard/shader/snorm sources against a printing hilog stub, and exercises
# auto/native, force, off, state restoration, multi-context/table-full fallback,
# MSAA RB, error contract and the format-name log contract through the real
# glXGetProcAddress path.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
tmp=${TMPDIR:-/tmp}/meow-snorm-guard-test.$$
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp"

cc=${CC:-clang}
inc="-I$here/stub -I$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge"
bridge="$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge"

"$cc" -std=c11 -Wall -Wextra -Werror -O1 -shared -fPIC \
    "$here/fakegl.c" -o "$tmp/libGLv4.so"
"$cc" -std=c11 -Wall -Wextra -Werror -O1 -shared -fPIC $inc \
    "$bridge/meowglguard.c" "$bridge/meowglshader.c" "$bridge/meowglsnorm.c" \
    "$bridge/meowglslopt.c" \
    -o "$tmp/libmeowglguard.so" -ldl
"$cc" -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O1 -rdynamic \
    "$here/test_snorm_guard.c" -L"$tmp" -lGLv4 -Wl,-rpath,"$tmp" \
    -o "$tmp/test" -ldl

run_case() {
    args=$1
    shift
    out=$(LD_LIBRARY_PATH="$tmp" MEOW_GUARD_SO="$tmp/libmeowglguard.so" "$tmp/test" $args 2>&1) || {
        echo "$out"
        echo "GUARD TEST FAILED: $args"
        exit 1
    }
    echo "$out"
    for pat in "$@"; do
        if ! printf '%s\n' "$out" | grep -Fq "$pat"; then
            echo "EXPECTED LOG MISSING ($args): $pat"
            exit 1
        fi
    done
}

run_case "auto 0" \
    "mapping to RGBA16F(0x881A)" \
    "mapping to RGB16F(0x881B)" \
    "via TexStorage2D" \
    "context table full (16)" \
    "state unavailable; mapping R16_SNORM(0x8F98) -> R32F(0x822E) via TexImage2D conservatively"
run_case "auto 1" \
    "SNORM FBO probe RGBA8_SNORM(0x8F97) via TexImage2D complete; keeping native format" \
    "state unavailable; mapping R16_SNORM(0x8F98) -> R32F(0x822E) via TexImage2D conservatively"
run_case "1 0" \
    "force-mapping RGBA8_SNORM(0x8F97) -> RGBA16F(0x881A) via TexImage2D" \
    "force-mapping RGB8_SNORM(0x8F96) -> RGB16F(0x881B) via TexStorage2D"
run_case "1 1" \
    "force-mapping RGBA8_SNORM(0x8F97) -> RGBA16F(0x881A) via TexImage2D"
run_case "0 0"
run_case "0 1"

# =-0 must not install A12 probe/mapping paths or log SNORM mappings.
out=$(LD_LIBRARY_PATH="$tmp" MEOW_GUARD_SO="$tmp/libmeowglguard.so" "$tmp/test" 0 0 2>&1)
if printf '%s\n' "$out" | grep -Fq "mapping"; then
    echo "EXPECTED NO SNORM MAPPING LOG WITH =0"
    echo "$out"
    exit 1
fi
echo "SNORM guard host regression: PASS"
