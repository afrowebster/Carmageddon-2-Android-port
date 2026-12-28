/* The Race screen: see racescreen.h and GLOSSARY.md. */
#include <math.h>
#include "racescreen.h"

int race_screen(int w, int h, RaceScreen *s) {
    if (w <= 0 || h <= 0) return 0;
    float a = (float)w / h;
    RsDisc *b = s->button;
    s->aspect = a;
    s->hud_known = ws_head_up_map(w, h, &s->head_up_map) && ws_held_power_up(w, h, &s->held_power_up);
    if (!s->hud_known) s->head_up_map = s->held_power_up = (WsRect){ 0, 0, 0, 0 };

    if (!s->hud_known || !ws_shown_map(w, h, &s->map)) s->map = (WsRect){ 0, 0, 0, 0 };

    /* left: steering */
    b[RS_LEFT]  = (RsDisc){ 0.17f, 0.80f, 0.13f };
    b[RS_RIGHT] = (RsDisc){ 0.47f, 0.80f, 0.13f };
    /* right side; the bottom-right corner stays clear (the game's own place for the Head-up map) */
    b[RS_GAS]   = (RsDisc){ a - 0.21f, 0.69f, 0.13f };
    b[RS_BRAKE] = (RsDisc){ a - 0.47f, 0.84f, 0.10f };
    /* handbrake: at the same 0.23 distance from gas as use power-up */
    b[RS_HAND]  = (RsDisc){ a - 0.149f, 0.468f, 0.08f };
    /* use power-up: in the notch between gas and brake, 0.23 from both centres, so a thumb can hold
       gas and use together (nitrous needs throttle) */
    b[RS_USE]   = (RsDisc){ a - 0.253f, 0.916f, 0.075f };
    b[RS_NEXT]  = (RsDisc){ a - 0.40f, 0.52f, 0.06f };
    b[RS_COIN]  = (RsDisc){ a - 0.23f, 0.10f, 0.055f };   /* next to pause */
    b[RS_PAUSE] = (RsDisc){ a - 0.09f, 0.10f, 0.055f };
    /* repair and recover: under the Head-up map, as far below it as the steering arrows are above the
       bottom of the screen, with the same gap between the two; clear of the camera cutout on the left */
    {
        const RsDisc *st = &b[RS_LEFT];
        const float gap = 1.0f - (st->y + st->r), r = 0.065f;
        const float l = s->head_up_map.x0, top = s->head_up_map.y1 + gap;
        b[RS_REPAIR]  = (RsDisc){ l + r, top + r, r };
        b[RS_RECOVER] = (RsDisc){ l + 3 * r + gap, top + r, r };
    }
    /* the BUY fan: on a circle around the coin, opening to the lower left, all equally spaced
       (radius 0.17 from the coin, 48 degrees apart: 0.138 between neighbours) */
    for (int i = 0; i < 3; i++) {
        float t = (195.0f + 48.0f * i) * 3.14159265f / 180.0f;
        b[RS_ARMOUR + i] = (RsDisc){ b[RS_COIN].x + 0.17f * cosf(t), b[RS_COIN].y - 0.17f * sinf(t), 0.06f };
    }
    /* the Performance readout: one line of text (up to 0.84 wide), centred just under the game's top
       HUD (which ends about a fifth of the way down), clear of the open BUY fan */
    s->readout = (WsRect){ a / 2 - 0.42f, 0.215f, a / 2 + 0.42f, 0.265f };
    return 1;
}
