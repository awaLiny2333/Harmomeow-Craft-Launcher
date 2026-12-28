/*
 * meowglsnorm.h - A12 production policy: SNORM render-target format virtualization.
 *
 * Pure C (no GL/OHOS/JNI dependencies) so it can be host-tested and then
 * used by meowglguard.c.  It owns:
 *   1. the SNORM -> renderable substitute mapping table;
 *   2. the auto/force/off policy and the per-format capability cache whose
 *      values must come from a real FBO probe (never glGetInternalformativ);
 *   3. the per-context capability cache.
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
 * runs wrappers from several threads, protect cap[] (or make it TLS per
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

struct MeowSnormState {
    int mode;
    int cap[8];                    /* indexed by SNORM family slot, see map table */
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

#ifdef __cplusplus
}
#endif

#endif /* MEOW_SNORM_RT_H */
