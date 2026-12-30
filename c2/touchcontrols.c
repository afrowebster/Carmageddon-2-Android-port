/* The Touch controls: see touchcontrols.h and GLOSSARY.md. */
#include <math.h>
#include <string.h>
#include "touchcontrols.h"

#define NF 10                    /* fingers tracked */
#define ZONE 1.25f               /* touch zone radius / drawn radius */
#define FAN_TIMEOUT 3000         /* ms the fan stays open untouched */
#define FAN_BUY_CLOSE 400        /* ms after tapping a fan item */
#define TAP_MS 500               /* a tap on the map: let go within this time, ... */
#define TAP_MOVE 0.05f           /* ... this near to where it went down */
#define SKIP_AFTER 1500          /* ms after the end of the race: a tap before that was still meant for driving */

enum { HOLD, COIN, FAN_ITEM };
static int kind(int b) { return b == RS_COIN ? COIN : b >= RS_ARMOUR ? FAN_ITEM : HOLD; }
static int race_only(int b) { return b != RS_PAUSE; }

typedef struct { int64_t id; int active, btn, btn2, mouse, map; float x0, y0; uint32_t t0; } Finger;   /* btn2: chord partner; map: went down on the map at x0, y0, t0 */
static Finger fingers[NF];
static int held[RS_NBUTTONS];
static TcOut out;
static RaceScreen scr;
static int fan_open, fan_hover = -1, fan_force;
static uint32_t fan_until;
static int pad_mode, readout, last_race = -1;
static uint32_t over_since;

static int passed(uint32_t now, uint32_t t) { return (int32_t)(t - now) <= 0; }

static void press(int b, int down) {
    if (b < 0) return;
    if (down) { if (held[b]++ == 0) out.button(b, 1); }
    else if (held[b] > 0 && --held[b] == 0) out.button(b, 0);
}

static float dist(int b, float x, float y) {
    float dx = x - scr.button[b].x, dy = y - scr.button[b].y;
    return sqrtf(dx * dx + dy * dy);
}

static int hit(float x, float y, int race) {
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < RS_NBUTTONS; i++) {
        if (race_only(i) && !race) continue;
        if (kind(i) == FAN_ITEM && !fan_open) continue;
        float d = dist(i, x, y);
        if (d < scr.button[i].r * ZONE && d < bd) { bd = d; best = i; }
    }
    return best;
}

/* gas + use power-up and gas + handbrake: a touch inside both buttons' touch zones presses both */
static int chord_of(int b, float x, float y) {
    int cand[2], n = 0;
    if (b == RS_GAS) { cand[n++] = RS_USE; cand[n++] = RS_HAND; }
    else if (b == RS_USE || b == RS_HAND) cand[n++] = RS_GAS;
    for (int i = 0; i < n; i++) if (dist(cand[i], x, y) < scr.button[cand[i]].r * ZONE) return cand[i];
    return -1;
}
static void set_chord(Finger *f, int c) {
    if (c == f->btn2) return;
    press(f->btn2, 0); f->btn2 = c; press(c, 1);
}
static void release(Finger *f) {
    set_chord(f, -1);
    press(f->btn, 0); f->btn = -1;
}

void tc_init(const TcOut *o, int ro, int fo) {
    out = *o; readout = ro; fan_force = fo;
    memset(fingers, 0, sizeof fingers); memset(held, 0, sizeof held);
    fan_open = 0; fan_hover = -1; pad_mode = 0; last_race = -1;
}

void tc_gamepad(int active) {
    if (active && !pad_mode) for (int i = 0; i < NF; i++) if (fingers[i].active) release(&fingers[i]);
    pad_mode = active;
}

static int inside(const WsRect *r, float x, float y) { return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1; }

static void down(Finger *f, float x, float y, float nx, float ny, int race, uint32_t now) {
    f->btn = -1; f->btn2 = -1; f->mouse = 0; f->map = 0;
    if (pad_mode) {
        tc_gamepad(0);
        if (race) return;               /* In race the first touch only brings the buttons back */
    }
    f->btn = hit(x, y, race);
    int on_readout = readout && inside(&scr.readout, x, y);
    if (race == TC_RACE_OVER && last_race == race && passed(now, over_since + SKIP_AFTER) && f->btn != RS_PAUSE && !on_readout) {
        f->btn = -1;
        out.button(RS_SKIP, 1); out.button(RS_SKIP, 0);     /* (held until the game polls, as for the fan) */
        return;
    }
    if (f->btn == RS_COIN) { fan_open = !fan_open; fan_until = now + FAN_TIMEOUT; fan_hover = -1; return; }
    if (fan_open && (f->btn < 0 || kind(f->btn) != FAN_ITEM)) fan_open = 0;   /* a touch elsewhere closes it */
    if (f->btn >= 0 && kind(f->btn) == FAN_ITEM) fan_until = now + FAN_BUY_CLOSE;   /* buy, then close */
    if (on_readout) {                   /* tap the readout */
        f->btn = -1;
        if (out.readout_tap) out.readout_tap();
        return;
    }
    if (f->btn >= 0) { press(f->btn, 1); set_chord(f, chord_of(f->btn, x, y)); return; }
    if (race && inside(&scr.map, x, y)) { f->map = 1; f->x0 = x; f->y0 = y; f->t0 = now; return; }
    if (!race && out.mouse(nx, ny, TC_MOUSE_DOWN)) f->mouse = 1;   /* menus: the touch is the mouse */
}

