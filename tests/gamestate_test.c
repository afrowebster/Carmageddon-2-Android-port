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
/* the original's steering function, reduced to how often it runs and with which dt */
static int steer_runs; static float steer_dt; static uint32_t steer_keys;
static void control_car(void) {
    CPU s = cpu;
    cpu.esi = steer_keys; rt_hook(&cpu, 0x4175e2);
    if (cpu.esi) { steer_runs++; steer_dt = grf(cpu.esp + 12); } else gwf(0x75bc2c + 0x125c, 0);
    rt_hook(&cpu, 0x417a12);
    cpu = s;
}
uint32_t rt_invoke(CPU *c, uint32_t fn, int n, ...) {
    va_list ap; va_start(ap, n); uint32_t a = va_arg(ap, uint32_t); va_end(ap);
    if (fn != 0x4175e0 || n != 1) return 0;
    uint32_t sp = c->esp; c->esp -= 64; gw32(c->esp + 12, a); control_car(); c->esp = sp; return 0;
}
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
        if (sscanf(line + (line[0] == '<'), "%x", &addr) != 1) continue;   /* <: before the instruction */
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

/* steps the effects take in `seconds` at this frame length (ms, alternating between two) */
static int flame_steps(int ms_a, int ms_b, int seconds) {
    int n = 0, t = 0;
    for (int i = 0; t < seconds * 1000; i++) {
        int ms = i & 1 ? ms_b : ms_a; t += ms;
        gw32(0x74d3e4, ms); c2_frame_shown();
        cpu.ecx = 8; rt_hook(&cpu, 0x4fbeec); n += cpu.ecx == 8;
    }
    return n;
}
static void test_effect_rate(void) {
    /* at 60, 90, 120 and 240 fps: 30 a second, as at 30 fps */
    int n;
    CHECK((n = flame_steps(17, 16, 20)) >= 590 && n <= 610);
    CHECK((n = flame_steps(11, 11, 20)) >= 590 && n <= 610);
    CHECK((n = flame_steps(8, 9, 20)) >= 590 && n <= 610);
    CHECK((n = flame_steps(4, 4, 20)) >= 590 && n <= 610);
    /* at 45 fps it is still 30 a second on average */
    CHECK((n = flame_steps(22, 22, 20)) >= 590 && n <= 610);
    /* 30 fps and slower: every frame, like the original */
    CHECK(flame_steps(33, 34, 20) == 598 || flame_steps(33, 34, 20) == 597);
    CHECK(flame_steps(40, 40, 20) == 500);
    CHECK(flame_steps(100, 100, 20) == 200);
    /* a frame with a step: everything as the game computed it */
    gw32(0x74d3e4, 40); c2_frame_shown();
    uint32_t p = GUEST_HEAP_LO + 0x40;
    cpu.esi = p;
    gw32(p, 7); cpu.eax = 9; rt_hook(&cpu, 0x4fbe46); CHECK(cpu.eax == 9);
    cpu.eax = 216; rt_hook(&cpu, 0x4fbbdc); CHECK(cpu.eax == 216);
    gwf(p + 4, 0.25f); rt_hook(&cpu, 0x4faeaa); CHECK(grf(p + 4) == 0.25f);
    /* a frame without: flames keep their picture, no puff yet, the lone puff keeps its strength */
    gw32(0x74d3e4, 1); c2_frame_shown();
    cpu.ecx = 9; rt_hook(&cpu, 0x4fbeec); CHECK(cpu.ecx == 8);
    cpu.eax = 9; rt_hook(&cpu, 0x4fbe46); CHECK(cpu.eax == 7);
    cpu.eax = 216; rt_hook(&cpu, 0x4fbbdc); CHECK(cpu.eax == 200);
    cpu.eax = 120; rt_hook(&cpu, 0x4fbbdc); CHECK(cpu.eax == 120);
    gwf(p + 4, 0.25f); rt_hook(&cpu, 0x4faeaa); CHECK(grf(p + 4) == 0.5f);
}

