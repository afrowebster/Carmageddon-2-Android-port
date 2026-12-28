/* The Widescreen view: see widescreen.h and GLOSSARY.md. */
#include "widescreen.h"
#include "gamestate.h"

/* the moved HUD pieces (game pixels, the game's 640x480 picture):
   the Head-up map (drawn by the game into its 2D layer at about 558,416-619,469) moves to the top-left
   corner of the screen at twice its size; the Held power-up (icon, time left and name on a dark panel
   at about 4,345-144,394, widening to x 396 while cycling, which ended up under the steering buttons)
   moves against the left screen edge, below the repair and recover touch buttons and above the
   steering arrows. The timed power-ups' column above it stays where it is */
#define MAP_X0 556
#define MAP_Y0 414
#define MAP_X1 622
#define MAP_Y1 472
#define MAP_SCALE 2
#define HUD_MARGIN 4
#define POW_Y0 340
#define POW_Y1 400.5f
#define POW_X1 420     /* the whole selector strip: it widens to about x 396 while cycling power-ups */
#define POW_TOP 262    /* top of the moved Held power-up */

/* 1/w a 3D vertex can have; HUD pieces carry 1 or garbage */
#define REAL_OOW(w) ((w) > 1e-5f && (w) < 1e4f)

static int gw, gh, vw;          /* game picture, target width */
static float xoff, wide_k;      /* the 4:3 picture's left edge; the 3D scene's stretch */
static int active, scene;       /* widened; a 3D-scene draw placed this frame */
static float bx0 = 1e9f, bx1 = -1e9f;   /* x range of this frame's Backdrop draws */

int ws_configure(int game_w, int game_h, float asp) {
    gw = game_w; gh = game_h;
    float ga = (float)gw / gh;
    if (asp < ga) asp = ga;     /* never narrower than 4:3 */
    if (asp > 2.4f) asp = 2.4f;
    vw = ((int)(gh * asp + 0.5f) + 1) & ~1;
    xoff = (vw - gw) / 2.0f;
    wide_k = (float)vw / gw;
    return vw;
}
float ws_picture_x(void) { return xoff; }

/* the large map is a 4:3 picture, the race in its small window too */
static void large_map(void) {
    if (!c2_in_race() || !c2_map_open()) return;
    active = 0;
    c2_set_camera_aspect((float)gw / gh);
}
/* only In race (menus, the pause screen and the post-race Wrecks gallery also draw 3D, and have their
   own 2D layer content), and only once the race cameras are widened */
void ws_frame_shown(void) {
    c2_frame_shown();
    active = wide_k > 1.001f && c2_in_race() && !c2_map_open() && c2_set_camera_aspect((float)gw / gh * wide_k);
    large_map();
}
int ws_active(void) { return active; }
void ws_frame_begin(void) { large_map(); scene = 0; bx0 = 1e9f; bx1 = -1e9f; }
int ws_scene_drawn(void) { return scene; }

#define VX(v, i) (*(const float *)((const char *)(v)->x + (i) * (v)->stride))
#define VY(v, i) (*(const float *)((const char *)(v)->y + (i) * (v)->stride))
#define VD(v, i) (*(const float *)((const char *)(v)->depth + (i) * (v)->stride))
#define VW(v, i) (*(const float *)((const char *)(v)->oow + (i) * (v)->stride))

enum { KEEP, STRETCH, BACKDROP };

static int kind_of(const WsVerts *v, WsHints h) {
    int n = v->n;
    if (h.perspective) {        /* 3D scene: perspective hint set and real 1/w on every vertex */
        int ok = 1;             /* (2D fills leave the hint alone and w unset) */
        for (int i = 0; i < n; i++) if (!REAL_OOW(VW(v, i))) { ok = 0; break; }
        if (ok) return STRETCH;
    }
    if (h.depth_test && n) {
        /* world draws without the perspective hint (skid marks, sparks, smoke): depth-tested with a
           real, varying 1/w per vertex */
        float w0 = 1e9f, w1 = -1e9f; int ok = 1;
        for (int i = 0; i < n; i++) { float w = VW(v, i); if (!REAL_OOW(w)) { ok = 0; break; } if (w < w0) w0 = w; if (w > w1) w1 = w; }
        if (ok && w1 - w0 > 1e-5f) return STRETCH;
        /* what is left tells itself apart by its depth. HUD pieces have one depth for all corners, or 0, and
           1/w 1 or unset. World draws without perspective correction (the repulse and electro ray arcs, the
           splinters off a car) also leave 1/w unset, but their depth varies; a sprite that faces the camera
           has one depth but a real 1/w */
        if (scene) {
            float d0 = 1e9f, d1 = -1e9f;
            for (int i = 0; i < n; i++) { float d = VD(v, i); if (d < d0) d0 = d; if (d > d1) d1 = d; }
            if (d0 > 1e-3f && (d1 - d0 > 1e-5f || (ok && w0 != 1.0f))) return STRETCH;
        }
    }
    return KEEP;
}

