#pragma once
/* The Race screen (see GLOSSARY.md): where everything goes on the screen, in one unit system:
 * y 0..1 from the top of the screen, x 0..screen_w/screen_h from its left edge.
 * The moved HUD pieces are where the Widescreen view puts them (c2/widescreen.h); the touch controls
 * are placed around them. Plain numbers, no SDL or GL. */
#include "widescreen.h"

/* the touch buttons */
enum {
    RS_LEFT, RS_RIGHT,               /* steering */
    RS_GAS, RS_BRAKE, RS_HAND,       /* accelerate, brake/reverse, handbrake */
    RS_USE, RS_NEXT,                 /* use power-up, next power-up */
    RS_COIN,                         /* BUY: opens the fan */
    RS_REPAIR, RS_RECOVER,
    RS_PAUSE,
    RS_ARMOUR, RS_POWER, RS_OFFENSIVE,   /* the BUY fan */
    RS_NBUTTONS,
    RS_MAP = RS_NBUTTONS,            /* not a drawn button: a tap on the map */
    RS_SKIP                          /* nor this: a tap once the race is over */
};
typedef struct { float x, y, r; } RsDisc;

typedef struct {
    float aspect;               /* screen width / height: x runs 0..aspect */
    int hud_known;              /* the Widescreen view is set up; until then the HUD rects are empty
                                   (no race has started, so the buttons placed by them aren't shown) */
    WsRect head_up_map, held_power_up;
    WsRect map;                 /* tapped to open and close the large map: the Head-up map, or the large map itself */
    RsDisc button[RS_NBUTTONS]; /* as drawn; the touch zone is a bit larger (c2/touchcontrols.h) */
    WsRect readout;             /* the Performance readout: drawn from its top-left, tapped anywhere in it */
} RaceScreen;

/* the Race screen for a screen of screen_w x screen_h pixels; 0 if that size is not valid */
int race_screen(int screen_w, int screen_h, RaceScreen *out);
