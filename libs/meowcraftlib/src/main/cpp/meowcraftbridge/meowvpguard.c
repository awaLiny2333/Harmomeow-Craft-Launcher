/* meowvpguard.c -- SPIR-V guard for the Vulkan
 * vertexPipelineStoresAndAtomics feature used by the meowvulkan shim.
 *
 * Source: production port of the research vp-guard SPIR-V guard.  The SPIR-V
 * opcode/enum tables live in meowvpguard_tables.h (generated from the
 * SPIRV-Headers spirv.core.grammar.json, SPIR-V 1.0..1.6).  Pure C11 + libc:
 * no Vulkan headers, no OHOS headers, no external libraries, no device,
 * network or UI access.  The shim creates one MeowVpModule per VkShaderModule
 * at vkCreateShaderModule (the caller's words are parsed immediately and not
 * retained), calls meow_vp_check_stage at vkCreateGraphicsPipelines, and
 * destroys the record at vkDestroyShaderModule.
 *
 * Thread safety: a MeowVpModule is immutable once meow_vp_module_create
 * returns and may be read concurrently from any thread (all query functions
 * take const MeowVpModule *).  The guard has no global mutable state.  The
 * caller owns the module record's lifetime and must serialize
 * create/destroy/use of that same record.
 *
 * Fail-closed policy (restricted stages only: Vertex / TessellationControl /
 * TessellationEvaluation / Geometry):
 *   - structural SPIR-V parse error / unsupported version / bad header
 *   - any opcode unknown to the generated SPIR-V 1.6 table
 *   - no Shader capability, or Kernel / Linkage capability, or bad addressing /
 *     memory model
 *   - unknown/missing called function, untyped/raw/indirect/generic pointers
 *   - actual store/atomic to gated memory (L1)
 *   - (strict modes) storage variables not decorated NonWritable (L2)
 * Other stages (Fragment / GLCompute / Mesh / Task / Ray) are never rejected:
 * vertexPipelineStoresAndAtomics does not gate them.
 *
 * The early verdict returned at vkCreateShaderModule is only an optimization:
 * it avoids handing a certainly-invalid restricted-stage shader to the vendor
 * compiler.  Correctness is enforced at pipeline time by meow_vp_check_stage,
 * which sees the actual stage and entry point.  Modules with structural parse
 * errors, unknown opcodes or multiple entry points are always deferred to that
 * pipeline-time check so non-restricted uses of the same module stay allowed.
 */
#include "meowvpguard.h"
#include "meowvpguard_tables.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- SPIR-V enum values used by the guard (subset of the grammar) -------- */
enum {
    SC_UNIFORMCONSTANT = 0,
    SC_INPUT = 1,
    SC_UNIFORM = 2,
    SC_OUTPUT = 3,
    SC_WORKGROUP = 4,
    SC_PRIVATE = 6,
    SC_FUNCTION = 7,
    SC_PUSHCONSTANT = 9,
    SC_IMAGE = 11,
    SC_STORAGEBUFFER = 12,
    SC_PHYSICALSTORAGEBUFFER = 5349,
    SC_TASKPAYLOADWORKGROUPEXT = 5402,
};

enum {
    EM_VERTEX = 0,
    EM_TC = 1,
    EM_TE = 2,
    EM_GEOMETRY = 3,
    EM_FRAGMENT = 4,
    EM_GLCOMPUTE = 5,
    EM_KERNEL = 6,
};

enum {
    DEC_BLOCK = 2,
    DEC_BUFFERBLOCK = 3,
    DEC_NONWRITABLE = 24,
};

enum {
    CAP_SHADER = 1,
    CAP_LINKAGE = 5,
    CAP_KERNEL = 6,
};

enum {
    ADDR_LOGICAL = 0,
    ADDR_PSB64 = 5348,
};

enum {
    MM_GLSL450 = 1,
    MM_VULKAN = 3,
};

enum {
    DIM_BUFFER = 5,
    DIM_SUBPASSDATA = 6,
};

#define DM_NONWRITABLE 1u
#define DM_BLOCK       2u
#define DM_BUFFERBLOCK 4u

/* max diagnostics collected per entry point */
#define VP_MAX_DIAG 16
#define VP_WHY_LEN 1400

/* ------------------------------------------------------------------------- */
/* small utilities                                                           */
/* ------------------------------------------------------------------------- */
typedef struct {
    char buf[VP_WHY_LEN];
    size_t len;
    int n;
} Why;

static void why_init(Why *y) { y->buf[0] = '\0'; y->len = 0; y->n = 0; }

static void why_add(Why *y, const char *code, const char *fmt, ...)
{
    if (y->n >= VP_MAX_DIAG || y->len >= sizeof(y->buf) - 8) return;
    char tmp[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    int k = snprintf(y->buf + y->len, sizeof(y->buf) - y->len, "%s%s: %s",
                     y->len ? "; " : "", code, tmp);
    if (k > 0) {
        size_t add = (size_t)k;
        if (add >= sizeof(y->buf) - y->len) add = sizeof(y->buf) - y->len - 1;
        y->len += add;
    }
    y->n++;
}

static const char *sc_name(int sc)
{
    switch (sc) {
        case SC_UNIFORMCONSTANT: return "UniformConstant";
        case SC_INPUT: return "Input";
        case SC_UNIFORM: return "Uniform";
        case SC_OUTPUT: return "Output";
        case SC_WORKGROUP: return "Workgroup";
        case 5: return "CrossWorkgroup";
        case SC_PRIVATE: return "Private";
        case SC_FUNCTION: return "Function";
        case 8: return "Generic";
        case SC_PUSHCONSTANT: return "PushConstant";
        case 10: return "AtomicCounter";
        case SC_IMAGE: return "Image";
        case SC_STORAGEBUFFER: return "StorageBuffer";
        case SC_PHYSICALSTORAGEBUFFER: return "PhysicalStorageBuffer";
        case SC_TASKPAYLOADWORKGROUPEXT: return "TaskPayloadWorkgroupEXT";
        default: return "StorageClass_other";
    }
}

static const char *em_name(uint32_t em)
{
    switch (em) {
        case EM_VERTEX: return "Vertex";
        case EM_TC: return "TessellationControl";
        case EM_TE: return "TessellationEvaluation";
        case EM_GEOMETRY: return "Geometry";
        case EM_FRAGMENT: return "Fragment";
        case EM_GLCOMPUTE: return "GLCompute";
        case EM_KERNEL: return "Kernel";
        case 5267: return "TaskNV";
        case 5268: return "MeshNV";
        case 5313: return "RayGenerationKHR";
        case 5314: return "IntersectionKHR";
        case 5315: return "AnyHitKHR";
        case 5316: return "ClosestHitKHR";
        case 5317: return "MissKHR";
        case 5318: return "CallableKHR";
        case 5364: return "TaskEXT";
        case 5365: return "MeshEXT";
        default: return "ExecutionModel_other";
    }
}

static int is_restricted_model(uint32_t em)
{
    return em == EM_VERTEX || em == EM_TC || em == EM_TE || em == EM_GEOMETRY;
}

static int stage_to_model(uint32_t stage)
{
    switch (stage) {
        case MEOW_VP_STAGE_VERTEX: return EM_VERTEX;
        case MEOW_VP_STAGE_TESSELLATION_CONTROL: return EM_TC;
        case MEOW_VP_STAGE_TESSELLATION_EVALUATION: return EM_TE;
        case MEOW_VP_STAGE_GEOMETRY: return EM_GEOMETRY;
        default: return -1;
    }
}

static uint32_t model_to_stage(uint32_t em)
{
    switch (em) {
        case EM_VERTEX: return MEOW_VP_STAGE_VERTEX;
        case EM_TC: return MEOW_VP_STAGE_TESSELLATION_CONTROL;
        case EM_TE: return MEOW_VP_STAGE_TESSELLATION_EVALUATION;
        case EM_GEOMETRY: return MEOW_VP_STAGE_GEOMETRY;
        case EM_FRAGMENT: return 0x10u;
        case EM_GLCOMPUTE: return 0x20u;
        case 5267: return 0x40u;
        case 5268: return 0x80u;
        case 5364: return 0x8000u;
        case 5365: return 0x10000u;
        default: return 0u;
    }
}

/* ---- opcode classification (same sets as vp_guard.py) -------------------- */
static int is_atomic_op(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpAtomicLoad:
        case SPV_OP_OpAtomicStore:
        case SPV_OP_OpAtomicExchange:
        case SPV_OP_OpAtomicCompareExchange:
        case SPV_OP_OpAtomicCompareExchangeWeak:
        case SPV_OP_OpAtomicIIncrement:
        case SPV_OP_OpAtomicIDecrement:
        case SPV_OP_OpAtomicIAdd:
        case SPV_OP_OpAtomicISub:
        case SPV_OP_OpAtomicSMin:
        case SPV_OP_OpAtomicUMin:
        case SPV_OP_OpAtomicSMax:
        case SPV_OP_OpAtomicUMax:
        case SPV_OP_OpAtomicAnd:
        case SPV_OP_OpAtomicOr:
        case SPV_OP_OpAtomicXor:
        case SPV_OP_OpAtomicFlagTestAndSet:
        case SPV_OP_OpAtomicFlagClear:
        case SPV_OP_OpAtomicFMinEXT:
        case SPV_OP_OpAtomicFMaxEXT:
        case SPV_OP_OpAtomicFAddEXT:
            return 1;
        default:
            return 0;
    }
}

