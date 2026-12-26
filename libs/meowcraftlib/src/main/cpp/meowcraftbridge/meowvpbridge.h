/* meowvpbridge.h -- state + module table + policy for the guarded
 * vertexPipelineStoresAndAtomics virtualization in libmeowvulkan.so.
 *
 * The shim owns the Vulkan structs and the real loader calls; this bridge owns
 * only the decision state:
 *   - whether guarded virtualization is requested (env / hooks),
 *   - whether the device actually reports the feature (raw query),
 *   - the shader-module table (VkShaderModule handle -> parsed SPIR-V guard),
 *   - early module rejection, pipeline-stage checks and destroy cleanup.
 *
 * No Vulkan headers, no hilog, no libc beyond C11 + pthread: testable on host.
 */
#ifndef MEOW_VP_BRIDGE_H
#define MEOW_VP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#include "meowvpguard.h"

#ifdef __cplusplus
extern "C" {
#endif

/* VkShaderStageFlagBits values (only the restricted four are inspected here). */
#define MEOW_VP_BRIDGE_STAGE_VERTEX              0x00000001u
#define MEOW_VP_BRIDGE_STAGE_TESSELLATION_CONTROL 0x00000002u
#define MEOW_VP_BRIDGE_STAGE_TESSELLATION_EVALUATION 0x00000004u
#define MEOW_VP_BRIDGE_STAGE_GEOMETRY            0x00000008u
#define MEOW_VP_BRIDGE_STAGE_RESTRICTED_MASK \
    (MEOW_VP_BRIDGE_STAGE_VERTEX | MEOW_VP_BRIDGE_STAGE_TESSELLATION_CONTROL | \
     MEOW_VP_BRIDGE_STAGE_TESSELLATION_EVALUATION | MEOW_VP_BRIDGE_STAGE_GEOMETRY)

/* Called once from the shim's init_once() after g_hooks is known.  Idempotent.
 * Reads MEOW_VK_VP_GUARD (default ON when unset/1; 0/empty disables) and
 * MEOW_VK_VP_GUARD_MODE (strict [default] | semantic | strict_reads).
 * 'detect' is intentionally not a production mode and maps to strict (never
 * lie about support while accepting actual uses).  Does NOT decide activation:
 * activation needs a device feature query. */
void meow_vp_bridge_init(int hooks_enabled);

int meow_vp_bridge_requested(void); /* env on + hooks were on */
int meow_vp_bridge_raw(void);       /* -1 unknown, 0 unsupported, 1 supported */
int meow_vp_bridge_active(void);    /* requested && raw == 0 */
const char *meow_vp_bridge_mode_name(void);

/* Record the raw device value observed by vkGetPhysicalDeviceFeatures[2].
 * Returns 1 when the shim must report vertexPipelineStoresAndAtomics=1
 * (i.e. the device lacks it and guarded virtualization is requested);
 * returns 0 on a capable device or when disabled.  The first raw query fixes
 * the decision; a later inconsistent value updates active fail-safely (raw=0
 * activates the guard; raw=1 disables it and leaves later modules untracked,
 * so restricted-stage pipelines would reject until the module is recreated).
 */
int meow_vp_bridge_feature_query(int raw);

/* Human-readable stage for logs. */
const char *meow_vp_stage_name(uint32_t stage);

/* ---- shader module lifecycle (called only while guard_active) ----------- */
typedef struct MeowVpPrepared MeowVpPrepared;

/* Parse SPIR-V and decide whether vkCreateShaderModule may proceed:
 *   0  allow (prep != NULL; pass it to commit after the real create succeeds)
 *   1  reject early (why explains; do not call the vendor compiler)
 *   2  internal/allocation failure (fail closed: reject)
 * A structurally malformed module is allowed here (prep holds a fail-closed
 * guard object); restricted-stage pipeline use is rejected at pipeline time
 * and non-restricted/compute use stays allowed. */
int meow_vp_bridge_module_prepare(const void *spv, size_t spv_size,
                                  MeowVpPrepared **out,
                                  char *why, size_t why_len);

/* Record a successfully created module handle.  Returns 0 normally, -1 if the
 * module could not be tracked (it then fails closed for restricted stages). */
int meow_vp_bridge_module_commit(MeowVpPrepared *prep, uintptr_t handle);

/* Release a prepared token after the real create failed (or was skipped). */
void meow_vp_bridge_module_discard(MeowVpPrepared *prep);

/* vkDestroyShaderModule: remove + free any guard record for the handle. */
void meow_vp_bridge_module_destroy(uintptr_t handle);

/* vkDestroyDevice: drop all remaining module records (implicit teardown). */
void meow_vp_bridge_module_clear(void);

/* vkCreateGraphicsPipelines per-stage check:
 *   0 allow, 1 reject.
 * Non-restricted stages (fragment/compute/mesh/...) always allow without a
 * table lookup.  Restricted stage with an untracked module rejects.  The
 * module table lock is held across the (immutable) guard check, so a
 * concurrent vkDestroyShaderModule cannot free the record mid-check; callers
 * still must not destroy a module while creating a pipeline that uses it
 * (Vulkan's own lifetime rule). */
int meow_vp_bridge_pipeline_stage(uintptr_t module_handle, uint32_t stage,
                                  const char *entry_name,
                                  char *why, size_t why_len);

#ifdef __cplusplus
}
#endif

#endif /* MEOW_VP_BRIDGE_H */
