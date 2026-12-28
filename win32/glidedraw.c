/* Glide drawing without GL: see glidedraw.h */
#include <stdlib.h>
#include <string.h>
#include "glidedraw.h"
#include "../c2/widescreen.h"

#define MAXV 65536

static GdSink sink;
static GdGlide S;          /* the Glide render state */
static int color_fmt;
static GdVtx v[MAXV]; static int nv;   /* pending vertices, all of primitive S.prim */
static int tri3d;
static GdDraw *draws; static int ndraws, capdraws;     /* recorded, not yet submitted */
static GdVtx *dverts; static int ndverts, capdverts;

void gd_init(const GdSink *s) {
    sink = *s;
    memset(&S, 0, sizeof S);
    S.blend_s = 4; S.blend_d = 0; S.blend_as = 4; S.blend_ad = 0;   /* ONE, ZERO: no blending */
    S.color_mask = S.alpha_mask = 1; S.depth_mask = 1; S.alpha_func = 7;
    S.cc_func = 1; S.ac_func = 1; S.tc_mode = 2;
    S.filter_min = S.filter_mag = 1;
    color_fmt = 0; nv = 0; tri3d = 0; ndraws = 0; ndverts = 0;
}
const GdGlide *gd_glide(void) { return &S; }

/* ------------------------------------------------------------------ colours */
void gd_color_format(int fmt) { color_fmt = fmt; }
void gd_unpack_color(uint32_t c, float out[4]) {
    float a, r, g, b;
    switch (color_fmt) {
    case 1: a = c >> 24; b = (c >> 16) & 255; g = (c >> 8) & 255; r = c & 255; break;   /* ABGR */
    case 2: r = c >> 24; g = (c >> 16) & 255; b = (c >> 8) & 255; a = c & 255; break;   /* RGBA */
    case 3: b = c >> 24; g = (c >> 16) & 255; r = (c >> 8) & 255; a = c & 255; break;   /* BGRA */
    default: a = c >> 24; r = (c >> 16) & 255; g = (c >> 8) & 255; b = c & 255; break;  /* ARGB */
    }
    out[0] = r / 255.f; out[1] = g / 255.f; out[2] = b / 255.f; out[3] = a / 255.f;
}

/* ------------------------------------------------------------------ recording */
static const GLenum blendf_src[16] = { GL_ZERO, GL_SRC_ALPHA, GL_DST_COLOR, GL_DST_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
    GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_DST_ALPHA, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_SRC_ALPHA_SATURATE };
static const GLenum blendf_dst[16] = { GL_ZERO, GL_SRC_ALPHA, GL_SRC_COLOR, GL_DST_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
    GL_ONE_MINUS_SRC_COLOR, GL_ONE_MINUS_DST_ALPHA, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO, GL_ZERO };
static const GLenum cmpf[8] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };

/* the combine units read the texture */
static int uses_texture(void) {
    return S.tc_mode == 2 && (S.cc_other == 1 || S.ac_other == 1 || S.cc_fact == 4 || S.cc_fact == 12 || S.ac_fact == 4 || S.ac_fact == 12);
}