/* the steering in 2 s of frames this long: how many updates, and that its time adds up */
static int steer_updates(int ms) {
    uint32_t t = 1000; steer_runs = 0;
    gw32(0x763460, 0); gw32(0x74a5ec, t);
    cpu.ecx = 0x75bc2c; cpu.esp = GUEST_HEAP_LO + 0x800;
    for (; t < 3000; t += ms) {
        gw32(0x79efb0, t); gw32(0x74d3e4, ms);
        gwf(cpu.esp + 12, ms / 1000.f); gwf(0x75bc2c + 0x125c, 0.5f);
        control_car();
        if (grf(0x75bc2c + 0x125c) != 0.5f) return -1;          /* the turn speed survives a frame without an update */
        uint32_t p = gr32(0x74a5ec); while (p < t + ms) p += 40; gw32(0x74a5ec, p);     /* the physics */
    }
    return steer_runs;
}
static void test_steering(void) {
    steer_keys = 0x10000;
    c2_steering(STEER_25);
    static const int MS[] = { 4, 8, 16, 20, 33, 40, 80 };
    for (int i = 0; i < 7; i++) { int n = steer_updates(MS[i]); CHECK(n >= 50 && n <= 52); CHECK(steer_dt == (float)(40 * (double)0.001f)); }
    c2_steering(STEER_60);
    for (int i = 0; i < 7; i++) { int n = steer_updates(MS[i]); CHECK(n >= 118 && n <= 124); CHECK(steer_dt == 1 / 60.f); }
    c2_steering(STEER_FRAME);
    CHECK(steer_updates(20) == 100 && steer_dt == 0.02f);
    /* another car (net play): untouched */
    c2_steering(STEER_25); cpu.ecx = 0x1000000; cpu.esi = 0x10000; rt_hook(&cpu, 0x4175e2); CHECK(cpu.esi == 0x10000);
}

/* the wreck gallery's update, reduced to the buttons and the slide: presses an arrow for `held` ms at this frame length,
   a second time after `again` ms (0: not); returns how many cars it moved in 2 s */
static int gallery_moves(int ms, uint32_t held, uint32_t again) {
    static uint32_t t = 100000; uint32_t t0 = t; int moves = 0;
    for (t += 1000; t < t0 + 3000; t += ms) {
        uint32_t s = t - t0 - 1000; int down = s < held || (again && s >= again && s < again + held);
        rt_hook(&cpu, 0x46eb9e);
        cpu.ecx = 0; rt_hook(&cpu, 0x46ebe1); int before = cpu.ecx;
        cpu.eax = down; rt_hook(&cpu, 0x46ebf2);
        CHECK(!(down && before) || s > 0);
        cpu.ecx = t; cpu.edx = 5; rt_hook(&cpu, 0x46ec72);
        int left = gr32(0x688b00); left -= cpu.edx; gw32(0x688b00, left > 0 ? left : 0); gw32(0x7635ec, t);
        gw32(0x688770, 4); cpu.eax = down; rt_hook(&cpu, 0x46f2fa);
        if (cpu.eax && !gr32(0x688b00)) { gw32(0x688b00, 30); moves++; }
    }
    return moves;
}
static void test_wreck_gallery(void) {
    static const int MS[] = { 8, 16, 20, 25, 40, 60 };
    for (int i = 0; i < 6; i++) {
        CHECK(gallery_moves(MS[i], 60, 0) == 1);
        CHECK(gallery_moves(MS[i], 150, 0) == 1);
        CHECK(gallery_moves(MS[i], 1500, 0) == 1);      /* held: still one */
        CHECK(gallery_moves(MS[i], 60, 130) == 2);      /* the second during the slide: not lost */
    }
}

int main(void) {
    g_mem = mmap(NULL, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(g_mem != MAP_FAILED);
    test_in_race();
    test_hook_list();
    test_camera_aspect();
    test_debug_scans();
    test_effect_rate();
    test_steering();
    test_wreck_gallery();
    printf(fails ? "gamestate: %d failed\n" : "gamestate: ok\n", fails);
    return fails != 0;
}
