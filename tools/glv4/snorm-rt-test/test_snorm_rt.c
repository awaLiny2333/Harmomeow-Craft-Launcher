/* test_snorm_rt.c - host unit tests for the A12 SNORM RT policy/tracker. */
#include "meowglsnorm.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
static int g_pass = 0;

#define CHECK(cond, name) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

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
#define GL_RGBA8        0x8058
#define GL_RGB8         0x8051
#define GL_R11F_G11F_B10F 0x8C3A
#define GL_TEXTURE_2D   0x0DE1

static void test_mapping_table(void)
{
    unsigned int mapped = 0;
    int slot = -1;
    printf("== mapping table (8-bit -> 16F, 16-bit -> 32F; component count preserved) ==\n");
    CHECK(meow_snorm_map(GL_R8_SNORM, &mapped, &slot) && mapped == GL_R16F && slot == 0, "R8_SNORM -> R16F");
    CHECK(meow_snorm_map(GL_RG8_SNORM, &mapped, &slot) && mapped == GL_RG16F && slot == 1, "RG8_SNORM -> RG16F");
    CHECK(meow_snorm_map(GL_RGB8_SNORM, &mapped, &slot) && mapped == GL_RGB16F && slot == 2, "RGB8_SNORM -> RGB16F");
    CHECK(meow_snorm_map(GL_RGBA8_SNORM, &mapped, &slot) && mapped == GL_RGBA16F && slot == 3, "RGBA8_SNORM -> RGBA16F");
    CHECK(meow_snorm_map(GL_R16_SNORM, &mapped, &slot) && mapped == GL_R32F && slot == 4, "R16_SNORM -> R32F");
    CHECK(meow_snorm_map(GL_RG16_SNORM, &mapped, &slot) && mapped == GL_RG32F && slot == 5, "RG16_SNORM -> RG32F");
    CHECK(meow_snorm_map(GL_RGB16_SNORM, &mapped, &slot) && mapped == GL_RGB32F && slot == 6, "RGB16_SNORM -> RGB32F");
    CHECK(meow_snorm_map(GL_RGBA16_SNORM, &mapped, &slot) && mapped == GL_RGBA32F && slot == 7, "RGBA16_SNORM -> RGBA32F");
    CHECK(!meow_snorm_map(GL_RGBA8, &mapped, &slot), "RGBA8 is not SNORM");
    CHECK(!meow_snorm_map(GL_RGBA16F, &mapped, &slot), "RGBA16F is not SNORM");
    CHECK(!meow_snorm_map(GL_R11F_G11F_B10F, &mapped, &slot), "R11F is not SNORM");
    CHECK(meow_snorm_is_snorm(GL_RGB8_SNORM) && !meow_snorm_is_snorm(GL_RGB8), "is_snorm family");
    CHECK(meow_snorm_map(0xDEADBEEF, NULL, NULL) == 0, "unknown format untouched");
}

static void test_mode_parse(void)
{
    printf("== MEOW_FIX_SNORM_RT parsing ==\n");
    CHECK(meow_snorm_parse_mode(NULL) == MEOW_SNORM_AUTO, "unset -> auto");
    CHECK(meow_snorm_parse_mode("auto") == MEOW_SNORM_AUTO, "auto");
    CHECK(meow_snorm_parse_mode("1") == MEOW_SNORM_FORCE_ON, "1 -> on");
    CHECK(meow_snorm_parse_mode("on") == MEOW_SNORM_FORCE_ON, "on -> on");
    CHECK(meow_snorm_parse_mode("0") == MEOW_SNORM_FORCE_OFF, "0 -> off");
    CHECK(meow_snorm_parse_mode("off") == MEOW_SNORM_FORCE_OFF, "off -> off");
    CHECK(meow_snorm_parse_mode("bogus") == MEOW_SNORM_AUTO, "invalid -> auto (caller warns)");
}

