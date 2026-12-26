/* vp_guard_test.c -- host-only regression test for meowvpguard.c.
 *
 * Self-contained: embedded SPIR-V vectors (vp_guard_test_vectors.h), no
 * Vulkan headers, no device, no network, no files read at runtime.  Covers the
 * vertexPipelineStoresAndAtomics guard contract used by the meowvulkan shim:
 *   - stage checks: gated writes/atomics/image writes, read-only storage
 *     (NonWritable vs unmarked), helper reachability, fragment/compute allow;
 *   - F3 early-verdict semantics: early reject only for a parse-clean single
 *     restricted entry that would be rejected; parse errors / unknown opcodes /
 *     multiple entries defer to meow_vp_check_stage, which still fails closed
 *     for restricted stages and allows non-restricted stages.
 *
 * Build/run: sh tools/vulkan/vp-guard-test/run.sh
 */
#include "meowvpguard.h"
#include "vp_guard_test_vectors.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static int g_fail;

#define VERTEX  MEOW_VP_STAGE_VERTEX
#define TESS_C  MEOW_VP_STAGE_TESSELLATION_CONTROL
#define TESS_E  MEOW_VP_STAGE_TESSELLATION_EVALUATION
#define GEOM    MEOW_VP_STAGE_GEOMETRY
#define FRAG    0x00000010u
#define COMPUTE 0x00000020u

#define VEC(name) kSpv##name, (sizeof(kSpv##name) / sizeof(kSpv##name[0]))

static void check_true(int ok, const char *what, int line)
{
    g_checks++;
    if (!ok) {
        g_fail++;
        printf("FAIL line %d: %s\n", line, what);
    }
}

#define CHECK(ok, what) check_true((ok), (what), __LINE__)

static const char *stage_label(uint32_t stage)
{
    switch (stage) {
        case VERTEX: return "Vertex";
        case TESS_C: return "TessellationControl";
        case TESS_E: return "TessellationEvaluation";
        case GEOM: return "Geometry";
        case FRAG: return "Fragment";
        case COMPUTE: return "GLCompute";
        default: return "Other";
    }
}

static MeowVpModule *must_create(const char *what, const uint32_t *words,
                                 size_t nwords, MeowVpMode mode)
{
    MeowVpModule *m = meow_vp_module_create(words, nwords, mode);
    if (!m) {
        printf("FATAL: %s: meow_vp_module_create returned NULL (mode=%s)\n",
               what, meow_vp_mode_name(mode));
        exit(2);
    }
    return m;
}

static void expect_stage(const char *what, const MeowVpModule *m,
                         uint32_t stage, const char *entry, MeowVpMode mode,
                         int expect_rc, int expect_would,
                         const char *needle1, const char *needle2)
{
    char why[2048];
    int would = -1;
    int rc = meow_vp_check_stage(m, stage, entry, mode, why, sizeof(why), &would);
    int ok = (rc == expect_rc);
    if (expect_would >= 0 && would != expect_would) ok = 0;
    if (needle1 && strstr(why, needle1) == NULL) ok = 0;
    if (needle2 && strstr(why, needle2) == NULL) ok = 0;
    g_checks++;
    if (!ok) {
        g_fail++;
        printf("FAIL %s: stage=%s(0x%x) entry=%s mode=%s: want %s/would=%d [%s|%s], "
               "got %s/would=%d :: %s\n",
               what, stage_label(stage), stage, entry ? entry : "(null)",
               meow_vp_mode_name(mode),
               expect_rc == MEOW_VP_REJECT ? "reject" : "allow", expect_would,
               needle1 ? needle1 : "", needle2 ? needle2 : "",
               rc == MEOW_VP_REJECT ? "reject" : "allow", would, why);
    }
}

static void expect_early(const char *what, const MeowVpModule *m,
                         MeowVpMode mode, int expect_reject, const char *needle)
{
    char why[512];
    why[0] = '\0';
    int got = meow_vp_module_early_verdict(m, mode, why, sizeof(why));
    int ok = (got == expect_reject) && (needle == NULL || strstr(why, needle) != NULL);
    g_checks++;
    if (!ok) {
        g_fail++;
        printf("FAIL early %s (mode=%s): want %d [%s], got %d :: %s\n",
               what, meow_vp_mode_name(mode), expect_reject, needle ? needle : "",
               got, why);
    }
}