static void move(Finger *f, float x, float y, float nx, float ny, int race) {
    if (f->mouse) { out.mouse(nx, ny, TC_MOUSE_MOVE); return; }
    if (f->map && fabsf(x - f->x0) + fabsf(y - f->y0) > TAP_MOVE) f->map = 0;    /* a slide, not a tap */
    int b = hit(x, y, race);
    if (f->btn == RS_COIN) {            /* slid off the coin: highlight the fan item under the finger */
        fan_hover = (b >= 0 && kind(b) == FAN_ITEM) ? b : -1;
        return;
    }
    if (f->btn >= 0 && kind(f->btn) == FAN_ITEM) return;
    /* sliding a finger between buttons (e.g. steer left -> right), or onto one */
    if (b != f->btn && b >= 0 && race_only(b) && kind(b) == HOLD) {
        /* press the new button (and its chord partner) before letting go of the old ones, so a button
           held both before and after (gas, sliding into the gas + use chord) is never let go */
        int c = chord_of(b, x, y);
        press(b, 1); press(c, 1);
        press(f->btn, 0); press(f->btn2, 0);
        f->btn = b; f->btn2 = c;
    }
    if (f->btn < 0) return;
    /* slid off every button, far from its own: let go */
    if (b < 0 && dist(f->btn, x, y) > scr.button[f->btn].r * 2.0f) release(f);
    else set_chord(f, chord_of(f->btn, x, y));
}

static void up(Finger *f, float nx, float ny, int race, uint32_t now) {
    if (f->mouse) out.mouse(nx, ny, TC_MOUSE_UP);
    if (f->map && race && f->btn < 0 && now - f->t0 <= TAP_MS) { out.button(RS_MAP, 1); out.button(RS_MAP, 0); }
    f->map = 0;
    if (f->btn == RS_COIN && fan_hover >= 0) {   /* hold coin, slide, release: buy */
        press(fan_hover, 1); press(fan_hover, 0);   /* the key delivery holds a quick tap until the game polls */
        fan_open = 0;
    } else if (f->btn == RS_COIN) fan_until = now + FAN_TIMEOUT;
    fan_hover = -1;
    release(f);
    f->active = 0; f->mouse = 0;
}

void tc_touch(const RaceScreen *s, int type, int64_t id, float nx, float ny, int race, uint32_t now) {
    scr = *s;
    float x = nx * s->aspect, y = ny;
    Finger *f = NULL;
    for (int i = 0; i < NF; i++) if (fingers[i].active && fingers[i].id == id) f = &fingers[i];
    if (type == TC_DOWN) {
        int nact = 0; for (int i = 0; i < NF; i++) nact += fingers[i].active;
        if (nact == 2) readout = !readout;          /* the third finger */
        if (!f) for (int i = 0; i < NF; i++) if (!fingers[i].active) { f = &fingers[i]; break; }
        if (!f) return;
        f->active = 1; f->id = id;
        down(f, x, y, nx, ny, race, now);
    } else if (f) {
        if (type == TC_MOVE) move(f, x, y, nx, ny, race);
        else up(f, nx, ny, race, now);
    }
}

static int fan_touched(void) {
    for (int i = 0; i < NF; i++)
        if (fingers[i].active && fingers[i].btn >= 0 && kind(fingers[i].btn) != HOLD) return 1;
    return 0;
}

void tc_tick(int race, uint32_t now) {
    if (fan_open && !fan_touched() && passed(now, fan_until)) fan_open = 0;
    if (!race) fan_open = 0;
    if (fan_force && race) fan_open = 1;
    if (race != last_race) {
        if (race == TC_RACE_OVER) over_since = now;
        if (!race) for (int i = 0; i < NF; i++)
            if (fingers[i].active && fingers[i].btn >= 0 && race_only(fingers[i].btn)) release(&fingers[i]);
        last_race = race;
    }
}

int tc_button_shown(int b, int race) {
    if (pad_mode) return 0;
    if (race_only(b) && !race) return 0;
    return kind(b) != FAN_ITEM || fan_open;
}
int tc_button_lit(int b) { return held[b] || (b == RS_COIN && fan_open) || b == fan_hover; }
int tc_hidden(void) { return pad_mode; }
int tc_readout_shown(void) { return readout; }
