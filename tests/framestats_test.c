/* Tests for Frame statistics (win32/framestats.c), through its interface only. */
#include <math.h>
#include <stdio.h>
#include "../win32/framestats.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define NEAR(a, b, e) (fabsf((a) - (b)) < (e))

int main(void) {
    FsReport r;
    /* 60 frames a second for 5 s: 16.667 ms each, 4 of them GL, 10 swap; 100 draws and 300 triangles each */
    uint64_t us = 1000000; uint32_t ms = 100000;
    int reports = 0;
    for (int f = 0; f <= 300; f++) {
        fs_add((FsCounts){ .draws = 100, .tris = 300 });
        if (f == 0) fs_add((FsCounts){ .decodes = 30, .downloads = 30, .palettes = 300 });
        fs_gl_us(4000);
        us += 16667; ms = 100000 + (uint32_t)(f * 50 / 3);
        if (fs_frame(10000, us, ms, &r)) {
            reports++;
            CHECK(f == 300);
            CHECK(r.frames == 300 && NEAR(r.fps, 60, 0.1f) && NEAR(r.ms_per_frame, 16.67f, 0.01f));
            /* the counts include the frame before the first one timed */
            CHECK(r.per_frame.draws == 100 && r.per_frame.tris == 301 && r.per_frame.decodes == 0 && r.per_frame.palettes == 1);
        }
    }
    CHECK(reports == 1);
    /* the readout settles on the split */
    float fps, game, gl, sw; fs_readout(&fps, &game, &gl, &sw);
    CHECK(NEAR(fps, 60, 0.1f) && NEAR(gl, 4, 0.01f) && NEAR(sw, 10, 0.01f) && NEAR(game, 2.667f, 0.01f));
    /* the counts start again after a report */
    for (int f = 1; f <= 300; f++) { fs_add((FsCounts){ .draws = 7 }); us += 16667; if (fs_frame(0, us, ms + f * 50 / 3, &r)) CHECK(r.per_frame.draws == 7); }
    if (fails) { printf("framestats: %d failed\n", fails); return 1; }
    printf("framestats: all passed\n");
    return 0;
}
