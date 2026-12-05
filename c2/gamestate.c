/* The game state the port needs from Carmageddon II (see gamestate.h and GLOSSARY.md).
 * Every game address used at run time by the port's own code is here; the build-time patches to the
 * game's code are in tools/patches.txt. */
#include "gamestate.h"

void rt_commit(uint32_t lo, uint32_t hi);
uint32_t gheap_top(void);

/* hooks (tools/hooks.txt) */
#define HOOK_RACE_FRAME  0x4933c1u   /* the race loop (0x492950) updating the race timer, once per race frame */
#define HOOK_IMAGE_LOAD  0x53111fu   /* BRender ImageLoad: the driver's arena was just allocated into ebx */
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

void c2_frame_shown(void) {
    in_race = race_frame_now;
    race_frame_now = 0;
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
    default:
        LOG("unknown hook %x", at);
    }
}

void game_init(void) {}
