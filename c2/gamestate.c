/* The game state the port needs from Carmageddon II (see gamestate.h and GLOSSARY.md).
 * Every game address used at run time by the port's own code is here; the build-time patches to the
 * game's code are in tools/patches.txt. */
#include "gamestate.h"

void rt_commit(uint32_t lo, uint32_t hi);
uint32_t gheap_top(void);

/* hooks (tools/hooks.txt) */
#define HOOK_RACE_FRAME  0x4933c1u   /* the race loop (0x492950) updating the race timer, once per race frame */
#define HOOK_IMAGE_LOAD  0x53111fu   /* BRender ImageLoad: the driver's arena was just allocated into ebx */
#define HOOK_FLAME_NEXT     0x4fbeecu   /* FlameAnimate: a flame's picture number, just incremented, in ecx */
#define HOOK_FLAME_REPLAY   0x4fbe46u   /* the same in the action replay: the new number in eax, the old one at [esi] */
#define HOOK_COLUMN_PUFF    0x4fbbdcu   /* MungeSmokeColumn: ms since the last puff in eax, compared with COLUMN_PUFF_MS */
#define HOOK_LONE_PUFF      0x4faeaau   /* RenderSmoke: a lone puff's strength at [esi + 4], just halved */
#define HOOK_STEER          0x4175e2u   /* ControlCar4: the car in ecx, its keys just loaded into esi, dt (s) at [esp + 12] */
#define HOOK_STEER_END1     0x417a12u   /* its returns */
#define HOOK_STEER_END2     0x417a1au
#define CONTROL_CAR         0x4175e0u
#define PLAYER_CAR          0x75bc2cu
#define CAR_TURN_SPEED      0x125cu
#define LAST_TICK           0x79efb0u   /* the game's clock at the last frame, ms */
#define RACE_START          0x763460u
#define PHYSICS_TICK        0x74a5ecu   /* how far the physics has got, ms since the race start */
#define PHYSICS_MS          40
#define HOOK_WRECKS_START   0x46eb9eu   /* WrecksUpdateFunc, see tools/hooks.txt */
#define HOOK_WRECKS_BEFORE  0x46ebe1u
#define HOOK_WRECKS_BUTTON  0x46ebf2u
#define HOOK_WRECKS_SLIDE   0x46ec72u
#define HOOK_WRECKS_ACT     0x46f2fau
#define WRECKS_UPDATED      0x7635ecu   /* the time of the last update, ms */
#define WRECKS_TO_SLIDE     0x688b00u   /* how far it still has to slide */
#define WRECKS_ITEM         0x688770u   /* the item under the mouse; 3, 4: the arrows */
#define COLUMN_PUFF_MS      200         /* above it, a smoke column makes a puff every frame */
#define RACE_FINISHED       0x74d62cu   /* the race is decided */
#define MAP_VIEW            0x75b9a4u   /* 1: the head-up map, 2: the large map */
#define FRAME_PERIOD        0x74d3e4u   /* the last frame's length, ms */
#define BDD_BASE         0x10000000u /* where the 3dfx driver (3dfx_win.bdd) was lifted */

/* the race cameras: two camera actor globals; each actor's BRender camera is at +0x5c, and the
   camera's hither, yon and aspect at +0x8, +0xc, +0x10 */
static const uint32_t camera_actors[] = { 0x74c7b0, 0x74c7b4 };
#define ACTOR_CAMERA     0x5c
#define CAMERA_HITHER    0x8
#define CAMERA_YON       0xc
#define CAMERA_ASPECT    0x10
/* the sky model's cached field of view: the sky is rebuilt only when it differs from the camera's */
#define SKY_CACHED_FOV   0x67c4acu

static int race_frame_now;   /* the race loop ran since the last frame shown */
static int in_race;

int c2_in_race(void) { return in_race; }
int c2_map_open(void) { return gr32(MAP_VIEW) == 2; }
int c2_race_over(void) { return gr32(RACE_FINISHED) != 0; }

/* The game was made for 25 to 30 frames a second and advances a few effects by one step per frame shown: the
   pictures of flames, the puffs of burning cars' smoke columns, the fading of a lone puff. They take a step in
   this frame only if one is due at EFFECT_FPS; at that rate or below, in every frame, as in the original. */
