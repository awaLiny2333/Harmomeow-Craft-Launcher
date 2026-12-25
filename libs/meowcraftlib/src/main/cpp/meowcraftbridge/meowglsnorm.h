/*
 * meowglsnorm.h - A12 production policy: SNORM render-target format virtualization.
 *
 * Pure C (no GL/OHOS/JNI dependencies) so it can be host-tested and then
 * used by meowglguard.c.  It owns:
 *   1. the SNORM -> renderable substitute mapping table;
 *   2. the auto/force/off policy and the per-format capability cache whose
 *      values must come from a real FBO probe (never glGetInternalformativ);
 *   3. an optional small per-context texture -> (requested, mapped) tracker for
 *      diagnostics/future alias queries; the current minimal guard does not wire
 *      it (allocation entries map directly).
 *
 * NOT a complete GL wrapper.  The guard (meowglguard.c) owns the GL entry points,
 * real-FBO probe and per-context table; see the A12 report for the contract.
 */
#ifndef MEOW_SNORM_RT_H
#define MEOW_SNORM_RT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque state; the guard must keep ONE state per EGL context
 * (meow_gl_current_context()) and drop it when that context is destroyed.
 * EGLContext pointers can be reused after destroy: key the per-context table by
 * (context pointer, generation) or drop the entry in an eglDestroyContext
 * wrapper; otherwise an old capability cache could be inherited by a new
 * context.  The single-threaded GL use here needs no lock; if the guard ever
 * runs wrappers from several threads, protect cap[]/track[] (or make it TLS per
 * thread/context). */
typedef struct MeowSnormState MeowSnormState;

/* Policy from MEOW_FIX_SNORM_RT: "auto" (default), "1"/"on", "0"/"off". */
enum MeowSnormMode {
    MEOW_SNORM_AUTO = 0,       /* probe real FBO once per format; map only if 0x8CDD */
    MEOW_SNORM_FORCE_ON = 1,   /* map every SNORM allocation (pixels == NULL) */
    MEOW_SNORM_FORCE_OFF = 2,  /* never map; keep stock GL behaviour */
};

/* Probe result for one SNORM internal format. */
enum MeowSnormCap {
    MEOW_SNORM_CAP_UNKNOWN = 0,
    MEOW_SNORM_CAP_SUPPORTED = 1,    /* real SNORM FBO is complete */
    MEOW_SNORM_CAP_UNSUPPORTED = 2,  /* real SNORM FBO failed (e.g. 0x8CDD) */
};

/* Tracked textures (guard bookkeeping). */
#define MEOW_SNORM_TRACK_MAX 64

typedef struct MeowSnormTex {
    unsigned int texture;          /* GL texture name (0 = empty slot) */
    unsigned int target;           /* GL_TEXTURE_2D / 1D / 3D */
    unsigned int requested_format; /* SNORM format the app asked for */
    unsigned int mapped_format;    /* actual format passed to the real GL */
} MeowSnormTex;

struct MeowSnormState {
    int mode;
    int cap[8];                    /* indexed by SNORM family slot, see map table */
    MeowSnormTex track[MEOW_SNORM_TRACK_MAX];
    unsigned int alloc_count;      /* textures mapped (diagnostics) */
    unsigned int map_count;        /* allocations remapped (diagnostics) */
    unsigned int probe_count;      /* FBO probes performed (diagnostics) */
};

/* ---- mapping table ---------------------------------------------------- */
/* Returns 1 and fills *mapped (and *slot 0..7) iff internalformat is one of the
 * eight SNORM formats; otherwise returns 0. 8-bit SNORM -> 16F (more precision
 * than the 8-bit grid); 16-bit SNORM -> 32F (lossless vs the 15-bit grid). */
int meow_snorm_map(unsigned int internalformat, unsigned int *mapped, int *slot);

/* True iff internalformat is one of the eight SNORM formats. */
int meow_snorm_is_snorm(unsigned int internalformat);

