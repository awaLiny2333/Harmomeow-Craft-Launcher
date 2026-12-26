#!/bin/sh
# Host-only regression for meowvpguard.c (the Vulkan vertexPipelineStoresAndAtomics
# SPIR-V guard used by the meowvulkan shim).
#
# No Vulkan loader/headers, device, network, Java or OHOS SDK are needed.  Only
# the clang C compiler and libc; everything is written to a mktemp directory
# that is removed on exit.  Run from any working directory:
#
#   sh tools/vulkan/vp-guard-test/run.sh
#
# Overrides:
#   CC=clang                              compiler to use
#   MEOW_VP_GUARD_BRIDGE_DIR=<dir>        directory holding meowvpguard.c/.h
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
bridge=${MEOW_VP_GUARD_BRIDGE_DIR:-"$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge"}
cc=${CC:-clang}

if [ ! -f "$bridge/meowvpguard.c" ] || [ ! -f "$bridge/meowvpguard.h" ]; then
    echo "error: meowvpguard sources not found in $bridge" >&2
    exit 2
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/meow-vp-guard-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

common="-std=c11 -Wall -Wextra -Werror"

echo "== plain build + run"
"$cc" $common -O2 -I"$bridge" -I"$here" \
    "$here/vp_guard_test.c" "$bridge/meowvpguard.c" \
    -o "$tmp/vp_guard_test"
"$tmp/vp_guard_test"

echo "== ASan/UBSan build + run"
"$cc" $common -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$bridge" -I"$here" \
    "$here/vp_guard_test.c" "$bridge/meowvpguard.c" \
    -o "$tmp/vp_guard_test_asan"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    "$tmp/vp_guard_test_asan"

echo "OK: vp-guard host regression passed (plain + ASan/UBSan)"