static int atomic_has_result(uint32_t op)
{
    return op != SPV_OP_OpAtomicStore && op != SPV_OP_OpAtomicFlagClear;
}

static int is_store_like(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpStore:
        case SPV_OP_OpCopyMemory:
        case SPV_OP_OpCopyMemorySized:
        case SPV_OP_OpCooperativeMatrixStoreKHR:
        case SPV_OP_OpCooperativeMatrixStoreNV:
        case SPV_OP_OpCooperativeVectorStoreNV:
        case SPV_OP_OpCooperativeMatrixStoreTensorNV:
            return 1;
        default:
            return 0;
    }
}

static int is_unconditional_write(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpImageWrite:
        case SPV_OP_OpSubgroupBlockWriteINTEL:
        case SPV_OP_OpSubgroupImageBlockWriteINTEL:
        case SPV_OP_OpSubgroupImageMediaBlockWriteINTEL:
        case SPV_OP_OpImageVectorWriteQCOM:
        case SPV_OP_OpTensorWriteARM:
        case SPV_OP_OpWritePipe:
        case SPV_OP_OpReservedWritePipe:
        case SPV_OP_OpReserveWritePipePackets:
        case SPV_OP_OpCommitWritePipe:
        case SPV_OP_OpGroupReserveWritePipePackets:
        case SPV_OP_OpGroupCommitWritePipe:
        case SPV_OP_OpWritePipeBlockingALTERA:
        /* newer / other extension writers (not available on this device) */
        case SPV_OP_OpCooperativeVectorOuterProductAccumulateNV:
        case SPV_OP_OpCooperativeVectorReduceSumAccumulateNV:
        case SPV_OP_OpCooperativeVectorMatrixAccumulateEXT:
        case SPV_OP_OpRestoreMemoryINTEL:
        case SPV_OP_OpSubgroup2DBlockStoreINTEL:
        case SPV_OP_OpPredicatedStoreINTEL:
            return 1;
        default:
            return 0;
    }
}

static int is_unsafe_pointer_op(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpUntypedVariableKHR:
        case SPV_OP_OpUntypedAccessChainKHR:
        case SPV_OP_OpUntypedInBoundsAccessChainKHR:
        case SPV_OP_OpUntypedPtrAccessChainKHR:
        case SPV_OP_OpUntypedInBoundsPtrAccessChainKHR:
        case SPV_OP_OpUntypedImageTexelPointerEXT:
        case SPV_OP_OpRawAccessChainNV:
        case SPV_OP_OpBufferPointerEXT:
        case SPV_OP_OpFunctionPointerCallINTEL:
        case SPV_OP_OpPtrCastToGeneric:
        case SPV_OP_OpGenericCastToPtr:
        case SPV_OP_OpGenericCastToPtrExplicit:
        case SPV_OP_OpPtrCastToCrossWorkgroupALTERA:
        /* extension memory ops whose pointer/tensor storage class cannot be resolved */
        case SPV_OP_OpTensorReadARM:
        case SPV_OP_OpCooperativeVectorLoadNV:
        case SPV_OP_OpCooperativeMatrixLoadTensorNV:
        case SPV_OP_OpCooperativeVectorMatrixLoadEXT:
        case SPV_OP_OpSubgroup2DBlockLoadINTEL:
        case SPV_OP_OpSubgroup2DBlockLoadTransformINTEL:
        case SPV_OP_OpSubgroup2DBlockLoadTransposeINTEL:
        case SPV_OP_OpSubgroup2DBlockPrefetchINTEL:
        case SPV_OP_OpPredicatedLoadINTEL:
            return 1;
        default:
            return 0;
    }
}

static int is_access_chain(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpAccessChain:
        case SPV_OP_OpInBoundsAccessChain:
        case SPV_OP_OpPtrAccessChain:
        case SPV_OP_OpInBoundsPtrAccessChain:
            return 1;
        default:
            return 0;
    }
}

static int is_image_query(uint32_t op)
{
    switch (op) {
        case SPV_OP_OpImageQuerySize:
        case SPV_OP_OpImageQuerySizeLod:
        case SPV_OP_OpImageQueryLod:
        case SPV_OP_OpImageQueryLevels:
        case SPV_OP_OpImageQuerySamples:
        case SPV_OP_OpImageQueryFormat:
        case SPV_OP_OpImageQueryOrder:
            return 1;
        default:
            return 0;
    }
}

static int is_gated_store_class(int sc)
{
    return sc == SC_STORAGEBUFFER || sc == SC_PHYSICALSTORAGEBUFFER ||
           sc == SC_IMAGE || sc == SC_UNIFORM;
}

static int is_allowed_atomic_class(int sc)
{
    return sc == SC_WORKGROUP || sc == SC_TASKPAYLOADWORKGROUPEXT;
}

/* ------------------------------------------------------------------------- */
/* parse context                                                             */
/* ------------------------------------------------------------------------- */
typedef struct { uint32_t id, type; } VpParam;

typedef struct {
    uint32_t id, type_id;
    uint32_t start, end;      /* range in ctx->insts [start,end), excluding OpFunctionEnd */
    VpParam *params; uint32_t n_params, cap_params;
    uint32_t *ret_vals; uint32_t n_ret, cap_ret;
} VpFn;

typedef struct {
    uint32_t id;
    uint32_t *members; uint32_t n_members, cap_members;
} VpStruct;

typedef struct {
    uint32_t model, func;
    char *name;
    uint32_t *iface; uint32_t n_iface;
    int restricted;
    int would_reject;
    char why[VP_WHY_LEN];
} VpEntry;

typedef struct { uint32_t sid, member; } VpMemberNonw;
typedef struct { uint32_t grp, target; } VpGroupTarget;
typedef struct { uint32_t grp, sid, member; } VpGroupMember;

typedef struct {
    const uint32_t *w;
    size_t n;
    uint32_t bound;
    int parse_failed;
    char errs[4][200];
    int n_errs;
    int n_unknown;
    uint32_t first_unknown_op, first_unknown_off;
    int has_memmodel;
    uint32_t addr, mm;
    int caps_shader, caps_kernel, caps_linkage;

    int32_t *val_type, *def_inst, *ptr_sc, *ptr_pointee, *fwd_sc;
    int32_t *arr_elem, *img_sampled, *img_dim;
    int32_t *var_type, *var_sc;
    uint8_t *var_decor, *type_decor, *tensor_type;
    int32_t *struct_idx;
    uint8_t *defined_type;
    int32_t *func_of;
    uint8_t *is_group, *group_decor;
    int32_t *name_off;
    int32_t *param_fn, *param_idx;

    uint32_t *insts; size_t n_inst, cap_inst;
    VpFn *fns; size_t n_fn, cap_fn;
    VpStruct *structs; size_t n_struct, cap_struct;
    VpEntry *eps; size_t n_ep, cap_ep;
    VpMemberNonw *mnonw; size_t n_mnonw, cap_mnonw;
    VpGroupTarget *gt; size_t n_gt, cap_gt;
    VpGroupMember *gm; size_t n_gm, cap_gm;
    uint32_t *unknowns; size_t n_unk, cap_unk;
} Ctx;

static void add_err(Ctx *c, const char *fmt, ...)
{
    c->parse_failed = 1;
    if (c->n_errs >= 4) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->errs[c->n_errs], sizeof(c->errs[c->n_errs]), fmt, ap);
    va_end(ap);
    c->n_errs++;
}

static int id_ok(const Ctx *c, uint32_t id) { return id < c->bound; }

