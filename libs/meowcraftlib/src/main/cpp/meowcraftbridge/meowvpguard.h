/* meowvpguard.h -- production SPIR-V guard for the Vulkan
 * vertexPipelineStoresAndAtomics feature used by the meowvulkan shim.
 *
 * Integration shape (see meowvulkan.c):
 *   - at vkCreateShaderModule: copy/parse pCode while it is valid with
 *     meow_vp_module_create(), and keep the returned MeowVpModule * in the
 *     shim's shader-module table (it does not retain the caller's words);
 *   - at vkCreateGraphicsPipelines: call meow_vp_check_stage() per stage with
 *     the stage flag, entry-point name and mode (also used by compute /
 *     non-gated stages, which always allow);
 *   - at vkDestroyShaderModule: release the record with
 *     meow_vp_module_destroy().
 *   meow_vp_module_early_verdict() is an optional vkCreateShaderModule
 *   optimization; see its comment.
 *
 * Constraints: pure C11 + libc.  No Vulkan headers, no OHOS headers, no
 * external libraries, no device or UI access, no global mutable state.
 *
 * Thread safety: a MeowVpModule is immutable after meow_vp_module_create()
 * returns.  Every query function takes const MeowVpModule * and may be called
 * concurrently from any thread.  The caller owns the record's lifetime and
 * must not destroy it while another thread is using it.
 *
 * Modes (set at create time; check_stage's and early_verdict's mode should
 * match the module's create-time mode):
 *   strict        L1 + L2 (actual writes/atomics + VUID-06341 NonWritable)
 *   semantic      L1 only (actual writes/atomics; read-only storage allowed)
 *   strict_reads  strict + reject any storage read in a restricted stage
 *   detect        never reject; report would_reject + reasons (audit only)
 */
#ifndef MEOW_VP_GUARD_H
#define MEOW_VP_GUARD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MEOW_VP_MODE_STRICT = 0,       /* L1 + L2: actual writes/atomics + VUID-06341 NonWritable */
    MEOW_VP_MODE_SEMANTIC = 1,     /* L1 only: actual writes/atomics (read-only storage allowed) */
    MEOW_VP_MODE_STRICT_READS = 2, /* strict + reject any storage read in restricted stage */
    MEOW_VP_MODE_DETECT = 3        /* never reject; report would_reject + reasons (audit only) */
} MeowVpMode;

/* Returned by meow_vp_check_stage / meow_vp_module_early_verdict */
#define MEOW_VP_ALLOW  0
#define MEOW_VP_REJECT 1

/* VkShaderStageFlagBits values used by the guard (restricted set only). */
#define MEOW_VP_STAGE_VERTEX                0x00000001u
#define MEOW_VP_STAGE_TESSELLATION_CONTROL  0x00000002u
#define MEOW_VP_STAGE_TESSELLATION_EVALUATION 0x00000004u
#define MEOW_VP_STAGE_GEOMETRY              0x00000008u

typedef struct MeowVpModule MeowVpModule;

/* Parse a SPIR-V module and pre-compute, for every OpEntryPoint, whether the
 * module may be used in a stage restricted by vertexPipelineStoresAndAtomics.
 * The caller's words are NOT retained: the analysis runs inside this call, so
 * pCode may be freed by the application immediately after vkCreateShaderModule.
 * Never returns NULL unless malloc fails.  Malformed modules are represented by
 * a module object that fails closed for restricted stages (and is harmless for
 * other stages); see meow_vp_check_stage. */
MeowVpModule *meow_vp_module_create(const uint32_t *words, size_t word_count,
                                    MeowVpMode mode);

void meow_vp_module_destroy(MeowVpModule *m);

/* vkCreateGraphicsPipelines check for one shader stage:
 *   stage      VkShaderStageFlagBits
 *   entry_name VkPipelineShaderStageCreateInfo::pName (NULL treated as missing)
 * Returns MEOW_VP_ALLOW or MEOW_VP_REJECT.  If why != NULL, a human-readable
 * reason (diagnostic code + detail, e.g. "GATED_STORE: OpStore writes
 * StorageBuffer via %23 'ssbo'") is written.  In DETECT mode the return value
 * is always ALLOW and why starts with "WOULD_REJECT" when the strict check
 * would reject; *would_reject (optional) is set accordingly.
 *
 * Fail-closed for restricted stages: structural parse failure, unknown opcode,
 * module health errors, missing entry point / function, unresolved pointers
 * and gated writes/atomics reject.  Non-restricted stages (anything other than
 * Vertex/TessellationControl/TessellationEvaluation/Geometry) always allow.
 * With a NULL module record a restricted stage rejects (DETECT: allow).
 * This is the authoritative stage-aware check; correctness never depends on
 * the early verdict. */
int meow_vp_check_stage(const MeowVpModule *m, uint32_t stage,
                        const char *entry_name, MeowVpMode mode,
                        char *why, size_t why_len, int *would_reject);

/* Optional vkCreateShaderModule early-reject advice (pure optimization; it
 * avoids sending a certainly-invalid restricted-stage module to the vendor
 * compiler).  Correctness is enforced by meow_vp_check_stage at pipeline
 * creation, so this function is deliberately conservative:
 *   - returns 1 only when the module parsed cleanly (no structural parse
 *     errors, no unknown opcodes), has exactly one OpEntryPoint, that entry
 *     point is a restricted stage (Vertex/TC/TE/Geometry), and the guard would
 *     reject it;
 *   - returns 0 (defer) for structural parse errors, unknown opcodes, zero or
 *     multiple entry points, a single non-restricted entry point
 *     (Fragment/Compute/Mesh/Task/Ray), or a single clean restricted entry.
 *     The same module may still be used as Fragment/Compute or by another
 *     entry point, and malformed modules are rejected only when a restricted
 *     stage is actually requested at pipeline creation.
 * DETECT mode always returns 0.  A non-NULL `why` receives a short reason. */
int meow_vp_module_early_verdict(const MeowVpModule *m, MeowVpMode mode,
                                 char *why, size_t why_len);

/* Introspection (tests / logging): number of parsed OpEntryPoints. */
size_t meow_vp_module_entry_count(const MeowVpModule *m);
/* Returns 0 on success; fills name (do not free) and VkShaderStageFlagBits
 * (0 if the ExecutionModel has no VkShaderStageFlagBits mapping). */
int meow_vp_module_entry_info(const MeowVpModule *m, size_t idx,
                              const char **name, uint32_t *stage);

const char *meow_vp_mode_name(MeowVpMode mode);

#ifdef __cplusplus
}
#endif

#endif /* MEOW_VP_GUARD_H */