static void snapshot(GdState *d) {
    memset(d, 0, sizeof *d);
    int tc = S.tc_mode;
    GdTexture t = { 0 };
    if (tc == 2 && !(uses_texture() && sink.texture(&t))) tc = 0;
    d->tc = tc;
    d->pi = (S.alpha_func != 7 || (S.chroma_on && tc == 2)) ? 1 : 0;
    if (tc == 2) {
        d->tex = t.tex;
        int mx = t.w > t.h ? t.w : t.h;
        d->tscale[0] = 1.0f / (256.0f * t.w / mx); d->tscale[1] = 1.0f / (256.0f * t.h / mx);
        d->minf = S.filter_min ? GL_LINEAR : GL_NEAREST;
        if (S.mipmap && t.mipmapped) d->minf = S.filter_min ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
        d->magf = S.filter_mag ? GL_LINEAR : GL_NEAREST;
        d->ws = S.clamp_s ? GL_CLAMP_TO_EDGE : GL_REPEAT; d->wt = S.clamp_t ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    }
    int cc[5] = { S.cc_func, S.cc_fact, S.cc_local, S.cc_other, S.cc_inv }; memcpy(d->cc, cc, sizeof cc);
    int ac[5] = { S.ac_func, S.ac_fact, S.ac_local, S.ac_other, S.ac_inv }; memcpy(d->ac, ac, sizeof ac);
    memcpy(d->cnst, S.constant, sizeof d->cnst);
    d->afunc = S.alpha_func; d->aref = S.alpha_ref;
    d->chroma = S.chroma_on;
    if (S.chroma_on) { float ck[4]; gd_unpack_color(S.chroma, ck); memcpy(d->ckey, ck, 12); }
    d->fog = S.fog_mode; memcpy(d->fogc, S.fog_color, 12);
    d->blend = !(S.blend_s == 4 && S.blend_d == 0);
    if (d->blend) { d->bs = blendf_src[S.blend_s & 15]; d->bd = blendf_dst[S.blend_d & 15]; d->bas = blendf_src[S.blend_as & 15]; d->bad = blendf_dst[S.blend_ad & 15]; }
    d->depth = S.depth_mode != 0;
    d->dfunc = cmpf[S.depth_func & 7];
    d->dmask = S.depth_mode && S.depth_mask;
    d->cm = S.color_mask; d->am = S.alpha_mask;
}

void gd_flush(void) {
    if (!nv) return;
    if (sink.recording) sink.recording(v, nv);
    GdState st;
    snapshot(&st);   /* may upload a texture, which may submit recorded draws first */
    if (ndraws == capdraws) { capdraws = capdraws ? capdraws * 2 : 1024; draws = realloc(draws, capdraws * sizeof *draws); }
    GdDraw *d = &draws[ndraws];
    d->st = st;
    {   /* where the Widescreen view puts this draw */
        WsVerts wv = { &v[0].x, &v[0].y, &v[0].rawoow, &v[0].d, sizeof(GdVtx), nv };
        WsPlacement p = ws_place_draw(&wv, (WsHints){ (S.stw_hint & 4) != 0, S.depth_mode != 0, S.depth_mask != 0 });
        d->st.xf[0] = p.x_scale; d->st.xf[1] = p.x_offset;
        if (p.y_shift) for (int i = 0; i < nv; i++) v[i].y += p.y_shift;
        d->backdrop = p.backdrop;
    }
    if (ndverts + nv > capdverts) { while (ndverts + nv > capdverts) capdverts = capdverts ? capdverts * 2 : 65536; dverts = realloc(dverts, capdverts * sizeof *dverts); }
    memcpy(dverts + ndverts, v, nv * sizeof *v);
    d->prim = S.prim; d->first = ndverts; d->count = nv;
    ndverts += nv; ndraws++;
    nv = 0;
}

void gd_submit(void) {
    if (!ndraws) return;
    float k, off;   /* Backdrop draws refitted to the full width */
    if (ws_fit_backdrop(&k, &off))
        for (int i = 0; i < ndraws; i++) if (draws[i].backdrop) { draws[i].st.xf[0] = k; draws[i].st.xf[1] = off; }
    int n = ndraws, nvs = ndverts;
    ndraws = 0; ndverts = 0;
    sink.submit(draws, n, dverts, nvs);
}
void gd_sync(void) { gd_flush(); gd_submit(); }

/* ------------------------------------------------------------------ state */
#define SET(cond, assign) do { if (cond) { gd_flush(); assign; } } while (0)
#define ALWAYS 1

