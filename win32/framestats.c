/* Frame statistics: see framestats.h */
#include "framestats.h"

static FsCounts n;                          /* since the last report */
static uint64_t gl_us;                      /* this frame */
static float fps, game_ms, gl_ms, swap_ms;  /* smoothed */
static uint64_t last_end;
static uint32_t frames, t0, f0; static int started;

void fs_add(FsCounts c) { n.draws += c.draws; n.tris += c.tris; n.decodes += c.decodes; n.downloads += c.downloads; n.palettes += c.palettes; }
void fs_gl_us(uint64_t us) { gl_us += us; }

int fs_frame(uint64_t swap_us, uint64_t end_us, uint32_t game_ms_now, FsReport *r) {
    /* per-frame split: game code (everything else), GL submission, swap (waiting for the GPU / vsync) */
    if (last_end) {
        float frame = (end_us - last_end) / 1000.0f, gl = gl_us / 1000.0f, sw = swap_us / 1000.0f;
        const float a = 0.1f;
        fps += a * (1000.0f / (frame > 0.1f ? frame : 0.1f) - fps);
        gl_ms += a * (gl - gl_ms);
        swap_ms += a * (sw - swap_ms);
        game_ms += a * (frame - gl - sw - game_ms);
    }
    last_end = end_us; gl_us = 0;
    frames++;
    if (!started) { started = 1; t0 = game_ms_now; f0 = frames; }
    if (game_ms_now - t0 < 5000) return 0;
    uint32_t nf = frames - f0 ? frames - f0 : 1;
    r->frames = nf;
    r->fps = (frames - f0) * 1000.0f / (game_ms_now - t0);
    r->ms_per_frame = (game_ms_now - t0) / (float)nf;
    r->per_frame = (FsCounts){ n.draws / nf, n.tris / nf, n.decodes / nf, n.downloads / nf, n.palettes / nf };
    n = (FsCounts){ 0 };
    t0 = game_ms_now; f0 = frames;
    return 1;
}

void fs_readout(float *f, float *game, float *gl, float *sw) { *f = fps; *game = game_ms; *gl = gl_ms; *sw = swap_ms; }
