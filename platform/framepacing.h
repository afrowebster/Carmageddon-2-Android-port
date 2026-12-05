#pragma once
/* Frame pacing: the Frame cap (see GLOSSARY.md) and how frames are timed to it, without SDL.
 *  - the cap is 30, 60, 120 or 0 = unlimited; changing it is remembered (out.save)
 *  - vsync shows a frame every n display refreshes, n chosen to match the cap on this display
 *    (120 Hz: 30 -> 4, 60 -> 2, 120 -> 1); unlimited turns vsync off
 *  - on top of vsync, frames are held back in software so the cap holds on any display
 *  - the virtual clock (testing): the game's clock advances exactly 1/fps seconds per frame, plus
 *    1 us per read so waiting loops still progress, whatever the real frame rate; no holding back */
#include <stdint.h>

typedef struct {
    void (*swap_interval)(int refreshes);   /* 0: vsync off */
    void (*save)(int cap);
} FpOut;
/* vsync: 0 never uses it (testing); vclock_fps: 0 for the real clock */
void fp_init(FpOut out, int vsync, int vclock_fps);
/* the display's refresh rate (60 until known); takes effect at the next fp_set_cap */
void fp_display(int hz);

int fp_cap(void);
/* anything other than 30, 60, 120 or 0 becomes 60 */
void fp_set_cap(int cap);
/* 30 -> 60 -> 120 -> unlimited -> 30 */
void fp_cycle_cap(void);

/* a frame was shown at real time now_us: the real time to hold the next frame back until
   (now_us if not at all) */
uint64_t fp_frame_shown(uint64_t now_us);

/* the virtual clock: whether it runs, a frame has passed, and the time in us / ms it reads */
int fp_virtual(void);
void fp_virtual_frame(void);
uint64_t fp_virtual_us(void);
uint32_t fp_virtual_ms(void);
