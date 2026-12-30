#pragma once
/* The game state the port needs from Carmageddon II: whether the game is In race (see GLOSSARY.md),
 * the hooks the lifter inserts into the game's code (tools/hooks.txt), and the game-memory edits the
 * widescreen view makes. All of the game's addresses for these live in gamestate.c. */
#include "../runtime/runtime.h"

/* In race: the race loop ran during the last frame shown */
int c2_in_race(void);
/* In race the large map fills the screen, with the race in a small window */
int c2_map_open(void);
/* the race is decided (won, lost or left): the tally and the way back to the menus follow */
int c2_race_over(void);
/* the renderer has shown a frame; c2_in_race() now describes that frame */
void c2_frame_shown(void);
/* how fast the player's steering builds up. The original adds to it once per frame shown, so it depended on the
   frame rate. 0: as at 25 frames a second, one update per physics step (what the formula is written for);
   1: as at 60 (the original on a modern PC); 2: once per frame, unchanged (testing) */
enum { STEER_25, STEER_60, STEER_FRAME };
void c2_steering(int mode);

/* give the race cameras this aspect (width / height), rebuilding the sky for it when it changes;
   returns whether there was a race camera to set */
int c2_set_camera_aspect(float aspect);

/* called by the lifted game code at each address in tools/hooks.txt */
void rt_hook(CPU *c, uint32_t at);
void game_init(void);

/* debugging: log what in game memory looks like race camera data (aspect 4/3 at +0x10) and the
   pointers to it, two levels deep (C2_RACEDUMP) */
void c2_debug_log_cameras(void);
/* debugging: call once a frame; on the 4th call, logs the game's globals that changed by a small
   step (3..40) the same way at each call: frame-period counters and count-down timers (C2_SCANVARS) */
void c2_debug_scan_counters(void);