#define GROW(arr, n, cap, type)                                                \
    do {                                                                       \
        if ((n) >= (cap)) {                                                    \
            size_t ncap = (cap) ? (cap) * 2 : 16;                              \
            type *np = (type *)realloc((arr), ncap * sizeof(type));            \
            if (!np) return -1;                                                \
            (arr) = np;                                                        \
            (cap) = ncap;                                                      \
        }                                                                      \
    } while (0)

static int add_inst(Ctx *c, uint32_t off)
{
    GROW(c->insts, c->n_inst, c->cap_inst, uint32_t);
    c->insts[c->n_inst++] = off;
    return 0;
}

static int add_unknown(Ctx *c, uint32_t off, uint32_t op)
{
    if (c->n_unknown == 0) { c->first_unknown_off = off; c->first_unknown_op = op; }
    c->n_unknown++;
    GROW(c->unknowns, c->n_unk, c->cap_unk, uint32_t);
    c->unknowns[c->n_unk++] = op;
    return 0;
}

static int add_fn(Ctx *c, uint32_t id, uint32_t type_id, uint32_t start)
{
    GROW(c->fns, c->n_fn, c->cap_fn, VpFn);
    VpFn *f = &c->fns[c->n_fn];
    memset(f, 0, sizeof(*f));
    f->id = id; f->type_id = type_id; f->start = start; f->end = start;
    c->n_fn++;
    if (id_ok(c, id)) c->func_of[id] = (int32_t)(c->n_fn - 1);
    return (int)(c->n_fn - 1);
}

static int add_struct(Ctx *c, uint32_t id, const uint32_t *members, uint32_t n)
{
    GROW(c->structs, c->n_struct, c->cap_struct, VpStruct);
    VpStruct *s = &c->structs[c->n_struct];
    memset(s, 0, sizeof(*s));
    s->id = id;
    if (n) {
        s->members = (uint32_t *)malloc(n * sizeof(uint32_t));
        if (!s->members) return -1;
        memcpy(s->members, members, n * sizeof(uint32_t));
        s->n_members = n;
        s->cap_members = n;
    }
    c->n_struct++;
    if (id_ok(c, id)) c->struct_idx[id] = (int32_t)(c->n_struct - 1);
    return 0;
}

static int add_mnonw(Ctx *c, uint32_t sid, uint32_t member)
{
    for (size_t i = 0; i < c->n_mnonw; i++)
        if (c->mnonw[i].sid == sid && c->mnonw[i].member == member) return 0;
    GROW(c->mnonw, c->n_mnonw, c->cap_mnonw, VpMemberNonw);
    c->mnonw[c->n_mnonw].sid = sid;
    c->mnonw[c->n_mnonw].member = member;
    c->n_mnonw++;
    return 0;
}

static int add_param(Ctx *c, VpFn *f, uint32_t id, uint32_t type)
{
    GROW(f->params, f->n_params, f->cap_params, VpParam);
    f->params[f->n_params].id = id;
    f->params[f->n_params].type = type;
    if (id_ok(c, id)) {
        c->param_fn[id] = (int32_t)(f - c->fns);
        c->param_idx[id] = (int32_t)(f->n_params);
    }
    f->n_params++;
    return 0;
}

static int add_ret(Ctx *c, VpFn *f, uint32_t val)
{
    (void)c;
    GROW(f->ret_vals, f->n_ret, f->cap_ret, uint32_t);
    f->ret_vals[f->n_ret++] = val;
    return 0;
}

static void apply_decor(Ctx *c, uint32_t target, uint32_t mask)
{
    if (!mask || !id_ok(c, target)) return;
    c->var_decor[target] |= (uint8_t)mask;
    c->type_decor[target] |= (uint8_t)mask;
}

/* read a LiteralString starting at word index `start`; returns word index
 * after the string (the word containing the NUL), or 0 on error.  On little
 * endian hosts the bytes of the words are the SPIR-V string bytes. */
static size_t read_str_next(const Ctx *c, size_t start, size_t end)
{
    if (end > c->n) end = c->n;
    for (size_t i = start; i < end; i++) {
        uint32_t x = c->w[i];
        if ((x & 0xFFu) == 0 || (x & 0xFF00u) == 0 || (x & 0xFF0000u) == 0 ||
            (x & 0xFF000000u) == 0)
            return i + 1;
    }
    return 0;
}

static char *read_str_dup(const Ctx *c, size_t start, size_t end)
{
    size_t nxt = read_str_next(c, start, end);
    if (nxt == 0 || nxt > end) return NULL;
    size_t maxbytes = (nxt - start) * 4;
    char *s = (char *)malloc(maxbytes + 1);
    if (!s) return NULL;
    memcpy(s, c->w + start, maxbytes);
    s[maxbytes] = '\0';
    return s;
}

/* ------------------------------------------------------------------------- */
/* parse                                                                     */
/* ------------------------------------------------------------------------- */
static int parse_module(Ctx *c, const uint32_t *words, size_t n)
{
    int rc = 0;
    memset(c, 0, sizeof(*c));
    c->w = words;
    c->n = n;

    if (n < 5) { add_err(c, "shorter than the 5-word SPIR-V header"); return 0; }
    if (words[0] != SPV_MAGIC) {
        add_err(c, "bad magic 0x%08x (expected 0x%08x)", words[0], SPV_MAGIC);
        return 0;
    }
    c->bound = words[3];
    {
        uint32_t ver = words[1];
        uint32_t major = (ver >> 16) & 0xFFu, minor = (ver >> 8) & 0xFFu;
        if (major != 1 || minor > 6) {
            add_err(c, "unsupported SPIR-V version %u.%u (table covers 1.0..1.6)", major, minor);
        }
    }
    if (c->bound == 0 || c->bound > 1000000u || (uint64_t)c->bound > (uint64_t)n * 8 + 1024) {
        add_err(c, "unreasonable header bound %u (words=%zu)", c->bound, n);
        c->bound = 1; /* allow safe empty arrays; parse loop still runs but ids are invalid */
        c->parse_failed = 1;
    }
    uint32_t B = c->bound;
#define ALLOC_I32(name) do {                                                   \
        c->name = (int32_t *)malloc((size_t)B * sizeof(int32_t));              \
        if (!c->name) { rc = -1; goto fail; }                                  \
        for (uint32_t _i = 0; _i < B; _i++) c->name[_i] = -1;                  \
    } while (0)
#define ALLOC_U8(name) do {                                                    \
        c->name = (uint8_t *)calloc((size_t)B, 1);                             \
        if (!c->name) { rc = -1; goto fail; }                                  \
    } while (0)
    ALLOC_I32(val_type); ALLOC_I32(def_inst); ALLOC_I32(ptr_sc); ALLOC_I32(ptr_pointee);
    ALLOC_I32(fwd_sc); ALLOC_I32(arr_elem); ALLOC_I32(img_sampled); ALLOC_I32(img_dim);
    ALLOC_I32(var_type); ALLOC_I32(var_sc); ALLOC_I32(struct_idx);
    ALLOC_I32(func_of); ALLOC_I32(name_off); ALLOC_I32(param_fn); ALLOC_I32(param_idx);
    ALLOC_U8(var_decor); ALLOC_U8(type_decor); ALLOC_U8(defined_type);
    ALLOC_U8(is_group); ALLOC_U8(group_decor); ALLOC_U8(tensor_type);
