/* 3dfx Glide 2.x on OpenGL ES 3.
 *
 * The game's BRender driver (hardware_3dfx.bdd) talks to glide2x.dll. This file is that DLL:
 *  - the Glide render state and primitives become draw records in win32/glidedraw.c (no GL there);
 *    this file draws them with one shader that implements Glide's colour/alpha combine units,
 *    texture combine (one TMU), chroma key, alpha test and table fog
 *  - TMU memory is emulated as a byte array; textures are decoded to RGBA8 on first use and cached
 *    by (address, format, size, palette generation)
 *  - the frame is rendered into an FBO at a multiple of the game resolution, then scaled to the
 *    screen; linear-frame-buffer writes are overlaid as a texture (unwritten pixels keep the 3D image)
 */
#include <math.h>
#include "win32.h"
#include "../platform/plat.h"
#include "../c2/widescreen.h"
#include "glidedraw.h"

/* ------------------------------------------------------------------ state */
#define TMU_MEM (4u << 20)
#define VBO_BYTES (8u << 20)

typedef GdVtx HVtx;

typedef struct {
    uint32_t addr; int fmt, small_lod, large_lod, aspect;
    uint32_t palgen;
    GLuint tex; int w, h;
    uint32_t last_use;
    GLint p_min, p_mag, p_ws, p_wt;   /* sampler state last applied to this texture */
} TexEnt;
#define NTEX 2048

static struct {
    int inited, open;
    int gw, gh;                  /* game resolution */
    int scale, fw, fh;           /* FBO size */
    GLuint fbo, fbtex, fbdepth;
    GLuint prog, vao, vbo;
    GLuint progs[2];   /* [0] without discard (keeps the GPU's early depth / hidden-surface removal), [1] with alpha test + chroma key */
    GLuint blit_prog, blit_vao, blit_vbo;
    GLuint lfbtex; uint16_t *lfbbuf; uint16_t *lfbfill;
    GLuint fogtex;
    uint8_t fogtab[64]; int fog_dirty;
    /* textures */
    uint8_t *tmu;
    uint32_t pal[256]; uint32_t palgen;
    uint32_t src_addr; int src_fmt, src_small, src_large, src_aspect; int src_valid;
    TexEnt tc[NTEX]; uint32_t tick;
    TexEnt *cur;
    uint32_t frames;
    int in3d;
    size_t vbo_off;
    uint32_t st_draws, st_uploads, st_downloads, st_pal, st_tris;   /* per-second statistics */
    /* the render target is vw x gh game pixels, laid out by the Widescreen view (c2/widescreen.h) */
    int vw;
} G;

/* ------------------------------------------------------------------ shaders */
static const char *VS =
"#version 300 es\n"
"precision highp float;\n"
"layout(location=0) in vec4 a_pos;\n"     /* x, y, depth(0..1), oow */
"layout(location=1) in vec4 a_col;\n"
"layout(location=2) in vec3 a_tex;\n"     /* s, t, vertex 1/w (fog) */
"uniform vec2 u_scr; uniform vec2 u_xf;\n"
"out vec4 v_col; out vec2 v_tex; out float v_w;\n"
"void main() {\n"
"  float w = a_pos.w > 0.0 ? 1.0 / a_pos.w : 1.0;\n"
"  vec2 n = vec2((a_pos.x * u_xf.x + u_xf.y) / u_scr.x * 2.0 - 1.0, 1.0 - a_pos.y / u_scr.y * 2.0);\n"
"  gl_Position = vec4(n * w, (a_pos.z * 2.0 - 1.0) * w, w);\n"
"  v_col = a_col / 255.0; v_tex = a_tex.xy; v_w = a_tex.z > 0.0 ? 1.0 / a_tex.z : w;\n"
"}\n";

static const char *FS =
"#version 300 es\n"
"precision highp float;\n"
"in vec4 v_col; in vec2 v_tex; in float v_w;\n"
"uniform sampler2D u_tex; uniform sampler2D u_fogt;\n"
"uniform ivec4 u_cc; uniform int u_ccinv;\n"   /* func, factor, local, other */
"uniform ivec4 u_ac; uniform int u_acinv;\n"
"uniform int u_tc; uniform vec2 u_tscale;\n"
"uniform vec4 u_const;\n"
"uniform int u_afunc; uniform float u_aref;\n"
"uniform int u_chroma; uniform vec3 u_ckey;\n"
"uniform int u_fog; uniform vec3 u_fogc;\n"
"out vec4 o;\n"
"vec3 cfactor(int f, vec3 loc, float loca, float otha, float texa) {\n"
"  if (f == 0) return vec3(0.0); if (f == 1) return loc; if (f == 2) return vec3(otha); if (f == 3) return vec3(loca);\n"
"  if (f == 4) return vec3(texa); if (f == 8) return vec3(1.0); if (f == 9) return 1.0 - loc;\n"
"  if (f == 10) return vec3(1.0 - otha); if (f == 11) return vec3(1.0 - loca); if (f == 12) return vec3(1.0 - texa);\n"
"  return vec3(0.0); }\n"
"vec3 comb(int fn, vec3 f, vec3 loc, float loca, vec3 oth) {\n"
"  if (fn == 0) return vec3(0.0); if (fn == 1) return loc; if (fn == 2) return vec3(loca);\n"
"  if (fn == 3) return f * oth; if (fn == 4) return f * oth + loc; if (fn == 5) return f * oth + loca;\n"
"  if (fn == 6) return f * (oth - loc); if (fn == 7) return f * (oth - loc) + loc; if (fn == 8) return f * (oth - loc) + loca;\n"
"  if (fn == 9) return f * (-loc) + loc; if (fn == 16) return f * (-loc) + loca;\n"
"  return loc; }\n"
"bool cmpf(int fn, float a, float b) {\n"
"  if (fn == 0) return false; if (fn == 1) return a < b; if (fn == 2) return a == b; if (fn == 3) return a <= b;\n"
"  if (fn == 4) return a > b; if (fn == 5) return a != b; if (fn == 6) return a >= b; return true; }\n"
"void main() {\n"
"  vec4 vc = clamp(v_col, 0.0, 1.0);\n"
"  vec4 tx = vec4(0.0);\n"
"  if (u_tc == 1) tx = vec4(1.0); else if (u_tc == 2) tx = texture(u_tex, v_tex * u_tscale);\n"
"#ifdef ALLOW_DISCARD\n"
"  if (u_chroma != 0 && u_tc == 2 && all(lessThan(abs(tx.rgb - u_ckey), vec3(0.5 / 255.0)))) discard;\n"
"#endif\n"
"  vec3 cl = u_cc.z == 1 ? u_const.rgb : vc.rgb; float cla = u_ac.z == 1 ? u_const.a : vc.a;\n"
"  vec3 co = u_cc.w == 1 ? tx.rgb : (u_cc.w == 2 ? u_const.rgb : vc.rgb);\n"
"  float aoth = u_ac.w == 1 ? tx.a : (u_ac.w == 2 ? u_const.a : vc.a);\n"
"  float aloc = u_ac.z == 1 ? u_const.a : vc.a;\n"
"  float coth_a = u_cc.w == 1 ? tx.a : (u_cc.w == 2 ? u_const.a : vc.a);\n"
"  vec3 rgb = comb(u_cc.x, cfactor(u_cc.y, cl, aloc, coth_a, tx.a), cl, aloc, co);\n"
"  float a = comb(u_ac.x, cfactor(u_ac.y, vec3(aloc), aloc, aoth, tx.a), vec3(aloc), aloc, vec3(aoth)).x;\n"
"  if (u_ccinv != 0) rgb = 1.0 - rgb; if (u_acinv != 0) a = 1.0 - a;\n"
"  rgb = clamp(rgb, 0.0, 1.0); a = clamp(a, 0.0, 1.0);\n"
"#ifdef ALLOW_DISCARD\n"
"  if (!cmpf(u_afunc, floor(a * 255.0 + 0.5), u_aref)) discard;\n"
"#endif\n"
"  if (u_fog == 1) {\n"
"    float w = max(v_w, 1.0); float k = floor(log2(w)); float m = w / exp2(k);\n"
"    float idx = clamp(4.0 * k + 8.0 - 8.0 / m, 0.0, 63.0);\n"
"    float f = texture(u_fogt, vec2((idx + 0.5) / 64.0, 0.5)).r;\n"
"    rgb = mix(rgb, u_fogc, f);\n"
"  } else if (u_fog == 2) rgb = mix(rgb, u_fogc, vc.a);\n"
"  o = vec4(rgb, a);\n"
"}\n";

