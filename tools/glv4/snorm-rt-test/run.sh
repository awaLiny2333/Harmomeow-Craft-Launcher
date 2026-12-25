#!/bin/sh
# Host-only regression for meowglsnorm.c. No device, GL, or OHOS headers needed.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
cc=${CC:-clang}
tmp=${TMPDIR:-/tmp}/meow-snorm-rt-test.$$
trap 'rm -f "$tmp"' EXIT

"$cc" -std=c11 -Wall -Wextra -Werror -O2 \
    -I"$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge" \
    "$here/test_snorm_rt.c" \
    "$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglsnorm.c" \
    -o "$tmp"
"$tmp"
