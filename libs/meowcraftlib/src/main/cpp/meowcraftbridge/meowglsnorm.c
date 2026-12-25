/* meowglsnorm.c - implementation of the A12 SNORM RT policy/tracker. */
#include "meowglsnorm.h"

#include <stdlib.h>
#include <string.h>

/* GL enums (kept local: this file is host-testable without GL headers). */
#define GL_R8_SNORM     0x8F94
#define GL_RG8_SNORM    0x8F95
#define GL_RGB8_SNORM   0x8F96
#define GL_RGBA8_SNORM  0x8F97
#define GL_R16_SNORM    0x8F98
#define GL_RG16_SNORM   0x8F99
#define GL_RGB16_SNORM  0x8F9A
#define GL_RGBA16_SNORM 0x8F9B

#define GL_R16F         0x822D
#define GL_RG16F        0x822F
#define GL_RGB16F       0x881B
#define GL_RGBA16F      0x881A
#define GL_R32F         0x822E
#define GL_RG32F        0x8230
#define GL_RGB32F       0x8815
#define GL_RGBA32F      0x8814

typedef struct {
    unsigned int snorm;
    unsigned int mapped;
} MapRow;

/* Order defines the capability-cache slot (0..7). */
static const MapRow kMap[8] = {
    { GL_R8_SNORM,     GL_R16F    },
    { GL_RG8_SNORM,    GL_RG16F   },
    { GL_RGB8_SNORM,   GL_RGB16F  },
    { GL_RGBA8_SNORM,  GL_RGBA16F },
    { GL_R16_SNORM,    GL_R32F    },
    { GL_RG16_SNORM,   GL_RG32F   },
    { GL_RGB16_SNORM,  GL_RGB32F  },
    { GL_RGBA16_SNORM, GL_RGBA32F },
};

int meow_snorm_map(unsigned int internalformat, unsigned int *mapped, int *slot)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (kMap[i].snorm == internalformat) {
            if (mapped) *mapped = kMap[i].mapped;
            if (slot) *slot = i;
            return 1;
        }
    }
    return 0;
}

int meow_snorm_is_snorm(unsigned int internalformat)
{
    return meow_snorm_map(internalformat, NULL, NULL);
}

int meow_snorm_parse_mode(const char *value)
{
    if (value == NULL || value[0] == '\0') return MEOW_SNORM_AUTO;
    if (strcmp(value, "auto") == 0) return MEOW_SNORM_AUTO;
    if (strcmp(value, "1") == 0 || strcmp(value, "on") == 0) return MEOW_SNORM_FORCE_ON;
    if (strcmp(value, "0") == 0 || strcmp(value, "off") == 0) return MEOW_SNORM_FORCE_OFF;
    return MEOW_SNORM_AUTO;
}

MeowSnormState *meow_snorm_state_create(const char *env_value)
{
    MeowSnormState *st = (MeowSnormState *)calloc(1, sizeof(*st));
    if (st == NULL) return NULL;
    st->mode = meow_snorm_parse_mode(env_value);
    return st;
}

void meow_snorm_state_destroy(MeowSnormState *st)
{
    free(st);
}

int meow_snorm_decide(MeowSnormState *st,
                      unsigned int internalformat,
                      int pixels_is_null,
                      int *needs_probe,
                      unsigned int *p_mapped,
                      int *p_should_map)
{
    unsigned int mapped = 0;
    int slot = 0;
    int map;

    if (needs_probe) *needs_probe = 0;
    if (p_mapped) *p_mapped = internalformat;
    if (p_should_map) *p_should_map = 0;
    if (st == NULL) return 0;

    map = meow_snorm_map(internalformat, &mapped, &slot);
    if (!map) return 0;
    if (st->mode == MEOW_SNORM_FORCE_OFF) return 0;

    /* Minimal sufficient set: only NULL allocations (Iris RTs / GlImage-like
     * storage) and renderbuffers are remapped.  Data-bearing uploads keep the
     * real SNORM texture so custom-texture sampling semantics are untouched. */
    if (!pixels_is_null) return 0;

    if (st->mode == MEOW_SNORM_FORCE_ON) {
        if (p_mapped) *p_mapped = mapped;
        if (p_should_map) *p_should_map = 1;
        return 1;
    }

    /* AUTO */
    if (st->cap[slot] == MEOW_SNORM_CAP_UNKNOWN) {
        if (needs_probe) *needs_probe = 1;
        return 0;   /* caller probes then retries */
    }
    if (st->cap[slot] == MEOW_SNORM_CAP_UNSUPPORTED) {
        if (p_mapped) *p_mapped = mapped;
        if (p_should_map) *p_should_map = 1;
        return 1;
    }
    return 0; /* native SNORM FBO works: leave it alone */
}

int meow_snorm_record_probe(MeowSnormState *st, unsigned int internalformat, int supported)
{
    unsigned int mapped = 0;
    int slot = 0;
    if (st == NULL) return 0;
    if (!meow_snorm_map(internalformat, &mapped, &slot)) return 0;
    st->cap[slot] = supported ? MEOW_SNORM_CAP_SUPPORTED : MEOW_SNORM_CAP_UNSUPPORTED;
    st->probe_count++;
    return 1;
}

int meow_snorm_track_set(MeowSnormState *st, unsigned int texture, unsigned int target,
                         unsigned int requested_format, unsigned int mapped_format)
{
    int i, free_slot = -1;
    if (st == NULL || texture == 0) return 0;
    for (i = 0; i < MEOW_SNORM_TRACK_MAX; i++) {
        if (st->track[i].texture == texture) {
            st->track[i].target = target;
            st->track[i].requested_format = requested_format;
            st->track[i].mapped_format = mapped_format;
            return 1;
        }
        if (free_slot < 0 && st->track[i].texture == 0) free_slot = i;
    }
    if (free_slot < 0) return 0; /* full: caller logs once, still behaves correctly */
    st->track[free_slot].texture = texture;
    st->track[free_slot].target = target;
    st->track[free_slot].requested_format = requested_format;
    st->track[free_slot].mapped_format = mapped_format;
    if (mapped_format != requested_format) st->map_count++;
    st->alloc_count++;
    return 1;
}

int meow_snorm_track_note_alloc(MeowSnormState *st, unsigned int texture, unsigned int target,
                                unsigned int requested_format, unsigned int mapped_format)
{
    if (mapped_format != requested_format) {
        return meow_snorm_track_set(st, texture, target, requested_format, mapped_format);
    }
    meow_snorm_track_remove(st, texture);
    return 0;
}

void meow_snorm_track_remove(MeowSnormState *st, unsigned int texture)
{
    int i;
    if (st == NULL || texture == 0) return;
    for (i = 0; i < MEOW_SNORM_TRACK_MAX; i++) {
        if (st->track[i].texture == texture) {
            memset(&st->track[i], 0, sizeof(st->track[i]));
            return;
        }
    }
}

const MeowSnormTex *meow_snorm_track_find(const MeowSnormState *st, unsigned int texture)
{
    int i;
    if (st == NULL || texture == 0) return NULL;
    for (i = 0; i < MEOW_SNORM_TRACK_MAX; i++) {
        if (st->track[i].texture == texture) return &st->track[i];
    }
    return NULL;
}

unsigned int meow_snorm_track_count(const MeowSnormState *st)
{
    unsigned int n = 0;
    int i;
    if (st == NULL) return 0;
    for (i = 0; i < MEOW_SNORM_TRACK_MAX; i++) {
        if (st->track[i].texture != 0) n++;
    }
    return n;
}