static void test_auto_policy(void)
{
    MeowSnormState *st = meow_snorm_state_create(NULL);
    unsigned int mapped = 0;
    int probe = -1, map = -1;
    CHECK(st != NULL, "state create");

    printf("== AUTO: probe-first, then map only unsupported formats ==\n");
    /* First NULL allocation: capability unknown -> ask for probe, do not map yet. */
    meow_snorm_decide(st, GL_RGBA8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 1 && map == 0 && mapped == GL_RGBA8_SNORM, "unknown -> needs_probe, no map");
    /* Real FBO probe fails (0x8CDD). */
    meow_snorm_record_probe(st, GL_RGBA8_SNORM, 0);
    CHECK(st->probe_count == 1, "probe counted once");
    meow_snorm_decide(st, GL_RGBA8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 1 && mapped == GL_RGBA16F, "unsupported -> RGBA16F");
    /* Same format again: cached, no probe. */
    meow_snorm_decide(st, GL_RGBA8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 1 && mapped == GL_RGBA16F && st->probe_count == 1, "cached decision");

    /* colortex1 RGB8_SNORM: first time probes, then maps to RGB16F. */
    meow_snorm_decide(st, GL_RGB8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 1 && map == 0, "RGB8_SNORM unknown -> probe");
    meow_snorm_record_probe(st, GL_RGB8_SNORM, 0);
    meow_snorm_decide(st, GL_RGB8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 1 && mapped == GL_RGB16F, "RGB8_SNORM unsupported -> RGB16F");

    /* A format that really is renderable on another driver: not mapped. */
    meow_snorm_decide(st, GL_RGBA16_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 1 && map == 0, "RGBA16_SNORM unknown -> probe");
    meow_snorm_record_probe(st, GL_RGBA16_SNORM, 1);
    meow_snorm_decide(st, GL_RGBA16_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 0 && mapped == GL_RGBA16_SNORM, "supported -> leave native SNORM");

    /* Data-bearing upload: never mapped (minimal sufficient set). */
    meow_snorm_decide(st, GL_RGBA8_SNORM, 0, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 0 && mapped == GL_RGBA8_SNORM, "pixels != NULL -> native SNORM");
    /* Non-SNORM: never mapped, no probe. */
    meow_snorm_decide(st, GL_R11F_G11F_B10F, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 0 && mapped == GL_R11F_G11F_B10F, "non-SNORM -> passthrough");
    meow_snorm_state_destroy(st);
}

static void test_force_modes(void)
{
    MeowSnormState *st;
    unsigned int mapped = 0;
    int probe = -1, map = -1;

    printf("== FORCE_ON / FORCE_OFF ==\n");
    st = meow_snorm_state_create("1");
    meow_snorm_decide(st, GL_RGBA8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 1 && mapped == GL_RGBA16F, "force on: map without probe");
    CHECK(st->probe_count == 0, "force on: no probe");
    meow_snorm_decide(st, GL_RGBA8_SNORM, 0, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 0, "force on: still skips data-bearing");
    meow_snorm_state_destroy(st);

    st = meow_snorm_state_create("0");
    meow_snorm_record_probe(st, GL_RGBA8_SNORM, 0);
    meow_snorm_decide(st, GL_RGBA8_SNORM, 1, &probe, &mapped, &map);
    CHECK(probe == 0 && map == 0 && mapped == GL_RGBA8_SNORM, "force off: never map");
    meow_snorm_state_destroy(st);
}

