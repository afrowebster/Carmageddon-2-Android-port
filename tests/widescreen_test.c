/* Tests for the Widescreen view (c2/widescreen.c), through its interface only.
 * The game state it asks (c2/gamestate.h) is faked here. */
#include <math.h>
#include <stdio.h>
#include "../c2/widescreen.h"
#include "../c2/gamestate.h"

static int fake_map; int c2_map_open(void) { return fake_map; }
static int fake_in_race, fake_has_camera = 1;
static float fake_aspect;
void c2_frame_shown(void) {}
int c2_in_race(void) { return fake_in_race; }
int c2_set_camera_aspect(float a) { fake_aspect = a; return fake_has_camera; }

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-3f)

typedef struct { float x, y, oow, depth; } V;
static WsPlacement place(const V *v, int n, int perspective, int depth_test, int depth_write) {
    WsVerts wv = { &v[0].x, &v[0].y, &v[0].oow, &v[0].depth, sizeof(V), n };
    return ws_place_draw(&wv, (WsHints){ perspective, depth_test, depth_write });
}
/* a quad with these corners and 1/w per corner */
static void quad(V q[4], float x0, float y0, float x1, float y1, float w0, float w1, float w2, float w3) {
    q[0] = (V){ x0, y0, w0 }; q[1] = (V){ x1, y0, w1 }; q[2] = (V){ x0, y1, w2 }; q[3] = (V){ x1, y1, w3 };
}
static void race_frame(void) { fake_in_race = 1; ws_frame_shown(); ws_frame_begin(); }

static void test_unconfigured(void) {
    int gx, gy; WsRect r;
    CHECK(!ws_screen_to_game(0.5f, 0.5f, 1920, 1080, &gx, &gy));
    CHECK(!ws_head_up_map(1920, 1080, &r));
}

static void test_target_width(void) {
    /* as wide as the screen; even; never narrower than 4:3 nor wider than 2.4:1 */
    CHECK(ws_configure(640, 480, 16 / 9.0f) == 854);
    CHECK(NEAR(ws_picture_x(), 107));
    CHECK(ws_configure(640, 480, 4 / 3.0f) == 640);
    CHECK(ws_configure(640, 480, 1.0f) == 640);
    CHECK(ws_configure(640, 480, 3.0f) == 1152);
    CHECK(NEAR(ws_picture_x(), 256));
}

static void test_when_active(void) {
    ws_configure(640, 480, 16 / 9.0f);
    /* not In race: 4:3 in the middle */
    fake_in_race = 0; ws_frame_shown();
    CHECK(!ws_active());
    V q[4]; quad(q, 0, 0, 100, 100, 0.5f, 0.5f, 0.6f, 0.6f);
    WsPlacement p = place(q, 4, 1, 1, 1);
    CHECK(p.x_scale == 1 && NEAR(p.x_offset, 107) && p.y_shift == 0 && !p.backdrop);
    /* In race: widened, with the race cameras set to the target's aspect */
    fake_in_race = 1; ws_frame_shown();
    CHECK(ws_active());
    CHECK(NEAR(fake_aspect, 854 / 480.0f));
    /* no race camera to widen: not widened */
    fake_has_camera = 0; ws_frame_shown();
    CHECK(!ws_active());
    fake_has_camera = 1;
    /* a 4:3 screen has nothing to widen */
    ws_configure(640, 480, 4 / 3.0f); ws_frame_shown();
    CHECK(!ws_active());
    ws_configure(640, 480, 16 / 9.0f);
}

