/* meowvpbridge.c -- guarded vertexPipelineStoresAndAtomics virtualization:
 * decision state + shader-module table + policy (no Vulkan/hilog deps).
 *
 * Threading:
 *   - init() and feature queries happen during device bring-up (single thread).
 *   - module table + guard records are protected by g_lock; Iris precompiles
 *     world/gbuffer/shadow pipelines on its background executor, so
 *     vkCreateShaderModule/vkCreateGraphicsPipelines are NOT single-threaded
 *     once Iris is in the process.
 *   - MeowVpModule is immutable after parse; pipeline checks only read it.
 *
 * Failure policy: fail closed for restricted shader stages only.  An
 * untracked/malformed module is rejected for vertex/tess/geom but remains
 * usable for fragment/compute (those are not gated by this feature).
 */
#define _GNU_SOURCE
#include "meowvpbridge.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uintptr_t handle;
    MeowVpModule *mod;
} VpSlot;

struct MeowVpPrepared {
    MeowVpModule *mod;
};

static int g_inited;
static int g_requested;
static int g_raw = -1;
static int g_active;
static MeowVpMode g_mode = MEOW_VP_MODE_STRICT;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static VpSlot *g_slots;
static size_t g_nslots;
static size_t g_capslots;

static int env_on(const char *name) {
    const char *s = getenv(name);
    if (s == NULL) return 1;                 /* unset = on (project default) */
    if (s[0] == '\0' || strcmp(s, "0") == 0) return 0;
    return 1;
}

static MeowVpMode parse_mode(const char *s) {
    /* 'detect' is deliberately not a production mode: reporting the feature
     * as supported without rejecting real uses would hand UB to the driver. */
    if (s != NULL && strcmp(s, "semantic") == 0) return MEOW_VP_MODE_SEMANTIC;
    if (s != NULL && strcmp(s, "strict_reads") == 0) return MEOW_VP_MODE_STRICT_READS;
    return MEOW_VP_MODE_STRICT;
}

void meow_vp_bridge_init(int hooks_enabled) {
    if (g_inited) return;
    g_inited = 1;
    g_mode = parse_mode(getenv("MEOW_VK_VP_GUARD_MODE"));
    g_requested = hooks_enabled ? env_on("MEOW_VK_VP_GUARD") : 0;
    g_raw = -1;
    g_active = 0;
}

int meow_vp_bridge_requested(void) { return g_requested; }
int meow_vp_bridge_raw(void) { return g_raw; }
int meow_vp_bridge_active(void) { return g_active; }

const char *meow_vp_bridge_mode_name(void) {
    return meow_vp_mode_name(g_mode);
}

int meow_vp_bridge_feature_query(int raw) {
    if (!g_inited) return 0;
    int r = raw ? 1 : 0;
    if (g_raw != r) {
        g_raw = r;
        g_active = (g_requested && r == 0) ? 1 : 0;
    }
    return (g_active && r == 0) ? 1 : 0;
}

const char *meow_vp_stage_name(uint32_t stage) {
    switch (stage) {
        case MEOW_VP_BRIDGE_STAGE_VERTEX: return "vertex";
        case MEOW_VP_BRIDGE_STAGE_TESSELLATION_CONTROL: return "tess-control";
        case MEOW_VP_BRIDGE_STAGE_TESSELLATION_EVALUATION: return "tess-eval";
        case MEOW_VP_BRIDGE_STAGE_GEOMETRY: return "geometry";
        case 0x00000010u: return "fragment";
        case 0x00000020u: return "compute";
        default: return "other";
    }
}

/* ---- module table -------------------------------------------------------- */

static MeowVpModule *table_take_locked(uintptr_t handle) {
    for (size_t i = 0; i < g_nslots; i++) {
        if (g_slots[i].handle == handle) {
            MeowVpModule *m = g_slots[i].mod;
            g_slots[i] = g_slots[g_nslots - 1];
            g_nslots--;
            return m;
        }
    }
    return NULL;
}

static int table_put_locked(uintptr_t handle, MeowVpModule *mod, MeowVpModule **old_out) {
    if (old_out) *old_out = NULL;
    for (size_t i = 0; i < g_nslots; i++) {
        if (g_slots[i].handle == handle) {
            /* A handle reuse without a destroy hook reaching us should not
             * happen; replace and let the caller free the old record after
             * dropping the lock. */
            if (old_out) *old_out = g_slots[i].mod;
            g_slots[i].mod = mod;
            return 0;
        }
    }
    if (g_nslots == g_capslots) {
        size_t nc = g_capslots ? g_capslots * 2 : 32;
        VpSlot *np = (VpSlot *)realloc(g_slots, nc * sizeof(VpSlot));
        if (!np) return -1;
        g_slots = np;
        g_capslots = nc;
    }
    g_slots[g_nslots].handle = handle;
    g_slots[g_nslots].mod = mod;
    g_nslots++;
    return 0;
}

