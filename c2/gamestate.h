#pragma once
/* The game state the port needs from Carmageddon II: whether the game is In race (see GLOSSARY.md),
 * the hooks the lifter inserts into the game's code (tools/hooks.txt), and the game-memory edits the
 * widescreen view makes. All of the game's addresses for these live in gamestate.c. */
#include "../runtime/runtime.h"

/* In race: the race loop ran during the last frame shown */
int c2_in_race(void);
/* the renderer has shown a frame; c2_in_race() now describes that frame */
void c2_frame_shown(void);
/* give the race cameras this aspect (width / height), rebuilding the sky for it when it changes;
   returns whether there was a race camera to set */
int c2_set_camera_aspect(float aspect);

/* called by the lifted game code at each address in tools/hooks.txt */
void rt_hook(CPU *c, uint32_t at);
void game_init(void);
