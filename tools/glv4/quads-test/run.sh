#!/bin/sh
# Host-only C regression for meowglquads.h; no device, GL, OHOS or app build.
# POSIX equivalent of run.ps1. Needs clang (or set CC) and a host C runtime.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/meowglquads_test.c"
CC="${CC:-clang}"
EXE="$(mktemp "${TMPDIR:-/tmp}/meowglquads_test.XXXXXX")"
trap 'rm -f "$EXE"' EXIT HUP INT TERM

CFLAGS="-std=c11 -Wall -Wextra -Werror -O2 -DNDEBUG -D_CRT_SECURE_NO_WARNINGS"

for platform in host arm64 ohos ohos-arm64; do
    flags="-U__OHOS__ -U__aarch64__"
    case "$platform" in
        arm64|ohos-arm64) flags="$flags -D__aarch64__=1" ;;
    esac
    case "$platform" in
        ohos|ohos-arm64) flags="$flags -D__OHOS__=1" ;;
    esac
    expect=off
    if [ "$platform" = "ohos-arm64" ]; then
        expect=on
    fi
    # shellcheck disable=SC2086
    "$CC" $CFLAGS $flags "$SRC" -o "$EXE"
    echo "$platform -> $expect"
    "$EXE" "$expect"
done

# perf-hook integration: same ohos-arm64 target with a minimal perf stub.
# shellcheck disable=SC2086
"$CC" $CFLAGS -U__OHOS__ -U__aarch64__ -D__aarch64__=1 -D__OHOS__=1 -DMEOW_PERF_HOOKS \
    "$SRC" -o "$EXE"
echo "ohos-arm64+perf -> on"
"$EXE" on
