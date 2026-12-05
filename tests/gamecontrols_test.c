/* Tests for the Game controls (c2/gamecontrols.c), through their interface. The win32 layer is faked. */
#include <stdio.h>
#include <string.h>
#include "../c2/gamecontrols.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* the fakes: each key's state, and how many changes reached it */
static int dik[256], vk[256], dik_changes, vk_changes;
void dinput_key(int k, int down) { CHECK(dik[k & 255] != down); dik[k & 255] = down; dik_changes++; }
void user32_key_event(int k, int down) { CHECK(vk[k & 255] != down); vk[k & 255] = down; vk_changes++; }
static void reset(void) { memset(dik, 0, sizeof dik); memset(vk, 0, sizeof vk); dik_changes = vk_changes = 0; }

static void test_every_control_has_a_key(void) {
    for (int c = 0; c < GC_COUNT; c++) {
        reset();
        gc_press(c, 1);
        CHECK(dik_changes == 1);
        CHECK(strcmp(gc_name(c), "?") != 0);
        gc_press(c, 0);
        CHECK(dik_changes == 2);
        for (int i = 0; i < 256; i++) CHECK(!dik[i] && !vk[i]);
    }
}

static void test_pause_reaches_menus(void) {
    /* Esc: polled by the race, read from window messages by the menus */
    reset();
    gc_press(GC_PAUSE, 1);
    CHECK(dik[0x01] && vk[0x1B]);
    gc_press(GC_PAUSE, 0);
    CHECK(!dik[0x01] && !vk[0x1B]);
    gc_press(GC_OK, 1);
    CHECK(dik[0x1C] && vk[0x0D]);
    gc_press(GC_OK, 0);
}

static void test_race_controls_are_polled_only(void) {
    reset();
    gc_press(GC_ACCELERATE, 1);
    CHECK(dik[0x48] && vk_changes == 0);
    gc_press(GC_ACCELERATE, 0);
}

static void test_two_sources(void) {
    /* touch and controller both hold accelerate: one press reaches the game, let go when both let go */
    reset();
    gc_press(GC_PAUSE, 1); gc_press(GC_PAUSE, 1);
    CHECK(dik_changes == 1 && vk_changes == 1);
    gc_press(GC_PAUSE, 0);
    CHECK(dik[0x01] && vk[0x1B]);
    gc_press(GC_PAUSE, 0);
    CHECK(!dik[0x01] && !vk[0x1B]);
}

static void test_stray_releases(void) {
    reset();
    gc_press(GC_REPAIR, 0);         /* never pressed */
    gc_press(-1, 1); gc_press(GC_COUNT, 1);
    CHECK(dik_changes == 0 && vk_changes == 0);
}

int main(void) {
    test_every_control_has_a_key();
    test_pause_reaches_menus();
    test_race_controls_are_polled_only();
    test_two_sources();
    test_stray_releases();
    if (fails) { printf("gamecontrols: %d failed\n", fails); return 1; }
    printf("gamecontrols: all passed\n");
    return 0;
}
