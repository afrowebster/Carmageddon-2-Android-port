#pragma once
/* The Widescreen view (see GLOSSARY.md): In race, the 3D scene is widened to the screen's aspect while
 * the HUD stays 4:3 in the middle, apart from the Head-up map and the Held power-up, which move to make
 * room for the touch controls. Outside a race the whole picture is 4:3 in the middle.
 *
 * The renderer draws into a target as high as the game's picture (game pixels) and as wide as the
 * screen's aspect; this module says where each draw and each piece of the game's 2D layer goes in it.
 * It knows the game's HUD, not GL: everything here is plain numbers. */

/* set up for a game picture of game_w x game_h and a screen of this aspect (width / height);
   returns the target's width in game pixels (its height is game_h) */
int ws_configure(int game_w, int game_h, float screen_aspect);
/* x of the 4:3 picture's left edge in the target */
float ws_picture_x(void);

/* the renderer has shown a frame (the frame's game state is now known, see c2/gamestate.h):
   decides whether the next frames are drawn widened */
void ws_frame_shown(void);
/* the next frames are drawn widened */
int ws_active(void);
/* the game starts drawing a new picture: what it draws before the 3D scene is Backdrop again */
void ws_frame_begin(void);
/* a 3D-scene draw has been placed since ws_frame_begin */
int ws_scene_drawn(void);

/* one draw's vertices: x and y in game pixels, oow the 1/w the game gave, depth 0 (near) .. 1; stride in bytes */
typedef struct { const float *x, *y, *oow, *depth; int stride, n; } WsVerts;
typedef struct {
    int perspective;   /* the game set its perspective-correction hint */
    int depth_test, depth_write;
} WsHints;
/* where a draw goes: target x = x * x_scale + x_offset; y += y_shift */
typedef struct { float x_scale, x_offset, y_shift; int backdrop; } WsPlacement;
WsPlacement ws_place_draw(const WsVerts *v, WsHints h);
/* a batch of placed draws is being submitted: if its Backdrop draws should be refitted to the full
   target width, returns 1 with their new x_scale and x_offset. The fit covers all the Backdrop placed
   since ws_frame_begin, so a sky split over several batches is fitted as one as long as its first
   tiles aren't submitted before its last ones are placed. */
int ws_fit_backdrop(float *x_scale, float *x_offset);

/* the game's 2D layer (game pixels) changed in rows y0..y1: copy these rectangles of it into the
   target; returns how many (at most 2) */
typedef struct { float sx0, sy0, sx1, sy1;    /* in the 2D layer, game pixels */
                 float dx0, dy0, dx1, dy1; }   /* in the target, game pixels */
    WsCopy;
int ws_layer_copies(int y0, int y1, WsCopy out[2]);

/* the target is shown as large as fits a screen of screen_w x screen_h, centred: the fraction of the
   screen's width and height it covers */
void ws_fit_screen(int screen_w, int screen_h, float *fx, float *fy);
/* where the Widescreen view puts the Head-up map on a screen of screen_w x screen_h, in the touch
   controls' units: y 0..1 from the top of the screen, x 0..screen_w/screen_h from its left edge;
   returns 0 before ws_configure */
typedef struct { float x0, y0, x1, y1; } WsRect;
int ws_head_up_map(int screen_w, int screen_h, WsRect *r);
/* where the player sees a map right now: the Head-up map, or the large map while it is open */
int ws_shown_map(int screen_w, int screen_h, WsRect *r);
/* the same for the moved Held power-up: the whole selector strip, as wide as it gets while cycling */
int ws_held_power_up(int screen_w, int screen_h, WsRect *r);

/* a point on that screen (0..1 each way) -> game pixel in the 4:3 picture; 0 if outside it or
   before ws_configure */
int ws_screen_to_game(float nx, float ny, int screen_w, int screen_h, int *gx, int *gy);
