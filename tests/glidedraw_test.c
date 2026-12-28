/* Tests for Glide drawing (win32/glidedraw.c), through its interface only: the GL side is a fake sink
 * that keeps what it is given; the Widescreen view is the real one, with the game state faked. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../win32/glidedraw.h"
#include "../c2/widescreen.h"
#include "../c2/gamestate.h"

static int fake_in_race;
void c2_frame_shown(void) {}
int c2_map_open(void) { return 0; }
int c2_in_race(void) { return fake_in_race; }
int c2_set_camera_aspect(float a) { (void)a; return 1; }

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-4f)

/* the fake GL side */
static GdTexture tex;          /* what the texture callback returns (tex 0: no texture) */
static int tex_calls, submit_in_texture;
static GdDraw got[64]; static int ngot;
static GdVtx gotv[1024]; static int ngotv;
static int texture(GdTexture *t) { tex_calls++; if (submit_in_texture) gd_submit(); if (!tex.tex) return 0; *t = tex; return 1; }
static void submit(const GdDraw *d, int n, const GdVtx *v, int nv) {
    for (int i = 0; i < n; i++) { got[ngot] = d[i]; got[ngot].first += ngotv; ngot++; }
    memcpy(gotv + ngotv, v, nv * sizeof *v); ngotv += nv;
}

static void reset(void) {
    gd_init(&(GdSink){ texture, submit, NULL });
    tex = (GdTexture){ 0 }; tex_calls = 0; submit_in_texture = 0; ngot = 0; ngotv = 0;
    ws_configure(640, 480, 4 / 3.0f);
    fake_in_race = 0; ws_frame_shown(); ws_frame_begin();
}
static GdGlideVtx gv(float x, float y) {
    return (GdGlideVtx){ .x = x, .y = y, .ooz = 32767.5f, .r = 10, .g = 20, .b = 30, .a = 255, .oow = 0.5f, .sow = 64, .tow = 32, .oow0 = 0.25f };
}
static void tri(float x) { GdGlideVtx a = gv(x, 0), b = gv(x + 10, 0), c = gv(x, 10); gd_triangle(&a, &b, &c); }

static void test_redundant_state_keeps_batch(void) {
    reset();
    gd_color_combine_preset(2);
    tri(0);
    gd_color_combine_preset(2);          /* same values: one batch */
    gd_blend(4, 0, 4, 0);
    gd_depth_mask(1);
    gd_fog_mode(0);
    gd_tex_combine(1);                   /* functions other than zero (0) and one (10): the texel, as before */
    gd_tex_combine(2);
    tri(20);
    gd_sync();
    CHECK(ngot == 1 && got[0].count == 6);
    /* a real change splits */
    reset();
    tri(0); gd_blend(1, 5, 1, 5); tri(20); gd_sync();
    CHECK(ngot == 2);
    CHECK(!got[0].st.blend && got[1].st.blend && got[1].st.bs == GL_SRC_ALPHA && got[1].st.bd == GL_ONE_MINUS_SRC_ALPHA);
    /* setters without change detection split on every call (batch extents decide Widescreen placement) */
    reset();
    tri(0); gd_cull(0); tri(20); gd_sync();
    CHECK(ngot == 2);
}

static void test_combine_presets(void) {
    reset();
    CHECK(gd_color_combine_preset(4));
    tri(0); gd_sync();
    /* decal texture: other = texture, factor one, function scale-other */
    CHECK(got[0].st.cc[0] == 3 && got[0].st.cc[1] == 8 && got[0].st.cc[2] == 0 && got[0].st.cc[3] == 1 && got[0].st.cc[4] == 0);
    /* DELTA0 (3): flat colour from the constant colour, not iterated */
    reset();
    gd_color_combine_preset(3);
    float k[4] = { 0.25f, 0.5f, 0.75f, 1 };
    gd_constant(k);
    tri(0); gd_sync();
    CHECK(got[0].st.cc[0] == 1 && got[0].st.cc[2] == 1);
    CHECK(NEAR(got[0].st.cnst[1], 0.5f));
    /* 16: zero, inverted */
    reset(); gd_color_combine_preset(16); tri(0); gd_sync();
    CHECK(got[0].st.cc[0] == 0 && got[0].st.cc[4] == 1);
    CHECK(!gd_color_combine_preset(17));
}

