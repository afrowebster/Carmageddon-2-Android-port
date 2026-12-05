#pragma once
/* Glide drawing without GL: the Glide render state the game sets, its triangles, lines and points, and
 * the draw records they become. A record holds the vertices and everything GL needs to draw them (GL
 * enums and uniform values); the GL side (win32/glide.c) only uploads and issues them.
 *  - colour/alpha combine, texture combine, blending, depth, fog, chroma key and alpha test become a
 *    draw state; setting it records the pending vertices first. The setters the game calls hundreds
 *    of times a frame with the same value (depth mask, blending, combine, constant colour, fog mode)
 *    record only on a real change; the others record on every call, because a batch's vertices decide
 *    where the Widescreen view places it, so batches must split where the game's calls split them
 *  - vertices: W or Z depth, perspective from the right 1/w (STW hint), garbage w on untextured draws
 *  - each draw is placed by the Widescreen view (c2/widescreen.h), and the frame's Backdrop is fitted
 *    to the full width when the records are submitted */
#include <stdint.h>
#include <GLES3/gl3.h>

/* a Glide vertex as the game gives it (the first 12 floats of GrVertex) */
typedef struct { float x, y, z, r, g, b, ooz, a, oow, sow, tow, oow0; } GdGlideVtx;
/* a vertex as drawn; rawoow: the vertex's 1/w as the game gave it */
typedef struct { float x, y, d, oow, r, g, b, a, s, t, q, rawoow; } GdVtx;

/* everything GL needs for one draw */
typedef struct {
    int pi;                                         /* program: 0 without discard, 1 with alpha test + chroma key */
    GLuint tex; GLint minf, magf, ws, wt; float tscale[2];
    int tc, cc[5], ac[5], afunc, chroma, fog;       /* shader: texture mode, colour/alpha combine, ... */
    float cnst[4], aref, ckey[3], fogc[3], xf[2];   /* xf: target x = x * xf[0] + xf[1] */
    int blend; GLenum bs, bd, bas, bad;
    int depth; GLenum dfunc; int dmask, cm, am;
} GdState;
typedef struct { GdState st; GLenum prim; int first, count; int backdrop; } GdDraw;

/* the texture the game has selected, as the GL side has it */
typedef struct { GLuint tex; int w, h; int mipmapped; } GdTexture;
typedef struct {
    /* the selected texture, uploaded if needed (which may submit recorded draws first); 0 if none */
    int (*texture)(GdTexture *t);
    /* draw these records; their vertices are v[first..first+count) */
    void (*submit)(const GdDraw *draws, int ndraws, const GdVtx *v, int nv);
    /* optional, for debug dumps: a batch of pending vertices is about to be recorded */
    void (*recording)(const GdVtx *v, int n);
} GdSink;

void gd_init(const GdSink *sink);

/* the Glide render state (Glide's own values) */
void gd_color_format(int fmt);                          /* grSstWinOpen's colour format */
void gd_unpack_color(uint32_t c, float rgba[4]);        /* a Glide colour in that format, 0..1 */
void gd_color_mask(int rgb, int a);
void gd_depth_mask(int on);
void gd_depth_mode(int mode);
void gd_depth_func(int func);
void gd_cull(int mode);
void gd_blend(int src, int dst, int asrc, int adst);
void gd_alpha_ref(int ref);
void gd_alpha_combine(int func, int factor, int local, int other, int invert);
int  gd_color_combine_preset(int preset);              /* guColorCombineFunction; 0 if unknown */
void gd_tex_combine(int rgb_function);                  /* grTexCombineFunction's rgb function */
void gd_constant(const float rgba[4]);
void gd_constant_packed(uint32_t c);
void gd_chroma_mode(int on);
void gd_chroma_value(uint32_t c);
void gd_fog_mode(uint32_t mode);
void gd_fog_color(uint32_t c);
void gd_hint(uint32_t type, uint32_t value);
void gd_tex_filter(int min_linear, int mag_linear);
void gd_tex_clamp(int s, int t);
void gd_tex_mipmap(int on);
/* the masks a buffer clear uses */
void gd_masks(int *rgb, int *a, int *depth);

/* primitives */
void gd_triangle(const GdGlideVtx *a, const GdGlideVtx *b, const GdGlideVtx *c);
void gd_line(const GdGlideVtx *a, const GdGlideVtx *b);
void gd_point(const GdGlideVtx *a);

/* record the pending vertices (call before something the draw state doesn't cover changes, such
   as the selected texture) */
void gd_flush(void);
/* draw everything recorded so far */
void gd_submit(void);
/* both: before anything that must see the drawn pixels */
void gd_sync(void);
/* depth-written triangles since the last call (a frame with many of them shows 3D) */
int gd_take_tris_3d(void);

/* read-only Glide state, for debug dumps */
typedef struct {
    int cc_func, cc_fact, cc_local, cc_other, cc_inv;
    int ac_func, ac_fact, ac_local, ac_other, ac_inv;
    int tc_mode; float constant[4];
    int blend_s, blend_d, blend_as, blend_ad;
    int depth_mode, depth_func, depth_mask;
    int alpha_func; float alpha_ref;
    int cull, color_mask, alpha_mask;
    int chroma_on; uint32_t chroma;
    int fog_mode; float fog_color[3];
    int filter_min, filter_mag, clamp_s, clamp_t, mipmap;
    uint32_t stw_hint; GLenum prim;
} GdGlide;
const GdGlide *gd_glide(void);
