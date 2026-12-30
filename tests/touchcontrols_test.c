/* Tests for the Touch controls (c2/touchcontrols.c), through their interface: fingers in, game keys and
 * mouse out. The Race screen is real (16:9); the game state is faked. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../c2/touchcontrols.h"
#include "../c2/gamestate.h"

void c2_frame_shown(void) {}
static int map_open; int c2_map_open(void) { return map_open; }
int c2_in_race(void) { return 1; }
int c2_set_camera_aspect(float a) { (void)a; return 1; }

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* the fakes: which keys are down, how many times each went down, the mouse, readout taps */
static int down[RS_SKIP + 1], presses[RS_SKIP + 1], mouse_events, mouse_last = -1, taps;
static void key(int b, int d) { CHECK(down[b] != d); down[b] = d; presses[b] += d; }
static int mouse(float nx, float ny, int phase) { (void)nx; (void)ny; mouse_events++; mouse_last = phase; return 1; }
static void tap(void) { taps++; }

static RaceScreen scr;
static uint32_t now;
static int race = 1;
static void reset(int readout) {
    memset(down, 0, sizeof down); memset(presses, 0, sizeof presses);
    mouse_events = 0; mouse_last = -1; taps = 0; now = 1000; race = 1;
    tc_init(&(TcOut){ key, mouse, tap }, readout, 0);
    tc_tick(race, now);
}
/* finger f at a point in Race screen units */
static void at(int type, int f, float x, float y) { tc_touch(&scr, type, f, x / scr.aspect, y, race, now); }
static void on(int type, int f, int b) { at(type, f, scr.button[b].x, scr.button[b].y); }
static int keys_down(void) { int n = 0; for (int i = 0; i < RS_NBUTTONS; i++) n += down[i]; return n; }

static void test_hold(void) {
    reset(0);
    on(TC_DOWN, 1, RS_GAS);
    CHECK(down[RS_GAS] && keys_down() == 1);
    on(TC_UP, 1, RS_GAS);
    CHECK(keys_down() == 0);
}

static void test_slide_steering(void) {
    reset(0);
    on(TC_DOWN, 1, RS_LEFT);
    on(TC_MOVE, 1, RS_RIGHT);
    CHECK(!down[RS_LEFT] && down[RS_RIGHT]);
    on(TC_UP, 1, RS_RIGHT);
    CHECK(keys_down() == 0);
}

static void test_two_fingers_same_button(void) {
    reset(0);
    on(TC_DOWN, 1, RS_GAS);
    on(TC_DOWN, 2, RS_GAS);
    on(TC_UP, 1, RS_GAS);
    CHECK(down[RS_GAS]);            /* still held by the other finger */
    on(TC_UP, 2, RS_GAS);
    CHECK(!down[RS_GAS] && presses[RS_GAS] == 1);
}

/* the point between two buttons where both touch zones overlap */
static void between(int a, int b, float *x, float *y) {
    RsDisc p = scr.button[a], q = scr.button[b];
    float d = hypotf(q.x - p.x, q.y - p.y), t = (p.r * 1.2f) / d;   /* inside a's zone, near b */
    if (t > 1) t = 0.5f;
    *x = p.x + (q.x - p.x) * t; *y = p.y + (q.y - p.y) * t;
}

static void test_gas_use_chord(void) {
    float x, y;
    reset(0);
    between(RS_GAS, RS_USE, &x, &y);
    at(TC_DOWN, 1, x, y);
    CHECK(down[RS_GAS] && down[RS_USE]);
    on(TC_MOVE, 1, RS_GAS);         /* back onto gas alone: use lets go */
    CHECK(down[RS_GAS] && !down[RS_USE]);
    at(TC_MOVE, 1, x, y);           /* and rejoins */
    CHECK(down[RS_GAS] && down[RS_USE]);
    CHECK(presses[RS_GAS] == 1);    /* gas was held all along, never let go for a moment */
    at(TC_UP, 1, x, y);
    CHECK(keys_down() == 0);
}

static void test_slide_far_off_lets_go(void) {
    reset(0);
    on(TC_DOWN, 1, RS_LEFT);
    at(TC_MOVE, 1, scr.button[RS_LEFT].x + 0.05f, scr.button[RS_LEFT].y - 0.05f);   /* a little off: held */
    CHECK(down[RS_LEFT]);
    at(TC_MOVE, 1, scr.button[RS_LEFT].x, scr.button[RS_LEFT].y - 0.4f);           /* far off: let go */
    CHECK(!down[RS_LEFT]);
    on(TC_MOVE, 1, RS_LEFT);        /* sliding back on presses it again */
    CHECK(down[RS_LEFT]);
    on(TC_UP, 1, RS_LEFT);
    CHECK(keys_down() == 0);
}