#undef ALLOC_I32
#undef ALLOC_U8

    size_t i = 5;
    int cur_fn = -1;
    while (i < n) {
        uint32_t word = words[i];
        uint32_t wc = word >> 16, op = word & 0xFFFFu;
        if (wc == 0) { add_err(c, "zero word-count instruction at word %zu", i); break; }
        if (i + wc > n) {
            add_err(c, "truncated instruction 0x%x at word %zu (wc=%u left=%zu)", op, i, wc, n - i);
            break;
        }
        if (add_inst(c, (uint32_t)i) < 0) { rc = -1; goto fail; }
        uint32_t inst_idx = (uint32_t)(c->n_inst - 1);
        const char *nm = spv_opname(op);

        if (!spv_known_op(op)) {
            add_unknown(c, (uint32_t)i, op);
        } else if (spv_has_result_type(op)) {
            if (wc < 3) { add_err(c, "%s at word %zu is too short", nm ? nm : "op", i); }
            else {
                uint32_t rt = words[i + 1], rid = words[i + 2];
                if (id_ok(c, rid)) {
                    c->val_type[rid] = (int32_t)rt;
                    c->def_inst[rid] = (int32_t)inst_idx;
                } else {
                    add_err(c, "result id %u >= bound %u in %s at word %zu", rid, B, nm ? nm : "op", i);
                }
            }
        } else if (spv_has_result(op)) {
            if (wc < 2) { add_err(c, "%s at word %zu is too short", nm ? nm : "op", i); }
            else {
                uint32_t rid = words[i + 1];
                if (id_ok(c, rid)) {
                    c->def_inst[rid] = (int32_t)inst_idx;
                    if (spv_is_type_op(op)) c->defined_type[rid] = 1;
                } else {
                    add_err(c, "result id %u >= bound %u in %s at word %zu", rid, B, nm ? nm : "op", i);
                }
            }
        }

        if (op == SPV_OP_OpFunction) {
            if (wc < 5) { add_err(c, "short OpFunction at word %zu", i); }
            else {
                uint32_t type = words[i + 1], id = words[i + 2];
                if (cur_fn >= 0) add_err(c, "nested OpFunction at word %zu", i);
                int fi = add_fn(c, id, type, (uint32_t)c->n_inst);
                if (fi < 0) { rc = -1; goto fail; }
                cur_fn = fi;
            }
        } else if (op == SPV_OP_OpFunctionEnd) {
            if (cur_fn < 0) add_err(c, "OpFunctionEnd outside a function at word %zu", i);
            else { c->fns[cur_fn].end = inst_idx; cur_fn = -1; }
        } else if (cur_fn >= 0) {
            if (op == SPV_OP_OpFunctionParameter && wc >= 3) {
                if (add_param(c, &c->fns[cur_fn], words[i + 2], words[i + 1]) < 0) { rc = -1; goto fail; }
            } else if (op == SPV_OP_OpReturnValue && wc >= 2) {
                if (add_ret(c, &c->fns[cur_fn], words[i + 1]) < 0) { rc = -1; goto fail; }
            }
        } else {
            /* module-level instruction */
            switch (op) {
                case SPV_OP_OpCapability:
                    if (wc >= 2) {
                        if (words[i + 1] == CAP_SHADER) c->caps_shader = 1;
                        else if (words[i + 1] == CAP_KERNEL) c->caps_kernel = 1;
                        else if (words[i + 1] == CAP_LINKAGE) c->caps_linkage = 1;
                    }
                    break;
                case SPV_OP_OpExtension:
                    if (wc < 2 || read_str_next(c, i + 1, i + wc) == 0)
                        add_err(c, "unterminated OpExtension string at word %zu", i);
                    break;
                case SPV_OP_OpMemoryModel:
                    if (wc >= 3) { c->has_memmodel = 1; c->addr = words[i + 1]; c->mm = words[i + 2]; }
                    break;
                case SPV_OP_OpEntryPoint: {
                    if (wc < 4) { add_err(c, "short OpEntryPoint at word %zu", i); break; }
                    size_t nxt = read_str_next(c, i + 3, i + wc);
                    if (nxt == 0 || nxt > i + wc) {
                        add_err(c, "unterminated OpEntryPoint name at word %zu", i);
                        break;
                    }
                    char *name = read_str_dup(c, i + 3, i + wc);
                    if (!name) { rc = -1; goto fail; }
                    GROW(c->eps, c->n_ep, c->cap_ep, VpEntry);
                    VpEntry *e = &c->eps[c->n_ep];
                    memset(e, 0, sizeof(*e));
                    e->model = words[i + 1];
                    e->func = words[i + 2];
                    e->name = name;
                    e->restricted = is_restricted_model(e->model);
                    size_t iface_start = nxt;
                    uint32_t n_iface = (uint32_t)((i + wc) - iface_start);
                    if (n_iface) {
                        e->iface = (uint32_t *)malloc((size_t)n_iface * sizeof(uint32_t));
                        if (!e->iface) { rc = -1; goto fail; }
                        memcpy(e->iface, words + iface_start, (size_t)n_iface * sizeof(uint32_t));
                        e->n_iface = n_iface;
                    }
                    c->n_ep++;
                    break;
                }
                case SPV_OP_OpName:
                    if (wc >= 3) {
                        uint32_t tgt = words[i + 1];
                        if (id_ok(c, tgt) && read_str_next(c, i + 2, i + wc) != 0)
                            c->name_off[tgt] = (int32_t)(i + 2);
                    }
                    break;
                case SPV_OP_OpDecorate:
                    if (wc >= 3) {
                        uint32_t tgt = words[i + 1], dec = words[i + 2];
                        uint32_t mask = 0;
                        if (dec == DEC_NONWRITABLE) mask = DM_NONWRITABLE;
                        else if (dec == DEC_BLOCK) mask = DM_BLOCK;
                        else if (dec == DEC_BUFFERBLOCK) mask = DM_BUFFERBLOCK;
                        if (mask && id_ok(c, tgt)) {
                            if (c->is_group[tgt]) c->group_decor[tgt] |= (uint8_t)mask;
                            else apply_decor(c, tgt, mask);
                        }
                    }
                    break;
                case SPV_OP_OpMemberDecorate:
                    if (wc >= 4) {
                        uint32_t sid = words[i + 1], mem = words[i + 2], dec = words[i + 3];
                        if (dec == DEC_NONWRITABLE) {
                            if (add_mnonw(c, sid, mem) < 0) { rc = -1; goto fail; }
                        }
                    }
                    break;
                case SPV_OP_OpDecorationGroup:
                    if (wc >= 2 && id_ok(c, words[i + 1])) c->is_group[words[i + 1]] = 1;
                    break;
                case SPV_OP_OpGroupDecorate:
                    if (wc >= 3) {
                        for (uint32_t k = 2; k < wc; k++) {
                            GROW(c->gt, c->n_gt, c->cap_gt, VpGroupTarget);
                            c->gt[c->n_gt].grp = words[i + 1];
                            c->gt[c->n_gt].target = words[i + k];
                            c->n_gt++;
                        }
                    }
                    break;
                case SPV_OP_OpGroupMemberDecorate:
                    if (wc >= 4) {
                        for (uint32_t k = 2; k + 1 < wc; k += 2) {
                            GROW(c->gm, c->n_gm, c->cap_gm, VpGroupMember);
                            c->gm[c->n_gm].grp = words[i + 1];
                            c->gm[c->n_gm].sid = words[i + k];
                            c->gm[c->n_gm].member = words[i + k + 1];
                            c->n_gm++;
                        }
                    }
                    break;
                case SPV_OP_OpTypePointer:
                    if (wc >= 4 && id_ok(c, words[i + 1])) {
                        c->ptr_sc[words[i + 1]] = (int32_t)words[i + 2];
                        c->ptr_pointee[words[i + 1]] = (int32_t)words[i + 3];
                    }
                    break;
                case SPV_OP_OpTypeForwardPointer:
                    if (wc >= 3 && id_ok(c, words[i + 1])) {
                        c->fwd_sc[words[i + 1]] = (int32_t)words[i + 2];
                        c->defined_type[words[i + 1]] = 1;
                    }
                    break;
                case SPV_OP_OpTypeStruct:
                    if (wc >= 2) {
                        if (add_struct(c, words[i + 1], words + i + 2, wc - 2) < 0) { rc = -1; goto fail; }
                    }
                    break;
                case SPV_OP_OpTypeArray:
                    if (wc >= 4 && id_ok(c, words[i + 1])) c->arr_elem[words[i + 1]] = (int32_t)words[i + 2];
                    break;
                case SPV_OP_OpTypeRuntimeArray:
                    if (wc >= 3 && id_ok(c, words[i + 1])) c->arr_elem[words[i + 1]] = (int32_t)words[i + 2];
                    break;
                case SPV_OP_OpTypeImage:
                    if (wc >= 8 && id_ok(c, words[i + 1])) {
                        c->img_dim[words[i + 1]] = (int32_t)words[i + 3];
                        c->img_sampled[words[i + 1]] = (int32_t)words[i + 7];
                    }
                    break;
                case SPV_OP_OpTypeTensorARM:
                    if (wc >= 2 && id_ok(c, words[i + 1])) c->tensor_type[words[i + 1]] = 1;
                    break;
                case SPV_OP_OpVariable:
                    if (wc >= 4 && id_ok(c, words[i + 2])) {
                        c->var_type[words[i + 2]] = (int32_t)words[i + 1];
                        c->var_sc[words[i + 2]] = (int32_t)words[i + 3];
                    }
                    break;
                default:
                    break;
            }
        }
        i += wc;
    }
    if (cur_fn >= 0) {
        add_err(c, "OpFunction %u not closed by OpFunctionEnd", c->fns[cur_fn].id);
        c->fns[cur_fn].end = (uint32_t)c->n_inst;
    }
    if (!c->has_memmodel) add_err(c, "missing OpMemoryModel");

    /* apply deferred group decorations */
    for (size_t k = 0; k < c->n_gt; k++) {
        uint32_t grp = c->gt[k].grp, tgt = c->gt[k].target;
        if (grp < B && tgt < B) apply_decor(c, tgt, c->group_decor[grp]);
    }
    for (size_t k = 0; k < c->n_gm; k++) {
        uint32_t grp = c->gm[k].grp, sid = c->gm[k].sid, mem = c->gm[k].member;
        if (grp < B && (c->group_decor[grp] & DM_NONWRITABLE)) {
            if (add_mnonw(c, sid, mem) < 0) { rc = -1; goto fail; }
        }
    }
    return 0;