/* ---- policy ----------------------------------------------------------- */
/* Parse MEOW_FIX_SNORM_RT. NULL / "auto" -> AUTO; "1"/"on" -> FORCE_ON;
 * "0"/"off" -> FORCE_OFF; anything else -> AUTO (caller may warn). */
int meow_snorm_parse_mode(const char *value);

MeowSnormState *meow_snorm_state_create(const char *env_value);
void meow_snorm_state_destroy(MeowSnormState *st);

/* Decision for one allocation/request.
 *
 * internalformat: requested GL internal format
 * pixels_is_null: 1 when the app passed pixels == NULL (Iris RT allocation),
 *                 0 for a data-bearing upload (Iris raw custom textures etc.)
 * *needs_probe:   set to 1 when AUTO has no capability result for this format
 *                 yet; the caller must run the real-FBO probe, call
 *                 meow_snorm_record_probe(), then call this function again.
 * p_mapped:       format the guard should pass to the real GL (== requested
 *                 when no mapping applies),
 * p_should_map:   convenience 0/1.
 *
 * Rules (minimal sufficient set, see REPORT.md §5.2):
 *   - non-SNORM                              -> never map
 *   - FORCE_OFF                              -> never map
 *   - FORCE_ON                               -> map iff pixels_is_null
 *   - AUTO + pixels_is_null + UNKNOWN        -> needs_probe = 1, no map yet
 *   - AUTO + pixels_is_null + UNSUPPORTED    -> map
 *   - AUTO + pixels_is_null + SUPPORTED      -> no map (native SNORM works)
 *   - pixels != NULL                         -> never map (leave real SNORM
 *                                               texture sampling semantics
 *                                               untouched; Iris RTs pass NULL)
 */
int meow_snorm_decide(MeowSnormState *st,
                      unsigned int internalformat,
                      int pixels_is_null,
                      int *needs_probe,
                      unsigned int *p_mapped,
                      int *p_should_map);

/* Record a real-FBO probe result for the SNORM format (cap = 1 supported,
 * 0 unsupported).  Returns 1 if the format was SNORM. */
int meow_snorm_record_probe(MeowSnormState *st, unsigned int internalformat, int supported);

/* ---- tracker ---------------------------------------------------------- */
/* NOTE: the tracker is OPTIONAL.  The minimal fix (NULL-allocation remap +
 * real-FBO probe) does not need it; it exists for diagnostics and for a future
 * query-alias/readback feature.  Do not make correctness depend on it. */

/* Record that `texture` was allocated with `requested`, and `mapped` was
 * actually passed to GL.  Replaces any previous entry for `texture`.
 * Returns 1 if tracked, 0 if table full or texture == 0. */
int meow_snorm_track_set(MeowSnormState *st, unsigned int texture, unsigned int target,
                         unsigned int requested_format, unsigned int mapped_format);

/* Remove tracking on glDeleteTextures (or when a data-bearing re-spec turns a
 * previously mapped texture back into a real SNORM texture). */
void meow_snorm_track_remove(MeowSnormState *st, unsigned int texture);

/* Bookkeeping for EVERY allocation/re-spec path (SNORM-mapped, native SNORM,
 * non-SNORM, glTexStorage*, renderbuffer): if `mapped != requested` records the
 * entry; otherwise removes any stale entry for `texture`.  This is what avoids
 * the "mapped texture later re-specified as native SNORM/non-SNORM" stale row.
 * Returns 1 if an entry is now present, 0 otherwise. */
int meow_snorm_track_note_alloc(MeowSnormState *st, unsigned int texture, unsigned int target,
                                unsigned int requested_format, unsigned int mapped_format);

/* Look up a tracked texture; returns pointer or NULL. */
const MeowSnormTex *meow_snorm_track_find(const MeowSnormState *st, unsigned int texture);

/* Number of live tracked entries (test/diagnostic helper). */
unsigned int meow_snorm_track_count(const MeowSnormState *st);

#ifdef __cplusplus
}
#endif

#endif /* MEOW_SNORM_RT_H */
