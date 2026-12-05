#pragma once
/* Frame statistics: the Performance readout's numbers (smoothed per frame) and the per-frame averages
 * the renderer logs every 5 seconds. Plain numbers: the renderer reports what it did and when. */
#include <stdint.h>

typedef struct { uint32_t draws, tris, decodes, downloads, palettes; } FsCounts;
/* the renderer did this much work (added up until the next report) */
void fs_add(FsCounts c);
/* time spent issuing GL work this frame */
void fs_gl_us(uint64_t us);

/* every 5 seconds of game clock: frames per second, ms per frame and the work per frame */
typedef struct { float fps, ms_per_frame; FsCounts per_frame; uint32_t frames; } FsReport;
/* a frame was shown: its swap took swap_us and ended at end_us (real clock, us); game_ms is the game
   clock. Returns 1 and fills *r when a report is due. */
int fs_frame(uint64_t swap_us, uint64_t end_us, uint32_t game_ms, FsReport *r);

/* for the Performance readout: frames per second and ms per frame in game code, GL and swap */
void fs_readout(float *fps, float *game, float *gl, float *swap);