static void expect_entry(const char *what, const MeowVpModule *m, size_t idx,
                         const char *expect_name, uint32_t expect_stage)
{
    const char *name = NULL;
    uint32_t stage = 0;
    int rc = meow_vp_module_entry_info(m, idx, &name, &stage);
    int ok = (rc == 0) && name != NULL && strcmp(name, expect_name) == 0 &&
             stage == expect_stage;
    g_checks++;
    if (!ok) {
        g_fail++;
        printf("FAIL entry %s: idx=%zu want %s/0x%x, got rc=%d name=%s stage=0x%x\n",
               what, idx, expect_name, expect_stage, rc, name ? name : "(null)", stage);
    }
}

/* ------------------------------------------------------------------------- */
/* F3 early verdict semantics                                                */
/* ------------------------------------------------------------------------- */
static void test_early_verdicts(void)
{
    static const struct {
        const char *what;
        const uint32_t *words;
        size_t nwords;
        int expect;
        const char *needle;
    } cases[] = {
        /* single restricted entry that would be rejected -> early reject */
        { "vertex ssbo store", VEC(VertexSsboStore), 1,
          "requires vertexPipelineStoresAndAtomics" },
        { "vertex ssbo atomic", VEC(VertexSsboAtomicIadd), 1,
          "requires vertexPipelineStoresAndAtomics" },
        { "vertex image write", VEC(VertexImageWrite), 1,
          "requires vertexPipelineStoresAndAtomics" },
        { "vertex helper chain store", VEC(VertexHelperChainStore), 1,
          "requires vertexPipelineStoresAndAtomics" },
        { "vertex read-only unmarked (strict L2)", VEC(VertexSsboLoadWritable), 1,
          "requires vertexPipelineStoresAndAtomics" },
        /* single clean restricted entry -> allow/defer */
        { "vertex read-only NonWritable", VEC(VertexSsboLoadNonwritable), 0,
          "is clean" },
        /* single non-restricted entry -> never early-rejected */
        { "fragment storage writes", VEC(FragmentSsboStoreAtomicImagewrite), 0,
          "not restricted" },
        { "compute storage writes", VEC(ComputeSsboStoreAtomic), 0,
          "not restricted" },
        /* F3: parse error / unknown opcode / multi-entry defer to pipeline */
        { "malformed truncated", VEC(MalformedTruncated), 0,
          "defer to pipeline creation" },
        { "unknown opcode in function", VEC(UnknownOpInFunc), 0,
          "defer to pipeline creation" },
        { "multi-entry vertex-bad fragment-clean", VEC(MultiEpVertexBadFragmentClean), 0,
          "defer to pipeline creation" },
        { "stage matrix multi-entry", VEC(StageMatrixStore), 0,
          "defer to pipeline creation" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        MeowVpModule *m = must_create(cases[i].what, cases[i].words,
                                      cases[i].nwords, MEOW_VP_MODE_STRICT);
        expect_early(cases[i].what, m, MEOW_VP_MODE_STRICT, cases[i].expect,
                     cases[i].needle);
        meow_vp_module_destroy(m);
    }

    /* The same read-only unmarked module is clean in semantic mode: early
     * advice follows the create-time mode, and correctness stays in
     * meow_vp_check_stage. */
    MeowVpModule *m = must_create("load writable semantic",
                                  VEC(VertexSsboLoadWritable),
                                  MEOW_VP_MODE_SEMANTIC);
    expect_early("load writable semantic", m, MEOW_VP_MODE_SEMANTIC, 0, "is clean");
    meow_vp_module_destroy(m);

    /* DETECT mode never returns an early reject. */
    m = must_create("store detect", VEC(VertexSsboStore), MEOW_VP_MODE_DETECT);
    expect_early("store detect", m, MEOW_VP_MODE_DETECT, 0, "detect mode: never rejects");
    meow_vp_module_destroy(m);
    m = must_create("unknown detect", VEC(UnknownOpInFunc), MEOW_VP_MODE_DETECT);
    expect_early("unknown detect", m, MEOW_VP_MODE_DETECT, 0, "detect mode: never rejects");
    meow_vp_module_destroy(m);

    /* Malformed modules defer in every non-DETECT mode. */
    m = must_create("malformed semantic", VEC(MalformedTruncated), MEOW_VP_MODE_SEMANTIC);
    expect_early("malformed semantic", m, MEOW_VP_MODE_SEMANTIC, 0,
                 "defer to pipeline creation");
    meow_vp_module_destroy(m);
}

/* ------------------------------------------------------------------------- */
/* Restricted-stage violations: store / atomic / image write / helper        */
/* ------------------------------------------------------------------------- */
static void test_vertex_violations(void)
{
    MeowVpModule *m;

    /* OpStore to StorageBuffer (vertex). */
    m = must_create("store", VEC(VertexSsboStore), MEOW_VP_MODE_STRICT);
    expect_stage("store strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("store strict null entry", m, VERTEX, NULL, MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("store strict missing entry", m, VERTEX, "nope", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("store strict tess-control entry", m, TESS_C, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1, "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("store strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("store strict compute", m, COMPUTE, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("store strict task stage", m, 0x40u, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    CHECK(meow_vp_check_stage(m, VERTEX, "main", MEOW_VP_MODE_STRICT, NULL, 0, NULL)
              == MEOW_VP_REJECT,
          "check_stage with NULL why/would_reject still rejects a gated vertex write");
    meow_vp_module_destroy(m);

    m = must_create("store semantic", VEC(VertexSsboStore), MEOW_VP_MODE_SEMANTIC);
    expect_stage("store semantic vertex", m, VERTEX, "main", MEOW_VP_MODE_SEMANTIC,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("store strict_reads", VEC(VertexSsboStore), MEOW_VP_MODE_STRICT_READS);
    expect_stage("store strict_reads vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_REJECT, 1,
                 "GATED_STORE", "READ_STORAGE_CONSERVATIVE");
    meow_vp_module_destroy(m);

    m = must_create("store detect", VEC(VertexSsboStore), MEOW_VP_MODE_DETECT);
    expect_stage("store detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "GATED_STORE");
    expect_stage("store detect fragment", m, FRAG, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    /* OpAtomicIAdd on StorageBuffer (vertex). */
    m = must_create("atomic", VEC(VertexSsboAtomicIadd), MEOW_VP_MODE_STRICT);
    expect_stage("atomic strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_ATOMIC", NULL);
    expect_stage("atomic strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("atomic semantic", VEC(VertexSsboAtomicIadd), MEOW_VP_MODE_SEMANTIC);
    expect_stage("atomic semantic vertex", m, VERTEX, "main", MEOW_VP_MODE_SEMANTIC,
                 MEOW_VP_REJECT, 1, "GATED_ATOMIC", NULL);
    meow_vp_module_destroy(m);

    m = must_create("atomic detect", VEC(VertexSsboAtomicIadd), MEOW_VP_MODE_DETECT);
    expect_stage("atomic detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "GATED_ATOMIC");
    meow_vp_module_destroy(m);

    /* OpImageWrite in a restricted stage. */
    m = must_create("image write", VEC(VertexImageWrite), MEOW_VP_MODE_STRICT);
    expect_stage("image write strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "IMAGE_WRITE", NULL);
    expect_stage("image write strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("image write semantic", VEC(VertexImageWrite), MEOW_VP_MODE_SEMANTIC);
    expect_stage("image write semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "IMAGE_WRITE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("image write detect", VEC(VertexImageWrite), MEOW_VP_MODE_DETECT);
    expect_stage("image write detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "IMAGE_WRITE");
    meow_vp_module_destroy(m);

    /* Helper chain: main -> helper1 -> helper2 writes the SSBO (indirect). */
    m = must_create("helper chain", VEC(VertexHelperChainStore), MEOW_VP_MODE_STRICT);
    expect_stage("helper chain strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("helper chain semantic", VEC(VertexHelperChainStore),
                    MEOW_VP_MODE_SEMANTIC);
    expect_stage("helper chain semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("helper chain detect", VEC(VertexHelperChainStore), MEOW_VP_MODE_DETECT);
    expect_stage("helper chain detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "GATED_STORE");
    meow_vp_module_destroy(m);
}

/* ------------------------------------------------------------------------- */
/* Read-only storage: NonWritable (allow) vs unmarked (strict L2 reject)     */
/* ------------------------------------------------------------------------- */
static void test_readonly_storage(void)
{
    MeowVpModule *m;

    m = must_create("readonly nw", VEC(VertexSsboLoadNonwritable), MEOW_VP_MODE_STRICT);
    expect_stage("readonly nw strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, NULL, NULL);
    expect_stage("readonly nw strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly nw semantic", VEC(VertexSsboLoadNonwritable),
                    MEOW_VP_MODE_SEMANTIC);
    expect_stage("readonly nw semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_ALLOW, 0, NULL, NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly nw strict_reads", VEC(VertexSsboLoadNonwritable),
                    MEOW_VP_MODE_STRICT_READS);
    expect_stage("readonly nw strict_reads vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_REJECT, 1,
                 "READ_STORAGE_CONSERVATIVE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly nw detect", VEC(VertexSsboLoadNonwritable),
                    MEOW_VP_MODE_DETECT);
    expect_stage("readonly nw detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 0, NULL, NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly writable", VEC(VertexSsboLoadWritable), MEOW_VP_MODE_STRICT);
    expect_stage("readonly writable strict vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1,
                 "VAR_NOT_NONWRITABLE", "VUID-RuntimeSpirv-NonWritable-06341");
    meow_vp_module_destroy(m);

    m = must_create("readonly writable semantic", VEC(VertexSsboLoadWritable),
                    MEOW_VP_MODE_SEMANTIC);
    expect_stage("readonly writable semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_ALLOW, 0, NULL, NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly writable strict_reads", VEC(VertexSsboLoadWritable),
                    MEOW_VP_MODE_STRICT_READS);
    expect_stage("readonly writable strict_reads vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_REJECT, 1,
                 "READ_STORAGE_CONSERVATIVE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("readonly writable detect", VEC(VertexSsboLoadWritable),
                    MEOW_VP_MODE_DETECT);
    expect_stage("readonly writable detect vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_DETECT, MEOW_VP_ALLOW, 1,
                 "WOULD_REJECT", "VAR_NOT_NONWRITABLE");
    meow_vp_module_destroy(m);
}

/* ------------------------------------------------------------------------- */
/* Fragment / compute are never gated by this feature                        */
/* ------------------------------------------------------------------------- */
static void test_non_restricted(void)
{
    MeowVpModule *m;

    m = must_create("fragment", VEC(FragmentSsboStoreAtomicImagewrite),
                    MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 1, "fragment module has 1 entry");
    expect_entry("fragment entry", m, 0, "main", FRAG);
    expect_stage("fragment strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("fragment strict vertex (not found)", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1,
                 "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("fragment strict_reads fragment", m, FRAG, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("fragment detect", VEC(FragmentSsboStoreAtomicImagewrite),
                    MEOW_VP_MODE_DETECT);
    expect_stage("fragment detect fragment", m, FRAG, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("compute", VEC(ComputeSsboStoreAtomic), MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 1, "compute module has 1 entry");
    expect_entry("compute entry", m, 0, "main", COMPUTE);
    expect_stage("compute strict compute", m, COMPUTE, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("compute strict vertex (not found)", m, VERTEX, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1,
                 "ENTRYPOINT_NOT_FOUND", NULL);
    meow_vp_module_destroy(m);

    m = must_create("stage matrix", VEC(StageMatrixStore), MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 6, "stage matrix has 6 entries");
    expect_stage("matrix strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix strict tess-control", m, TESS_C, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix strict tess-eval", m, TESS_E, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix strict geometry", m, GEOM, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("matrix strict compute", m, COMPUTE, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("stage matrix semantic", VEC(StageMatrixStore), MEOW_VP_MODE_SEMANTIC);
    expect_stage("matrix semantic tess-control", m, TESS_C, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix semantic geometry", m, GEOM, "main", MEOW_VP_MODE_SEMANTIC,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix semantic fragment", m, FRAG, "main", MEOW_VP_MODE_SEMANTIC,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("stage matrix strict_reads", VEC(StageMatrixStore),
                    MEOW_VP_MODE_STRICT_READS);
    expect_stage("matrix strict_reads tess-eval", m, TESS_E, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("matrix strict_reads geometry", m, GEOM, "main",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    meow_vp_module_destroy(m);

    m = must_create("stage matrix detect", VEC(StageMatrixStore), MEOW_VP_MODE_DETECT);
    expect_stage("matrix detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "GATED_STORE");
    expect_stage("matrix detect fragment", m, FRAG, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);
}

/* ------------------------------------------------------------------------- */
/* F3: malformed / unknown / multi-entry deferred modules still fail closed  */
/* ------------------------------------------------------------------------- */
static void test_deferred_modules(void)
{
    MeowVpModule *m;

    /* Truncated single-entry module: early allows/defer, restricted stage
     * rejects fail-closed, non-restricted stage allows. */
    m = must_create("malformed truncated", VEC(MalformedTruncated), MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 1,
          "truncated module still exposes its parsed single entry");
    expect_entry("truncated entry", m, 0, "main", VERTEX);
    expect_early("truncated strict", m, MEOW_VP_MODE_STRICT, 0,
                 "defer to pipeline creation");
    expect_stage("truncated strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "MODULE_INVALID", NULL);
    expect_stage("truncated strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("malformed semantic", VEC(MalformedTruncated), MEOW_VP_MODE_SEMANTIC);
    expect_stage("truncated semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "MODULE_INVALID", NULL);
    meow_vp_module_destroy(m);

    m = must_create("malformed detect", VEC(MalformedTruncated), MEOW_VP_MODE_DETECT);
    expect_stage("truncated detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "MODULE_INVALID");
    expect_stage("truncated detect fragment", m, FRAG, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    /* Unknown opcode inside the restricted function: defer early, reject at
     * pipeline time with UNKNOWN_OP; fragment remains allowed. */
    m = must_create("unknown op", VEC(UnknownOpInFunc), MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 1, "unknown-op module has 1 entry");
    expect_early("unknown strict", m, MEOW_VP_MODE_STRICT, 0,
                 "defer to pipeline creation");
    expect_stage("unknown strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "UNKNOWN_OP", NULL);
    expect_stage("unknown strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("unknown semantic", VEC(UnknownOpInFunc), MEOW_VP_MODE_SEMANTIC);
    expect_stage("unknown semantic vertex", m, VERTEX, "main",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "UNKNOWN_OP", NULL);
    meow_vp_module_destroy(m);

    m = must_create("unknown detect", VEC(UnknownOpInFunc), MEOW_VP_MODE_DETECT);
    expect_stage("unknown detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "WOULD_REJECT", "UNKNOWN_OP");
    meow_vp_module_destroy(m);

    /* Two entries: bad Vertex "vbad" + clean Fragment "fclean".  Early defers;
     * stage+entry matching keeps the clean fragment allowed and the bad vertex
     * rejected. */
    m = must_create("multi-entry", VEC(MultiEpVertexBadFragmentClean),
                    MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 2, "multi-entry module has 2 entries");
    expect_entry("multi entry 0", m, 0, "vbad", VERTEX);
    expect_entry("multi entry 1", m, 1, "fclean", FRAG);
    CHECK(meow_vp_module_entry_info(m, 2, NULL, NULL) < 0,
          "entry_info out of range returns -1");
    CHECK(meow_vp_module_entry_info(m, 0, NULL, NULL) == 0,
          "entry_info accepts NULL name/stage outputs");
    expect_early("multi strict", m, MEOW_VP_MODE_STRICT, 0,
                 "defer to pipeline creation");
    expect_stage("multi strict vertex vbad", m, VERTEX, "vbad", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("multi strict vertex fclean (not found)", m, VERTEX, "fclean",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1,
                 "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("multi strict fragment fclean", m, FRAG, "fclean",
                 MEOW_VP_MODE_STRICT, MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("multi strict fragment vbad (non-restricted)", m, FRAG, "vbad",
                 MEOW_VP_MODE_STRICT, MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("multi strict tess-control vbad (not found)", m, TESS_C, "vbad",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1,
                 "ENTRYPOINT_NOT_FOUND", NULL);
    expect_stage("multi strict_reads fragment fclean", m, FRAG, "fclean",
                 MEOW_VP_MODE_STRICT_READS, MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("multi-entry semantic", VEC(MultiEpVertexBadFragmentClean),
                    MEOW_VP_MODE_SEMANTIC);
    expect_stage("multi semantic vertex vbad", m, VERTEX, "vbad",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_REJECT, 1, "GATED_STORE", NULL);
    expect_stage("multi semantic fragment fclean", m, FRAG, "fclean",
                 MEOW_VP_MODE_SEMANTIC, MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    /* A module with a single non-restricted entry is never early-rejected even
     * though it parses cleanly and writes storage. */
    m = must_create("fragment lower", VEC(FragmentSsboStoreAtomicImagewrite),
                    MEOW_VP_MODE_STRICT);
    expect_early("fragment lower", m, MEOW_VP_MODE_STRICT, 0, "not restricted");
    meow_vp_module_destroy(m);
}

/* ------------------------------------------------------------------------- */
/* API edge cases: empty / NULL module, entry introspection, mode names      */
/* ------------------------------------------------------------------------- */
static void test_api_edges(void)
{
    char why[256];

    CHECK(strcmp(meow_vp_mode_name(MEOW_VP_MODE_STRICT), "strict") == 0,
          "mode name strict");
    CHECK(strcmp(meow_vp_mode_name(MEOW_VP_MODE_SEMANTIC), "semantic") == 0,
          "mode name semantic");
    CHECK(strcmp(meow_vp_mode_name(MEOW_VP_MODE_STRICT_READS), "strict_reads") == 0,
          "mode name strict_reads");
    CHECK(strcmp(meow_vp_mode_name(MEOW_VP_MODE_DETECT), "detect") == 0,
          "mode name detect");
    CHECK(strcmp(meow_vp_mode_name((MeowVpMode)99), "unknown") == 0,
          "mode name unknown");

    CHECK(meow_vp_module_entry_count(NULL) == 0, "entry_count(NULL) is 0");
    CHECK(meow_vp_module_entry_info(NULL, 0, NULL, NULL) < 0,
          "entry_info(NULL) is an error");
    why[0] = '\0';
    CHECK(meow_vp_module_early_verdict(NULL, MEOW_VP_MODE_STRICT, why, sizeof(why)) == 0,
          "early_verdict(NULL) returns 0");
    CHECK(strcmp(why, "no module") == 0, "early_verdict(NULL) reason is 'no module'");
    meow_vp_module_destroy(NULL);

    /* No module record: restricted stage fails closed; non-restricted allows. */
    expect_stage("null module strict vertex", NULL, VERTEX, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_REJECT, 1, "MODULE_INVALID", NULL);
    expect_stage("null module strict fragment", NULL, FRAG, "main",
                 MEOW_VP_MODE_STRICT, MEOW_VP_ALLOW, 0, "not gated", NULL);
    expect_stage("null module detect vertex", NULL, VERTEX, "main",
                 MEOW_VP_MODE_DETECT, MEOW_VP_ALLOW, 1, "MODULE_INVALID", NULL);
    expect_stage("null module detect fragment", NULL, FRAG, "main",
                 MEOW_VP_MODE_DETECT, MEOW_VP_ALLOW, 0, "not gated", NULL);

    /* Empty input: parse failure, deferred early, fail-closed restricted stage. */
    MeowVpModule *m = must_create("empty", NULL, 0, MEOW_VP_MODE_STRICT);
    CHECK(meow_vp_module_entry_count(m) == 0, "empty module has 0 entries");
    expect_early("empty strict", m, MEOW_VP_MODE_STRICT, 0,
                 "defer to pipeline creation");
    expect_stage("empty strict vertex", m, VERTEX, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_REJECT, 1, "MODULE_INVALID", NULL);
    expect_stage("empty strict fragment", m, FRAG, "main", MEOW_VP_MODE_STRICT,
                 MEOW_VP_ALLOW, 0, "not gated", NULL);
    meow_vp_module_destroy(m);

    m = must_create("empty detect", NULL, 0, MEOW_VP_MODE_DETECT);
    expect_stage("empty detect vertex", m, VERTEX, "main", MEOW_VP_MODE_DETECT,
                 MEOW_VP_ALLOW, 1, "MODULE_INVALID", "ENTRYPOINT_NOT_FOUND");
    meow_vp_module_destroy(m);
}

int main(void)
{
    test_early_verdicts();
    test_vertex_violations();
    test_readonly_storage();
    test_non_restricted();
    test_deferred_modules();
    test_api_edges();

    printf("vp_guard host test: %d checks, %d fail\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