static const char *BVS =
"#version 300 es\n"
"layout(location=0) in vec4 a; out vec2 t;\n"
"void main() { gl_Position = vec4(a.xy, 0.0, 1.0); t = a.zw; }\n";
static const char *BFS =
"#version 300 es\n"
"precision mediump float; in vec2 t; uniform sampler2D s; uniform int u_key; out vec4 o;\n"
"void main() { vec4 c = texture(s, t); if (u_key != 0 && c.a < 0.5) discard; o = vec4(c.rgb, 1.0); }\n";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[4096]; glGetShaderInfoLog(s, sizeof log, NULL, log); rt_fatal("shader: %s", log); }
    return s;
}
static GLuint link(const char *vs, const char *fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compile(GL_VERTEX_SHADER, vs));
    glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[4096]; glGetProgramInfoLog(p, sizeof log, NULL, log); rt_fatal("link: %s", log); }
    return p;
}
/* uniform location, looked up once per call site (lookups by name are slow on some GL drivers) */
typedef struct { GLint scr, xf, cc, ccinv, ac, acinv, cnst, afunc, aref, chroma, ckey, fog, fogc, tex, fogt, tc, tscale; } Loc;
static Loc L[2];
#define U(p, n) ({ static GLint _l = -2; static GLuint _p; if (_l == -2 || _p != (p)) { _l = glGetUniformLocation(p, n); _p = (p); } _l; })

static void gs_reset(void);
static void sync_gl(void) { gd_sync(); }
void glide_screenshot(const char *path);
/* C2_PROF: log frame stages that take longer than 20 ms */
static int prof = -1;
/* frame timing for the on-screen performance readout */
#include <time.h>
static inline uint64_t now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000ull + ts.tv_nsec / 1000; }
static uint64_t perf_gl_us, perf_swap_us;            /* accumulated this frame */
static float perf_fps, perf_game_ms, perf_gl_ms, perf_swap_ms;  /* smoothed, for display */
void glide_perf(float *fps, float *game, float *gl, float *swap) { *fps = perf_fps; *game = perf_game_ms; *gl = perf_gl_ms; *swap = perf_swap_ms; }
void rt_prof_report_reset(void);
static uint32_t prof_t(void) { return plat_ticks(); }

static void setup_fbo(void) {
    int dw, dh; plat_drawable_size(&dw, &dh);
    int s = dh / G.gh; if (s < 1) s = 1; if (s > 4) s = 4;
    if (getenv("C2_SCALE")) s = atoi(getenv("C2_SCALE"));
    /* fill the screen: the target is as wide as the display's aspect ratio */
    float asp = plat_screen_aspect();
    if (getenv("C2_ASPECT")) asp = (float)atof(getenv("C2_ASPECT"));
    G.vw = ws_configure(G.gw, G.gh, asp);
    G.scale = s; G.fw = G.vw * s; G.fh = G.gh * s;
    if (!G.fbo) { glGenFramebuffers(1, &G.fbo); glGenTextures(1, &G.fbtex); glGenRenderbuffers(1, &G.fbdepth); }
    glBindTexture(GL_TEXTURE_2D, G.fbtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, G.fw, G.fh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindRenderbuffer(GL_RENDERBUFFER, G.fbdepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, G.fw, G.fh);
    glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.fbtex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, G.fbdepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) rt_fatal("FBO incomplete");
    glViewport(0, 0, G.fw, G.fh);
    glClearColor(0, 0, 0, 1); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    LOG("glide: game %dx%d, render target %dx%d", G.gw, G.gh, G.fw, G.fh);
}

static void gl_init(void) {
    if (G.inited) return;
    G.inited = 1;
    plat_create_gl(G.gw, G.gh);
    {
        /* the fragment shader's version line must come first: insert the define after it */
        const char *nl = strchr(FS, '\n') + 1;
        size_t n1 = nl - FS;
        char *fs1 = malloc(strlen(FS) + 64);
        memcpy(fs1, FS, n1); strcpy(fs1 + n1, "#define ALLOW_DISCARD 1\n"); strcat(fs1, nl);
        G.progs[0] = link(VS, FS);
        G.progs[1] = link(VS, fs1);
        free(fs1);
        for (int i = 0; i < 2; i++) {
            GLuint p = G.progs[i];
            Loc *l = &L[i];
            l->scr = glGetUniformLocation(p, "u_scr"); l->xf = glGetUniformLocation(p, "u_xf");
            l->cc = glGetUniformLocation(p, "u_cc"); l->ccinv = glGetUniformLocation(p, "u_ccinv");
            l->ac = glGetUniformLocation(p, "u_ac"); l->acinv = glGetUniformLocation(p, "u_acinv");
            l->cnst = glGetUniformLocation(p, "u_const"); l->afunc = glGetUniformLocation(p, "u_afunc");
            l->aref = glGetUniformLocation(p, "u_aref"); l->chroma = glGetUniformLocation(p, "u_chroma");
            l->ckey = glGetUniformLocation(p, "u_ckey"); l->fog = glGetUniformLocation(p, "u_fog");
            l->fogc = glGetUniformLocation(p, "u_fogc"); l->tex = glGetUniformLocation(p, "u_tex");
            l->fogt = glGetUniformLocation(p, "u_fogt"); l->tc = glGetUniformLocation(p, "u_tc");
            l->tscale = glGetUniformLocation(p, "u_tscale");
        }
        G.prog = G.progs[0];
    }
    glGenVertexArrays(1, &G.vao); glBindVertexArray(G.vao);
    glGenBuffers(1, &G.vbo); glBindBuffer(GL_ARRAY_BUFFER, G.vbo);
    glBufferData(GL_ARRAY_BUFFER, VBO_BYTES, NULL, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(HVtx), (void *)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(HVtx), (void *)16);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(HVtx), (void *)32);
    G.blit_prog = link(BVS, BFS);
    glGenVertexArrays(1, &G.blit_vao); glBindVertexArray(G.blit_vao);
    glGenBuffers(1, &G.blit_vbo); glBindBuffer(GL_ARRAY_BUFFER, G.blit_vbo);
    glBufferData(GL_ARRAY_BUFFER, 16 * sizeof(float), NULL, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, (void *)0);
    glGenTextures(1, &G.fogtex);
    glBindTexture(GL_TEXTURE_2D, G.fogtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 64, 1, 0, GL_RED, GL_UNSIGNED_BYTE, G.fogtab);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glGenTextures(1, &G.lfbtex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
}

/* ------------------------------------------------------------------ textures */
static const int aspect_w[7] = { 8, 4, 2, 1, 1, 1, 1 }, aspect_h[7] = { 1, 1, 1, 1, 2, 4, 8 };
static void lod_dims(int lod, int aspect, int *w, int *h) {
    int big = 256 >> lod;
    *w = big; *h = big;
    if (aspect < 3) { *h = big / aspect_w[aspect]; if (*h < 1) *h = 1; }
    else if (aspect > 3) { *w = big / aspect_h[aspect]; if (*w < 1) *w = 1; }
}
static int fmt_bytes(int fmt) { return fmt >= 8 ? 2 : 1; }
static uint32_t mip_size(int small, int large, int aspect, int fmt) {
    uint32_t n = 0;
    for (int l = large; l <= small; l++) { int w, h; lod_dims(l, aspect, &w, &h); n += (uint32_t)w * h * fmt_bytes(fmt); }
    return n;
}