static void test_tracker(void)
{
    MeowSnormState *st = meow_snorm_state_create("1");
    const MeowSnormTex *e;
    unsigned int i;
    char name[64];

    printf("== tracker: add/find/replace/delete/reuse/full ==\n");
    CHECK(meow_snorm_track_set(st, 7, GL_TEXTURE_2D, GL_RGBA8_SNORM, GL_RGBA16F), "track tex 7");
    e = meow_snorm_track_find(st, 7);
    CHECK(e && e->requested_format == GL_RGBA8_SNORM && e->mapped_format == GL_RGBA16F && e->target == GL_TEXTURE_2D, "find tex 7");
    CHECK(st->alloc_count == 1 && st->map_count == 1, "counters after mapped alloc");
    CHECK(meow_snorm_track_set(st, 7, GL_TEXTURE_2D, GL_RGBA8_SNORM, GL_RGBA8_SNORM), "replace entry");
    e = meow_snorm_track_find(st, 7);
    CHECK(e && e->mapped_format == GL_RGBA8_SNORM && e->requested_format == GL_RGBA8_SNORM, "replace data-bearing re-spec -> native");
    CHECK(st->alloc_count == 1 && st->map_count == 1, "replace does not bump diagnostics counters");
    CHECK(meow_snorm_track_set(st, 8, GL_TEXTURE_2D, GL_RGB8_SNORM, GL_RGB16F), "track tex 8");
    CHECK(meow_snorm_track_count(st) == 2, "two live entries");
    meow_snorm_track_remove(st, 7);
    CHECK(meow_snorm_track_find(st, 7) == NULL && meow_snorm_track_count(st) == 1, "delete tex 7");
    /* Reuse the freed name for a different format after delete. */
    CHECK(meow_snorm_track_set(st, 7, GL_TEXTURE_2D, GL_RGB16_SNORM, GL_RGB32F), "reuse name 7");
    e = meow_snorm_track_find(st, 7);
    CHECK(e && e->requested_format == GL_RGB16_SNORM && e->mapped_format == GL_RGB32F, "reused name has new entry");
    CHECK(!meow_snorm_track_set(st, 0, GL_TEXTURE_2D, GL_RGBA8_SNORM, GL_RGBA16F), "texture 0 ignored");
    /* ALL re-spec paths go through note_alloc so no stale row survives. */
    CHECK(meow_snorm_track_note_alloc(st, 9, GL_TEXTURE_2D, GL_RGBA8_SNORM, GL_RGBA16F) == 1, "note_alloc mapped -> tracked");
    CHECK(meow_snorm_track_find(st, 9) != NULL, "note_alloc mapped row present");
    CHECK(meow_snorm_track_note_alloc(st, 9, GL_TEXTURE_2D, GL_RGBA16F, GL_RGBA16F) == 0, "note_alloc non-SNORM re-spec -> untracked");
    CHECK(meow_snorm_track_find(st, 9) == NULL, "stale row removed after non-SNORM re-spec");
    CHECK(meow_snorm_track_note_alloc(st, 9, GL_TEXTURE_2D, GL_RGB8_SNORM, GL_RGB8_SNORM) == 0, "note_alloc native-SNORM re-spec -> untracked");
    CHECK(meow_snorm_track_find(st, 9) == NULL, "no row for native SNORM");
    CHECK(meow_snorm_track_note_alloc(st, 9, GL_TEXTURE_2D, GL_RGB8_SNORM, GL_RGB16F) == 1, "note_alloc mapped again -> tracked");
    CHECK(meow_snorm_track_find(st, 9) != NULL, "row present again");
    meow_snorm_track_remove(st, 9);
    /* Fill the table; the 65th distinct name is rejected, not corrupting old ones. */
    for (i = 0; i < 200; i++) (void)meow_snorm_track_set(st, 100 + i, GL_TEXTURE_2D, GL_RGBA8_SNORM, GL_RGBA16F);
    snprintf(name, sizeof(name), "count after overflow = %u", meow_snorm_track_count(st));
    CHECK(meow_snorm_track_count(st) == MEOW_SNORM_TRACK_MAX, name);
    CHECK(meow_snorm_track_find(st, 8) != NULL, "old entry survives overflow");
    meow_snorm_state_destroy(st);
}

int main(void)
{
    test_mapping_table();
    test_mode_parse();
    test_auto_policy();
    test_force_modes();
    test_tracker();
    printf("\nunit tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
