#!/bin/sh
# Host-only C11 regression for the meowglperf.h clear skip/defer state machine.
# No device, OpenGL, EGL, or OHOS headers are needed.  The test includes the
# production header directly and links only against libc.
# Usage: sh run.sh [--sanitize]
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)
tmp=${TMPDIR:-/tmp}/meow-perf-test.$$
trap 'rm -rf "$tmp"' EXIT INT TERM
mkdir -p "$tmp"

sanitize=0
if [ "$#" -gt 1 ]; then
    echo "usage: sh $0 [--sanitize]" >&2
    exit 2
fi
if [ "${1:-}" = "--sanitize" ]; then
    sanitize=1
elif [ "$#" -gt 0 ]; then
    echo "usage: sh $0 [--sanitize]" >&2
    exit 2
fi

cc=${CC:-clang}
bridge="$root/libs/meowcraftlib/src/main/cpp/meowcraftbridge"
src="$here/meowglperf_test.c"

# Make the run independent of the caller's renderer environment.
unset MEOW_GL_QUADS MEOW_SKIP_REDUNDANT_CLEAR MEOW_DEFER_CLEAR MEOW_FBO0_INVALIDATE \
      MEOW_TBDR_INVALIDATE MEOW_GL_PROFILE MEOW_SKIP_CLEAR_STATS

run_init() {
    quads=$1
    exp_skip=$2
    exp_defer=$3
    exp_fbo0=$4
    expect=$5
    shift 5
    env "$@" "$bin" init "$quads" "$exp_skip" "$exp_defer" "$exp_fbo0" "$expect"
}

run_runtime() {
    scenario=$1
    shift
    env MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=1 "$@" "$bin" "$scenario"
}

run_suite() {
    bin=$1

    # 1) Opt-in defaults / init combinations.
    #    - MEOW_GL_QUADS=1 alone must not turn anything on (defaults stay 0).
    #    - MEOW_DEFER_CLEAR=1 without skip is rejected.
    #    - quads_ok=0 disables skip/defer/fbo0 even when explicitly requested.
    #    - skip=1 defaults defer to 1, but defer=0 still disables it.
    #    - fbo0 defaults to 0 and is independent of skip.
    run_init 1 0 0 0 - MEOW_GL_QUADS=1
    run_init 1 0 0 0 "MEOW_DEFER_CLEAR=1 requires MEOW_SKIP_REDUNDANT_CLEAR=1" \
        MEOW_DEFER_CLEAR=1
    run_init 0 0 0 0 "perf clear options disabled because QUADS is not active" \
        MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=1 MEOW_FBO0_INVALIDATE=1
    run_init 1 1 1 0 - MEOW_SKIP_REDUNDANT_CLEAR=1
    run_init 1 1 1 1 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_FBO0_INVALIDATE=1
    run_init 1 0 0 1 - MEOW_FBO0_INVALIDATE=1
    run_init 1 1 0 0 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=0
    run_init 1 1 1 0 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_FBO0_INVALIDATE=0

    # 2) Deferred clear flush under scissor / partial base color mask, with state
    #    save+restore and draw-buffer slot preservation.
    run_runtime flush-scissor
    run_runtime flush-mask
    run_runtime flush-restore
    run_runtime flush-discard

    # 3) GL_DRAW_BUFFER0 == GL_NONE, GL_DRAW_BUFFER1 == GL_COLOR_ATTACHMENT0: the
    #    deferred clear must be merged/flushed at slot 1, never slot 0.
    run_runtime hole-materialize
    run_runtime hole-flush

    # 4) glColorMaski / glBindImageTexture flush pending and disable optimization.
    run_runtime colormaski
    run_runtime bindimage

    # 5) review2 P2-2: sticky opt-outs set before the first bind/clear sync.
    run_runtime sticky-colormaski
    run_runtime sticky-bindimage

    # 6) review2 P2-1: attachment changes flush pending and mark the target unsafe.
    run_runtime attach-rb
    run_runtime attach-layer
    run_runtime attach-read-other

    # 7) review2 P2-5: popAttrib conservative state and FBO0 suppression.
    run_runtime popattrib MEOW_FBO0_INVALIDATE=1

    # 8) review2 P2-4: clearBuffer/blit mark fbo_drawn; FBO0 stats log.
    run_runtime fbo0-off
    run_runtime fbo0-on MEOW_FBO0_INVALIDATE=1
    run_runtime fbo0-clearbuf-blit MEOW_FBO0_INVALIDATE=1
    run_runtime fbo0-stats MEOW_FBO0_INVALIDATE=1 MEOW_SKIP_CLEAR_STATS=1

    # 9) review2 P2-6: dirty_all / unknown FBO flush pending before dirtying.
    run_runtime dirty-all-tex
    run_runtime unknown-fbo

    # 10) review2 P2-7: sampler arrays and unit>=32 flush all pending.
    run_runtime sampler-array
    run_runtime sampler-unit40

    # 11) auxiliary upload flush.
    run_runtime upload

    # 12) review2 P2-3: display list observation flushes pending and disables all
    #     perf optimizations for this process.
    run_runtime display-list MEOW_FBO0_INVALIDATE=1 MEOW_TBDR_INVALIDATE=1 \
        MEOW_GL_PROFILE=1

    # 13) review3 P2-1: non-color attachment binds must not flush/mark unsafe.
    run_runtime noncolor-attachments

    # 14) review3 P2-3: generic glFramebufferTexture target tracking and detach.
    run_runtime generic-2d
    run_runtime generic-3d
    run_runtime generic-unknown
    run_runtime generic-detach

    # 15) review3 P2-3 / task item 4: named-FBO attachment variants.
    run_runtime named-generic-2d
    run_runtime named-generic-3d
    run_runtime named-layer
    run_runtime named-color-rb

    # 16) review3 P2-4: context switch + newly synced hooks drop old pending.
    run_runtime ctx-switch-sync
    run_runtime ctx-switch-upload

    # 17) review2 P2-1: GL_READ_FRAMEBUFFER texture attach on the draw FBO.
    #     Kept last so the rest of the suite still runs if this fails.
    run_runtime attach-read
}

if [ "$sanitize" -eq 1 ]; then
    echo "perf-test: ASan+UBSan build"
    "$cc" -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
        -fno-omit-frame-pointer -I"$bridge" "$src" -o "$tmp/test-sanitize"
    run_suite "$tmp/test-sanitize"
    echo "perf-test: ALL PASS (sanitize)"
    exit 0
fi

echo "perf-test: -O2 build"
"$cc" -std=c11 -Wall -Wextra -Werror -O2 -I"$bridge" "$src" -o "$tmp/test-o2"
run_suite "$tmp/test-o2"

# Same scenarios under UBSan when the toolchain supports the sanitizer runtime.
if "$cc" -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=undefined \
        -fno-sanitize-recover=all -I"$bridge" "$src" -o "$tmp/test-ubsan" 2>"$tmp/ubsan-build.log"; then
    echo "perf-test: UBSan build"
    run_suite "$tmp/test-ubsan"
else
    echo "perf-test: UBSan build unavailable; continuing with -O2 only" >&2
    sed 's/^/  /' "$tmp/ubsan-build.log" >&2
fi

echo "perf-test: ALL PASS"
