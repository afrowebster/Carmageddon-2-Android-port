/* Tests for the game-state module (c2/gamestate.c), through its interface only.
 * Guest memory is a sparse 4 GB mapping, as in the runtime. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../c2/gamestate.h"

uint8_t *g_mem;
static char last_log[512], all_log[8192];
void rt_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof last_log, fmt, ap); va_end(ap);
    size_t n = strlen(all_log); snprintf(all_log + n, sizeof all_log - n, "%s\n", last_log);
}
void rt_commit(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
static uint32_t heap_top = GUEST_HEAP_LO + 0x100000;
uint32_t gheap_top(void) { return heap_top; }

enum { RACE_FRAME = 0x4933c1, CAM_GLOBAL0 = 0x74c7b0, CAM_GLOBAL1 = 0x74c7b4, SKY_FOV = 0x67c4ac };
static CPU cpu;
static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void reset_memory(void) {
    memset(g_mem + 0x58f000, 0, 0x7a2000 - 0x58f000);
    memset(g_mem + GUEST_HEAP_LO, 0, 0x100000);
}

/* a camera actor at `actor` whose BRender camera (at `cam`) has the given aspect */
static void put_camera(uint32_t global, uint32_t actor, uint32_t cam, float aspect) {
    gw32(global, actor);
    gw32(actor + 0x5c, cam);
    gwf(cam + 8, 0.1f); gwf(cam + 0xc, 1000.0f); gwf(cam + 0x10, aspect);
}

static void test_in_race(void) {
    /* a fresh game is not in a race */
    CHECK(!c2_in_race());
    /* a frame in which the race loop ran is a race frame */
    rt_hook(&cpu, RACE_FRAME); c2_frame_shown();
    CHECK(c2_in_race());
    /* the answer describes the last frame shown, until the next one is shown */
    CHECK(c2_in_race());
    /* the first frame without the race loop (results, pause menu, wrecks gallery) ends the race */
    c2_frame_shown();
    CHECK(!c2_in_race());
    /* the race-frame hook alone changes nothing until its frame is shown */
    rt_hook(&cpu, RACE_FRAME);
    CHECK(!c2_in_race());
    c2_frame_shown();
    CHECK(c2_in_race());
    c2_frame_shown();
    CHECK(!c2_in_race());
}

static void test_hook_list(void) {
    /* every hook the lifter inserts (tools/hooks.txt) is handled */
    FILE *f = fopen("tools/hooks.txt", "r");
    CHECK(f != NULL);
    if (!f) return;
    char line[256]; int n = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned addr;
        if (sscanf(line, "%x", &addr) != 1) continue;
        last_log[0] = 0;
        rt_hook(&cpu, addr);
        if (strstr(last_log, "unknown hook")) { printf("FAIL: hook %x in tools/hooks.txt is not handled\n", addr); fails++; }
        n++;
    }
    fclose(f);
    CHECK(n > 0);
    c2_frame_shown(); c2_frame_shown();
    /* and an address that is not a hook is reported */
    last_log[0] = 0;
    rt_hook(&cpu, 0x401000);
    CHECK(strstr(last_log, "unknown hook") != NULL);
}

static void test_camera_aspect(void) {
    reset_memory();
    /* no camera actors yet (menus): nothing to widen */
    CHECK(!c2_set_camera_aspect(16.0f / 9));
    CHECK(gr16(SKY_FOV) == 0);

    /* a race camera at 4:3 is widened, and the sky is told to rebuild */
    put_camera(CAM_GLOBAL0, GUEST_HEAP_LO + 0x1000, GUEST_HEAP_LO + 0x2000, 4.0f / 3);
    CHECK(c2_set_camera_aspect(16.0f / 9));
    CHECK(grf(GUEST_HEAP_LO + 0x2000 + 0x10) == 16.0f / 9);
    CHECK(gr16(SKY_FOV) == 0xffff);

    /* already at the wanted aspect: still a camera, but the sky is left alone */
    gw16(SKY_FOV, 0);
    CHECK(c2_set_camera_aspect(16.0f / 9));
    CHECK(gr16(SKY_FOV) == 0);

    /* both camera actors are widened */
    put_camera(CAM_GLOBAL1, GUEST_HEAP_LO + 0x3000, GUEST_HEAP_LO + 0x4000, 4.0f / 3);
    CHECK(c2_set_camera_aspect(2.0f));
    CHECK(grf(GUEST_HEAP_LO + 0x2000 + 0x10) == 2.0f);
    CHECK(grf(GUEST_HEAP_LO + 0x4000 + 0x10) == 2.0f);

    /* pointers outside the heap, or data that is not a camera, are not touched */
    reset_memory();
    put_camera(CAM_GLOBAL0, 0x1234, GUEST_HEAP_LO + 0x2000, 4.0f / 3);   /* actor not in the heap */
    put_camera(CAM_GLOBAL1, GUEST_HEAP_LO + 0x3000, GUEST_HEAP_LO + 0x4000, 4.0f / 3);
    gwf(GUEST_HEAP_LO + 0x4000 + 0xc, 0.05f);                            /* yon in front of hither */
    CHECK(!c2_set_camera_aspect(16.0f / 9));
    CHECK(grf(GUEST_HEAP_LO + 0x4000 + 0x10) == 4.0f / 3);
    CHECK(gr16(SKY_FOV) == 0);
}

static void test_debug_scans(void) {
    reset_memory();
    /* a frame counter going up by 5 and a timer going down by 7; a value moving by 1 and one jumping are not logged */
    all_log[0] = 0;
    for (int f = 0; f < 4; f++) {
        gw32(0x600000, 100 + 5 * f); gw32(0x600010, 1000 - 7 * f); gw32(0x600020, f); gw32(0x600030, f * f * 10);
        c2_debug_scan_counters();
    }
    CHECK(strstr(all_log, "SCAN 00600000 += 5 5 5 (now 115)") != NULL);
    CHECK(strstr(all_log, "SCAN 00600010 -= 7 7 7 (now 979)") != NULL);
    CHECK(!strstr(all_log, "00600020") && !strstr(all_log, "00600030"));
    /* only once */
    all_log[0] = 0; c2_debug_scan_counters();
    CHECK(all_log[0] == 0);
    /* camera data in the heap (hither 0.1, yon 1000, aspect 4/3) and a global pointing at it */
    reset_memory();
    uint32_t cam = GUEST_HEAP_LO + 0x100;
    gwf(cam + 8, 0.1f); gwf(cam + 12, 1000); gwf(cam + 16, 4 / 3.0f);
    gw32(0x650000, cam);
    all_log[0] = 0;
    c2_debug_log_cameras();
    char want[64]; snprintf(want, sizeof want, "RD camera data %08x", cam);
    CHECK(strstr(all_log, want) != NULL);
    CHECK(strstr(all_log, "RD   ptr at 00650000") != NULL);
}

int main(void) {
    g_mem = mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(g_mem != MAP_FAILED);
    test_in_race();
    test_hook_list();
    test_camera_aspect();
    test_debug_scans();
    printf(fails ? "gamestate: %d failed\n" : "gamestate: ok\n", fails);
    return fails != 0;
}