static void decode(const uint8_t *src, int fmt, int n, uint32_t *dst) {
    for (int i = 0; i < n; i++) {
        uint32_t r, g, b, a = 255;
        if (fmt_bytes(fmt) == 1) {
            uint8_t v = src[i];
            switch (fmt) {
            case 0: r = (v >> 5) * 255 / 7; g = ((v >> 2) & 7) * 255 / 7; b = (v & 3) * 255 / 3; break;
            case 2: r = g = b = 255; a = v; break;
            case 3: r = g = b = v; break;
            case 4: r = g = b = (v & 15) * 17; a = (v >> 4) * 17; break;
            case 5: { uint32_t p = G.pal[v]; r = (p >> 16) & 255; g = (p >> 8) & 255; b = p & 255; break; }
            default: r = g = b = v;
            }
        } else {
            uint16_t v = src[2 * i] | (src[2 * i + 1] << 8);
            switch (fmt) {
            case 8: { uint8_t q = v & 255; r = (q >> 5) * 255 / 7; g = ((q >> 2) & 7) * 255 / 7; b = (q & 3) * 255 / 3; a = v >> 8; break; }
            case 0xa: r = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; b = (v & 31) * 255 / 31; break;
            case 0xb: r = ((v >> 10) & 31) * 255 / 31; g = ((v >> 5) & 31) * 255 / 31; b = (v & 31) * 255 / 31; a = (v >> 15) ? 255 : 0; break;
            case 0xc: a = (v >> 12) * 17; r = ((v >> 8) & 15) * 17; g = ((v >> 4) & 15) * 17; b = (v & 15) * 17; break;
            case 0xd: r = g = b = v & 255; a = v >> 8; break;
            case 0xe: { uint32_t p = G.pal[v & 255]; r = (p >> 16) & 255; g = (p >> 8) & 255; b = p & 255; a = v >> 8; break; }
            default: r = g = b = v & 255;
            }
        }
        dst[i] = r | (g << 8) | (b << 16) | (a << 24);
    }
}

static TexEnt *tex_get(void) {
    if (!G.src_valid) return NULL;
    int pal = G.src_fmt == 5 || G.src_fmt == 0xe;
    TexEnt *free_e = NULL, *lru = &G.tc[0];
    for (int i = 0; i < NTEX; i++) {
        TexEnt *e = &G.tc[i];
        if (!e->tex) { if (!free_e) free_e = e; continue; }
        if (e->addr == G.src_addr && e->fmt == G.src_fmt && e->large_lod == G.src_large && e->small_lod == G.src_small &&
            e->aspect == G.src_aspect && (!pal || e->palgen == G.palgen)) { e->last_use = G.tick; return e; }
        if (e->last_use < lru->last_use) lru = e;
    }
    TexEnt *e = free_e ? free_e : lru;
    G.st_uploads++;
    if (e->tex) gd_submit();   /* recorded draws may still use the texture being replaced */
    if (!e->tex) glGenTextures(1, &e->tex);
    e->addr = G.src_addr; e->fmt = G.src_fmt; e->large_lod = G.src_large; e->small_lod = G.src_small;
    e->aspect = G.src_aspect; e->palgen = G.palgen; e->last_use = G.tick;
    glBindTexture(GL_TEXTURE_2D, e->tex);
    uint32_t off = G.src_addr;
    int levels = 0;
    for (int l = G.src_large; l <= G.src_small; l++, levels++) {
        int w, h; lod_dims(l, G.src_aspect, &w, &h);
        if (levels == 0) { e->w = w; e->h = h; }
        uint32_t n = (uint32_t)w * h;
        if (off + n * fmt_bytes(G.src_fmt) > TMU_MEM) break;
        uint32_t *buf = malloc(n * 4);
        decode(G.tmu + off, G.src_fmt, n, buf);
        glTexImage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        free(buf);
        off += n * fmt_bytes(G.src_fmt);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    e->p_min = GL_NEAREST_MIPMAP_LINEAR; e->p_mag = GL_LINEAR; e->p_ws = e->p_wt = GL_REPEAT;   /* GL defaults */
    gs_reset();
    return e;
}

/* ------------------------------------------------------------------ drawing */
/* GL state cache: mobile drivers are slow at redundant state changes, so only real changes are sent.
   gs_reset() must be called after code outside the batch path touches GL state. */
static struct {
    int valid;
    int blend; GLenum bs, bd, bas, bad;
    int depth; GLenum dfunc; int dmask;
    int cm, am;
    GLuint tex0;
    int pi;            /* current program (index into G.progs) */
} GS;
/* uniform values last sent to each program */
static struct {
    int valid;
    int u_cc[5], u_ac[5], u_afunc, u_chroma, u_fog, u_tc;
    float u_const[4], u_aref, u_ckey[3], u_fogc[3], u_tscale[2], u_xf[2];
} UC[2];
static void gs_reset(void) { GS.valid = 0; UC[0].valid = UC[1].valid = 0; }

#define SET_I(field, v, call) do { if (!GS.valid || GS.field != (v)) { GS.field = (v); call; } } while (0)
#define SET_U(field, v, call) do { if (!u->valid || u->field != (v)) { u->field = (v); call; } } while (0)

/* ---- recorded draws ----
   Mobile GL drivers stall when a vertex buffer is written while earlier draws may still read it, and
   this game issues hundreds of small draws per frame. So draws are recorded (win32/glidedraw.c) and
   submitted together: one buffer upload, then the draw calls. Anything that must see the drawn pixels
   or replaces a GL object in use (clears, frame-buffer overlays, texture replacement, read-backs, end
   of frame) submits first. */
/* sampler parameters last set on each GL texture name */
#define TPMAX 65536
static GLint tp_min[TPMAX], tp_mag[TPMAX], tp_ws[TPMAX], tp_wt[TPMAX];

static void apply(const GdState *d) {
    if (!GS.valid) {
        glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
        glViewport(0, 0, G.fw, G.fh);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, G.fogtex);
        glActiveTexture(GL_TEXTURE0);
        glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glBindVertexArray(G.vao);
        glBindBuffer(GL_ARRAY_BUFFER, G.vbo);
        memset(&GS, 0, sizeof GS);
        GS.tex0 = (GLuint)-1; GS.pi = -1;
        UC[0].valid = UC[1].valid = 0;
    }
    int pi = d->pi;
    if (GS.pi != pi) { glUseProgram(G.progs[pi]); GS.pi = pi; G.prog = G.progs[pi]; }
    Loc *l = &L[pi];
    typeof(&UC[0]) u = &UC[pi];
    if (!u->valid) {
        glUniform2f(l->scr, (float)G.vw, (float)G.gh);
        glUniform1i(l->tex, 0); glUniform1i(l->fogt, 1);
        u->u_xf[0] = -1e30f;
    }
    if (!u->valid || memcmp(u->u_cc, d->cc, sizeof d->cc)) { memcpy(u->u_cc, d->cc, sizeof d->cc); glUniform4i(l->cc, d->cc[0], d->cc[1], d->cc[2], d->cc[3]); glUniform1i(l->ccinv, d->cc[4]); }
    if (!u->valid || memcmp(u->u_ac, d->ac, sizeof d->ac)) { memcpy(u->u_ac, d->ac, sizeof d->ac); glUniform4i(l->ac, d->ac[0], d->ac[1], d->ac[2], d->ac[3]); glUniform1i(l->acinv, d->ac[4]); }
    if (!u->valid || memcmp(u->u_const, d->cnst, 16)) { memcpy(u->u_const, d->cnst, 16); glUniform4fv(l->cnst, 1, d->cnst); }
    if (pi == 1) {
        SET_U(u_afunc, d->afunc, glUniform1i(l->afunc, d->afunc));
        SET_U(u_aref, d->aref, glUniform1f(l->aref, d->aref));
        SET_U(u_chroma, d->chroma, glUniform1i(l->chroma, d->chroma));
        if (d->chroma && (!u->valid || memcmp(u->u_ckey, d->ckey, 12))) { memcpy(u->u_ckey, d->ckey, 12); glUniform3f(l->ckey, d->ckey[0], d->ckey[1], d->ckey[2]); }
    }
    SET_U(u_fog, d->fog, glUniform1i(l->fog, d->fog));
    if (d->fog && (!u->valid || memcmp(u->u_fogc, d->fogc, 12))) { memcpy(u->u_fogc, d->fogc, 12); glUniform3fv(l->fogc, 1, d->fogc); }
    if (d->tc == 2) {
        if (GS.tex0 != d->tex) { glBindTexture(GL_TEXTURE_2D, d->tex); GS.tex0 = d->tex; }
        if (!u->valid || memcmp(u->u_tscale, d->tscale, 8)) { memcpy(u->u_tscale, d->tscale, 8); glUniform2f(l->tscale, d->tscale[0], d->tscale[1]); }
        GLuint t = d->tex;
        if (t >= TPMAX || tp_min[t] != d->minf) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d->minf); if (t < TPMAX) tp_min[t] = d->minf; }
        if (t >= TPMAX || tp_mag[t] != d->magf) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, d->magf); if (t < TPMAX) tp_mag[t] = d->magf; }
        if (t >= TPMAX || tp_ws[t] != d->ws) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, d->ws); if (t < TPMAX) tp_ws[t] = d->ws; }
        if (t >= TPMAX || tp_wt[t] != d->wt) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, d->wt); if (t < TPMAX) tp_wt[t] = d->wt; }
    }
    SET_U(u_tc, d->tc, glUniform1i(l->tc, d->tc));
    if (memcmp(u->u_xf, d->xf, 8)) { memcpy(u->u_xf, d->xf, 8); glUniform2f(l->xf, d->xf[0], d->xf[1]); }
    u->valid = 1;
    int v = GS.valid;
    SET_I(blend, d->blend, (d->blend ? glEnable : glDisable)(GL_BLEND));
    if (d->blend && (!v || GS.bs != d->bs || GS.bd != d->bd || GS.bas != d->bas || GS.bad != d->bad)) {
        GS.bs = d->bs; GS.bd = d->bd; GS.bas = d->bas; GS.bad = d->bad;
        glBlendFuncSeparate(d->bs, d->bd, d->bas, d->bad);
    }
    SET_I(depth, d->depth, (d->depth ? glEnable : glDisable)(GL_DEPTH_TEST));
    if (d->depth) SET_I(dfunc, d->dfunc, glDepthFunc(d->dfunc));
    SET_I(dmask, d->dmask, glDepthMask(d->dmask));
    if (!v || GS.cm != d->cm || GS.am != d->am) { GS.cm = d->cm; GS.am = d->am; glColorMask(d->cm, d->cm, d->cm, d->am); }
    GS.valid = 1;
}

