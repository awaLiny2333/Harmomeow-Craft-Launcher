#!/usr/bin/env sh
# Host-only C regression for meowglslopt; no device, GL, OHOS, or app build.
# Usage: sh run.sh [--sanitize]
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
test="$root/tools/glv4/glsl-opt-test/meowglslopt_test.c"
impl="$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglslopt.c"
inc="$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge"

exe=$(mktemp "${TMPDIR:-/tmp}/meowglslopt_test.XXXXXX")
trap 'rm -f "$exe"' EXIT INT TERM

if [ "${1:-}" = "--sanitize" ]; then
    clang -std=c11 -Wall -Wextra -Werror -O1 -g \
        -fsanitize=address,undefined -fno-omit-frame-pointer \
        -I "$inc" "$test" "$impl" -o "$exe"
else
    clang -std=c11 -Wall -Wextra -Werror -O2 -I "$inc" "$test" "$impl" -o "$exe"
fi

"$exe"