int meow_vp_bridge_module_prepare(const void *spv, size_t spv_size,
                                  MeowVpPrepared **out,
                                  char *why, size_t why_len) {
    if (out == NULL) {
        if (why && why_len) snprintf(why, why_len, "INTERNAL: out token is NULL");
        return 2;
    }
    *out = NULL;
    if (why && why_len) why[0] = '\0';
    if (!g_inited || !g_active) return 0;

    /* Any non-word-aligned / empty / null SPIR-V is represented as an empty
     * (structurally invalid) module: it is allowed through shader-module
     * creation, then fails closed for restricted pipeline stages.  Require
     * 4-byte alignment before dereferencing as uint32_t (UBSan; valid Vulkan
     * pCode is aligned; a misaligned caller is treated as malformed). */
    const uint32_t *words = NULL;
    size_t nwords = 0;
    if (spv != NULL && spv_size > 0 && (spv_size % 4u) == 0 &&
        (((uintptr_t)spv) & 3u) == 0) {
        words = (const uint32_t *)spv;
        nwords = spv_size / 4u;
    }
    MeowVpModule *m = meow_vp_module_create(words, nwords, g_mode);
    if (m == NULL) {
        if (why && why_len) snprintf(why, why_len, "OUT_OF_MEMORY: cannot allocate guard module");
        return 2;
    }

    char early_why[1024];
    early_why[0] = '\0';
    if (meow_vp_module_early_verdict(m, g_mode, early_why, sizeof(early_why))) {
        if (why && why_len) snprintf(why, why_len, "%s", early_why);
        meow_vp_module_destroy(m);
        return 1;
    }

    MeowVpPrepared *p = (MeowVpPrepared *)calloc(1, sizeof(MeowVpPrepared));
    if (p == NULL) {
        meow_vp_module_destroy(m);
        if (why && why_len) snprintf(why, why_len, "OUT_OF_MEMORY: cannot allocate prepare token");
        return 2;
    }
    p->mod = m;
    *out = p;
    return 0;
}

int meow_vp_bridge_module_commit(MeowVpPrepared *prep, uintptr_t handle) {
    if (prep == NULL) return 0;
    MeowVpModule *m = prep->mod;
    free(prep);
    if (m == NULL) return 0;
    if (!g_active || handle == 0) {
        meow_vp_module_destroy(m);
        return 0;
    }
    MeowVpModule *old = NULL;
    pthread_mutex_lock(&g_lock);
    int rc = table_put_locked(handle, m, &old);
    pthread_mutex_unlock(&g_lock);
    if (old) meow_vp_module_destroy(old);
    if (rc != 0) {
        meow_vp_module_destroy(m);
        return -1;
    }
    return 0;
}

void meow_vp_bridge_module_discard(MeowVpPrepared *prep) {
    if (prep == NULL) return;
    if (prep->mod) meow_vp_module_destroy(prep->mod);
    free(prep);
}

void meow_vp_bridge_module_destroy(uintptr_t handle) {
    if (handle == 0) return;
    pthread_mutex_lock(&g_lock);
    MeowVpModule *m = table_take_locked(handle);
    pthread_mutex_unlock(&g_lock);
    if (m) meow_vp_module_destroy(m);
}

int meow_vp_bridge_pipeline_stage(uintptr_t module_handle, uint32_t stage,
                                  const char *entry_name,
                                  char *why, size_t why_len) {
    if (why && why_len) why[0] = '\0';
    if (!g_inited || !g_active) return 0;
    if ((stage & MEOW_VP_BRIDGE_STAGE_RESTRICTED_MASK) == 0) return 0;

    /* Keep g_lock across the immutable-module check: vkDestroyShaderModule
     * may run concurrently (Iris background precompile), and dropping the
     * lock before check_stage would leave a borrowed pointer that destroy
     * could free (review P2-3).  check_stage does no locking/callbacks; this
     * serializes only the rare pipeline-creation checks. */
    pthread_mutex_lock(&g_lock);
    MeowVpModule *m = NULL;
    for (size_t i = 0; i < g_nslots; i++) {
        if (g_slots[i].handle == module_handle) {
            m = g_slots[i].mod;
            break;
        }
    }
    if (m == NULL) {
        pthread_mutex_unlock(&g_lock);
        if (why && why_len)
            snprintf(why, why_len, "MODULE_NOT_TRACKED: no guard record for shader module (guarded create hook missed?)");
        return 1;
    }
    char buf[1024];
    buf[0] = '\0';
    int would = 0;
    int r = meow_vp_check_stage(m, stage, entry_name, g_mode, buf, sizeof(buf), &would);
    if (r == MEOW_VP_REJECT) {
        /* Diagnostic for ID mismatch (e.g. Iris modules): list what entry
         * points the tracker actually holds for this handle.  Harmless on the
         * normal GATED_* paths; essential when ENTRYPOINT_NOT_FOUND appears. */
        size_t used = strlen(buf);
        if (used + 32 < sizeof(buf)) {
            used += (size_t)snprintf(buf + used, sizeof(buf) - used, "; module_entries=[");
            size_t ne = meow_vp_module_entry_count(m);
            for (size_t e = 0; e < ne && used + 80 < sizeof(buf); e++) {
                const char *en = NULL;
                uint32_t es = 0;
                if (meow_vp_module_entry_info(m, e, &en, &es) == 0)
                    used += (size_t)snprintf(buf + used, sizeof(buf) - used,
                                             "%s%s:%s", e ? "," : "", en ? en : "?",
                                             meow_vp_stage_name(es));
            }
            if (used + 8 < sizeof(buf)) snprintf(buf + used, sizeof(buf) - used, "]");
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (why && why_len) snprintf(why, why_len, "%s", buf);
    return (r == MEOW_VP_REJECT) ? 1 : 0;
}

/* Device teardown: drop every remaining module record (the application may
 * destroy a device without destroying all child shader modules explicitly). */
void meow_vp_bridge_module_clear(void) {
    pthread_mutex_lock(&g_lock);
    VpSlot *old = g_slots;
    size_t n = g_nslots;
    g_slots = NULL;
    g_nslots = 0;
    g_capslots = 0;
    pthread_mutex_unlock(&g_lock);
    if (old != NULL) {
        for (size_t i = 0; i < n; i++) meow_vp_module_destroy(old[i].mod);
        free(old);
    }
}
