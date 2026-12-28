/* Tests for the Race screen (c2/racescreen.c) with the real Widescreen view behind it: nothing on the
 * screen overlaps, on every screen shape the port runs on. The game state is faked. */
#include <math.h>
#include <stdio.h>
#include "../c2/racescreen.h"
#include "../c2/gamestate.h"

void c2_frame_shown(void) {}
int c2_map_open(void) { return 0; }
int c2_in_race(void) { return 1; }
int c2_set_camera_aspect(float a) { (void)a; return 1; }

static int fails;
static const char *shape;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, shape, #cond); fails++; } } while (0)

static int discs_overlap(RsDisc a, RsDisc b) { return hypotf(a.x - b.x, a.y - b.y) < a.r + b.r; }
static int disc_in_rect(RsDisc d, WsRect r) {   /* the disc touches the rectangle */
    float cx = fmaxf(r.x0, fminf(d.x, r.x1)), cy = fmaxf(r.y0, fminf(d.y, r.y1));
    return hypotf(d.x - cx, d.y - cy) < d.r;
}
static int rects_overlap(WsRect a, WsRect b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
static int is_fan(int b) { return b >= RS_ARMOUR; }

/* screens the port runs on: 16:10 tablets to tall phones (20:9, 21:9); 4:3 is not a target */
static const struct { const char *name; int w, h; } SCREENS[] = {
    {"16:10", 2560, 1600}, {"16:9", 1920, 1080}, {"19.5:9", 2340, 1080},
    {"20:9", 2400, 1080}, {"21:9", 2520, 1080}, {"2.4:1 and wider", 2992, 1080},
};

static void test_unconfigured(void) {
    RaceScreen s;
    shape = "unconfigured";
    CHECK(!race_screen(0, 1080, &s));
    CHECK(race_screen(1920, 1080, &s));   /* the pause button works before the game picture is set up */
    CHECK(!s.hud_known);
}

static void test_screen(int w, int h) {
    RaceScreen s;
    ws_configure(640, 480, (float)w / h);
    CHECK(race_screen(w, h, &s));
    CHECK(s.hud_known);
    for (int i = 0; i < RS_NBUTTONS; i++) {
        RsDisc b = s.button[i];
        /* on the screen */
        if (!(b.x - b.r >= 0 && b.x + b.r <= s.aspect && b.y - b.r >= 0 && b.y + b.r <= 1)) {
            printf("  button %d off the screen\n", i); CHECK(0);
        }
        /* clear of the moved HUD pieces and the performance readout */
        if (disc_in_rect(b, s.head_up_map)) { printf("  button %d over the Head-up map\n", i); CHECK(0); }
        if (disc_in_rect(b, s.held_power_up)) { printf("  button %d over the Held power-up\n", i); CHECK(0); }
        if (disc_in_rect(b, s.readout)) { printf("  button %d over the readout\n", i); CHECK(0); }
        /* clear of each other (the BUY fan only has to clear what it opens over, which is everything) */
        for (int j = i + 1; j < RS_NBUTTONS; j++) {
            if (is_fan(i) && is_fan(j)) continue;
            if (discs_overlap(b, s.button[j])) { printf("  buttons %d and %d overlap\n", i, j); CHECK(0); }
        }
    }
    CHECK(!rects_overlap(s.head_up_map, s.held_power_up));
    /* the Performance readout covers no HUD piece */
    CHECK(!rects_overlap(s.readout, s.head_up_map));
    CHECK(!rects_overlap(s.readout, s.held_power_up));
    /* the Held power-up sits between repair/recover and the steering arrows */
    CHECK(s.held_power_up.y0 >= s.button[RS_REPAIR].y + s.button[RS_REPAIR].r);
    CHECK(s.held_power_up.y1 <= s.button[RS_LEFT].y - s.button[RS_LEFT].r);
    /* repair and recover: as far below the map as the arrows are above the bottom */
    float gap = 1 - (s.button[RS_LEFT].y + s.button[RS_LEFT].r);
    CHECK(fabsf(s.button[RS_REPAIR].y - s.button[RS_REPAIR].r - s.head_up_map.y1 - gap) < 1e-4f);
}

int main(void) {
    test_unconfigured();
    for (unsigned i = 0; i < sizeof SCREENS / sizeof *SCREENS; i++) {
        shape = SCREENS[i].name;
        test_screen(SCREENS[i].w, SCREENS[i].h);
    }
    if (fails) { printf("racescreen: %d failed\n", fails); return 1; }
    printf("racescreen: all passed\n");
    return 0;
}