static void test_large_map(void) {
    ws_configure(640, 480, 16 / 9.0f); race_frame(); CHECK(ws_active() && NEAR(fake_aspect, 854 / 480.0f));
    /* the player opens it: from the next picture on 4:3, the 2D layer as one piece in the middle */
    fake_map = 1; ws_frame_begin();
    CHECK(!ws_active() && NEAR(fake_aspect, 640 / 480.0f));
    WsCopy c[2]; CHECK(ws_layer_copies(0, 479, c) == 1 && c[0].sx1 == 640 && NEAR(c[0].dx0, 107) && NEAR(c[0].dx1, 747));
    race_frame(); CHECK(!ws_active());
    fake_map = 0; race_frame(); CHECK(ws_active() && NEAR(fake_aspect, 854 / 480.0f));
}
static void test_draw_kinds(void) {
    ws_configure(640, 480, 16 / 9.0f);
    race_frame();
    const float k = 854 / 640.0f, off = 854 / 2.0f - 320 * k;
    V q[4];
    /* sky tile before the 3D scene: Backdrop */
    quad(q, 0, 0, 320, 100, 1, 1, 1, 1);
    WsPlacement p = place(q, 4, 0, 1, 1);
    CHECK(p.backdrop && NEAR(p.x_scale, k) && NEAR(p.x_offset, off));
    CHECK(!ws_scene_drawn());
    /* 3D scene: perspective hint and real 1/w */
    quad(q, 100, 100, 200, 200, 0.5f, 0.5f, 0.6f, 0.6f);
    p = place(q, 4, 1, 1, 1);
    CHECK(!p.backdrop && NEAR(p.x_scale, k) && NEAR(p.x_offset, off));
    CHECK(ws_scene_drawn());
    /* the same kind of 2D tile after the 3D scene is not Backdrop: HUD, kept 4:3 */
    quad(q, 200, 10, 300, 40, 1, 1, 1, 1);
    p = place(q, 4, 0, 1, 1);
    CHECK(!p.backdrop && p.x_scale == 1 && NEAR(p.x_offset, 107));
    /* perspective hint but a vertex without a real 1/w: kept */
    quad(q, 100, 100, 200, 200, 0.5f, 0.5f, 0.6f, 0);
    p = place(q, 4, 1, 0, 0);
    CHECK(p.x_scale == 1);
    /* skid mark: no hint, depth-tested, varying real 1/w: stretched */
    quad(q, 100, 300, 140, 310, 0.2f, 0.2f, 0.3f, 0.3f);
    p = place(q, 4, 0, 1, 0);
    CHECK(NEAR(p.x_scale, k));
    /* repulse ray: no hint, 1/w unset, but a depth that varies: stretched */
    quad(q, 160, 230, 270, 330, 2.5e-29f, 0.49f, 2.5e-29f, 2.5e-29f);
    q[0].depth = 0.9535f; q[1].depth = 0.9607f; q[2].depth = 0.956f; q[3].depth = 0.958f;
    p = place(q, 4, 0, 1, 0);
    CHECK(NEAR(p.x_scale, k) && NEAR(p.x_offset, off));
    /* HUD pieces with 1/w unset: one depth, or rounding noise at the front: kept */
    for (int i = 0; i < 4; i++) q[i].depth = 0.249996f;
    CHECK(place(q, 4, 0, 1, 0).x_scale == 1);
    for (int i = 0; i < 4; i++) q[i].depth = i * 6e-8f;
    CHECK(place(q, 4, 0, 1, 0).x_scale == 1);
    /* a splinter: opaque, 1/w unset at some corners, depth varies: stretched like the car it flies off */
    quad(q, 331, 268, 333, 271, 0, 0.676f, 1.4e-37f, 0.676f);
    q[0].depth = 0.961054f; q[1].depth = 0.961077f; q[2].depth = 0.96106f; q[3].depth = 0.96107f;
    p = place(q, 4, 1, 1, 1);
    CHECK(NEAR(p.x_scale, k) && NEAR(p.x_offset, off) && !p.backdrop);
    /* a sprite facing the camera: a real 1/w, the same at every corner: stretched */
    quad(q, 300, 200, 340, 240, 0.2f, 0.2f, 0.2f, 0.2f);
    for (int i = 0; i < 4; i++) q[i].depth = 0.8f;
    CHECK(NEAR(place(q, 4, 0, 1, 0).x_scale, k));
    /* the opponent's condition bar: opaque, one depth, 1/w unset: kept */
    quad(q, 108, 460, 208, 467, 0, 1.4e-37f, 0, 1.4e-37f);
    for (int i = 0; i < 4; i++) q[i].depth = 0.249996f;
    CHECK(place(q, 4, 1, 1, 1).x_scale == 1);
    for (int i = 0; i < 4; i++) q[i].depth = 0;
    /* HUD piece with w = 1 everywhere, depth-tested: kept */
    quad(q, 100, 300, 140, 310, 1, 1, 1, 1);
    p = place(q, 4, 0, 1, 0);
    CHECK(p.x_scale == 1);
    /* full-width 2D (underwater tint): stretched */
    quad(q, 0, 0, 640, 480, 0, 0, 0, 0);
    p = place(q, 4, 0, 0, 0);
    CHECK(NEAR(p.x_scale, k) && !p.backdrop);
    /* a new frame: Backdrop again before its 3D scene */
    ws_frame_begin();
    CHECK(!ws_scene_drawn());
    quad(q, 0, 0, 320, 100, 1, 1, 1, 1);
    CHECK(place(q, 4, 0, 1, 1).backdrop);
    ws_fit_backdrop(&(float){0}, &(float){0});
}