/* GL time is measured around the sink's calls (not nested: a texture upload may submit) */
static int gl_timing;
static uint64_t gl_t0;
static void gl_time_begin(void) { if (!gl_timing++) gl_t0 = now_us(); }
static void gl_time_end(void) { if (!--gl_timing) perf_gl_us += now_us() - gl_t0; }

/* upload the recorded vertices once and issue the recorded draws */
static void sink_submit(const GdDraw *cmds, int ncmds, const GdVtx *verts, int nverts) {
    gl_time_begin();
    if (!GS.valid) apply(&cmds[0].st);   /* binds the FBO, VAO and buffer */
    if (G.fog_dirty) {
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, G.fogtex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 64, 1, GL_RED, GL_UNSIGNED_BYTE, G.fogtab);
        glActiveTexture(GL_TEXTURE0);
        G.fog_dirty = 0;
    }
    glBindBuffer(GL_ARRAY_BUFFER, G.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nverts * sizeof(HVtx), verts, GL_STREAM_DRAW);
    for (int i = 0; i < ncmds; i++) {
        apply(&cmds[i].st);
        glDrawArrays(cmds[i].prim, cmds[i].first, cmds[i].count);
        G.st_tris += cmds[i].count / 3;
    }
    G.st_draws += ncmds;
    gl_time_end();
}

/* the selected texture, decoded and uploaded if not cached */
static int sink_texture(GdTexture *t) {
    gl_time_begin();
    TexEnt *e = tex_get();
    gl_time_end();
    if (!e) return 0;
    t->tex = e->tex; t->w = e->w; t->h = e->h; t->mipmapped = e->small_lod > e->large_lod;
    return 1;
}

static int race_dump;   /* C2_RACEDUMP: log every draw of one race frame */
/* debug dumps of each batch as it is recorded */
static void sink_recording(const GdVtx *v, int nv) {
    const GdGlide *g = gd_glide();
    if (race_dump == 1) {
        float x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9, w0 = 1e9, w1 = -1e9;
        for (int i = 0; i < nv; i++) { const HVtx *p = &v[i]; if (p->x < x0) x0 = p->x; if (p->x > x1) x1 = p->x; if (p->y < y0) y0 = p->y; if (p->y > y1) y1 = p->y;
            if (p->oow < w0) w0 = p->oow; if (p->oow > w1) w1 = p->oow; }
        static int seq;
        LOG("RD #%d n=%d prim=%x depth=%d/%d/%d blend=%d/%d/%d/%d tc=%d cc=%d/%d/%d/%d/%d ac=%d/%d/%d/%d/%d tex=%x fmt=%d lod=%d-%d asp=%d chroma=%d fog=%d afn=%d/%.0f bbox=%.0f,%.0f-%.0f,%.0f oow=%g..%g stw=%x rgba0=%.0f,%.0f,%.0f,%.0f",
            seq, nv, g->prim, g->depth_mode, g->depth_func, g->depth_mask, g->blend_s, g->blend_d, g->blend_as, g->blend_ad, g->tc_mode,
            g->cc_func, g->cc_fact, g->cc_local, g->cc_other, g->cc_inv, g->ac_func, g->ac_fact, g->ac_local, g->ac_other, g->ac_inv,
            G.src_addr, G.src_fmt, G.src_large, G.src_small, G.src_aspect, g->chroma_on, g->fog_mode, g->alpha_func, g->alpha_ref,
            x0, y0, x1, y1, w0, w1, g->stw_hint, v[0].r, v[0].g, v[0].b, v[0].a);
        for (int i = 0; i < nv && i < 3; i++)
            LOG("RD    v%d x=%.1f y=%.1f rgba=%.1f,%.1f,%.1f,%.1f oow=%g s=%g t=%g const=%.2f,%.2f,%.2f,%.2f", i, v[i].x, v[i].y, v[i].r, v[i].g, v[i].b, v[i].a, v[i].oow, v[i].s, v[i].t,
                g->constant[0], g->constant[1], g->constant[2], g->constant[3]);
        if (g->tc_mode == 2 && G.src_valid) {
            /* dump the texture as decoded */
            int w, h; lod_dims(G.src_large, G.src_aspect, &w, &h);
            uint32_t *buf = malloc((size_t)w * h * 4);
            decode(G.tmu + G.src_addr, G.src_fmt, w * h, buf);
            char pth[1200]; snprintf(pth, sizeof pth, "%s/rd_%03d_tex%06x_f%d.ppm", g_save_dir, seq, G.src_addr, G.src_fmt);
            FILE *f = fopen(pth, "wb");
            if (f) { fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (int i = 0; i < w * h; i++) { uint32_t px = (buf[i] >> 24) >= 128 ? buf[i] : ((buf[i] >> 24) ? 0x00800080u : 0x00ff00ffu); fwrite(&px, 1, 3, f); }
                fclose(f); }
            if (G.src_fmt >= 8) {   /* raw 16-bit texels too */
                snprintf(pth, sizeof pth, "%s/rd_%03d_tex%06x_f%d.raw", g_save_dir, seq, G.src_addr, G.src_fmt);
                FILE *r = fopen(pth, "wb"); if (r) { fwrite(G.tmu + G.src_addr, 2, w * h, r); fclose(r); }
            }
            free(buf);
        }
        seq++;
    }
    static int dbg = -1, ndbg;
    if (dbg < 0) dbg = getenv("C2_GDBG") ? atoi(getenv("C2_GDBG")) : 0;
    static int dfrom = -1;
    if (dfrom < 0) dfrom = getenv("C2_GDBG_FROM") ? atoi(getenv("C2_GDBG_FROM")) : 0;
    if (ndbg < dbg && (int)G.frames >= dfrom) {
        ndbg++;
        LOG("draw n=%d prim=%x cc=%d/%d/%d/%d/%d ac=%d/%d/%d/%d/%d tc=%d tex=%x fmt=%d lod=%d-%d asp=%d blend=%d/%d depth=%d/%d/%d chroma=%d fog=%d const=%.2f,%.2f,%.2f,%.2f",
            nv, g->prim, g->cc_func, g->cc_fact, g->cc_local, g->cc_other, g->cc_inv, g->ac_func, g->ac_fact, g->ac_local, g->ac_other, g->ac_inv,
            g->tc_mode, G.src_addr, G.src_fmt, G.src_large, G.src_small, G.src_aspect, g->blend_s, g->blend_d, g->depth_mode, g->depth_func, g->depth_mask,
            g->chroma_on, g->fog_mode, g->constant[0], g->constant[1], g->constant[2], g->constant[3]);
        for (int i = 0; i < 3 && i < nv; i++)
            LOG("   v x=%.1f y=%.1f d=%.4f oow=%g rgba=%.0f,%.0f,%.0f,%.0f st=%.1f,%.1f", v[i].x, v[i].y, v[i].d, v[i].oow, v[i].r, v[i].g, v[i].b, v[i].a, v[i].s, v[i].t);
    }
}
static const GdSink sink = { sink_texture, sink_submit, sink_recording };
#define STATE() gd_flush()