static void test_slide_onto_button(void) {
    reset(0);
    at(TC_DOWN, 1, scr.button[RS_LEFT].x, 0.4f);   /* In race, nothing there */
    CHECK(keys_down() == 0 && mouse_events == 0);
    on(TC_MOVE, 1, RS_LEFT);
    CHECK(down[RS_LEFT]);
    on(TC_UP, 1, RS_LEFT);
}

static void test_race_end_releases(void) {
    reset(0);
    on(TC_DOWN, 1, RS_GAS);
    race = 0; tc_tick(race, now);
    CHECK(!down[RS_GAS]);
    on(TC_UP, 1, RS_GAS);
    CHECK(keys_down() == 0);
}

static void test_menus_are_a_mouse(void) {
    reset(0);
    race = 0; tc_tick(race, now);
    on(TC_DOWN, 1, RS_GAS);         /* race buttons don't exist in menus */
    CHECK(keys_down() == 0 && mouse_last == TC_MOUSE_DOWN);
    at(TC_MOVE, 1, 0.5f, 0.5f);
    CHECK(mouse_last == TC_MOUSE_MOVE);
    at(TC_UP, 1, 0.5f, 0.5f);
    CHECK(mouse_last == TC_MOUSE_UP);
    on(TC_DOWN, 2, RS_PAUSE);       /* pause (Esc) works in menus too */
    CHECK(down[RS_PAUSE]);
    on(TC_UP, 2, RS_PAUSE);
}

static void test_buy_fan(void) {
    reset(0);
    CHECK(!tc_button_shown(RS_ARMOUR, race));
    on(TC_DOWN, 1, RS_COIN); on(TC_UP, 1, RS_COIN);     /* tap the coin: the fan opens */
    CHECK(tc_button_shown(RS_ARMOUR, race) && keys_down() == 0);
    on(TC_DOWN, 1, RS_POWER);                           /* tap an item: buy */
    CHECK(down[RS_POWER]);
    on(TC_UP, 1, RS_POWER);
    now += 500; tc_tick(race, now);
    CHECK(!tc_button_shown(RS_ARMOUR, race));          /* closes soon after buying */

    on(TC_DOWN, 1, RS_COIN);                            /* hold the coin, slide, release: buy */
    on(TC_MOVE, 1, RS_OFFENSIVE);
    CHECK(tc_button_lit(RS_OFFENSIVE) && !down[RS_OFFENSIVE]);
    on(TC_UP, 1, RS_OFFENSIVE);
    CHECK(presses[RS_OFFENSIVE] == 1 && !down[RS_OFFENSIVE]);
    CHECK(!tc_button_shown(RS_ARMOUR, race));

    on(TC_DOWN, 1, RS_COIN); on(TC_UP, 1, RS_COIN);     /* left alone, it closes after 3 s */
    now += 2900; tc_tick(race, now);
    CHECK(tc_button_shown(RS_ARMOUR, race));
    now += 200; tc_tick(race, now);
    CHECK(!tc_button_shown(RS_ARMOUR, race));
}

static void test_gamepad_hides(void) {
    reset(0);
    on(TC_DOWN, 1, RS_GAS);
    tc_gamepad(1);
    CHECK(tc_hidden() && keys_down() == 0 && !tc_button_shown(RS_PAUSE, race));
    on(TC_UP, 1, RS_GAS);
    on(TC_DOWN, 1, RS_GAS);         /* In race the first touch only brings the buttons back */
    CHECK(!tc_hidden() && keys_down() == 0);
    on(TC_UP, 1, RS_GAS);
    on(TC_DOWN, 1, RS_GAS);
    CHECK(down[RS_GAS]);
    on(TC_UP, 1, RS_GAS);
}

static void test_readout(void) {
    reset(0);
    at(TC_DOWN, 1, 1.0f, 0.5f); at(TC_DOWN, 2, 1.2f, 0.5f);
    CHECK(!tc_readout_shown());
    at(TC_DOWN, 3, 1.4f, 0.5f);     /* three fingers toggle it */
    CHECK(tc_readout_shown());
    at(TC_UP, 1, 1.0f, 0.5f); at(TC_UP, 2, 1.2f, 0.5f); at(TC_UP, 3, 1.4f, 0.5f);
    const float rx = (scr.readout.x0 + scr.readout.x1) / 2, ry = (scr.readout.y0 + scr.readout.y1) / 2;
    at(TC_DOWN, 1, rx, ry);         /* tap it: next Frame cap */
    CHECK(taps == 1 && keys_down() == 0);
    at(TC_UP, 1, rx, ry);
    reset(0);
    at(TC_DOWN, 1, rx, ry);         /* hidden: no tap */
    CHECK(taps == 0);
    at(TC_UP, 1, rx, ry);
}