fail:
    return rc;
}

/* ------------------------------------------------------------------------- */
/* type / provenance helpers                                                 */
/* ------------------------------------------------------------------------- */
static int32_t unwrap_type(const Ctx *c, int32_t t)
{
    for (int d = 0; d < 64 && t >= 0 && (uint32_t)t < c->bound; d++) {
        if (c->arr_elem[t] >= 0) { t = c->arr_elem[t]; continue; }
        break;
    }
    return t;
}

static int pointer_sc(const Ctx *c, int32_t type_id)
{
    if (type_id < 0 || (uint32_t)type_id >= c->bound) return -1;
    if (c->ptr_sc[type_id] >= 0) return c->ptr_sc[type_id];
    if (c->fwd_sc[type_id] >= 0) return c->fwd_sc[type_id];
    return -1;
}

static int pointer_pointee(const Ctx *c, int32_t type_id)
{
    if (type_id < 0 || (uint32_t)type_id >= c->bound) return -1;
    return c->ptr_pointee[type_id];
}

static int value_ptr_sc(const Ctx *c, uint32_t value_id)
{
    if (!id_ok(c, value_id)) return -1;
    int32_t t = c->val_type[value_id];
    if (t < 0) return -1;
    return pointer_sc(c, t);
}

/* -1 unresolved/neither, 0 UBO (Block), 1 storage buffer (BufferBlock) */
static int struct_is_storage_buffer(const Ctx *c, int32_t struct_tid)
{
    int32_t t = unwrap_type(c, struct_tid);
    if (t < 0 || (uint32_t)t >= c->bound) return -1;
    if (c->struct_idx[t] < 0) return -1;
    uint8_t m = c->type_decor[t];
    if (m & DM_BUFFERBLOCK) return 1;
    if (m & DM_BLOCK) return 0;
    return -1;
}

/* 0 not storage, 1 storage buffer, 2 storage image, 3 storage texel buffer,
 * 4 possibly-storage (conservative), 5 legacy Uniform+BufferBlock SSBO,
 * 6 Uniform unclassified, 7 physical storage buffer, 8 UniformConstant unknown */
static int classify_storage_var(const Ctx *c, uint32_t vid, int *out_sc)
{
    int sc = c->var_sc[vid];
    *out_sc = sc;
    if (sc == SC_STORAGEBUFFER) return 1;
    if (sc == SC_PHYSICALSTORAGEBUFFER) return 7;
    if (sc == SC_UNIFORM) {
        int32_t pointee = unwrap_type(c, pointer_pointee(c, c->var_type[vid]));
        int k = struct_is_storage_buffer(c, pointee);
        if (k == 1) return 5;
        if (k == 0) return 0;
        return 6;
    }
    if (sc == SC_UNIFORMCONSTANT) {
        int32_t t = unwrap_type(c, pointer_pointee(c, c->var_type[vid]));
        if (t < 0 || (uint32_t)t >= c->bound) return 8;
        if (c->tensor_type[t]) return 9;
        if (c->img_dim[t] >= 0) {
            int sampled = c->img_sampled[t], dim = c->img_dim[t];
            if (sampled == 1) return 0;
            if (dim == DIM_SUBPASSDATA) return 0;
            if (dim == DIM_BUFFER && sampled == 2) return 3;
            if (sampled == 2) return 2;
            if (sampled == 0) return 4;
            return 0;
        }
        if (c->defined_type[t]) return 0; /* sampler / sampled image / accel struct / ... */
        return 8;
    }
    return 0;
}

