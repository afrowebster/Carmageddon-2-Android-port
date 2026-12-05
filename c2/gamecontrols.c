/* The Game controls: see gamecontrols.h and GLOSSARY.md. */
#include "gamecontrols.h"

/* the win32 layer */
void dinput_key(int dik, int down);
void user32_key_event(int vk, int down);

/* the game's default keys: DirectInput code, and the virtual key for the window message (0: none) */
static const struct { int dik, vk; const char *name; } KEY[GC_COUNT] = {
    [GC_STEER_LEFT]    = {0x4B, 0,    "steer left"},       /* numpad 4 */
    [GC_STEER_RIGHT]   = {0x4D, 0,    "steer right"},      /* numpad 6 */
    [GC_ACCELERATE]    = {0x48, 0,    "accelerate"},       /* numpad 8 */
    [GC_BRAKE]         = {0x50, 0,    "brake"},            /* numpad 2 */
    [GC_HANDBRAKE]     = {0x39, 0x20, "handbrake"},        /* Space */
    [GC_USE_POWER_UP]  = {0x38, 0,    "use power-up"},     /* left Alt */
    [GC_NEXT_POWER_UP] = {0x1B, 0,    "next power-up"},    /* ] */
    [GC_REPAIR]        = {0x0E, 0x08, "repair"},           /* Backspace */
    [GC_RECOVER]       = {0xD2, 0x2D, "recover"},          /* Insert */
    [GC_BUY_ARMOUR]    = {0xD3, 0,    "buy armour"},       /* Delete */
    [GC_BUY_POWER]     = {0xCF, 0,    "buy power"},        /* End */
    [GC_BUY_OFFENSIVE] = {0xD1, 0,    "buy offensive"},    /* Page Down */
    [GC_MAP]           = {0x0F, 0x09, "map"},              /* Tab */
    [GC_COCKPIT]       = {0x2E, 'C',  "cockpit view"},     /* C */
    [GC_HORN]          = {0x23, 0,    "horn"},             /* H */
    [GC_TARGET_LOCK]   = {0x14, 0,    "target lock"},      /* T */
    [GC_UP]            = {0xC8, 0x26, "up"},
    [GC_DOWN]          = {0xD0, 0x28, "down"},
    [GC_LEFT]          = {0xCB, 0x25, "left"},
    [GC_RIGHT]         = {0xCD, 0x27, "right"},
    [GC_OK]            = {0x1C, 0x0D, "ok"},               /* Enter */
    [GC_PAUSE]         = {0x01, 0x1B, "pause"},            /* Esc */
};

static int held[GC_COUNT];

void gc_press(int c, int down) {
    if (c < 0 || c >= GC_COUNT) return;
    if (down) { if (held[c]++) return; }
    else { if (!held[c] || --held[c]) return; }
    dinput_key(KEY[c].dik, down);
    if (KEY[c].vk) user32_key_event(KEY[c].vk, down);
}

const char *gc_name(int c) { return c >= 0 && c < GC_COUNT ? KEY[c].name : "?"; }