static void test_tex_combine_and_texture(void) {
    reset();
    gd_color_combine_preset(4);          /* reads the texture */
    tex = (GdTexture){ 7, 128, 64, 1 };
    gd_tex_mipmap(1);
    gd_tex_clamp(1, 0);
    tri(0); gd_sync();
    CHECK(got[0].st.tc == 2 && got[0].st.tex == 7);
    CHECK(NEAR(got[0].st.tscale[0], 1 / 256.0f) && NEAR(got[0].st.tscale[1], 1 / 128.0f));
    CHECK(got[0].st.minf == GL_LINEAR_MIPMAP_NEAREST && got[0].st.magf == GL_LINEAR);
    CHECK(got[0].st.ws == GL_CLAMP_TO_EDGE && got[0].st.wt == GL_REPEAT);
    /* no texture selected: drawn without one */
    reset(); gd_color_combine_preset(4); tri(0); gd_sync();
    CHECK(got[0].st.tc == 0);
    /* combine that doesn't read the texture: the texture isn't asked for */
    reset(); tex = (GdTexture){ 7, 128, 64, 0 }; gd_color_combine_preset(2); tri(0); gd_sync();
    CHECK(tex_calls == 0 && got[0].st.tc == 0);
    /* texture combine "one" and "zero" */
    reset(); gd_tex_combine(10); tri(0); gd_sync();
    CHECK(got[0].st.tc == 1);
    reset(); gd_tex_combine(0); tri(0); gd_sync();
    CHECK(got[0].st.tc == 0);
}

static void test_fog_modes(void) {
    reset();
    gd_fog_mode(2); tri(0);              /* GR_FOG_WITH_TABLE */
    gd_fog_mode(1); tri(20);             /* GR_FOG_WITH_ITERATED_ALPHA */
    gd_fog_mode(0x102); tri(40);         /* flags above the low byte ignored */
    gd_sync();
    CHECK(ngot == 3 && got[0].st.fog == 1 && got[1].st.fog == 2 && got[2].st.fog == 1);
}

static void test_depth(void) {
    /* Z buffering: depth from 1/z */
    reset();
    gd_depth_mode(1);
    tri(0); gd_sync();
    CHECK(NEAR(gotv[0].d, 0.5f));
    CHECK(got[0].st.depth && got[0].st.dmask);
    /* W buffering: depth from 1/w */
    reset();
    gd_depth_mode(2); gd_depth_func(3);
    tri(0); gd_sync();
    CHECK(NEAR(gotv[0].d, 0.5f) && got[0].st.dfunc == GL_LEQUAL);
    GdGlideVtx a = gv(0, 0), b = gv(10, 0), c = gv(0, 10);
    a.oow = 0.2f; gd_triangle(&a, &b, &c); gd_sync();
    CHECK(NEAR(gotv[3].d, 0.8f));
    /* depth off: no test, no writes */
    reset(); gd_depth_mode(0); tri(0); gd_sync();
    CHECK(!got[0].st.depth && !got[0].st.dmask);
    CHECK(gd_take_tris_3d() == 0);
    reset(); gd_depth_mode(1); tri(0); tri(20);
    CHECK(gd_take_tris_3d() == 2 && gd_take_tris_3d() == 0);
}

static void test_perspective_w(void) {
    /* textured: perspective from the vertex's 1/w ... */
    reset();
    gd_color_combine_preset(4); tex = (GdTexture){ 7, 64, 64, 0 };
    tri(0); gd_sync();
    CHECK(NEAR(gotv[0].oow, 0.5f) && NEAR(gotv[0].s, 128) && NEAR(gotv[0].rawoow, 0.5f));
    /* ... or the TMU's, with the STW hint */
    reset();
    gd_color_combine_preset(4); tex = (GdTexture){ 7, 64, 64, 0 };
    gd_hint(0, 2);
    tri(0); gd_sync();
    CHECK(NEAR(gotv[0].oow, 0.25f) && NEAR(gotv[0].s, 256) && NEAR(gotv[0].q, 0.5f));
    /* untextured: w = 1, whatever the game left in it */
    reset();
    gd_color_combine_preset(2);
    GdGlideVtx a = gv(0, 0), b = gv(10, 0), c = gv(0, 10);
    a.oow = 1e30f; gd_triangle(&a, &b, &c); gd_sync();
    CHECK(gotv[0].oow == 1 && gotv[1].oow == 1);
    CHECK(gotv[0].rawoow == 1e30f);
}

static void test_discard_program(void) {
    reset(); tri(0); gd_sync();
    CHECK(got[0].st.pi == 0);
    /* chroma key on a textured draw needs the discard program, with the key unpacked (ARGB) */
    reset();
    gd_color_combine_preset(4); tex = (GdTexture){ 7, 64, 64, 0 };
    gd_chroma_mode(1); gd_chroma_value(0x00ff0080);
    tri(0); gd_sync();
    CHECK(got[0].st.pi == 1 && got[0].st.chroma && NEAR(got[0].st.ckey[0], 1) && NEAR(got[0].st.ckey[2], 128 / 255.0f));
    /* ... but not without a texture */
    reset(); gd_chroma_mode(1); gd_color_combine_preset(2); tri(0); gd_sync();
    CHECK(got[0].st.pi == 0);
}