#define EFFECT_FPS 30
static int effect_step = 1;
/* is a step due after this many more ms? due: the ms since the last one */
static int step_due(float *due, uint32_t ms) {
    const float period = 1000.0f / EFFECT_FPS;
    *due += ms;
    if (*due < period - 3) return 0;        /* (frame lengths are whole ms and vary a little) */
    *due -= period; if (*due > period) *due = 0;
    return 1;
}
static void effects_frame(uint32_t ms) { static float due; effect_step = step_due(&due, ms); }

/* ---- the wreck gallery: one press, one car; the slide as fast as at EFFECT_FPS ---- */
static struct { int down, seen, fresh, waiting; uint32_t now, pressed; float due; } W;
static void wrecks_act(CPU *c) {
    int item = (int)gr32(WRECKS_ITEM), arrow = item == 3 || item == 4;
    if (W.fresh && arrow) { W.waiting = 1; W.pressed = W.now; }
    if (!arrow || W.now - W.pressed > 600) W.waiting = 0;
    c->eax = W.fresh && !arrow;
    /* an arrow pressed during a slide counts when the slide is over (the game would ignore it) */
    if (W.waiting && !gr32(WRECKS_TO_SLIDE)) { c->eax = 1; W.waiting = 0; }
    W.fresh = 0;
}

void c2_frame_shown(void) {
    in_race = race_frame_now;
    race_frame_now = 0;
    effects_frame(gr32(FRAME_PERIOD));
}

static int in_heap(uint32_t a, uint32_t size) { return a >= GUEST_HEAP_LO && a + size <= gheap_top(); }

int c2_set_camera_aspect(float aspect) {
    int n = 0;
    for (int i = 0; i < 2; i++) {
        uint32_t actor = gr32(camera_actors[i]);
        if (!in_heap(actor, ACTOR_CAMERA + 4)) continue;
        uint32_t cam = gr32(actor + ACTOR_CAMERA);
        if (!in_heap(cam, CAMERA_ASPECT + 4)) continue;
        float hither = grf(cam + CAMERA_HITHER), yon = grf(cam + CAMERA_YON), asp = grf(cam + CAMERA_ASPECT);
        if (!(hither > 0 && hither < 10 && yon > hither && asp > 1.0f && asp < 4.0f)) continue;
        if (asp != aspect) {
            gwf(cam + CAMERA_ASPECT, aspect);
            gw16(SKY_CACHED_FOV, 0xffff);
        }
        n++;
    }
    return n > 0;
}

/* ---- the player's steering, independent of the frame rate ---- */
static int steer_mode;
void c2_steering(int mode) { steer_mode = mode; }
/* the physics steps this frame will take, by the game's own rule (PHILDoPhysics, 0x4b6630) */
static int physics_steps(void) {
    uint32_t from = gr32(LAST_TICK) - gr32(RACE_START), to = from + gr32(FRAME_PERIOD), at = gr32(PHYSICS_TICK);
    int n = 0;
    if (at < from) at = from / PHYSICS_MS * PHYSICS_MS;
    for (; at < to && n < 5; at += PHYSICS_MS) n++;
    return n;
}
static int steer_nested, steer_held; static uint32_t steer_turn;
static void steer_begin(CPU *c) {
    static float due;                   /* s of steering not yet done (STEER_60) */
    if (steer_mode == STEER_FRAME || steer_nested || c->ecx != PLAYER_CAR) return;
    int steps = physics_steps(), n = steps;
    float dt = (float)(PHYSICS_MS * (double)0.001f);        /* rounded as the game does it */
    if (steer_mode == STEER_60) {
        due += steps * dt; dt = 1 / 60.0f;
        for (n = 0; due >= dt - 1e-4f; due -= dt) n++;
    }
    if (!n) {                           /* nothing moves before the next step: no keys, and the turn speed as it was */
        steer_turn = gr32(c->ecx + CAR_TURN_SPEED); steer_held = 1;
        c->esi = 0;
        return;
    }
    uint32_t bits; memcpy(&bits, &dt, 4);
    steer_nested = 1;
    while (--n > 0) { CPU s = *c; rt_invoke(c, CONTROL_CAR, 1, bits); *c = s; }
    steer_nested = 0;
    gw32(c->esp + 12, bits);
}
static void steer_end(void) {
    if (steer_held) gw32(PLAYER_CAR + CAR_TURN_SPEED, steer_turn);
    steer_held = 0;
}