/* ------------------------------------------------------------------ presentation */
static int lfb_dirty;
static void lfb_overlay(void);

static void present_(void);
static void present(void) {
    sync_gl();
    ws_frame_begin();
    present_();
}
static void present_(void) {
    lfb_overlay();
    /* NB: the depth buffer must survive into the next frame (no glInvalidateFramebuffer): the game
       doesn't always clear it, and the sky backdrop relies on last frame's depth values */
    int dw, dh; plat_drawable_size(&dw, &dh);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, dw, dh);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    float sx, sy; ws_fit_screen(dw, dh, &sx, &sy);
    float q[16] = { -sx, -sy, 0, 0,  sx, -sy, 1, 0,  -sx, sy, 0, 1,  sx, sy, 1, 1 };
    glUseProgram(G.blit_prog);
    glUniform1i(U(G.blit_prog, "u_key"), 0);
    glBindVertexArray(G.blit_vao); glBindBuffer(GL_ARRAY_BUFFER, G.blit_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof q, q);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, G.fbtex);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gs_reset();
    /* a frame with plenty of depth-written triangles shows 3D (used only by the debug dumps below) */
    G.in3d = gd_take_tris_3d() > 40;
    ws_frame_shown();
    {
        static int env = -1, n3d;
        if (env < 0) env = getenv("C2_RACEDUMP") != NULL;
        if (race_dump == 1) {
            race_dump = 2; LOG("RD end of frame");
            { char pth[1200]; snprintf(pth, sizeof pth, "%s/rd_frame.ppm", g_save_dir); glide_screenshot(pth); }
            /* camera data blocks (aspect 4/3 at +0x10) and who points at them, two levels deep */
            extern uint32_t gheap_top(void);
            uint32_t ranges[2][2] = { { 0x58f000, 0x7a2000 }, { 0x30000000, gheap_top() } };
            uint32_t cams[8]; int nc = 0;
            for (uint32_t a = 0x30000000; a + 4 <= gheap_top() && nc < 8; a += 4) {
                float f = grf(a);
                if (f > 1.3333f && f < 1.33337f && grf(a - 4) > 1 && grf(a - 8) > 0 && grf(a - 8) < 1) cams[nc++] = a - 0x10;
            }
            for (int k = 0; k < nc; k++) {
                LOG("RD camera data %08x", cams[k]);
                for (int r = 0; r < 2; r++) for (uint32_t a = ranges[r][0]; a + 4 <= ranges[r][1]; a += 4) if (gr32(a) == cams[k]) {
                    LOG("RD   ptr at %08x", a);
                    for (int r2 = 0; r2 < 2; r2++) for (uint32_t a2 = ranges[r2][0]; a2 + 4 <= ranges[r2][1]; a2 += 4) {
                        uint32_t v = gr32(a2);
                        if (v <= a && a - v < 0x100) LOG("RD     ptr to %08x(+%x) at %08x", v, a - v, a2);
                    }
                }
            }
        }
        if (env && !race_dump && G.in3d && ++n3d == (getenv("C2_RACEDUMP_AT") ? atoi(getenv("C2_RACEDUMP_AT")) : 50)) { race_dump = 1; LOG("RD frame %u", G.frames); }
    }
    {
        { extern void plat_vclock_frame(void); plat_vclock_frame(); }
        {   /* C2_SCANVARS=frame: at that frame and the next few, log small integers in the game's globals that are the same every frame (frame-period candidates) */
            static int at = -1; if (at < 0) at = getenv("C2_SCANVARS") ? atoi(getenv("C2_SCANVARS")) : 0;
            static uint32_t snap[4][0x220000 / 4]; static int ns;
            if (at && (int)G.frames >= at && ns < 4) {
                for (uint32_t a = 0x58f000; a < 0x7a2000; a += 4) snap[ns][(a - 0x58f000) / 4] = gr32(a);
                if (++ns == 4) {
                    for (uint32_t a = 0x58f000; a < 0x7a2000; a += 4) {
                        uint32_t i = (a - 0x58f000) / 4;
                        uint32_t d1 = snap[1][i] - snap[0][i], d2 = snap[2][i] - snap[1][i], d3 = snap[3][i] - snap[2][i];
                        if (d1 >= 3 && d1 <= 40 && d2 >= 3 && d2 <= 40 && d3 >= 3 && d3 <= 40) LOG("SCAN %08x += %u %u %u (now %u)", a, d1, d2, d3, snap[3][i]);
                        uint32_t e1 = -d1, e2 = -d2, e3 = -d3;   /* decreasing (count-down timers) */
                        if (e1 >= 3 && e1 <= 40 && e2 >= 3 && e2 <= 40 && e3 >= 3 && e3 <= 40) LOG("SCAN %08x -= %u %u %u (now %d)", a, e1, e2, e3, (int)snap[3][i]);
                    }
                }
            }
        }
        {   /* C2_VSHOT=ms,ms,...: screenshots at these game-clock times (ms since start) */
            static const char *vs = (const char *)1; static int vi;
            if (vs == (const char *)1) vs = getenv("C2_VSHOT");
            if (vs) {
                const char *q = vs; for (int k = 0; k < vi && q; k++) { q = strchr(q, ','); if (q) q++; }
                if (q && *q && plat_ticks() - 100000 >= (uint32_t)atoi(q)) {
                    char p[1200]; snprintf(p, sizeof p, "%s/v_%06d.ppm", g_save_dir, atoi(q)); glide_screenshot(p); vi++;
                }
            }
        }
        uint64_t ts = now_us();
        plat_swap();
        uint64_t te = now_us();
        perf_swap_us += te - ts;
        /* per-frame split: game code (everything else), GL submission, swap (waiting for the GPU / vsync) */
        static uint64_t last;
        if (last) {
            float frame = (te - last) / 1000.0f, gl = perf_gl_us / 1000.0f, sw = perf_swap_us / 1000.0f;
            float a = 0.1f;
            perf_fps += a * (1000.0f / (frame > 0.1f ? frame : 0.1f) - perf_fps);
            perf_gl_ms += a * (gl - perf_gl_ms);
            perf_swap_ms += a * (sw - perf_swap_ms);
            perf_game_ms += a * (frame - gl - sw - perf_game_ms);
        }
        last = te; perf_gl_us = perf_swap_us = 0;
    }
    { static int slow = -1; if (slow < 0) slow = getenv("C2_SLOW") ? atoi(getenv("C2_SLOW")) : 0; if (slow) plat_sleep(slow); }  /* test: emulate a slow device */
    G.frames++;
    { static uint32_t last; uint32_t now = prof_t(); extern void rt_prof_report(void);
      if (prof > 0 && last && now - last > 200) { static int n; if (n++ < 50) { LOG("prof: frame %u took %u ms", G.frames, now - last); rt_prof_report(); } }
      last = now; }
    {
        static uint32_t t0, f0;
        uint32_t now = plat_ticks();
        if (!t0) { t0 = now; f0 = G.frames; }
        if (now - t0 >= 5000) {
            uint32_t nf = G.frames - f0 ? G.frames - f0 : 1;
            extern double rt_prof_api_ms(void); extern int g_prof_api;
            double api = g_prof_api ? rt_prof_api_ms() / nf : 0;
            LOG("fps %.1f (per frame: %u draws, %u tris, %u texture decodes, %u downloads, %u palette changes%s%.1f ms in APIs, %.1f ms total)",
                (G.frames - f0) * 1000.0 / (now - t0), G.st_draws / nf, G.st_tris / nf, G.st_uploads / nf, G.st_downloads / nf, G.st_pal / nf,
                g_prof_api ? "; " : "", api, (now - t0) / (double)nf);
            G.st_draws = G.st_tris = G.st_uploads = G.st_downloads = G.st_pal = 0;
            t0 = now; f0 = G.frames;
        }
    }
}


