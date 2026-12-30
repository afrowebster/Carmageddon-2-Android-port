#pragma once
/* The Touch controls (see GLOSSARY.md): what the fingers on the screen do. No SDL or GL: touches come in
 * as screen fractions with a clock in ms, game input goes out through TcOut, and the drawing code asks
 * what to show.
 *  - menus: the screen is a mouse (touch = move the pointer and click)
 *  - In race: the Race screen's buttons (c2/racescreen.h) hold the game's keys; a finger can slide
 *    between steering buttons, gas + use power-up and gas + handbrake form chords where their touch
 *    zones meet, and the BUY coin fans out Armour / Power / Offensive (slide and release, or tap then tap)
 *  - once the race is over the driving controls do nothing: a tap anywhere but on Pause skips the rest, the
 *    counting of the time bonus too (the game's Enter: the bonuses are paid in full)
 *  - a tap on the Head-up map opens the large map, a tap on the large map closes it
 *  - hidden while a game controller is in use, back on the next touch
 *  - three fingers toggle the performance readout; tapping the readout asks for the next frame cap */
#include <stdint.h>
#include "racescreen.h"

typedef struct {
    void (*button)(int b, int down);   /* a button's (or RS_MAP's, RS_SKIP's) game key goes down (1) or up (0) */
    /* menus: the pointer at a point of the screen (fractions 0..1); returns 0 if that is outside the
       game picture (nothing was sent) */
    int (*mouse)(float nx, float ny, int phase);
    void (*readout_tap)(void);
} TcOut;
enum { TC_MOUSE_DOWN, TC_MOUSE_MOVE, TC_MOUSE_UP };
enum { TC_DOWN, TC_MOVE, TC_UP };
enum { TC_MENUS, TC_RACE, TC_RACE_OVER };   /* in_race below; TC_RACE_OVER: In race, but the race is decided */

/* readout: the performance readout starts shown; fan_open: keep the BUY fan open In race (screenshots) */
void tc_init(const TcOut *out, int readout, int fan_open);
/* a finger went down, moved or went up at nx, ny (fractions of the screen) */
void tc_touch(const RaceScreen *s, int type, int64_t finger, float nx, float ny, int in_race, uint32_t now_ms);
/* once a frame: closes the BUY fan when due, releases race buttons when the race ends */
void tc_tick(int in_race, uint32_t now_ms);
/* a game controller is in use (1), or the last one went away (0) */
void tc_gamepad(int active);

/* for drawing */
int tc_button_shown(int b, int in_race);
int tc_button_lit(int b);        /* held, or the open coin, or the fan item under a finger */
int tc_hidden(void);             /* a game controller is in use */
int tc_readout_shown(void);
