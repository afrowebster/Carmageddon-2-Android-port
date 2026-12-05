/* Frame pacing: see framepacing.h */
#include "framepacing.h"

static FpOut out;
static int display_hz = 60, vsync = 1, vclock_fps;
static int cap = 60;
static uint64_t last_us;    /* when the last frame was let through */
static uint64_t vclock_us;

void fp_init(FpOut o, int vs, int vfps) {
    out = o; display_hz = 60; vsync = vs; vclock_fps = vfps > 0 ? vfps : 0;
    cap = 60; last_us = 0; vclock_us = 0;
}
void fp_display(int hz) { display_hz = hz > 0 ? hz : 60; }

int fp_cap(void) { return cap; }
void fp_set_cap(int c) {
    if (c != 30 && c != 60 && c != 120 && c != 0) c = 60;
    cap = c;
    if (out.save) out.save(c);
    int interval = 0;
    if (c > 0 && vsync) {
        interval = (display_hz + c / 2) / c;   /* refreshes per frame */
        if (interval < 1) interval = 1;
    }
    if (out.swap_interval) out.swap_interval(interval);
}
void fp_cycle_cap(void) {
    static const int caps[] = { 30, 60, 120, 0 };
    int i = 0; while (i < 4 && caps[i] != cap) i++;
    fp_set_cap(caps[(i + 1) % 4]);
}

uint64_t fp_frame_shown(uint64_t now) {
    uint64_t min_us = cap > 0 ? 1000000ull / cap - 500 : 0;   /* a little slack so vsync sets the pace */
    uint64_t due = now;
    if (!vclock_fps && min_us && last_us && now - last_us < min_us) due = last_us + min_us;
    last_us = due;
    return due;
}

int fp_virtual(void) { return vclock_fps > 0; }
void fp_virtual_frame(void) { if (vclock_fps) vclock_us += 1000000ull / vclock_fps; }
uint64_t fp_virtual_us(void) { return 100000000ull + vclock_us++; }
uint32_t fp_virtual_ms(void) { return (uint32_t)(100000 + vclock_us / 1000); }