void gd_color_mask(int rgb, int a) { SET(ALWAYS, (S.color_mask = rgb != 0, S.alpha_mask = a != 0)); }
void gd_depth_mask(int on) { on = on != 0; SET(on != S.depth_mask, S.depth_mask = on); }
void gd_depth_mode(int mode) { SET(ALWAYS, S.depth_mode = mode); }
void gd_depth_func(int func) { SET(ALWAYS, S.depth_func = func); }
void gd_cull(int mode) { SET(ALWAYS, S.cull = mode); }
void gd_blend(int src, int dst, int asrc, int adst) {
    SET(S.blend_s != src || S.blend_d != dst || S.blend_as != asrc || S.blend_ad != adst,
        (S.blend_s = src, S.blend_d = dst, S.blend_as = asrc, S.blend_ad = adst));
}
void gd_alpha_ref(int ref) { SET(ALWAYS, S.alpha_ref = ref & 255); }
void gd_alpha_combine(int fn, int fact, int loc, int oth, int inv) {
    inv = inv != 0;
    SET(S.ac_func != fn || S.ac_fact != fact || S.ac_local != loc || S.ac_other != oth || S.ac_inv != inv,
        (S.ac_func = fn, S.ac_fact = fact, S.ac_local = loc, S.ac_other = oth, S.ac_inv = inv));
}
static void color_combine(int fn, int fact, int loc, int oth, int inv) {
    SET(S.cc_func != fn || S.cc_fact != fact || S.cc_local != loc || S.cc_other != oth || S.cc_inv != inv,
        (S.cc_func = fn, S.cc_fact = fact, S.cc_local = loc, S.cc_other = oth, S.cc_inv = inv));
}
int gd_color_combine_preset(int preset) {
    enum { Z = 0, LOC = 1, LOCA = 2, SO = 3, SOAL = 4, SOALA = 5, SOML = 6, SOMLAL = 7 };   /* functions */
    enum { FZ = 0, FL = 1, FLA = 3, FTA = 4, F1 = 8 };                                     /* factors */
    enum { IT = 0, CO = 1 };                                                               /* local */
    enum { OIT = 0, OTX = 1, OCO = 2 };                                                    /* other */
    switch (preset) {
    case 0: color_combine(Z, FZ, IT, OIT, 0); break;
    case 1: color_combine(LOC, FZ, CO, OIT, 0); break;
    case 2: color_combine(LOC, FZ, IT, OIT, 0); break;
    /* the DELTA0 presets don't iterate colour: the SST-1 takes it from the constant colour register */
    case 3: color_combine(LOC, FZ, CO, OIT, 0); break;
    case 4: color_combine(SO, F1, IT, OTX, 0); break;
    case 5: color_combine(SO, FL, CO, OTX, 0); break;
    case 6: color_combine(SO, FL, IT, OTX, 0); break;
    case 7: color_combine(SO, FL, CO, OTX, 0); break;
    case 8: color_combine(SOALA, FL, IT, OTX, 0); break;
    case 9: color_combine(SO, FLA, IT, OTX, 0); break;
    case 10: color_combine(SOAL, FLA, IT, OTX, 0); break;
    case 11: color_combine(SOAL, F1, IT, OTX, 0); break;
    case 12: color_combine(SOML, F1, IT, OTX, 0); break;
    case 13: color_combine(SOMLAL, FTA, IT, OCO, 0); break;
    case 14: color_combine(SOALA, FL, IT, OTX, 0); break;
    case 15: color_combine(SOAL, FLA, IT, OTX, 0); break;
    case 16: color_combine(Z, FZ, IT, OIT, 1); break;
    default: return 0;
    }
    return 1;
}
void gd_tex_combine(int rgb_function) {
    int tc = rgb_function == 0 ? 0 : rgb_function == 10 ? 1 : 2;   /* zero, one, the texel */
    SET(tc != S.tc_mode, S.tc_mode = tc);
}
void gd_constant(const float rgba[4]) { SET(memcmp(rgba, S.constant, sizeof S.constant), memcpy(S.constant, rgba, sizeof S.constant)); }
void gd_constant_packed(uint32_t c) { float f[4]; gd_unpack_color(c, f); gd_constant(f); }
void gd_chroma_mode(int on) { SET(ALWAYS, S.chroma_on = on != 0); }
void gd_chroma_value(uint32_t c) { SET(ALWAYS, S.chroma = c); }
void gd_fog_mode(uint32_t mode) {
    mode &= 0xff;
    /* GR_FOG_WITH_ITERATED_ALPHA = 1, GR_FOG_WITH_TABLE = 2; the draw state: 1 = table, 2 = iterated alpha */
    int fm = mode == 2 ? 1 : mode == 1 ? 2 : 0;
    SET(fm != S.fog_mode, S.fog_mode = fm);
}
void gd_fog_color(uint32_t c) { gd_flush(); float f[4]; gd_unpack_color(c, f); memcpy(S.fog_color, f, 12); }
void gd_hint(uint32_t type, uint32_t value) { if (type == 0) SET(ALWAYS, S.stw_hint = value); }   /* GR_HINT_STWHINT */
void gd_tex_filter(int min_linear, int mag_linear) { SET(ALWAYS, (S.filter_min = min_linear != 0, S.filter_mag = mag_linear != 0)); }
void gd_tex_clamp(int s, int t) { SET(ALWAYS, (S.clamp_s = s != 0, S.clamp_t = t != 0)); }
void gd_tex_mipmap(int on) { SET(ALWAYS, S.mipmap = on != 0); }
void gd_masks(int *rgb, int *a, int *depth) { *rgb = S.color_mask; *a = S.alpha_mask; *depth = S.depth_mask; }