void glide_screenshot(const char *path) {
    sync_gl();
    uint8_t *b = malloc((size_t)G.fw * G.fh * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
    glReadPixels(0, 0, G.fw, G.fh, GL_RGBA, GL_UNSIGNED_BYTE, b);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", G.fw, G.fh);
        for (int y = G.fh - 1; y >= 0; y--) for (int x = 0; x < G.fw; x++) fwrite(b + ((size_t)y * G.fw + x) * 4, 1, 3, f);
        fclose(f);
    }
    free(b);
    LOG("screenshot %s", path);
}

/* ------------------------------------------------------------------ LFB */
/* Writes go into a 16-bit shadow buffer that is pre-filled with a sentinel; on swap the written
   pixels (those differing from the sentinel) are drawn over the 3D image. */
#define LFB_KEY 0xF81Fu   /* magenta */
#define LFB_STRIDE 1024   /* pixels per LFB row: the Voodoo's frame buffer is always 1024 pixels (2048 bytes) wide */
#define LFB_AT(x, y) (lfb_guest + ((uint32_t)(y) * LFB_STRIDE + (uint32_t)(x)) * 2)
static int lfb_locked_write;
static uint32_t lfb_guest;    /* guest copy of the buffer handed out by grLfbLock */
static int lfb_wmode;
static int lfb_bgr = 0;

static void lfb_ensure(void) {
    if (lfb_guest) return;
    lfb_guest = gmalloc(LFB_STRIDE * 1024 * 2 + 64);
    G.lfbbuf = malloc(G.gw * G.gh * 4);
    for (int i = 0; i < LFB_STRIDE * 1024; i++) gw16(lfb_guest + i * 2, LFB_KEY);
}
static void lfb_overlay_(void);
static void lfb_overlay(void) {
    if (prof < 0) prof = getenv("C2_PROF") != NULL;
    uint32_t t = prof ? prof_t() : 0;
    lfb_overlay_();
    if (prof > 0 && prof_t() - t > 20) { static int n; if (n++ < 50) LOG("prof: lfb_overlay %u ms", prof_t() - t); }
}
static void lfb_overlay_(void) {
    if (!lfb_dirty) return;
    sync_gl();
    lfb_dirty = 0;
    uint32_t *rgba = (uint32_t *)G.lfbbuf;
    /* convert the written pixels and find the rows that changed */
    int y0 = G.gh, y1 = -1;
    for (int y = 0; y < G.gh; y++) {
        uint32_t row = LFB_AT(0, y);
        uint32_t *dst = rgba + (size_t)y * G.gw;
        int rowany = 0;
        for (int x = 0; x < G.gw; x++) {
            uint16_t v = gr16(row + x * 2);
            if (v == LFB_KEY) { dst[x] = 0; continue; }
            rowany = 1;
            uint32_t r = (v >> 11) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
            dst[x] = (lfb_bgr ? b | (r << 16) : r | (b << 16)) | (g << 8) | 0xff000000u;
            gw16(row + x * 2, LFB_KEY);
        }
        if (rowany) { if (y < y0) y0 = y; y1 = y; }
    }
    if (y1 < 0) return;
    if (race_dump == 1) LOG("RD LFB overlay rows %d-%d", y0, y1);
    /* the texture keeps its contents between frames: upload only the rows written now */
    static int tex_ready;
    glBindTexture(GL_TEXTURE_2D, G.lfbtex);
    if (!tex_ready) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, G.gw, G.gh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        tex_ready = 1;
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, G.gw, y1 - y0 + 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba + (size_t)y0 * G.gw);
    glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
    glViewport(0, 0, G.fw, G.fh);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glColorMask(1, 1, 1, 1);
    glUseProgram(G.blit_prog);
    glUniform1i(U(G.blit_prog, "u_key"), 1);
    glBindVertexArray(G.blit_vao); glBindBuffer(GL_ARRAY_BUFFER, G.blit_vbo);
    /* draw only the changed rows, where the Widescreen view puts them */
    WsCopy cp[2]; int ncp = ws_layer_copies(y0, y1, cp);
    for (int i = 0; i < ncp; i++) {
        float l = cp[i].dx0 / G.vw * 2 - 1, r = cp[i].dx1 / G.vw * 2 - 1, t = 1 - cp[i].dy0 / G.gh * 2, b = 1 - cp[i].dy1 / G.gh * 2;
        float u0 = cp[i].sx0 / G.gw, u1 = cp[i].sx1 / G.gw, v0 = cp[i].sy0 / G.gh, v1 = cp[i].sy1 / G.gh;
        float q[16] = { l, t, u0, v0,  r, t, u1, v0,  l, b, u0, v1,  r, b, u1, v1 };
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof q, q);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    gs_reset();
}

/* ------------------------------------------------------------------ API */
#define GAPI(name, n) static uint32_t gl_##name(CPU *c)
#define GDEF(name, n) { "glide2x.dll", "_" #name "@" #n, gl_##name, n }

