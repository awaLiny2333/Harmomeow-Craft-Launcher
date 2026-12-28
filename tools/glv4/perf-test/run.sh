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
unset MEOW_GL_QUADS MEOW_GL_PERF_DEFAULT MEOW_SKIP_REDUNDANT_CLEAR MEOW_DEFER_CLEAR \
      MEOW_FBO0_INVALIDATE MEOW_TBDR_INVALIDATE MEOW_GL_PROFILE MEOW_SKIP_CLEAR_STATS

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

run_default() {
    scenario=$1
    shift
    env "$@" "$bin" "$scenario"
}

run_ctx_switch_env() {
    env MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=1 \
        MEOW_FBO0_INVALIDATE=1 MEOW_TBDR_INVALIDATE=1 MEOW_GL_PROFILE=1 \
        "$@"
}

run_ctx_switch() {
    entry=$1
    shift
    run_ctx_switch_env "$@" "$bin" ctx-switch "$entry"
}

run_ctx_switch_null() {
    run_ctx_switch_env "$bin" ctx-switch-to-null
}

run_uninit_ctx() {
    mode=$1
    env MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=1 \
        MEOW_FBO0_INVALIDATE=1 MEOW_TBDR_INVALIDATE="$mode" \
        "$bin" uninit-ctx "$mode"
}

run_suite() {
    bin=$1

    # 1) perf_init defaults / opt-outs.
    #    Default-on skip/defer requires BOTH quads_ok=1 and MEOW_GL_PERF_DEFAULT=1.
    #    - quads_ok=1 with env unset: all OFF and silent.
    #    - quads_ok=1 + PERF_DEFAULT=1: skip/defer ON, fbo0 OFF.
    #    - quads_ok=0 with or without PERF_DEFAULT=1: all OFF.
    #    - PERF_DEFAULT=0 or PERF_DEFAULT=1 + SKIP=0: OFF.
    #    - explicit SKIP=1 works even without PERF_DEFAULT (and overrides =0);
    #      explicit DEFER=0 leaves skip on; defer=1 without skip is rejected.
    #    - invalid PERF_DEFAULT warns and keeps the default off; explicit skip=1
    #      still works.
    #    - quads_ok=0 turns explicit opt-ins off with a warning.
    #    - fbo0 defaults to 0 and is independent of skip.
    run_init 1 0 0 0 -
    run_init 1 0 0 0 - MEOW_GL_QUADS=1
    run_init 1 1 1 0 - MEOW_GL_PERF_DEFAULT=1
    run_init 0 0 0 0 -
    run_init 0 0 0 0 - MEOW_GL_PERF_DEFAULT=1
    run_init 1 0 0 0 - MEOW_GL_PERF_DEFAULT=0
    run_init 1 0 0 0 - MEOW_GL_PERF_DEFAULT=1 MEOW_SKIP_REDUNDANT_CLEAR=0
    run_init 1 1 1 0 - MEOW_SKIP_REDUNDANT_CLEAR=1
    run_init 1 1 1 0 - MEOW_GL_PERF_DEFAULT=0 MEOW_SKIP_REDUNDANT_CLEAR=1
    run_init 1 1 0 0 - MEOW_GL_PERF_DEFAULT=1 MEOW_DEFER_CLEAR=0
    run_init 1 1 0 0 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=0
    run_init 1 0 0 0 "MEOW_DEFER_CLEAR=1 requires MEOW_SKIP_REDUNDANT_CLEAR=1" \
        MEOW_GL_PERF_DEFAULT=1 MEOW_SKIP_REDUNDANT_CLEAR=0 MEOW_DEFER_CLEAR=1
    run_init 0 0 0 0 "perf clear options disabled because QUADS is not active" \
        MEOW_GL_PERF_DEFAULT=1 MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_DEFER_CLEAR=1 \
        MEOW_FBO0_INVALIDATE=1
    run_init 0 0 0 0 "perf clear options disabled because QUADS is not active" \
        MEOW_SKIP_REDUNDANT_CLEAR=1
    run_init 0 0 0 0 "perf clear options disabled because QUADS is not active" \
        MEOW_FBO0_INVALIDATE=1
    run_init 1 0 0 1 - MEOW_FBO0_INVALIDATE=1
    run_init 1 1 1 1 - MEOW_GL_PERF_DEFAULT=1 MEOW_FBO0_INVALIDATE=1
    run_init 1 1 1 1 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_FBO0_INVALIDATE=1
    run_init 1 1 1 0 - MEOW_SKIP_REDUNDANT_CLEAR=1 MEOW_FBO0_INVALIDATE=0
    run_init 1 0 0 0 "guard: invalid MEOW_GL_PERF_DEFAULT=2 (use 0/1)" \
        MEOW_GL_PERF_DEFAULT=2
    run_init 1 1 1 0 "guard: invalid MEOW_GL_PERF_DEFAULT=2 (use 0/1)" \
        MEOW_GL_PERF_DEFAULT=2 MEOW_SKIP_REDUNDANT_CLEAR=1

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

    # 13) non-color attachment binds: other-FBO attaches keep pending and stay
    #     safe; same-FBO attaches flush pending before the real attach.
    run_runtime noncolor-attachments
    run_runtime noncolor-same-fbo-flush
    run_runtime noncolor-multi-pending

    # 13b) deletion hardening: deleting textures/renderbuffers flushes all
    #      pending before the real delete, including depth attachment removal.
    run_runtime delete-hardening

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

    # 16) context switch permanently disables all perf optimizations (one-shot
    #     WARN, pending dropped without GL flush) for each first synced entry
    #     point; named non-color hooks must still detect the switch with no
    #     pending clear present.  A normal first context must not disable.
    for entry in readpixels delete-tex draw-buffers delete-fbos clear-buffer blit upload \
                 named-depth-tex named-depth-rb named-stencil-layer draw fullscreen-draw \
                 clear bind-fbo delete-rbs gen-mipmap gen-tex-mipmap copy-tex-sub2d copy-tex2d \
                 pop-attrib display-list; do
        run_ctx_switch "$entry"
    done
    run_ctx_switch_null
    run_default first-context MEOW_GL_PERF_DEFAULT=1

    # 16b) review5 P2-5: FBO0/TBDR opt-in with no current-context token (NULL)
    #      must not invalidate/clear; a later valid token resumes normal behavior.
    run_uninit_ctx 1
    run_uninit_ctx 2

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
