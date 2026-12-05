/* Tests for Frame pacing (platform/framepacing.c), through its interface only. */
#include <stdio.h>
#include "../platform/framepacing.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static int interval = -1, saved = -1;
static void swap_interval(int n) { interval = n; }
static void save(int cap) { saved = cap; }
static void init(int hz, int vsync, int vclock) { fp_init((FpOut){ swap_interval, save }, vsync, vclock); fp_display(hz); interval = saved = -1; }

static void test_cap_values(void) {
    init(60, 1, 0);
    CHECK(fp_cap() == 60);
    fp_set_cap(30); CHECK(fp_cap() == 30 && saved == 30);
    fp_set_cap(0); CHECK(fp_cap() == 0 && saved == 0);
    fp_set_cap(45); CHECK(fp_cap() == 60 && saved == 60);   /* not a cap: the default */
}

static void test_cycle(void) {
    init(60, 1, 0);
    fp_set_cap(30);
    fp_cycle_cap(); CHECK(fp_cap() == 60);
    fp_cycle_cap(); CHECK(fp_cap() == 120);
    fp_cycle_cap(); CHECK(fp_cap() == 0);
    fp_cycle_cap(); CHECK(fp_cap() == 30 && saved == 30);
}

static void test_swap_interval(void) {
    init(120, 1, 0);
    fp_set_cap(30); CHECK(interval == 4);
    fp_set_cap(60); CHECK(interval == 2);
    fp_set_cap(120); CHECK(interval == 1);
    fp_set_cap(0); CHECK(interval == 0);                    /* unlimited: vsync off */
    init(60, 1, 0);
    fp_set_cap(30); CHECK(interval == 2);
    fp_set_cap(120); CHECK(interval == 1);                  /* never below one refresh */
    init(90, 1, 0);
    fp_set_cap(60); CHECK(interval == 2);                   /* nearest: 1.5 rounds up */
    init(0, 1, 0);                                          /* unknown rate: 60 */
    fp_set_cap(30); CHECK(interval == 2);
    init(120, 0, 0);                                        /* vsync not allowed */
    fp_set_cap(60); CHECK(interval == 0);
}

static void test_hold_back(void) {
    init(60, 1, 0);
    fp_set_cap(60);
    uint64_t t = 1000000;
    CHECK(fp_frame_shown(t) == t);                          /* the first frame isn't held */
    /* a fast frame is held until 1/60 s (less 0.5 ms of slack) after the last */
    uint64_t due = fp_frame_shown(t + 5000);
    CHECK(due == t + 16666 - 500);
    /* a slow one isn't, and the next is timed from it */
    CHECK(fp_frame_shown(due + 30000) == due + 30000);
    CHECK(fp_frame_shown(due + 31000) == due + 30000 + 16166);
    /* unlimited: never held */
    fp_set_cap(0);
    CHECK(fp_frame_shown(t + 100000) == t + 100000);
    CHECK(fp_frame_shown(t + 100001) == t + 100001);
}

static void test_virtual_clock(void) {
    init(60, 1, 0);
    CHECK(!fp_virtual());
    init(60, 1, 25);
    CHECK(fp_virtual());
    uint32_t ms = fp_virtual_ms(); uint64_t us = fp_virtual_us();
    CHECK(fp_virtual_us() == us + 1);                       /* each read moves on 1 us */
    fp_virtual_frame();
    CHECK(fp_virtual_ms() == ms + 40);                      /* a frame is 1/25 s */
    /* frames aren't held back on the virtual clock */
    fp_set_cap(60);
    fp_frame_shown(1000000);
    CHECK(fp_frame_shown(1000001) == 1000001);
}

int main(void) {
    test_cap_values();
    test_cycle();
    test_swap_interval();
    test_hold_back();
    test_virtual_clock();
    if (fails) { printf("framepacing: %d failed\n", fails); return 1; }
    printf("framepacing: all passed\n");
    return 0;
}