/* ------------------------------------------------------------------ primitives */
/* 1/w as the GPU sees it: garbage values (the driver leaves w unset on 2D quads) become 1 */
static inline float sane(float x) { return (x > 1e-6f && x < 1e6f) ? x : 1.0f; }
static void push(const GdGlideVtx *g) {
    GdVtx *h = &v[nv++];
    h->x = g->x; h->y = g->y;
    float oow = g->oow;
    h->rawoow = oow;
    if (S.depth_mode == 2 || S.depth_mode == 4) h->d = 1.0f - (oow < 1.0f ? (oow > 0 ? oow : 0) : 1.0f);   /* W buffering */
    else { float z = g->ooz / 65535.0f; h->d = z < 0 ? 0 : z > 1 ? 1 : z; }
    /* perspective comes from the TMU's 1/w when the STW hint says it differs from the vertex's */
    float o0 = sane((S.stw_hint & 2) ? g->oow0 : oow);
    /* w only matters for perspective-correct texturing; untextured draws (HUD bars, panels) often
       carry garbage in it, which would wreck clipping precision */
    if (!uses_texture()) o0 = 1.0f;
    h->oow = o0;
    h->r = g->r; h->g = g->g; h->b = g->b; h->a = g->a;
    h->s = g->sow / o0; h->t = g->tow / o0; h->q = sane(oow);
}
static void begin(GLenum prim, int n) { if (S.prim != prim || nv + n > MAXV) { gd_flush(); S.prim = prim; } }

void gd_triangle(const GdGlideVtx *a, const GdGlideVtx *b, const GdGlideVtx *c) {
    if (S.cull) {
        float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
        if (S.cull == 1 && area < 0) return;   /* GR_CULL_NEGATIVE */
        if (S.cull == 2 && area > 0) return;   /* GR_CULL_POSITIVE */
    }
    begin(GL_TRIANGLES, 3);
    if (S.depth_mode && S.depth_mask) tri3d++;
    push(a); push(b); push(c);
}
void gd_line(const GdGlideVtx *a, const GdGlideVtx *b) { begin(GL_LINES, 2); push(a); push(b); }
void gd_point(const GdGlideVtx *a) { begin(GL_POINTS, 1); push(a); }
int gd_take_tris_3d(void) { int n = tri3d; tri3d = 0; return n; }