void rt_hook(CPU *c, uint32_t at) {
    switch (at) {
    case HOOK_RACE_FRAME:
        race_frame_now = 1;
        break;
    case HOOK_IMAGE_LOAD:
        /* place the driver image at its preferred base instead, where its code was lifted */
        rt_commit(BDD_BASE, BDD_BASE + 0x100000);
        LOG("ImageLoad: arena %08x -> %08x", c->ebx, BDD_BASE);
        c->ebx = BDD_BASE;
        break;
    case HOOK_FLAME_NEXT:
        if (!effect_step) c->ecx--;
        break;
    case HOOK_FLAME_REPLAY:
        if (!effect_step) c->eax = gr32(c->esi);
        break;
    case HOOK_COLUMN_PUFF:
        if (!effect_step && c->eax > COLUMN_PUFF_MS) c->eax = COLUMN_PUFF_MS;
        break;
    case HOOK_LONE_PUFF:
        if (!effect_step) gwf(c->esi + 4, grf(c->esi + 4) * 2);
        break;
    case HOOK_STEER: steer_begin(c); break;
    case HOOK_STEER_END1: case HOOK_STEER_END2: steer_end(); break;
    case HOOK_WRECKS_START: if (!W.seen) W.down = 0; W.seen = W.fresh = 0; break;
    case HOOK_WRECKS_BEFORE: c->ecx = W.down; break;
    case HOOK_WRECKS_BUTTON: W.fresh = c->eax && !W.down; W.down = c->eax != 0; W.seen = 1; break;
    case HOOK_WRECKS_SLIDE:
        W.now = c->ecx;
        if (!step_due(&W.due, c->ecx - gr32(WRECKS_UPDATED))) c->edx = 0;
        break;
    case HOOK_WRECKS_ACT: wrecks_act(c); break;
    default:
        LOG("unknown hook %x", at);
    }
}

void game_init(void) {}

/* ------------------------------------------------------------------ debugging */
#define GAME_DATA_LO 0x58f000u   /* the game's globals */
#define GAME_DATA_HI 0x7a2000u

void c2_debug_log_cameras(void) {
    uint32_t ranges[2][2] = { { GAME_DATA_LO, GAME_DATA_HI }, { GUEST_HEAP_LO, gheap_top() } };
    uint32_t cams[8]; int nc = 0;
    for (uint32_t a = GUEST_HEAP_LO; a + 4 <= gheap_top() && nc < 8; a += 4) {
        float f = grf(a);
        if (f > 1.3333f && f < 1.33337f && grf(a - 4) > 1 && grf(a - 8) > 0 && grf(a - 8) < 1) cams[nc++] = a - CAMERA_ASPECT;
    }
    for (int k = 0; k < nc; k++) {
        LOG("RD camera data %08x", cams[k]);
        for (int r = 0; r < 2; r++)
            for (uint32_t a = ranges[r][0]; a + 4 <= ranges[r][1]; a += 4) {
                if (gr32(a) != cams[k]) continue;
                LOG("RD   ptr at %08x", a);
                for (int r2 = 0; r2 < 2; r2++)
                    for (uint32_t a2 = ranges[r2][0]; a2 + 4 <= ranges[r2][1]; a2 += 4) {
                        uint32_t v = gr32(a2);
                        if (v <= a && a - v < 0x100) LOG("RD     ptr to %08x(+%x) at %08x", v, a - v, a2);
                    }
            }
    }
}

void c2_debug_scan_counters(void) {
    enum { N = (GAME_DATA_HI - GAME_DATA_LO) / 4 };
    static uint32_t (*snap)[N]; static int ns;
    if (ns >= 4) return;
    if (!snap) snap = malloc(sizeof *snap * 4);
    for (uint32_t i = 0; i < N; i++) snap[ns][i] = gr32(GAME_DATA_LO + 4 * i);
    if (++ns < 4) return;
#define STEP(d) ((d) >= 3 && (d) <= 40)
    for (uint32_t i = 0; i < N; i++) {
        uint32_t a = GAME_DATA_LO + 4 * i;
        uint32_t d1 = snap[1][i] - snap[0][i], d2 = snap[2][i] - snap[1][i], d3 = snap[3][i] - snap[2][i];
        if (STEP(d1) && STEP(d2) && STEP(d3)) LOG("SCAN %08x += %u %u %u (now %u)", a, d1, d2, d3, snap[3][i]);
        if (STEP(-d1) && STEP(-d2) && STEP(-d3)) LOG("SCAN %08x -= %u %u %u (now %d)", a, -d1, -d2, -d3, (int)snap[3][i]);
    }
#undef STEP
    free(snap); snap = NULL;
}