WsPlacement ws_place_draw(const WsVerts *v, WsHints h) {
    WsPlacement p = { 1.0f, xoff, 0.0f, 0 };
    if (!active) return p;
    int n = v->n, k = kind_of(v, h);
    if (k == STRETCH) scene = 1;
    else if (!scene && h.depth_test && h.depth_write)
        k = BACKDROP;           /* 2D tiles drawn before the 3D scene (the sky, in any number of draws) */
    else {                      /* full-width 2D: underwater tint, screen flashes */
        float x0 = 1e9f, x1 = -1e9f;
        for (int i = 0; i < n; i++) { float x = VX(v, i); if (x < x0) x0 = x; if (x > x1) x1 = x; }
        if (x0 <= 1.0f && x1 >= gw - 1.0f) k = STRETCH;
    }
    if (k != KEEP) {
        p.x_scale = wide_k;
        p.x_offset = vw / 2.0f - gw / 2.0f * wide_k;
    }
    if (k == BACKDROP) {
        p.backdrop = 1;
        for (int i = 0; i < n; i++) { float x = VX(v, i); if (x < bx0) bx0 = x; if (x > bx1) bx1 = x; }
    }
    if (k == KEEP && n) {       /* the Held power-up */
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int i = 0; i < n; i++) {
            float x = VX(v, i), y = VY(v, i);
            x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1;
            y0 = y < y0 ? y : y0; y1 = y > y1 ? y : y1;
        }
        if (x0 >= -1 && x1 <= POW_X1 && y0 >= POW_Y0 && y1 <= POW_Y1) {
            p.y_shift = POW_TOP - (POW_Y0 + 5);   /* (ws_held_power_up says where this lands) */
            p.x_offset = HUD_MARGIN;
        }
    }
    return p;
}

/* the sky tiles don't always span the whole 4:3 width (their positions follow the camera); map their
   combined x range onto the full target width so no stale pixels remain at the screen sides */
int ws_fit_backdrop(float *x_scale, float *x_offset) {
    float u0 = bx0, u1 = bx1;
    if (!(u1 - u0 > gw * 0.5f)) return 0;
    *x_scale = vw / (u1 - u0);
    *x_offset = -u0 * *x_scale;
    return 1;
}

int ws_layer_copies(int y0, int y1, WsCopy out[2]) {
    float r0 = (float)y0, r1 = (float)(y1 + 1);
    if (!active) {
        out[0] = (WsCopy){ 0, r0, (float)gw, r1,  xoff, r0, xoff + gw, r1 };
        return 1;
    }
    /* left two thirds in place (e.g. the opponent's condition bar in the lower HUD panel) */
    out[0] = (WsCopy){ 0, r0, gw * 2 / 3.0f, r1,  xoff, r0, xoff + gw * 2 / 3.0f, r1 };
    /* the Head-up map: top-left corner of the screen, MAP_SCALE times its size */
    int my0 = y0 > MAP_Y0 ? y0 : MAP_Y0, my1 = y1 + 1 < MAP_Y1 ? y1 + 1 : MAP_Y1;
    if (my0 >= my1) return 1;
    out[1] = (WsCopy){ MAP_X0, (float)my0, MAP_X1, (float)my1,
                       HUD_MARGIN, HUD_MARGIN + (my0 - MAP_Y0) * MAP_SCALE,
                       HUD_MARGIN + (MAP_X1 - MAP_X0) * MAP_SCALE, HUD_MARGIN + (my1 - MAP_Y0) * MAP_SCALE };
    return 2;
}

void ws_fit_screen(int sw, int sh, float *fx, float *fy) {
    float sa = (float)sw / sh, ta = (float)vw / gh;
    *fx = 1; *fy = 1;
    if (sa > ta) *fx = ta / sa; else *fy = sa / ta;
}

/* a rectangle of the target (game pixels) -> screen units (see ws_head_up_map) */
static WsRect target_to_screen(int sw, int sh, float x0, float y0, float x1, float y1) {
    float fx, fy; ws_fit_screen(sw, sh, &fx, &fy);
    float sa = (float)sw / sh, left = sa * (1 - fx) / 2, top = (1 - fy) / 2;
    return (WsRect){ left + x0 / vw * fx * sa, top + y0 / gh * fy, left + x1 / vw * fx * sa, top + y1 / gh * fy };
}

int ws_head_up_map(int sw, int sh, WsRect *r) {
    if (!vw || sw <= 0 || sh <= 0) return 0;
    *r = target_to_screen(sw, sh, HUD_MARGIN, HUD_MARGIN,
                          HUD_MARGIN + (MAP_X1 - MAP_X0) * MAP_SCALE, HUD_MARGIN + (MAP_Y1 - MAP_Y0) * MAP_SCALE);
    return 1;
}

int ws_shown_map(int sw, int sh, WsRect *r) {
    if (!c2_map_open()) return ws_head_up_map(sw, sh, r);
    if (!vw || sw <= 0 || sh <= 0) return 0;
    *r = target_to_screen(sw, sh, xoff, 0, xoff + gw, gh);      /* the 4:3 picture */
    return 1;
}

int ws_held_power_up(int sw, int sh, WsRect *r) {
    if (!vw || sw <= 0 || sh <= 0) return 0;
    float dy = POW_TOP - (POW_Y0 + 5);
    *r = target_to_screen(sw, sh, HUD_MARGIN, POW_Y0 + dy, HUD_MARGIN + POW_X1, POW_Y1 + dy);
    return 1;
}

int ws_screen_to_game(float nx, float ny, int sw, int sh, int *gx, int *gy) {
    if (!vw || sw <= 0 || sh <= 0) return 0;
    float fx, fy; ws_fit_screen(sw, sh, &fx, &fy);
    float x = ((nx * 2 - 1) / fx + 1) / 2 * vw - xoff, y = ((ny * 2 - 1) / fy + 1) / 2;
    if (x < 0 || x >= gw || y < 0 || y >= 1) return 0;
    *gx = (int)x; *gy = (int)(y * gh);
    return 1;
}