static int var_is_nonwritable(const Ctx *c, uint32_t vid)
{
    if (!id_ok(c, vid)) return 0;
    if (c->var_decor[vid] & DM_NONWRITABLE) return 1;
    int32_t pointee = unwrap_type(c, pointer_pointee(c, c->var_type[vid]));
    if (pointee < 0 || (uint32_t)pointee >= c->bound) return 0;
    if (c->type_decor[pointee] & DM_NONWRITABLE) return 1;
    int32_t si = c->struct_idx[pointee];
    if (si >= 0) {
        VpStruct *s = &c->structs[si];
        if (s->n_members == 0) return 0;
        uint32_t cnt = 0;
        for (uint32_t m = 0; m < s->n_members; m++) {
            if (c->type_decor[pointee] & DM_NONWRITABLE) { cnt++; continue; }
            for (size_t k = 0; k < c->n_mnonw; k++)
                if (c->mnonw[k].sid == (uint32_t)pointee && c->mnonw[k].member == m) { cnt++; break; }
        }
        if (cnt == s->n_members) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* analysis context                                                          */
/* ------------------------------------------------------------------------- */
typedef struct {
    Ctx *c;
    MeowVpMode mode;
    uint8_t *reach_fn;    /* indexed by function index */
    uint8_t *used_var;    /* indexed by id */
    uint8_t *trace_done;  /* indexed by id */
    uint8_t *trace_vis;   /* indexed by id */
    uint32_t *rlist;      /* reachable instruction indices (into c->insts) */
    size_t n_rlist, cap_rlist;
    Why *why;
    int fn_missing;
    uint32_t fn_missing_id;
} Actx;

static int rlist_add(Actx *a, uint32_t idx)
{
    GROW(a->rlist, a->n_rlist, a->cap_rlist, uint32_t);
    a->rlist[a->n_rlist++] = idx;
    return 0;
}

/* Forward declarations */
static int fn_by_id(const Ctx *c, uint32_t id);

static void trace_mark(Actx *a, uint32_t vid)
{
    Ctx *c = a->c;
    if (!id_ok(c, vid)) return;
    if (a->trace_done[vid] || a->trace_vis[vid]) return;
    a->trace_vis[vid] = 1;

    if (c->var_sc[vid] >= 0) {
        a->used_var[vid] = 1;
        goto done;
    }
    if (c->param_fn[vid] >= 0) {
        uint32_t fid = (uint32_t)c->param_fn[vid];
        uint32_t pidx = (uint32_t)c->param_idx[vid];
        int32_t callee = fn_by_id(c, fid);
        if (callee >= 0) {
            for (size_t k = 0; k < a->n_rlist; k++) {
                uint32_t off = c->insts[a->rlist[k]];
                uint32_t wc = c->w[off] >> 16, op = c->w[off] & 0xFFFFu;
                if (op == SPV_OP_OpFunctionCall && wc >= 4 && c->w[off + 3] == fid) {
                    uint32_t argw = off + 4 + pidx;
                    if (argw < off + wc) trace_mark(a, c->w[argw]);
                }
            }
        }
        goto done;
    }
    {
        int32_t di = c->def_inst[vid];
        if (di < 0) goto done;
        uint32_t off = c->insts[di];
        uint32_t wc = c->w[off] >> 16, op = c->w[off] & 0xFFFFu;
        if (is_access_chain(op) || op == SPV_OP_OpUntypedAccessChainKHR ||
            op == SPV_OP_OpUntypedInBoundsAccessChainKHR ||
            op == SPV_OP_OpUntypedPtrAccessChainKHR ||
            op == SPV_OP_OpUntypedInBoundsPtrAccessChainKHR ||
            op == SPV_OP_OpRawAccessChainNV) {
            if (wc >= 4) trace_mark(a, c->w[off + 3]);
        } else if (op == SPV_OP_OpCopyObject || op == SPV_OP_OpLoad ||
                   op == SPV_OP_OpBitcast || op == SPV_OP_OpConvertUToPtr ||
                   op == SPV_OP_OpConvertPtrToU || op == SPV_OP_OpImageTexelPointer ||
                   op == SPV_OP_OpImageRead || op == SPV_OP_OpImageSparseRead ||
                   op == SPV_OP_OpCooperativeMatrixLoadKHR ||
                   op == SPV_OP_OpCooperativeMatrixLoadNV) {
            if (wc >= 4) trace_mark(a, c->w[off + 3]);
        } else if (op == SPV_OP_OpImageWrite) {
            if (wc >= 2) trace_mark(a, c->w[off + 1]);
        } else if (is_image_query(op)) {
            if (wc >= 4) trace_mark(a, c->w[off + 3]);
        } else if (op == SPV_OP_OpPhi) {
            for (uint32_t k = 3; k + 1 < wc; k += 2) trace_mark(a, c->w[off + k]);
        } else if (op == SPV_OP_OpSelect) {
            if (wc >= 6) { trace_mark(a, c->w[off + 4]); trace_mark(a, c->w[off + 5]); }
        } else if (op == SPV_OP_OpFunctionCall) {
            if (wc >= 4) {
                int32_t fi = fn_by_id(c, c->w[off + 3]);
                if (fi >= 0) {
                    VpFn *f = &c->fns[fi];
                    for (size_t k = 0; k < f->n_ret; k++) trace_mark(a, f->ret_vals[k]);
                }
            }
        }
    }
done:
    a->trace_vis[vid] = 0;
    a->trace_done[vid] = 1;
}

static int fn_by_id(const Ctx *c, uint32_t id)
{
    if (!id_ok(c, id)) return -1;
    return c->func_of[id];
}

static void collect_used(Actx *a, uint32_t off, uint32_t op)
{
    Ctx *c = a->c;
    uint32_t wc = c->w[off] >> 16;
    uint32_t roots[4];
    int nr = 0;
    if (is_atomic_op(op)) {
        uint32_t pw = atomic_has_result(op) ? 3 : 1;
        if (wc > pw) roots[nr++] = c->w[off + pw];
    } else if (is_store_like(op)) {
        if (wc >= 2) roots[nr++] = c->w[off + 1];
        if ((op == SPV_OP_OpCopyMemory || op == SPV_OP_OpCopyMemorySized) && wc >= 3)
            roots[nr++] = c->w[off + 2];
    } else if (op == SPV_OP_OpImageWrite) {
        if (wc >= 2) roots[nr++] = c->w[off + 1];
    } else if (is_access_chain(op)) {
        if (wc >= 4) roots[nr++] = c->w[off + 3];
    } else if (op == SPV_OP_OpLoad || op == SPV_OP_OpImageRead ||
               op == SPV_OP_OpImageSparseRead || op == SPV_OP_OpImageTexelPointer ||
               op == SPV_OP_OpArrayLength || op == SPV_OP_OpConvertPtrToU ||
               op == SPV_OP_OpBitcast || op == SPV_OP_OpCopyObject ||
               op == SPV_OP_OpCooperativeMatrixLoadKHR ||
               op == SPV_OP_OpCooperativeMatrixLoadNV) {
        if (wc >= 4) roots[nr++] = c->w[off + 3];
    } else if (is_image_query(op)) {
        if (wc >= 4) roots[nr++] = c->w[off + 3];
    } else if (op == SPV_OP_OpPhi) {
        for (uint32_t k = 3; k + 1 < wc && nr < 4; k += 2) roots[nr++] = c->w[off + k];
    } else if (op == SPV_OP_OpSelect) {
        if (wc >= 6) { roots[nr++] = c->w[off + 4]; roots[nr++] = c->w[off + 5]; }
    } else if (op == SPV_OP_OpUntypedAccessChainKHR ||
               op == SPV_OP_OpUntypedInBoundsAccessChainKHR ||
               op == SPV_OP_OpUntypedPtrAccessChainKHR ||
               op == SPV_OP_OpUntypedInBoundsPtrAccessChainKHR) {
        if (wc >= 4) roots[nr++] = c->w[off + 3];
    }
    for (int k = 0; k < nr; k++) trace_mark(a, roots[k]);
}

/* reachability from an entry function */
static int compute_reachable(Actx *a, uint32_t entry_func)
{
    Ctx *c = a->c;
    int32_t fi0 = fn_by_id(c, entry_func);
    if (fi0 < 0) {
        a->fn_missing = 1;
        a->fn_missing_id = entry_func;
        return 0;
    }
    uint32_t *stack = NULL;
    size_t n_stack = 0, cap_stack = 0;
    int rc = 0;
    GROW(stack, n_stack, cap_stack, uint32_t);
    stack[n_stack++] = (uint32_t)fi0;
    while (n_stack) {
        uint32_t fi = stack[--n_stack];
        if (fi >= c->n_fn || a->reach_fn[fi]) continue;
        a->reach_fn[fi] = 1;
        VpFn *f = &c->fns[fi];
        for (uint32_t k = f->start; k < f->end; k++) {
            if (rlist_add(a, k) < 0) { rc = -1; goto out; }
            uint32_t off = c->insts[k];
            uint32_t wc = c->w[off] >> 16, op = c->w[off] & 0xFFFFu;
            if (op == SPV_OP_OpFunctionCall && wc >= 4) {
                uint32_t callee = c->w[off + 3];
                int32_t cfi = fn_by_id(c, callee);
                if (cfi < 0) {
                    if (!a->fn_missing) { a->fn_missing = 1; a->fn_missing_id = callee; }
                } else if (!a->reach_fn[cfi]) {
                    GROW(stack, n_stack, cap_stack, uint32_t);
                    stack[n_stack++] = (uint32_t)cfi;
                }
            }
        }
    }
out:
    free(stack);
    return rc;
}

/* health errors shared by entry analysis and "entrypoint not found" path */
static void health_errors(Ctx *c, Why *y)
{
    for (int k = 0; k < c->n_errs; k++) why_add(y, "MODULE_INVALID", "%s", c->errs[k]);
    if (c->n_unknown) {
        why_add(y, "MODULE_INVALID", "contains %d opcode(s) unknown to the SPIR-V 1.6 table (first 0x%x at word %u)",
                c->n_unknown, c->first_unknown_op, c->first_unknown_off);
    }
    if (!c->has_memmodel) {
        why_add(y, "MODULE_INVALID", "no OpMemoryModel");
    } else {
        if (c->addr != ADDR_LOGICAL && c->addr != ADDR_PSB64)
            why_add(y, "MODULE_INVALID", "addressing model %u is not Logical/PhysicalStorageBuffer64", c->addr);
        if (c->mm != MM_GLSL450 && c->mm != MM_VULKAN)
            why_add(y, "MODULE_INVALID", "memory model %u is not GLSL450/Vulkan", c->mm);
    }
    if (!c->caps_shader)
        why_add(y, "MODULE_INVALID", "module does not declare the Shader capability (VUID-08738)");
    if (c->caps_kernel)
        why_add(y, "MODULE_INVALID", "module declares Kernel capability (not a Vulkan shader)");
    if (c->caps_linkage)
        why_add(y, "MODULE_INVALID", "module declares Linkage capability (library module unsupported)");
}

/* Analyze one entry point.  Fills e->would_reject and e->why. */
static void analyze_entry(Ctx *c, VpEntry *e, MeowVpMode mode)
{
    Why y;
    why_init(&y);
    e->would_reject = 0;
    e->why[0] = '\0';
    if (!e->restricted) {
        snprintf(e->why, sizeof(e->why), "stage is not gated by vertexPipelineStoresAndAtomics");
        return;
    }

    Actx a;
    memset(&a, 0, sizeof(a));
    a.c = c;
    a.mode = mode;
    a.why = &y;
    int detect = (mode == MEOW_VP_MODE_DETECT);
    int strict_reads = (mode == MEOW_VP_MODE_STRICT_READS);
    size_t B = c->bound;
    a.reach_fn = (uint8_t *)calloc(c->n_fn ? c->n_fn : 1, 1);
    a.used_var = (uint8_t *)calloc(B, 1);
    a.trace_done = (uint8_t *)calloc(B, 1);
    a.trace_vis = (uint8_t *)calloc(B, 1);
    if (!a.reach_fn || !a.used_var || !a.trace_done || !a.trace_vis) {
        why_add(&y, "MODULE_INVALID", "out of memory during analysis");
        goto finish;
    }
    /* OpEntryPoint interface variables count as used for the L2 NonWritable
     * rule (VVL's ResourceInterfaceVariable is built from the entry point
     * interface; SPIR-V 1.4+ requires all statically used globals to be listed). */
    for (uint32_t k = 0; k < e->n_iface; k++) {
        uint32_t v = e->iface[k];
        if (id_ok(c, v) && c->var_sc[v] >= 0) a.used_var[v] = 1;
    }

    /* module health (fail closed for restricted stages) */
    health_errors(c, &y);

    if (compute_reachable(&a, e->func) < 0) {
        why_add(&y, "MODULE_INVALID", "out of memory during reachability");
        goto finish;
    }
    if (a.fn_missing)
        why_add(&y, "MISSING_FUNCTION", "OpFunctionCall target %%%u is not defined in the module", a.fn_missing_id);

    /* ---- L1 + provenance collection over reachable instructions -------- */
    for (size_t k = 0; k < a.n_rlist; k++) {
        uint32_t off = c->insts[a.rlist[k]];
        uint32_t wc = c->w[off] >> 16, op = c->w[off] & 0xFFFFu;
        const char *nm = spv_opname(op);
        if (!spv_known_op(op)) {
            why_add(&y, "UNKNOWN_OP", "unknown opcode 0x%x in reachable code", op);
            continue;
        }
        collect_used(&a, off, op);

        if (is_atomic_op(op)) {
            uint32_t pw = atomic_has_result(op) ? 3 : 1;
            const char *on = nm ? nm : "OpAtomic";
            if (wc <= pw) {
                why_add(&y, "GATED_ATOMIC", "%s: missing pointer operand", on);
            } else {
                uint32_t pid = c->w[off + pw];
                int sc = value_ptr_sc(c, pid);
                if (sc < 0)
                    why_add(&y, "GATED_ATOMIC", "%s: atomic target pointer %%%u has unresolved storage class", on, pid);
                else if (!is_allowed_atomic_class(sc))
                    why_add(&y, "GATED_ATOMIC", "%s on %s (pointer %%%u)", on, sc_name(sc), pid);
            }
        } else if (is_store_like(op)) {
            const char *on = nm ? nm : "OpStore";
            if (wc < 2) {
                why_add(&y, "GATED_STORE", "%s: missing pointer operand", on);
            } else {
                uint32_t pid = c->w[off + 1];
                int sc = value_ptr_sc(c, pid);
                if (sc < 0) {
                    why_add(&y, "GATED_STORE", "%s: target pointer %%%u has unresolved storage class", on, pid);
                } else if (is_gated_store_class(sc)) {
                    why_add(&y, "GATED_STORE", "%s writes %s (pointer %%%u)", on, sc_name(sc), pid);
                }
            }
        } else if (is_unconditional_write(op)) {
            if (op == SPV_OP_OpImageWrite) {
                uint32_t img = wc >= 2 ? c->w[off + 1] : 0;
                why_add(&y, "IMAGE_WRITE", "OpImageWrite in restricted stage (image value %%%u)", img);
            } else {
                why_add(&y, "GATED_WRITE", "%s in restricted stage", nm ? nm : "write-op");
            }
        } else if (is_unsafe_pointer_op(op)) {
            why_add(&y, "UNSAFE_OP", "%s cannot be resolved statically (untyped/raw/indirect/generic pointer)",
                    nm ? nm : "op");
        } else if (op == SPV_OP_OpBitcast) {
            if (wc >= 3) {
                int rt = (int)c->w[off + 1];
                if (pointer_sc(c, rt) >= 0)
                    why_add(&y, "UNSAFE_OP", "OpBitcast between pointer types in restricted stage (storage class laundering)");
            }
        } else if (op == SPV_OP_OpConvertUToPtr && strict_reads) {
            why_add(&y, "READ_STORAGE_CONSERVATIVE", "OpConvertUToPtr (physical storage buffer pointer) in restricted stage");
        }
    }

    /* ---- L2: NonWritable decoration of storage variables used ---------- */
    if (mode == MEOW_VP_MODE_STRICT || mode == MEOW_VP_MODE_STRICT_READS || detect) {
        for (uint32_t vid = 1; vid < B; vid++) {
            if (!a.used_var[vid] || c->var_sc[vid] < 0) continue;
            int sc = -1;
            int kind = classify_storage_var(c, vid, &sc);
            if (kind == 0) continue;
            int nonw = var_is_nonwritable(c, vid);
            const char *nmp = "storage";
            int is_buf = (kind == 1 || kind == 5);
            const char *kn = NULL;
            switch (kind) {
                case 1: kn = "storage buffer"; nmp = "storage buffer"; break;
                case 2: kn = "storage image"; nmp = "storage image"; break;
                case 3: kn = "storage texel buffer"; nmp = "storage texel buffer"; break;
                case 4: kn = "image variable (Sampled unknown; conservative)"; break;
                case 5: kn = "storage buffer (Uniform+BufferBlock)"; break;
                case 6: kn = "Uniform variable (unclassified Block/BufferBlock)"; break;
                case 7: kn = "physical storage buffer"; break;
                case 9: kn = "storage tensor"; break;
                default: kn = "UniformConstant variable of unknown type"; break;
            }
            const char *vname = "?";
            if (id_ok(c, vid) && c->name_off[vid] >= 0 && (size_t)c->name_off[vid] < c->n)
                vname = (const char *)(c->w + c->name_off[vid]);
            (void)is_buf; (void)nmp;
            if (strict_reads) {
                why_add(&y, "READ_STORAGE_CONSERVATIVE",
                        "restricted stage uses %s %%%u '%s'%s", kn, vid, vname,
                        nonw ? " [NonWritable]" : "");
            } else if (!nonw) {
                why_add(&y, "VAR_NOT_NONWRITABLE",
                        "%s %%%u '%s' used in restricted stage is not decorated NonWritable (VUID-RuntimeSpirv-NonWritable-06341)",
                        kn, vid, vname);
            }
        }
    }

    /* ---- strict_reads: reject read-only direct storage access too ------- */
    if (strict_reads) {
        for (size_t k = 0; k < a.n_rlist; k++) {
            uint32_t off = c->insts[a.rlist[k]];
            uint32_t wc = c->w[off] >> 16, op = c->w[off] & 0xFFFFu;
            if (op == SPV_OP_OpImageRead || op == SPV_OP_OpImageSparseRead) {
                why_add(&y, "READ_STORAGE_CONSERVATIVE",
                        "%s reads a storage image / storage texel buffer in a restricted stage",
                        spv_opname(op));
            } else if (op == SPV_OP_OpLoad || op == SPV_OP_OpArrayLength) {
                if (wc >= 4 && value_ptr_sc(c, c->w[off + 3]) == SC_PHYSICALSTORAGEBUFFER)
                    why_add(&y, "READ_STORAGE_CONSERVATIVE",
                            "%s reads PhysicalStorageBuffer memory in a restricted stage", spv_opname(op));
            } else if (op == SPV_OP_OpCopyMemory || op == SPV_OP_OpCopyMemorySized) {
                if (wc >= 2 && value_ptr_sc(c, c->w[off + 1]) == SC_PHYSICALSTORAGEBUFFER)
                    why_add(&y, "READ_STORAGE_CONSERVATIVE",
                            "%s reads PhysicalStorageBuffer memory in a restricted stage", spv_opname(op));
                if (wc >= 3 && value_ptr_sc(c, c->w[off + 2]) == SC_PHYSICALSTORAGEBUFFER)
                    why_add(&y, "READ_STORAGE_CONSERVATIVE",
                            "%s reads PhysicalStorageBuffer memory in a restricted stage", spv_opname(op));
            }
        }
    }

finish:
    e->would_reject = (y.n > 0);
    if (detect && e->would_reject) {
        snprintf(e->why, sizeof(e->why), "WOULD_REJECT: %s", y.buf);
    } else {
        snprintf(e->why, sizeof(e->why), "%s", y.buf);
    }
    free(a.reach_fn); free(a.used_var); free(a.trace_done); free(a.trace_vis); free(a.rlist);
}

/* ------------------------------------------------------------------------- */
/* public API                                                                */
/* ------------------------------------------------------------------------- */
/* Immutable snapshot after meow_vp_module_create() returns: every query below
 * only reads it, so one record may be shared across threads.  early_reject /
 * early_why cache the stage-blind module-level advice; stage verdicts are
 * computed from the per-entry fields in eps[]. */
struct MeowVpModule {
    MeowVpMode mode;
    int parse_failed;
    int n_unknown;
    int n_ep;
    VpEntry *eps;
    int early_reject;
    char early_why[320];
};

static void free_ctx(Ctx *c)
{
    free(c->val_type); free(c->def_inst); free(c->ptr_sc); free(c->ptr_pointee);
    free(c->fwd_sc); free(c->arr_elem); free(c->img_sampled); free(c->img_dim);
    free(c->var_type); free(c->var_sc); free(c->struct_idx); free(c->func_of);
    free(c->name_off); free(c->param_fn); free(c->param_idx);
    free(c->var_decor); free(c->type_decor); free(c->defined_type); free(c->tensor_type);
    free(c->is_group); free(c->group_decor);
    free(c->insts);
    for (size_t k = 0; k < c->n_fn; k++) { free(c->fns[k].params); free(c->fns[k].ret_vals); }
    free(c->fns);
    for (size_t k = 0; k < c->n_struct; k++) free(c->structs[k].members);
    free(c->structs);
    for (size_t k = 0; k < c->n_ep; k++) { free(c->eps[k].name); free(c->eps[k].iface); }
    free(c->eps);
    free(c->mnonw); free(c->gt); free(c->gm); free(c->unknowns);
}

MeowVpModule *meow_vp_module_create(const uint32_t *words, size_t word_count,
                                    MeowVpMode mode)
{
    MeowVpModule *m = (MeowVpModule *)calloc(1, sizeof(MeowVpModule));
    if (!m) return NULL;
    m->mode = mode;
    Ctx *c = (Ctx *)calloc(1, sizeof(Ctx));
    if (!c) { free(m); return NULL; }
    if (parse_module(c, words, word_count) < 0) {
        /* OOM mid-parse: fail closed for restricted stages */
        c->parse_failed = 1;
        if (c->n_errs == 0) snprintf(c->errs[0], sizeof(c->errs[0]), "out of memory while parsing");
        c->n_errs = c->n_errs ? c->n_errs : 1;
    }
    m->parse_failed = c->parse_failed;
    m->n_unknown = c->n_unknown;
    m->n_ep = (int)c->n_ep;
    if (c->n_ep) {
        m->eps = (VpEntry *)calloc(c->n_ep, sizeof(VpEntry));
        if (!m->eps) {
            free_ctx(c); free(c); free(m); return NULL;
        }
    }
    /* Analyze every entry point while c->eps still owns its name/iface. */
    for (size_t k = 0; k < c->n_ep; k++) analyze_entry(c, &c->eps[k], mode);

    /* early verdict */
    m->early_reject = 0;
    m->early_why[0] = '\0';
    if (mode == MEOW_VP_MODE_DETECT) {
        snprintf(m->early_why, sizeof(m->early_why), "detect mode: never rejects");
    } else if (c->parse_failed || c->n_unknown > 0) {
        /* Early verdict is stage-blind, so malformed/unknown modules are
         * deferred: the same module may still be a legitimate Fragment or
         * Compute shader.  Restricted stages remain fail-closed in
         * meow_vp_check_stage, which sees the actual stage and entry point. */
        if (c->parse_failed) {
            snprintf(m->early_why, sizeof(m->early_why),
                     "module failed structural SPIR-V parse (%s)%s; defer to pipeline creation",
                     c->n_errs ? c->errs[0] : "error",
                     c->n_unknown > 0 ? " and has unknown opcodes" : "");
        } else {
            snprintf(m->early_why, sizeof(m->early_why),
                     "module contains %d opcode(s) unknown to the SPIR-V 1.6 table; defer to pipeline creation",
                     c->n_unknown);
        }
    } else if (c->n_ep != 1) {
        snprintf(m->early_why, sizeof(m->early_why), "module has %zu entry points; defer to pipeline creation",
                 c->n_ep);
    } else {
        VpEntry *e = &c->eps[0];
        if (!e->restricted) {
            snprintf(m->early_why, sizeof(m->early_why), "single entry point is %s (not restricted)",
                     em_name(e->model));
        } else {
            if (e->would_reject) {
                m->early_reject = 1;
                snprintf(m->early_why, sizeof(m->early_why),
                         "single %s entry point '%s' requires vertexPipelineStoresAndAtomics: %s",
                         em_name(e->model), e->name ? e->name : "?", e->why);
            } else {
                snprintf(m->early_why, sizeof(m->early_why), "single %s entry point '%s' is clean",
                         em_name(e->model), e->name ? e->name : "?");
            }
        }
    }
    /* Transfer ownership of the analyzed entries to the module record. */
    for (size_t k = 0; k < c->n_ep; k++) {
        m->eps[k] = c->eps[k];
        c->eps[k].name = NULL;
        c->eps[k].iface = NULL;
    }
    free_ctx(c);
    free(c);
    return m;
}

void meow_vp_module_destroy(MeowVpModule *m)
{
    if (!m) return;
    for (int k = 0; k < m->n_ep; k++) {
        free(m->eps[k].name);
        free(m->eps[k].iface);
    }
    free(m->eps);
    free(m);
}

size_t meow_vp_module_entry_count(const MeowVpModule *m)
{
    return m ? (size_t)m->n_ep : 0;
}

int meow_vp_module_entry_info(const MeowVpModule *m, size_t idx,
                              const char **name, uint32_t *stage)
{
    if (!m || idx >= (size_t)m->n_ep) return -1;
    if (name) *name = m->eps[idx].name;
    if (stage) *stage = model_to_stage(m->eps[idx].model);
    return 0;
}

const char *meow_vp_mode_name(MeowVpMode mode)
{
    switch (mode) {
        case MEOW_VP_MODE_STRICT: return "strict";
        case MEOW_VP_MODE_SEMANTIC: return "semantic";
        case MEOW_VP_MODE_STRICT_READS: return "strict_reads";
        case MEOW_VP_MODE_DETECT: return "detect";
        default: return "unknown";
    }
}

int meow_vp_check_stage(const MeowVpModule *m, uint32_t stage,
                        const char *entry_name, MeowVpMode mode,
                        char *why, size_t why_len, int *would_reject)
{
    if (would_reject) *would_reject = 0;
    int model = stage_to_model(stage);
    if (model < 0) {
        if (why && why_len) snprintf(why, why_len, "stage 0x%x is not gated by vertexPipelineStoresAndAtomics", stage);
        return MEOW_VP_ALLOW;
    }
    if (why && why_len) why[0] = '\0';
    if (!m) {
        if (why && why_len) snprintf(why, why_len, "MODULE_INVALID: no module record");
        if (would_reject) *would_reject = 1;
        return (mode == MEOW_VP_MODE_DETECT) ? MEOW_VP_ALLOW : MEOW_VP_REJECT;
    }
    Why y;
    why_init(&y);
    if (m->parse_failed) {
        /* surface parse failure even if the entrypoint could not be parsed */
        why_add(&y, "MODULE_INVALID", "module failed structural SPIR-V parse");
    }
    if (m->n_unknown) {
        why_add(&y, "MODULE_INVALID", "module contains %d opcode(s) unknown to the SPIR-V 1.6 table", m->n_unknown);
    }
    int found = 0, any_reject = 0;
    for (int k = 0; k < m->n_ep; k++) {
        const VpEntry *e = &m->eps[k];
        if ((int)e->model != model) continue;
        if (entry_name == NULL || e->name == NULL || strcmp(e->name, entry_name) != 0) continue;
        found = 1;
        if (e->would_reject) {
            any_reject = 1;
            if (y.n < VP_MAX_DIAG) why_add(&y, "ENTRY_REJECT", "%s", e->why);
        }
    }
    if (!found) {
        why_add(&y, "ENTRYPOINT_NOT_FOUND",
                "no OpEntryPoint with name '%s' and execution model %s (stage 0x%x)",
                entry_name ? entry_name : "(null)", em_name((uint32_t)model), stage);
        if (would_reject) *would_reject = 1;
        if (why && why_len) snprintf(why, why_len, "%s", y.buf);
        return (mode == MEOW_VP_MODE_DETECT) ? MEOW_VP_ALLOW : MEOW_VP_REJECT;
    }
    if (would_reject) *would_reject = any_reject ? 1 : 0;
    if (why && why_len) snprintf(why, why_len, "%s", y.buf[0] ? y.buf : "allow: no gated storage write/atomic / NonWritable violation");
    if (mode == MEOW_VP_MODE_DETECT) return MEOW_VP_ALLOW;
    return any_reject ? MEOW_VP_REJECT : MEOW_VP_ALLOW;
}

int meow_vp_module_early_verdict(const MeowVpModule *m, MeowVpMode mode,
                                 char *why, size_t why_len)
{
    if (why && why_len) why[0] = '\0';
    if (!m) { if (why && why_len) snprintf(why, why_len, "no module"); return 0; }
    if (mode == MEOW_VP_MODE_DETECT) {
        if (why && why_len) snprintf(why, why_len, "detect mode: never rejects");
        return 0;
    }
    if (why && why_len) snprintf(why, why_len, "%s", m->early_why);
    return m->early_reject ? 1 : 0;
}