GAPI(grGlideInit, 0) {
    G.tmu = calloc(1, TMU_MEM);
    gd_init(&sink);
    LOG("grGlideInit");
    return 0;
}
GAPI(grGlideShutdown, 0) { return 0; }
GAPI(grErrorSetCallback, 4) { return 0; }
GAPI(grSstQueryHardware, 4) {
    uint32_t p = ARG(0);
    /* GrHwConfiguration: num_sst, then SSTs: type (0 = Voodoo), VoodooConfig {fbRam, fbiRev, nTexelfx, sliDetect, tmuConfig[2]{tmuRev, tmuRam}} */
    memset(GPTR(p), 0, 4 + 4 * 36);   /* GrHwConfiguration: num_sst + 4 x GrSstConfig (36 bytes) */
    gw32(p, 1);
    gw32(p + 4, 0);          /* GR_SSTTYPE_VOODOO */
    gw32(p + 8, 4);          /* fbRam MB */
    gw32(p + 12, 2);         /* fbiRev */
    gw32(p + 16, 1);         /* nTexelfx */
    gw32(p + 20, 0);         /* sliDetect */
    gw32(p + 24, 1); gw32(p + 28, 4);   /* tmu0 rev, ram MB */
    return 1;
}
GAPI(grSstSelect, 4) { return 0; }
static const int res_w[] = { 320, 320, 400, 512, 640, 640, 640, 640, 800, 960, 856, 512, 1024, 1280, 1600, 400, 1152, 1280, 1600 };
static const int res_h[] = { 200, 240, 256, 384, 200, 350, 400, 480, 600, 720, 480, 256, 768, 1024, 1200, 300, 864, 960, 1280 };
GAPI(grSstWinOpen, 28) {
    uint32_t res = ARG(1);
    gd_color_format(ARG(3));
    G.gw = res < 19 ? res_w[res] : 640; G.gh = res < 19 ? res_h[res] : 480;
    LOG("grSstWinOpen(res=%u -> %dx%d, refresh=%u, cfmt=%u, origin=%u, bufs=%u, aux=%u)", res, G.gw, G.gh, ARG(2), ARG(3), ARG(4), ARG(5), ARG(6));
    gl_init();
    setup_fbo();
    G.open = 1;
    return 1;
}
GAPI(grBufferClear, 12) {
    sync_gl();
    ws_frame_begin();
    float col[4]; gd_unpack_color(ARG(0), col);
    int cm, am, dm; gd_masks(&cm, &am, &dm);
    glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
    glViewport(0, 0, G.fw, G.fh);
    glColorMask(cm, cm, cm, am);
    glDepthMask(dm);
    glClearColor(col[0], col[1], col[2], (ARG(1) & 255) / 255.f);
    float d = (ARG(2) & 0xffff) / 65535.f;
    glClearDepthf(d);
    glClear(GL_COLOR_BUFFER_BIT | (dm ? GL_DEPTH_BUFFER_BIT : 0));
    gs_reset();
    return 0;
}
GAPI(grBufferSwap, 4) {
    present();
    G.tick++;
    {
        static int every = -1;
        if (every < 0) every = getenv("C2_SHOT_EVERY") ? atoi(getenv("C2_SHOT_EVERY")) : 0;
        if (every > 0 && G.frames % every == 0) { char p[1200]; snprintf(p, sizeof p, "%s/shot_%05u.ppm", g_save_dir, G.frames); glide_screenshot(p); }
    }
    plat_pump_events();
    return 0;
}
GAPI(grBufferNumPending, 0) { return 0; }
GAPI(grRenderBuffer, 4) { return 0; }
GAPI(grColorMask, 8) { gd_color_mask(ARG(0), ARG(1)); return 0; }
GAPI(grDepthMask, 4) { gd_depth_mask(ARG(0)); return 0; }
GAPI(grDepthBufferMode, 4) { gd_depth_mode(ARG(0)); return 0; }
GAPI(grDepthBufferFunction, 4) { gd_depth_func(ARG(0)); return 0; }
GAPI(grCullMode, 4) { gd_cull(ARG(0)); return 0; }
GAPI(grAlphaBlendFunction, 16) { gd_blend(ARG(0), ARG(1), ARG(2), ARG(3)); return 0; }
GAPI(grAlphaTestReferenceValue, 4) { gd_alpha_ref(ARG(0)); return 0; }
GAPI(grAlphaCombine, 20) { gd_alpha_combine(ARG(0), ARG(1), ARG(2), ARG(3), ARG(4)); return 0; }
GAPI(guColorCombineFunction, 4) {
    { static int seen[32]; if (ARG(0) < 32 && !seen[ARG(0)]++) LOG("guColorCombineFunction(%u) first use", ARG(0)); }
    if (!gd_color_combine_preset(ARG(0))) LOG("guColorCombineFunction(%u)?", ARG(0));
    return 0;
}
GAPI(grTexCombineFunction, 8) { gd_tex_combine(ARG(1)); return 0; }
GAPI(grConstantColorValue, 4) { gd_constant_packed(ARG(0)); return 0; }
GAPI(grConstantColorValue4, 16) {
    float v[4] = { ARGF(1) / 255.f, ARGF(2) / 255.f, ARGF(3) / 255.f, ARGF(0) / 255.f };
    gd_constant(v);
    return 0;
}
GAPI(grChromakeyMode, 4) { gd_chroma_mode(ARG(0)); return 0; }
GAPI(grChromakeyValue, 4) { gd_chroma_value(ARG(0)); return 0; }
GAPI(grFogMode, 4) { gd_fog_mode(ARG(0)); return 0; }
GAPI(grFogColorValue, 4) { gd_fog_color(ARG(0)); return 0; }
GAPI(grFogTable, 4) { sync_gl(); memcpy(G.fogtab, GPTR(ARG(0)), 64); G.fog_dirty = 1; return 0; }
GAPI(grGammaCorrectionValue, 4) { return 0; }
GAPI(grHints, 8) { gd_hint(ARG(0), ARG(1)); return 0; }
GAPI(grTexFilterMode, 12) { gd_tex_filter(ARG(1), ARG(2)); return 0; }
GAPI(grTexClampMode, 12) { gd_tex_clamp(ARG(1), ARG(2)); return 0; }
GAPI(grTexMipMapMode, 12) { gd_tex_mipmap(ARG(1)); return 0; }
GAPI(grTexLodBiasValue, 8) { return 0; }
GAPI(grTexDetailControl, 16) { return 0; }
GAPI(grTexMinAddress, 4) { return 0; }
GAPI(grTexMaxAddress, 4) { return TMU_MEM - 8; }
GAPI(grTexTextureMemRequired, 8) {
    uint32_t ti = ARG(1);
    uint32_t n = mip_size(gr32(ti), gr32(ti + 4), gr32(ti + 8), gr32(ti + 12));
    return (n + 7) & ~7u;
}
static void tex_invalidate(uint32_t lo, uint32_t hi) {
    for (int i = 0; i < NTEX; i++) {
        TexEnt *e = &G.tc[i];
        if (!e->tex) continue;
        uint32_t a = e->addr, b = a + mip_size(e->small_lod, e->large_lod, e->aspect, e->fmt);
        if (a < hi && lo < b) { gd_submit(); glDeleteTextures(1, &e->tex); e->tex = 0; gs_reset(); }
    }
}
GAPI(grTexDownloadMipMap, 16) {
    STATE();
    uint32_t addr = ARG(1), ti = ARG(3);
    int small = gr32(ti), large = gr32(ti + 4), aspect = gr32(ti + 8), fmt = gr32(ti + 12);
    uint32_t data = gr32(ti + 16);
    uint32_t n = mip_size(small, large, aspect, fmt);
    if (addr + n > TMU_MEM) { LOG("grTexDownloadMipMap out of range %x+%x", addr, n); return 0; }
    memcpy(G.tmu + addr, GPTR(data), n);
    G.st_downloads++;
    tex_invalidate(addr, addr + n);
    return 0;
}
GAPI(grTexSource, 16) {
    STATE();
    uint32_t ti = ARG(3);
    G.src_addr = ARG(1); G.src_small = gr32(ti); G.src_large = gr32(ti + 4); G.src_aspect = gr32(ti + 8); G.src_fmt = gr32(ti + 12);
    G.src_valid = 1;
    return 0;
}
GAPI(guTexSource, 4) { static int n; if (n++ < 3) LOG("guTexSource(%x)", ARG(0)); STATE(); if (ARG(0) == 0xffffffffu) G.src_valid = 0; return 0; }
GAPI(grTexDownloadTable, 12) {
    STATE();
    if (ARG(1) == 2) {   /* GR_TEXTABLE_PALETTE */
        const uint32_t *p = GPTR(ARG(2));
        if (memcmp(G.pal, p, 1024)) { memcpy(G.pal, p, 1024); G.palgen++; G.st_pal++; }
    }
    return 0;
}
GAPI(grDrawTriangle, 12) {
    if (getenv("C2_SKYSTACK") && G.in3d && !ws_scene_drawn() && !(gd_glide()->stw_hint & 4) && gd_glide()->depth_mask) {
        static int n;
        if (n++ < 2) {
            char line[1024]; int o = 0;
            for (int i = 0; i < 400 && o < 960; i++) { uint32_t v = gr32(c->esp + 4 * i); if ((v >= 0x401000 && v < 0x589000) || (v >= 0x10001000 && v < 0x1000b000)) o += snprintf(line + o, sizeof line - o, " %x", v); }
            LOG("sky stack:%s", line);
        }
    }
    gd_triangle(GPTR(ARG(0)), GPTR(ARG(1)), GPTR(ARG(2))); return 0;
}
GAPI(grDrawLine, 8) { gd_line(GPTR(ARG(0)), GPTR(ARG(1))); return 0; }
GAPI(grDrawPoint, 4) { gd_point(GPTR(ARG(0))); return 0; }