static void test_backdrop_fit(void) {
    ws_configure(640, 480, 16 / 9.0f);
    race_frame();
    V q[4];
    /* two sky tiles covering x 100..500: refitted to the full 854 */
    quad(q, 100, 0, 300, 100, 1, 1, 1, 1); place(q, 4, 0, 1, 1);
    quad(q, 300, 0, 500, 100, 1, 1, 1, 1); place(q, 4, 0, 1, 1);
    float xs, xo;
    CHECK(ws_fit_backdrop(&xs, &xo));
    CHECK(NEAR(xs, 854 / 400.0f) && NEAR(xo, -100 * 854 / 400.0f));
    /* a narrow Backdrop (under half the picture) is left as placed */
    race_frame();
    quad(q, 100, 0, 300, 100, 1, 1, 1, 1); place(q, 4, 0, 1, 1);
    CHECK(!ws_fit_backdrop(&xs, &xo));
    /* the fit covers the frame's whole Backdrop, however the renderer splits it into batches: the rest of
       the sky after a mid-sky submit is fitted with the tiles before it */
    quad(q, 300, 0, 500, 100, 1, 1, 1, 1); place(q, 4, 0, 1, 1);
    CHECK(ws_fit_backdrop(&xs, &xo));
    CHECK(NEAR(xs, 854 / 400.0f) && NEAR(xo, -100 * 854 / 400.0f));
    /* the next frame starts empty */
    race_frame();
    CHECK(!ws_fit_backdrop(&xs, &xo));
}

static void test_held_power_up(void) {
    ws_configure(640, 480, 16 / 9.0f);
    race_frame();
    V q[4];
    quad(q, 100, 100, 200, 200, 0.5f, 0.5f, 0.6f, 0.6f); place(q, 4, 1, 1, 1);   /* 3D scene first */
    /* the panel, widened to x 396 while cycling: moved against the left edge, up to y 262 */
    quad(q, 4, 345, 396, 394, 1, 1, 1, 1);
    WsPlacement p = place(q, 4, 0, 0, 0);
    CHECK(p.x_scale == 1 && p.x_offset == 4 && NEAR(p.y_shift, 262 - 345));
    /* something wider in that band is not the Held power-up */
    quad(q, 4, 345, 500, 394, 1, 1, 1, 1);
    p = place(q, 4, 0, 0, 0);
    CHECK(p.y_shift == 0 && NEAR(p.x_offset, 107));
    /* not In race: never moved */
    fake_in_race = 0; ws_frame_shown();
    quad(q, 4, 345, 396, 394, 1, 1, 1, 1);
    CHECK(place(q, 4, 0, 0, 0).y_shift == 0);
}