static void test_color_format(void) {
    reset();
    float c[4];
    gd_unpack_color(0x11223344, c);      /* ARGB */
    CHECK(NEAR(c[3], 0x11 / 255.0f) && NEAR(c[0], 0x22 / 255.0f) && NEAR(c[2], 0x44 / 255.0f));
    gd_color_format(1);                  /* ABGR */
    gd_unpack_color(0x11223344, c);
    CHECK(NEAR(c[0], 0x44 / 255.0f) && NEAR(c[2], 0x22 / 255.0f));
    gd_color_format(2);                  /* RGBA */
    gd_unpack_color(0x11223344, c);
    CHECK(NEAR(c[0], 0x11 / 255.0f) && NEAR(c[3], 0x44 / 255.0f));
}

static void test_cull(void) {
    reset();
    GdGlideVtx a = gv(0, 0), b = gv(10, 0), c = gv(0, 10);   /* positive area */
    gd_cull(2); gd_triangle(&a, &b, &c);
    gd_cull(1); gd_triangle(&a, &b, &c);
    gd_triangle(&a, &c, &b);
    gd_cull(0); gd_triangle(&a, &c, &b);
    gd_sync();
    CHECK(ngotv == 6);                   /* kept: (a,b,c) under cull 1, (a,c,b) with no culling */
}

static void test_primitives(void) {
    reset();
    GdGlideVtx a = gv(0, 0), b = gv(10, 0);
    tri(0); gd_line(&a, &b); gd_line(&a, &b); gd_point(&a); tri(20);
    gd_sync();
    CHECK(ngot == 4);
    CHECK(got[0].prim == GL_TRIANGLES && got[1].prim == GL_LINES && got[1].count == 4 && got[2].prim == GL_POINTS && got[3].prim == GL_TRIANGLES);
}

static void test_no_blend_for_one_zero(void) {
    reset(); gd_blend(4, 0, 1, 5); tri(0); gd_sync();
    CHECK(!got[0].st.blend);
    reset(); gd_blend(4, 4, 4, 4); tri(0); gd_sync();
    CHECK(got[0].st.blend && got[0].st.bs == GL_ONE && got[0].st.bd == GL_ONE);
}

static void test_widescreen_placement(void) {
    reset();
    ws_configure(640, 480, 16 / 9.0f);
    fake_in_race = 1; ws_frame_shown(); ws_frame_begin();
    const float k = 854 / 640.0f;
    gd_depth_mode(1);
    /* sky tiles before the 3D scene: Backdrop, refitted to the full width when submitted */
    GdGlideVtx q[4] = { gv(100, 0), gv(300, 0), gv(100, 100), gv(300, 100) };
    for (int i = 0; i < 4; i++) q[i].oow = 1;
    gd_triangle(&q[0], &q[1], &q[2]);
    gd_tex_filter(1, 1);                 /* splits */
    for (int i = 0; i < 4; i++) q[i].x += 200;
    gd_triangle(&q[0], &q[1], &q[2]);
    gd_tex_filter(1, 1);
    /* 3D scene */
    gd_hint(0, 4);
    tri(200);
    gd_sync();
    CHECK(ngot == 3 && got[0].backdrop && got[1].backdrop && !got[2].backdrop);
    CHECK(NEAR(got[0].st.xf[0], 854 / 400.0f) && NEAR(got[1].st.xf[1], -100 * 854 / 400.0f));
    CHECK(NEAR(got[2].st.xf[0], k));
}

static void test_texture_may_submit(void) {
    /* asking for the texture may submit the recorded draws (the GL side replacing a texture they use):
       the batch being recorded survives it */
    reset();
    gd_color_combine_preset(4); tex = (GdTexture){ 7, 64, 64, 0 };
    submit_in_texture = 1;
    tri(0); gd_flush();
    tri(20); gd_tex_filter(0, 0);
    CHECK(ngot == 1);                    /* the first draw, submitted while the second was recorded */
    gd_sync();
    CHECK(ngot == 2 && got[1].count == 3 && NEAR(gotv[got[1].first].x, 20));
}

int main(void) {
    test_redundant_state_keeps_batch();
    test_combine_presets();
    test_tex_combine_and_texture();
    test_fog_modes();
    test_depth();
    test_perspective_w();
    test_discard_program();
    test_color_format();
    test_cull();
    test_primitives();
    test_no_blend_for_one_zero();
    test_widescreen_placement();
    test_texture_may_submit();
    if (fails) { printf("glidedraw: %d failed\n", fails); return 1; }
    printf("glidedraw: all passed\n");
    return 0;
}
