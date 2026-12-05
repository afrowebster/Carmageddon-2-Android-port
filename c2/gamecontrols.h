#pragma once
/* The Game controls (see GLOSSARY.md): the game's own controls, each on its key in the game's default
 * key set. Touch buttons and the game controller press Game controls; this module turns them into the
 * DirectInput key the game polls and, for keys the menus read, the window message too. Several sources
 * can hold the same control: it is let go when the last one lets go. */

enum {
    GC_STEER_LEFT, GC_STEER_RIGHT, GC_ACCELERATE, GC_BRAKE, GC_HANDBRAKE,
    GC_USE_POWER_UP, GC_NEXT_POWER_UP, GC_REPAIR, GC_RECOVER,
    GC_BUY_ARMOUR, GC_BUY_POWER, GC_BUY_OFFENSIVE,
    GC_MAP, GC_COCKPIT, GC_HORN, GC_TARGET_LOCK,
    GC_UP, GC_DOWN, GC_LEFT, GC_RIGHT,   /* menus; In race left/right turn the camera */
    GC_OK,                               /* Enter */
    GC_PAUSE,                            /* Esc: the pause menu In race, back in menus */
    GC_COUNT
};

/* a source presses (1) or lets go of (0) a Game control; out-of-range controls are ignored */
void gc_press(int control, int down);
/* its name, for logs */
const char *gc_name(int control);