static void test_layer_copies(void) {
    ws_configure(640, 480, 16 / 9.0f);
    WsCopy c[2];
    /* not In race: the whole changed rows, 4:3 in the middle */
    fake_in_race = 0; ws_frame_shown();
    CHECK(ws_layer_copies(10, 19, c) == 1);
    CHECK(c[0].sx0 == 0 && c[0].sx1 == 640 && c[0].sy0 == 10 && c[0].sy1 == 20);
    CHECK(NEAR(c[0].dx0, 107) && NEAR(c[0].dx1, 747) && c[0].dy0 == 10 && c[0].dy1 == 20);
    /* In race, rows above the Head-up map: only the left two thirds, in place */
    fake_in_race = 1; ws_frame_shown();
    CHECK(ws_layer_copies(10, 19, c) == 1);
    CHECK(NEAR(c[0].sx1, 640 * 2 / 3.0f) && NEAR(c[0].dx0, 107));
    /* rows with the Head-up map: it also goes to the top-left corner at twice its size */
    CHECK(ws_layer_copies(400, 479, c) == 2);
    CHECK(c[1].sx0 == 556 && c[1].sx1 == 622 && c[1].sy0 == 414 && c[1].sy1 == 472);
    CHECK(c[1].dx0 == 4 && c[1].dx1 == 4 + 66 * 2 && c[1].dy0 == 4 && c[1].dy1 == 4 + 58 * 2);
    /* part of it changed: only those rows */
    CHECK(ws_layer_copies(420, 429, c) == 2);
    CHECK(c[1].sy0 == 420 && c[1].sy1 == 430 && c[1].dy0 == 4 + 6 * 2 && c[1].dy1 == 4 + 16 * 2);
}

static void test_screen_mapping(void) {
    int gx, gy;
    /* 16:9 screen, 16:9 target: the 4:3 picture is in the middle */
    ws_configure(640, 480, 16 / 9.0f);
    CHECK(ws_screen_to_game(0.5f, 0.5f, 1920, 1080, &gx, &gy) && gx == 320 && gy == 240);
    CHECK(!ws_screen_to_game(0.05f, 0.5f, 1920, 1080, &gx, &gy));   /* in the widened part */
    /* a screen wider than 2.4:1: the target is shown with bars at the sides */
    ws_configure(640, 480, 2.4f);
    float fx, fy; ws_fit_screen(2560, 1000, &fx, &fy);
    CHECK(NEAR(fx, 2.4f / 2.56f) && fy == 1);
    CHECK(ws_screen_to_game(0.5f, 0.0f, 2560, 1000, &gx, &gy) && gx == 320 && gy == 0);
    /* a taller window than the target: bars above and below */
    ws_configure(640, 480, 16 / 9.0f);
    ws_fit_screen(1600, 1200, &fx, &fy);
    CHECK(fx == 1 && NEAR(fy, (4 / 3.0f) / (854 / 480.0f)));
}

static void test_head_up_map_on_screen(void) {
    WsRect r;
    /* 16:9: the target fills the screen; the map is 4..136 x 4..120 of the 480 rows */
    ws_configure(640, 480, 1920 / 1080.0f);
    CHECK(ws_head_up_map(1920, 1080, &r));
    CHECK(fabsf(r.x0 - 4 / 480.0f) < 2e-3f && fabsf(r.x1 - 136 / 480.0f) < 2e-3f);
    CHECK(fabsf(r.y0 - 4 / 480.0f) < 2e-3f && fabsf(r.y1 - 120 / 480.0f) < 2e-3f);
    /* wider than 2.4:1: the picture has bars at the sides, and the map moves in with it */
    ws_configure(640, 480, 2560 / 1000.0f);
    CHECK(ws_head_up_map(2560, 1000, &r));
    CHECK(NEAR(r.x0, (2.56f - 2.4f) / 2 + 4 / 480.0f) && NEAR(r.y1, 120 / 480.0f));
}

int main(void) {
    test_unconfigured();
    test_target_width();
    test_when_active();
    test_large_map();
    test_draw_kinds();
    test_backdrop_fit();
    test_held_power_up();
    test_layer_copies();
    test_screen_mapping();
    test_head_up_map_on_screen();
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("widescreen: all passed\n");
    return 0;
}