static void test_map_tap(void) {
    reset(0);
    float x = (scr.map.x0 + scr.map.x1) / 2, y = (scr.map.y0 + scr.map.y1) / 2;
    CHECK(scr.map.x1 < 0.5f && y < 0.3f);               /* the Head-up map, top left */
    at(TC_DOWN, 1, x, y); CHECK(presses[RS_MAP] == 0);  /* on letting go */
    now += 120; at(TC_UP, 1, x, y); CHECK(presses[RS_MAP] == 1 && !down[RS_MAP] && mouse_events == 0);
    at(TC_DOWN, 1, x, y); now += 900; at(TC_UP, 1, x, y); CHECK(presses[RS_MAP] == 1);                          /* resting there */
    at(TC_DOWN, 1, x, y); at(TC_MOVE, 1, x + 0.1f, y); at(TC_UP, 1, x + 0.1f, y); CHECK(presses[RS_MAP] == 1);  /* sliding */
    at(TC_DOWN, 1, 1.0f, 0.5f); at(TC_UP, 1, 1.0f, 0.5f); CHECK(presses[RS_MAP] == 1);                          /* elsewhere */
    race = 0; at(TC_DOWN, 1, x, y); at(TC_UP, 1, x, y); CHECK(presses[RS_MAP] == 1 && mouse_events == 2); race = 1;
    /* the large map: a tap on it closes it, the buttons over it keep working */
    map_open = 1; race_screen(1920, 1080, &scr);
    at(TC_DOWN, 1, 0.9f, 0.5f); now += 100; at(TC_UP, 1, 0.9f, 0.5f); CHECK(presses[RS_MAP] == 2);
    on(TC_DOWN, 1, RS_NEXT); CHECK(down[RS_NEXT]); on(TC_UP, 1, RS_NEXT); CHECK(presses[RS_MAP] == 2);
    map_open = 0; race_screen(1920, 1080, &scr);
    /* hidden for a controller: the first touch only brings the buttons back */
    tc_gamepad(1); at(TC_DOWN, 1, x, y); at(TC_UP, 1, x, y); CHECK(presses[RS_MAP] == 2 && !tc_hidden());
}

/* the race is decided: a tap skips the rest */
static void test_skip_when_race_over(void) {
    reset(0);
    at(TC_DOWN, 1, 1.0f, 0.5f); at(TC_UP, 1, 1.0f, 0.5f); CHECK(presses[RS_SKIP] == 0);     /* racing: nothing */
    on(TC_DOWN, 1, RS_GAS);
    now += 100; race = TC_RACE_OVER; tc_tick(race, now);
    now += 500; on(TC_DOWN, 2, RS_LEFT); CHECK(presses[RS_SKIP] == 0 && down[RS_LEFT]); on(TC_UP, 2, RS_LEFT);   /* still driving */
    now += 5000; tc_tick(race, now); on(TC_MOVE, 1, RS_GAS); CHECK(presses[RS_SKIP] == 0);  /* gas held all the time: not a tap */
    on(TC_UP, 1, RS_GAS); CHECK(keys_down() == 0);
    on(TC_DOWN, 1, RS_PAUSE); CHECK(down[RS_PAUSE] && presses[RS_SKIP] == 0); on(TC_UP, 1, RS_PAUSE);
    at(TC_DOWN, 1, 1.0f, 0.5f); CHECK(presses[RS_SKIP] == 1 && !down[RS_SKIP]); at(TC_UP, 1, 1.0f, 0.5f);
    on(TC_DOWN, 1, RS_GAS); CHECK(presses[RS_SKIP] == 2 && !down[RS_GAS]); on(TC_UP, 1, RS_GAS);    /* on a button too */
    CHECK(presses[RS_SKIP] == 2 && keys_down() == 0 && mouse_events == 0);
    /* hidden controls: the first touch brings them back, the next one skips */
    tc_gamepad(1); at(TC_DOWN, 1, 1.0f, 0.5f); at(TC_UP, 1, 1.0f, 0.5f); CHECK(presses[RS_SKIP] == 2);
    at(TC_DOWN, 1, 1.0f, 0.5f); at(TC_UP, 1, 1.0f, 0.5f); CHECK(presses[RS_SKIP] == 3);
    /* the next race */
    race = TC_MENUS; tc_tick(race, now); race = TC_RACE; tc_tick(race, now); now += 9000;
    on(TC_DOWN, 1, RS_GAS); CHECK(down[RS_GAS] && presses[RS_SKIP] == 3); on(TC_UP, 1, RS_GAS);
}

int main(void) {
    ws_configure(640, 480, 16 / 9.0f);
    race_screen(1920, 1080, &scr);
    test_hold();
    test_slide_steering();
    test_two_fingers_same_button();
    test_gas_use_chord();
    test_slide_far_off_lets_go();
    test_slide_onto_button();
    test_race_end_releases();
    test_menus_are_a_mouse();
    test_buy_fan();
    test_gamepad_hides();
    test_readout();
    test_map_tap();
    test_skip_when_race_over();
    if (fails) { printf("touchcontrols: %d failed\n", fails); return 1; }
    printf("touchcontrols: all passed\n");
    return 0;
}