/* LFB */
GAPI(grLfbLock, 24) {
    uint32_t type = ARG(0), wmode = ARG(2), info = ARG(5);
    { static int n; if (n++ < 5) LOG("grLfbLock(type=%x buf=%x wmode=%x origin=%x pipe=%x)", type, ARG(1), wmode, ARG(3), ARG(4)); }
    sync_gl();
    lfb_ensure();
    int write = (type & 1) != 0;
    if (!write) {
        /* read: download the current image at game resolution */
        uint32_t *tmp = malloc((size_t)G.fw * G.fh * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
        glReadPixels(0, 0, G.fw, G.fh, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
        for (int y = 0; y < G.gh; y++) for (int x = 0; x < G.gw; x++) {
            uint32_t p = tmp[(size_t)(G.fh - 1 - y * G.scale) * G.fw + (int)((x + ws_picture_x()) * G.scale)];
            uint16_t v = (uint16_t)((((p & 255) >> 3) << 11) | ((((p >> 8) & 255) >> 2) << 5) | (((p >> 16) & 255) >> 3));
            gw16(LFB_AT(x, y), v);
        }
        free(tmp);
    } else {
        lfb_locked_write = 1;
        lfb_wmode = wmode;
        if (wmode != 0 && wmode != 0xff) LOG("grLfbLock: write mode %u not handled", wmode);
    }
    gw32(info + 4, lfb_guest);
    gw32(info + 8, LFB_STRIDE * 2);
    gw32(info + 12, 0);
    gw32(info + 16, 0);
    return 1;
}
GAPI(grLfbUnlock, 8) {
    if (ARG(0) & 1) { lfb_dirty = 1; lfb_locked_write = 0; gd_flush(); lfb_overlay(); }
    else {
        /* restore the sentinel so a later write lock starts transparent */
        for (int y = 0; y < G.gh; y++) for (int x = 0; x < G.gw; x++) gw16(LFB_AT(x, y), LFB_KEY);
    }
    return 1;
}
GAPI(grLfbWriteRegion, 32) {
    uint32_t x0 = ARG(1), y0 = ARG(2), fmt = ARG(3), w = ARG(4), h = ARG(5), stride = ARG(6), data = ARG(7);
    { static int n; if (n++ < 5) LOG("grLfbWriteRegion(buf=%x %u,%u fmt=%x %ux%u stride=%u)", ARG(0), x0, y0, fmt, w, h, stride); }
    lfb_ensure();
    for (uint32_t y = 0; y < h; y++) {
        if (y0 + y >= (uint32_t)G.gh) break;
        for (uint32_t x = 0; x < w; x++) {
            if (x0 + x >= (uint32_t)G.gw) break;
            uint16_t v;
            if (fmt == 0) v = gr16(data + y * stride + x * 2);
            else if (fmt == 1 || fmt == 2) { uint16_t s = gr16(data + y * stride + x * 2); v = ((s & 0x7c00) << 1) | ((s & 0x3e0) << 1) | (s & 31); }
            else { uint32_t p = gr32(data + y * stride + x * 4); v = (uint16_t)((((p >> 16) & 255) >> 3) << 11 | (((p >> 8) & 255) >> 2) << 5 | ((p & 255) >> 3)); }
            if (v == LFB_KEY) v ^= 0x20;
            gw16(LFB_AT(x0 + x, y0 + y), v);
        }
    }
    lfb_dirty = 1;
    gd_flush(); lfb_overlay();
    return 1;
}
GAPI(grLfbReadRegion, 28) {
    uint32_t x0 = ARG(1), y0 = ARG(2), w = ARG(3), h = ARG(4), stride = ARG(5), data = ARG(6);
    sync_gl();
    uint32_t *tmp = malloc((size_t)G.fw * G.fh * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, G.fbo);
    glReadPixels(0, 0, G.fw, G.fh, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        int sx = (int)((x0 + x + ws_picture_x()) * G.scale), sy = G.fh - 1 - (int)(y0 + y) * G.scale;
        if (sx >= G.fw || sy < 0) continue;
        uint32_t p = tmp[(size_t)sy * G.fw + sx];
        gw16(data + y * stride + x * 2, (uint16_t)((((p & 255) >> 3) << 11) | ((((p >> 8) & 255) >> 2) << 5) | (((p >> 16) & 255) >> 3)));
    }
    free(tmp);
    return 1;
}

const ApiDef glide_apis[] = {
    GDEF(grGlideInit, 0), GDEF(grGlideShutdown, 0), GDEF(grErrorSetCallback, 4), GDEF(grSstQueryHardware, 4),
    GDEF(grSstSelect, 4), GDEF(grSstWinOpen, 28), GDEF(grBufferClear, 12), GDEF(grBufferSwap, 4),
    GDEF(grBufferNumPending, 0), GDEF(grRenderBuffer, 4), GDEF(grColorMask, 8), GDEF(grDepthMask, 4),
    GDEF(grDepthBufferMode, 4), GDEF(grDepthBufferFunction, 4), GDEF(grCullMode, 4), GDEF(grAlphaBlendFunction, 16),
    GDEF(grAlphaTestReferenceValue, 4), GDEF(grAlphaCombine, 20), GDEF(guColorCombineFunction, 4),
    GDEF(grTexCombineFunction, 8), GDEF(grConstantColorValue, 4), GDEF(grConstantColorValue4, 16),
    GDEF(grChromakeyMode, 4), GDEF(grChromakeyValue, 4), GDEF(grFogMode, 4), GDEF(grFogColorValue, 4),
    GDEF(grFogTable, 4), GDEF(grGammaCorrectionValue, 4), GDEF(grHints, 8), GDEF(grTexFilterMode, 12),
    GDEF(grTexClampMode, 12), GDEF(grTexMipMapMode, 12), GDEF(grTexLodBiasValue, 8), GDEF(grTexDetailControl, 16),
    GDEF(grTexMinAddress, 4), GDEF(grTexMaxAddress, 4), GDEF(grTexTextureMemRequired, 8), GDEF(grTexDownloadMipMap, 16),
    GDEF(grTexSource, 16), GDEF(guTexSource, 4), GDEF(grTexDownloadTable, 12), GDEF(grDrawTriangle, 12),
    GDEF(grDrawLine, 8), GDEF(grDrawPoint, 4), GDEF(grLfbLock, 24), GDEF(grLfbUnlock, 8), GDEF(grLfbWriteRegion, 32),
    GDEF(grLfbReadRegion, 28),
    { 0 }
};
