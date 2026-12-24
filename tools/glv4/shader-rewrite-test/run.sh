#!/bin/sh
# Host-only regression for meowglshader.c. No device, GL, or OHOS headers needed.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
cc=${CC:-clang}
tmp=${TMPDIR:-/tmp}/meow-shader-rewrite-test.$$
trap 'rm -f "$tmp"' EXIT

"$cc" -std=c11 -Wall -Wextra -Werror -O2 \
    -I"$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge" \
    "$here/meowglshader_test.c" \
    "$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglshader.c" \
    -o "$tmp"
"$tmp"
