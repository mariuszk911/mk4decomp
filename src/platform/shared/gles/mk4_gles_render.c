/**
 * Shared GLES2 raster backend (Linux SDL + Amiga ogles2).
 *
 * This is the "option B" renderer: the engine keeps its own 3D projection and
 * counting sort, and this backend draws the resulting screen-space DrawEntry
 * stream with OpenGL ES 2.0. It is deliberately one source file for both
 * targets - the only platform-specific parts are context creation and the
 * swap (src/platform/sdl/video_gles_sdl.c, src/platform/amiga/video_gles_*.c).
 *
 * DrawEntry decode (28 bytes, include/engine/render_types.h):
 *   +0x00..+0x0a  screen-space x/y for three vertices
 *   +0x0c..+0x11  u/v bytes (texel units, 0..255)
 *   +0x12         sort key (already used by FlushDrawQueue)
 *   +0x14..+0x19  per-vertex RGB555 colours (see note below)
 *   +0x1a         u16 flags: 0x20 rect, 0x10 per-vertex colours, 0x40 alpha,
 *                 0x180 interlace/dither, low nibble = texture slot
 *
 * Two looks, both fed by the same mode-5 records:
 *
 * "hw" (default) - the look of the original's hardware renderers. MK4's
 *   Direct3D path (Renderer2_BeginFrame_D3D 0x4ada10, GlideTriBatchEmit
 *   0x4adca0) also drew screen-space, painter-sorted, affine triangles with
 *   no depth (sz = rhw = 1.0); what set it apart from software was its
 *   render state: Gouraud per-channel colour (SHADEMODE, option 0x4f479c),
 *   bilinear texture filtering (TEXTUREMAG/MIN, option 0x4f4794), colour-key
 *   transparency and real alpha/additive blending instead of the software
 *   checkerboards. This backend reproduces that, honours the game's own
 *   GRAPHICS options for filtering and shading, and renders supersampled at
 *   the window's resolution when the platform provides a scaling target.
 *
 * "sw" (MK4_GLES_LOOK=sw) - pixel-faithful to the software rasterisers:
 *   nearest texels, the 16-page shade table that scales each 5-bit channel
 *   by (page+1)/16, checkerboard interlace, native 640x480. Paletted (CLUT)
 *   quads (colour < 0x7fff) sample the engine's 16x64K palette in both looks.
 *
 * No depth test: the sorted queue is the painter order, exactly as in SW.
 */
#ifdef MK4_HAVE_GLES
#include "mk4_gles.h"

#include "platform/video_mode.h"
#include "portable/log.h"
#include "portable/mem_model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MK4_GLES_FB_VA
#define MK4_GLES_FB_VA 0x01000000u
#endif
#define MK4_TEX_BASE_VA   0x00f85b34u   /* u32: texture-page VA            */
#define MK4_PAL_BASE_VA   0x00f4d028u   /* u32: 16 x 128 KB palette pages  */
#define MK4_SLOT_DIRTY_VA 0x00f6e058u   /* u8 per slot: engine dirty flag  */
#define MK4_OPT_FILTER_VA 0x004f4794u   /* u32: GRAPHICS texture filtering */
#define MK4_OPT_SHADE_VA  0x004f479cu   /* u32: GRAPHICS Gouraud shading   */
#define MK4_TEX_SLOTS     16
#define MK4_PAGE_TEXELS   0x10000u      /* 256x256 */
#define MK4_PAGE_BYTES    0x20000u      /* 128 KB, RGB555 or palette       */

/* Largest offscreen target side; bounds memory at 4K-class windows. */
#define MK4_TARGET_CAP    4096
/* Vertices per batch: a full draw queue (3000 entries) of quads. */
#define MK4_BATCH_VERTS   (3000 * 6)

/* cu0..cv1: the texel-centre range the hw filter may sample (a rect's own
 * atlas region); NO_CLAMP for triangles. */
/* key: the record's depth-sort bucket for geometry that takes dynamic light,
 * or UNLIT. */
typedef struct {
    float x, y, u, v, r, g, b;
    float cu0, cv0, cu1, cv1;
    float key;
} GlesVert;

#define NO_CLAMP 1.0e4f
#define UNLIT    (-1.0f)

/* --- dynamic lights --------------------------------------------------------
 * The additive effects of a frame (fireballs, fire, sparks: the 0x80
 * primitives) are clustered into up to MK4_LIGHTS coloured point lights that
 * light the next frame's world geometry per pixel. Positions are screen x/y
 * plus the depth-sort bucket, the only depth the records carry; the falloff
 * spans 300 buckets, so the floor and fighters around an effect
 * light up while the backdrop behind it does not. */
#define MK4_LIGHTS        8
#define MK4_EMITTERS      512
#define MK4_CLUSTER_PX    110.0f        /* emitters closer than this merge  */
#define MK4_CLUSTER_KEY   70.0f

typedef struct {
    float x, y, key, w;                 /* centroid, bucket, area weight    */
    float r, g, b;                      /* mean texel colour, 0..1          */
    float x0, y0, x1, y1;               /* screen bounds                    */
} Emitter;

typedef struct {
    float x, y, key, rad;
    float r, g, b;
} Light;

static Emitter s_em[MK4_EMITTERS];
static int     s_nem;
static Light   s_lights[MK4_LIGHTS];
static int     s_nlights;
static int     s_submits;              /* records since the last rebuild   */
static int     s_dlight = 1;            /* MK4_GLES_DLIGHT                  */
static float   s_dlight_gain = 1.0f;

/* Blend equations. HALF is the faithful 50/50 constant blend; OVER/ADD_A
 * take their weight from the fragment alpha (coverage x opacity). */
enum { BL_NONE, BL_ADD, BL_HALF, BL_OVER, BL_ADD_A };

/* hw-look fragment modes */
enum { HW_COLOR = 10, HW_CLUT = 11, HW_BOX = 12 };

/* Everything a batch shares; a change flushes the pending vertices. */
typedef struct {
    GLuint prog;
    int    mode;
    GLuint tex;
    GLuint pal;
    int    blend;
    float  alpha;
} DrawState;

static int   s_w = 640, s_h = 480;          /* the game's frame             */
static int   s_tw = 640, s_th = 480;        /* the render target            */
static int   s_pad_x = 0;                   /* Hor+ X pad on each side      */
static int   s_wide_tris = 0;               /* 3D tris extending into wings */
static int   s_ambilight = 1;               /* MK4_GLES_AMBILIGHT           */
static float s_ambi_strength = 0.30f;
static int   s_ambi_frames = 0;             /* consecutive 4:3 frames       */
static float s_ambi_mix = 0.0f;             /* smooth fade-in 0..1          */
static GLuint s_ambi_vbo = 0;
static GLuint s_ambi_fbo = 0, s_ambi_tex = 0;
static int   s_ambi_pad_x = -1;
static GLuint s_prog, s_hw_prog, s_vbo;
static GLint  s_a_pos = -1, s_a_uv = -1, s_a_col = -1;
static GLint  s_u_tex = -1, s_u_pal = -1, s_u_mode = -1, s_u_size = -1;
static GLint  s_hu_mode = -1, s_hu_size = -1, s_hu_filter = -1, s_hu_alpha = -1;
static GLint  s_hu_lpos = -1, s_hu_lcol = -1, s_hu_nlight = -1;
static GLuint s_col_tex[MK4_TEX_SLOTS];
static GLuint s_idx_tex[MK4_TEX_SLOTS];
static GLuint s_pal_tex[16];
static unsigned char s_have_tex[MK4_TEX_SLOTS];
static unsigned char s_have_pal;
static unsigned int  s_tex_base, s_pal_base;
static unsigned short *s_565;            /* 64K texels */
static unsigned char  *s_la;             /* 64K * 2 bytes */
static int s_gl_error_logged;
/* MK4_GLES_STATS counters, taken by the platform (MK4_GLES_TakeCounters) */
static unsigned s_st_records, s_st_draws, s_st_uploads;

static int   s_hw = 1;                   /* look: 1 hw, 0 sw               */
static int   s_ssaa = 2;                 /* supersampling factor (hw look) */
static int   s_filter, s_gouraud;        /* per frame, from the options    */
static int   s_force_filter = -1, s_force_gouraud = -1;
static int   s_gamma = 0x32;             /* the game's neutral value       */

static GlesVert  *s_batch;
static int        s_nverts;
static DrawState  s_cur;
static int        s_cur_valid;

static const char *VS_SRC =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec3 a_col;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_col;\n"
    "varying vec2 v_screen;\n"
    "uniform vec2 u_size;\n"
    "void main() {\n"
    "    vec2 p = vec2(a_pos.x / u_size.x * 2.0 - 1.0,\n"
    "                  1.0 - a_pos.y / u_size.y * 2.0);\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "    v_uv = (a_uv + 0.5) / 256.0;\n"
    "    v_col = a_col;\n"
    "    v_screen = a_pos;\n"
    "}\n";

static const char *FS_SRC =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_pal;\n"
    "uniform int u_mode;\n"
    "varying vec2 v_uv;\n"
    "varying vec3 v_col;\n"
    "varying vec2 v_screen;\n"
    "void main() {\n"
    /* mode 3: ScanlineTexBlitInterlaced - every other pixel, texel 0 clear */
    "    if (u_mode == 3) {\n"
    "        vec3 t = texture2D(u_tex, v_uv).rgb;\n"
    "        if (t.r + t.g + t.b < 0.001) discard;\n"
    "        if (mod(floor(v_screen.x) + floor(v_screen.y), 2.0) > 0.5) discard;\n"
    "        gl_FragColor = vec4(t, 1.0);\n"
    /* mode 2: BlitBlend16bpp - next-texel gate + 2x2 average, 50/50 blend */
    "    } else if (u_mode == 2) {\n"
    "        vec3 gate = texture2D(u_tex, v_uv + vec2(1.0 / 256.0, 0.0)).rgb;\n"
    "        if (gate.r + gate.g + gate.b < 0.001) discard;\n"
    "        vec3 a = texture2D(u_tex, v_uv).rgb;\n"
    "        vec3 b = texture2D(u_tex, v_uv + vec2(0.0, 1.0 / 256.0)).rgb;\n"
    "        vec3 c = texture2D(u_tex, v_uv + vec2(1.0 / 256.0, 0.0)).rgb;\n"
    "        vec3 d = texture2D(u_tex, v_uv + vec2(1.0 / 256.0, 1.0 / 256.0)).rgb;\n"
    "        gl_FragColor = vec4((a + b + c + d) * 0.25, 1.0);\n"
    /* mode 1: paletted CLUT - index 0 transparent */
    "    } else if (u_mode == 1) {\n"
    "        vec4 t = texture2D(u_tex, v_uv);\n"
    "        float lo = floor(t.r * 255.0 + 0.5);\n"
    "        float hi = floor(t.a * 255.0 + 0.5);\n"
    "        if (lo < 0.5 && hi < 0.5) discard;\n"
    "        vec2 p = vec2(lo + 0.5, hi + 0.5) / 256.0;\n"
    "        gl_FragColor = vec4(texture2D(u_pal, p).rgb, 1.0);\n"
    /* mode 4: ScanlineTexBlit (rect) - texel 0 is the color key, no shade */
    "    } else if (u_mode == 4) {\n"
    "        vec3 t = texture2D(u_tex, v_uv).rgb;\n"
    "        if (t.r + t.g + t.b < 0.001) discard;\n"
    "        gl_FragColor = vec4(t, 1.0);\n"
    /* mode 0: plain / shaded textured triangle - texel 0 is the color key
     * (both TexturedTriRasterize and TexturedTriRasterizeShaded skip it). */
    "    } else {\n"
    "        vec3 t = texture2D(u_tex, v_uv).rgb;\n"
    "        if (t.r + t.g + t.b < 0.001) discard;\n"
    "        float avg = (v_col.r + v_col.g + v_col.b) / 3.0;\n"
    "        float page = floor(floor(avg) * 0.5);\n"
    "        float scale = (page + 1.0) / 16.0;\n"
    "        gl_FragColor = vec4(t * scale, 1.0);\n"
    "    }\n"
    "}\n";

/* --- hw look ---------------------------------------------------------------
 * Texture coordinates follow the D3D path: g_renderer2_lutTable maps texel
 * index i to i/256, the texel corner, so v_tc carries raw texel units and
 * the filter centres its 2x2 footprint at v_tc - 0.5.
 *
 * Texels stay GL_NEAREST in the texture objects; the shader filters by hand
 * so the colour key (texel 0, or CLUT index 0) is weighted out of the 2x2
 * footprint instead of bleeding black into every edge. The footprint's key-
 * free weight is the coverage: it becomes the fragment alpha, which turns
 * sprite cut-outs into smooth edges under the painter-order blend. */
static const char *HW_VS_SRC =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec3 a_col;\n"
    "attribute vec4 a_clamp;\n"
    "attribute float a_key;\n"
    "varying vec2 v_tc;\n"
    "varying vec3 v_col;\n"
    "varying vec4 v_clamp;\n"
    "varying vec3 v_where;\n"           /* screen x, y, depth bucket */
    "uniform vec2 u_size;\n"
    "void main() {\n"
    "    vec2 p = vec2(a_pos.x / u_size.x * 2.0 - 1.0,\n"
    "                  1.0 - a_pos.y / u_size.y * 2.0);\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "    v_tc = a_uv;\n"
    "    v_col = a_col;\n"
    "    v_clamp = a_clamp;\n"
    "    v_where = vec3(a_pos, a_key);\n"
    "}\n";

static const char *HW_FS_SRC =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_pal;\n"
    "uniform int u_mode;\n"
    "uniform float u_filter;\n"
    "uniform float u_alpha;\n"
    "varying vec2 v_tc;\n"
    "varying vec3 v_col;\n"
    "varying vec4 v_clamp;\n"
    "varying vec3 v_where;\n"
    /* dynamic lights: xy screen, z bucket, w radius; colour pre-scaled */
    "uniform vec4 u_lpos[8];\n"
    "uniform vec3 u_lcol[8];\n"
    "uniform int u_nlight;\n"
    "vec3 dlight() {\n"
    "    vec3 sum = vec3(0.0);\n"
    "    if (v_where.z < 0.0) return sum;\n"
    "    for (int i = 0; i < 8; i++) {\n"
    "        if (i >= u_nlight) break;\n"
    /* a sphere around the effect for what stands near it (fighters, props),
     * by screen distance and depth bucket */
    "        vec4 l = u_lpos[i];\n"
    "        vec2 d = (v_where.xy - l.xy) / l.w;\n"
    "        float dz = (v_where.z - l.z) * (1.0 / 300.0);\n"
    "        float a = max(0.0, 1.0 - dot(d, d) - dz * dz);\n"
    /* no normals: a surface well in front of the effect shows the camera
     * its side turned away from the light, so it only catches a spill */
    "        a *= mix(1.0, 0.35, smoothstep(30.0, 70.0, l.z - v_where.z));\n"
    /* and a flattened pool on the ground below it. The floor comes as a few
     * huge triangles whose one bucket says nothing about the pixel's depth,
     * so the pool ignores depth - except for surfaces nearer the camera than
     * the effect, which it cannot be shining down on */
    "        vec2 q = (v_where.xy - vec2(l.x, l.y + 0.55 * l.w))\n"
    "               / vec2(1.2 * l.w, 0.32 * l.w);\n"
    "        float b = max(0.0, 1.0 - dot(q, q)) * step(l.z - 60.0, v_where.z);\n"
    "        a = max(a, b);\n"
    "        sum += u_lcol[i] * (a * a);\n"
    "    }\n"
    "    return min(sum, vec3(0.55));\n"
    "}\n"
    /* one texel, premultiplied by its key mask: (rgb * k, k) */
    "vec4 tap(vec2 tc) {\n"
    "    vec2 uv = (floor(tc) + 0.5) / 256.0;\n"
    "    vec4 t = texture2D(u_tex, uv);\n"
    "    if (u_mode == 11) {\n"
    /* CLUT: index 0 is the key */
    "        float lo = floor(t.r * 255.0 + 0.5);\n"
    "        float hi = floor(t.a * 255.0 + 0.5);\n"
    "        float k = step(0.5, lo + hi);\n"
    "        vec3 c = texture2D(u_pal, vec2(lo + 0.5, hi + 0.5) / 256.0).rgb;\n"
    "        return vec4(c * k, k);\n"
    "    }\n"
    "    float k = step(0.001, t.r + t.g + t.b);\n"
    "    return vec4(t.rgb * k, k);\n"
    "}\n"
    /* premultiplied bilinear at tc, held inside the primitive's own atlas
     * region (v_clamp) so the footprint never pulls in a neighbour */
    "vec4 filt(vec2 tc) {\n"
    "    tc = clamp(tc, v_clamp.xy, v_clamp.zw);\n"
    "    vec2 p = tc - 0.5;\n"
    "    vec2 f = fract(p);\n"
    "    vec2 b = floor(p);\n"
    "    vec4 a = tap(b);\n"
    "    vec4 c = tap(b + vec2(1.0, 0.0));\n"
    "    vec4 d = tap(b + vec2(0.0, 1.0));\n"
    "    vec4 e = tap(b + vec2(1.0, 1.0));\n"
    "    return mix(mix(a, c, f.x), mix(d, e, f.x), f.y);\n"
    "}\n"
    "vec4 near(vec2 tc) {\n"
    "    return tap(clamp(tc, v_clamp.xy, v_clamp.zw));\n"
    "}\n"
    "void main() {\n"
    "    bool lin = u_filter > 0.5;\n"
    /* mode 12, BlitBlend16bpp: pixel u shows the opaque average of texels
     * u, u+1 (and the row below), key texels counting as black, and is drawn
     * only where texel u+1 is not the key. Filtered, the box average is the
     * bilinear sample half a texel on, and the gate is sampled a texel on. */
    "    if (u_mode == 12) {\n"
    "        vec4 c, g;\n"
    "        if (lin) {\n"
    "            c = filt(v_tc + 0.5);\n"
    "            g = filt(v_tc + vec2(1.0, 0.0));\n"
    "        } else {\n"
    "            c = (near(v_tc) + near(v_tc + vec2(1.0, 0.0))\n"
    "               + near(v_tc + vec2(0.0, 1.0)) + near(v_tc + 1.0)) * 0.25;\n"
    "            g = near(v_tc + vec2(1.0, 0.0));\n"
    "        }\n"
    "        float gc = lin ? smoothstep(0.3, 0.7, g.a) : g.a;\n"
    "        if (gc < 0.004) discard;\n"
    "        gl_FragColor = vec4(c.rgb * v_col, gc * u_alpha);\n"
    "        return;\n"
    "    }\n"
    "    vec4 s = lin ? filt(v_tc) : near(v_tc);\n"
    "    float cov = lin ? smoothstep(0.3, 0.7, s.a) : s.a;\n"
    "    if (cov < 0.004) discard;\n"
    /* the light adds to the surface's own shade, so it tints by the texture
     * (a lit floor glows in its own colours) and may overbright */
    "    vec3 rgb = s.rgb / max(s.a, 0.0001) * (v_col + dlight());\n"
    "    gl_FragColor = vec4(min(rgb, vec3(1.0)), cov * u_alpha);\n"
    "}\n";

static void log_gl(const char *what)
{
    if (!s_gl_error_logged) {
        s_gl_error_logged = 1;
        MK4_LOG("mk4 gles: %s failed (0x%x)", what, glGetError());
    }
}

static GLuint compile(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;

    if (!sh)
        return 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(sh, (GLsizei)sizeof log, NULL, log);
        MK4_LOG("mk4 gles: shader compile failed: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

/* Link a program with the shared attribute slots (0 pos, 1 uv, 2 colour). */
static GLuint link_program(const char *vsrc, const char *fsrc)
{
    GLuint vs = compile(GL_VERTEX_SHADER, vsrc);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fsrc);
    GLuint prog;
    GLint ok = 0;

    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "a_pos");
    glBindAttribLocation(prog, 1, "a_uv");
    glBindAttribLocation(prog, 2, "a_col");
    glBindAttribLocation(prog, 3, "a_clamp");
    glBindAttribLocation(prog, 4, "a_key");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, (GLsizei)sizeof log, NULL, log);
        MK4_LOG("mk4 gles: program link failed: %s", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* --- batching --------------------------------------------------------------
 * Consecutive entries that share a DrawState go to the GPU in one draw call.
 * The painter order is kept: a state change flushes before the new entry. */
static void flush_batch(void)
{
    if (s_nverts == 0)
        return;
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_nverts * (int)sizeof *s_batch),
                 s_batch, GL_STREAM_DRAW);
    glVertexAttribPointer((GLuint)s_a_pos, 2, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof *s_batch, (const void *)0);
    glVertexAttribPointer((GLuint)s_a_uv, 2, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof *s_batch, (const void *)(sizeof(float) * 2));
    glVertexAttribPointer((GLuint)s_a_col, 3, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof *s_batch, (const void *)(sizeof(float) * 4));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof *s_batch, (const void *)(sizeof(float) * 7));
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof *s_batch, (const void *)(sizeof(float) * 11));
    glDrawArrays(GL_TRIANGLES, 0, s_nverts);
    s_st_draws++;
    s_nverts = 0;
}

static void apply_blend(int blend)
{
    switch (blend) {
    case BL_ADD:                           /* ScanlineTexBlitAdditive */
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        break;
    case BL_HALF:                          /* ScanlineTexBlitAlpha: 50/50 */
        glEnable(GL_BLEND);
        glBlendColor(0.0f, 0.0f, 0.0f, 0.5f);
        glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
        break;
    /* The hw look keeps a glow mask in the target's alpha for the bloom:
     * additive light sources add their coverage, anything drawn over them
     * covers it again. The colour blend is unchanged. */
    case BL_OVER:
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
                            GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BL_ADD_A:
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
        break;
    default:
        glDisable(GL_BLEND);
        break;
    }
}

static void set_state(const DrawState *st)
{
    if (s_cur_valid && memcmp(st, &s_cur, sizeof *st) == 0)
        return;
    flush_batch();
    if (!s_cur_valid || st->prog != s_cur.prog)
        glUseProgram(st->prog);
    if (!s_cur_valid || st->pal != s_cur.pal) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, st->pal);
    }
    if (!s_cur_valid || st->tex != s_cur.tex || st->pal != s_cur.pal) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, st->tex);
    }
    if (st->prog == s_hw_prog) {
        glUniform1i(s_hu_mode, st->mode);
        glUniform1f(s_hu_alpha, st->alpha);
    } else {
        glUniform1i(s_u_mode, st->mode);
    }
    if (!s_cur_valid || st->blend != s_cur.blend)
        apply_blend(st->blend);
    s_cur = *st;
    s_cur_valid = 1;
}

static void emit(const GlesVert *v, int n)
{
    if (s_nverts + n > MK4_BATCH_VERTS)
        flush_batch();
    memcpy(s_batch + s_nverts, v, (size_t)n * sizeof *v);
    s_nverts += n;
}

/* --- textures ------------------------------------------------------------- */

/* 5-5-5 -> 5-6-5, duplicating the green low bit. */
static unsigned short to565(unsigned short c)
{
    unsigned r = (c >> 10) & 0x1f;
    unsigned g = (c >> 5) & 0x1f;
    unsigned b = c & 0x1f;
    unsigned g6 = (g << 1) | (g >> 4);

    return (unsigned short)((r << 11) | (g6 << 5) | b);
}

static void tex_params(GLenum wrap)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)wrap);
}

/* Upload one 256x256 texture page as RGB565 and the same page as a raw
 * 16-bit index texture (LUMINANCE_ALPHA). */
static void upload_slot(int slot)
{
    const unsigned short *src;
    unsigned base;
    unsigned i;

    if (slot < 0 || slot >= MK4_TEX_SLOTS || !s_565 || !s_la || !s_tex_base)
        return;
    base = s_tex_base + (unsigned)slot * MK4_PAGE_BYTES;
    src = (const unsigned short *)MK4_VA(unsigned short, base);
    if (!src)
        return;

    flush_batch();                  /* pending draws may sample this page */
    for (i = 0; i < MK4_PAGE_TEXELS; i++) {
        unsigned short c = src[i];
        s_565[i] = to565(c);
        s_la[i * 2 + 0] = (unsigned char)(c & 0xff);
        s_la[i * 2 + 1] = (unsigned char)(c >> 8);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_col_tex[slot]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0,
                 GL_RGB, GL_UNSIGNED_SHORT_5_6_5, s_565);
    glBindTexture(GL_TEXTURE_2D, s_idx_tex[slot]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, 256, 256, 0,
                 GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, s_la);
    s_have_tex[slot] = 1;
    s_st_uploads++;
    s_cur_valid = 0;                /* the unit-0 binding moved */
}

static void upload_palette(void)
{
    const unsigned short *src;
    unsigned page, i;

    if (!s_565 || !s_pal_base)
        return;
    flush_batch();
    glActiveTexture(GL_TEXTURE0);
    for (page = 0; page < 16; page++) {
        src = (const unsigned short *)MK4_VA(unsigned short,
                                             s_pal_base + page * MK4_PAGE_BYTES);
        if (!src)
            continue;
        for (i = 0; i < MK4_PAGE_TEXELS; i++)
            s_565[i] = to565(src[i]);
        glBindTexture(GL_TEXTURE_2D, s_pal_tex[page]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0,
                     GL_RGB, GL_UNSIGNED_SHORT_5_6_5, s_565);
    }
    s_have_pal = 1;
    s_st_uploads += 16;
    s_cur_valid = 0;
}

static void sync_textures(void)
{
    unsigned tex_base = *(unsigned int *)MK4_VA(unsigned int, MK4_TEX_BASE_VA);
    unsigned pal_base = *(unsigned int *)MK4_VA(unsigned int, MK4_PAL_BASE_VA);
    int s;

    if (tex_base != s_tex_base) {
        s_tex_base = tex_base;
        memset(s_have_tex, 0, sizeof s_have_tex);
    }
    if (pal_base != s_pal_base) {
        s_pal_base = pal_base;
        s_have_pal = 0;
    }
    if (!s_have_pal)
        upload_palette();

    for (s = 0; s < MK4_TEX_SLOTS; s++) {
        unsigned char *dirty = MK4_VA(unsigned char, MK4_SLOT_DIRTY_VA + (unsigned)s);
        if (!s_have_tex[s] || (dirty && *dirty)) {
            upload_slot(s);
            if (dirty)
                *dirty = 0;
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    s_cur_valid = 0;
}

/* --- record decode --------------------------------------------------------- */

static unsigned short color_at(const unsigned char *rec, int idx)
{
    return *(const unsigned short *)(rec + 0x14 + idx * 2);
}

/* sw look: 5-bit channels, consumed by the 16-page shade in FS_SRC */
static void flat_color(unsigned short c, GlesVert *v)
{
    v->r = (float)((c >> 10) & 0x1f);
    v->g = (float)((c >> 5) & 0x1f);
    v->b = (float)(c & 0x1f);
}

/* hw look: a per-channel modulate colour. (c + 2) / 33 keeps the software
 * shade's range - full bright at 31, about 1/16 at 0 - but per channel and
 * smooth, as the D3D diffuse colour was. */
static void hw_color(unsigned short c, GlesVert *v)
{
    v->r = (float)(((c >> 10) & 0x1f) + 2) / 33.0f;
    v->g = (float)(((c >> 5) & 0x1f) + 2) / 33.0f;
    v->b = (float)((c & 0x1f) + 2) / 33.0f;
}

static void white(GlesVert *v)
{
    v->r = 1.0f; v->g = 1.0f; v->b = 1.0f;
}

#define MK4_DRAW_QUEUE_VA 0x00f71310u
#define MK4_DRAW_ENTRY_SZ 0x1cu

static int rec_queue_index(const unsigned char *rec)
{
    const unsigned char *base = (const unsigned char *)MK4_VA(unsigned char, MK4_DRAW_QUEUE_VA);
    long diff = (long)(rec - base);

    if (diff < 0 || (diff % (long)MK4_DRAW_ENTRY_SZ) != 0)
        return -1;
    diff /= (long)MK4_DRAW_ENTRY_SZ;
    return diff < MK4_SUBPIXEL_QUEUE_MAX ? (int)diff : -1;
}

static void tri_vert(GlesVert *v, const unsigned char *rec, int i)
{
    int qidx = s_hw ? rec_queue_index(rec) : -1;
    if (qidx >= 0) {
        v->x = (float)g_mk4SubQueueXY[qidx][i * 2 + 0] * 0.0625f + (float)s_pad_x;
        v->y = (float)g_mk4SubQueueXY[qidx][i * 2 + 1] * 0.0625f;
    } else {
        const short *xy = (const short *)(rec + i * 4);
        v->x = (float)xy[0] + (float)s_pad_x;
        v->y = (float)xy[1];
    }
    if (s_pad_x > 0) {
        float rx = v->x - (float)s_pad_x;
        if (rx < -8.0f || rx > (float)s_w + 8.0f)
            s_wide_tris++;
    }
    v->u = (float)rec[0x0c + i * 2 + 0];
    v->v = (float)rec[0x0c + i * 2 + 1];
    v->cu0 = -NO_CLAMP; v->cv0 = -NO_CLAMP;
    v->cu1 = NO_CLAMP;  v->cv1 = NO_CLAMP;
    v->key = UNLIT;
}

static void draw_triangle_sw(const unsigned char *rec)
{
    unsigned short typ = *(const unsigned short *)(rec + 0x1a);
    unsigned short c0 = color_at(rec, 0);
    int slot = typ & 0xf;
    DrawState st;
    GlesVert v[3];

    memset(&st, 0, sizeof st);
    st.prog = s_prog;
    st.tex = s_col_tex[slot];
    st.pal = s_cur_valid ? s_cur.pal : 0;
    /* 0x180 (SW alpha triangle) is drawn plain for now: the SW twin for
     * TexturedTriRasterizeAlpha is asm-only. The effect checkerboards that
     * matter here are rects, handled in draw_rect. */
    if (c0 >= 0x7fff && !(typ & 0x10) && (typ & 0x180) == 0x80) {
        /* TexturedTriRasterizeAlphaPal: unshaded, texel 0 clear, saturating
         * additive blend (fire, fireballs). Drawn plain it leaves opaque
         * black fringes around the sprite. */
        st.mode = 4;
        st.blend = BL_ADD;
    } else {
        st.mode = 0;
        st.blend = BL_NONE;
    }
    set_state(&st);

    tri_vert(&v[0], rec, 0);
    tri_vert(&v[1], rec, 1);
    tri_vert(&v[2], rec, 2);
    if (typ & 0x10) {
        flat_color(color_at(rec, 0), &v[0]);
        flat_color(color_at(rec, 1), &v[1]);
        flat_color(color_at(rec, 2), &v[2]);
    } else {
        flat_color(c0, &v[0]);
        v[1].r = v[0].r; v[1].g = v[0].g; v[1].b = v[0].b;
        v[2].r = v[0].r; v[2].g = v[0].g; v[2].b = v[0].b;
    }
    emit(v, 3);
}

/* The software rasterisers' blend flags (+0x1a & 0x180, modes-3/4 table) as
 * real blending: 0x80 additive, 0x100 (checkerboard) and 0x180 (alpha) as a
 * true 50% translucency - what the checkerboard approximates, and the
 * Glide path's alpha for 0x180. */
static void hw_blend_for(unsigned int m, DrawState *st)
{
    if (m == 0x80) {
        st->blend = BL_ADD_A;
        st->alpha = 1.0f;
    } else if (m == 0x100 || m == 0x180) {
        st->blend = BL_OVER;
        st->alpha = 0.5f;
    } else {
        st->blend = BL_OVER;        /* opaque body, coverage-blended edges */
        st->alpha = 1.0f;
    }
}

/* Small float helpers, so the backend needs no libm on any target. */
static float absf(float x) { return x < 0.0f ? -x : x; }

static float sqrt_approx(float x)
{
    float r;
    int i;

    if (x <= 0.0f)
        return 0.0f;
    r = x > 1.0f ? x * 0.5f : 1.0f;
    for (i = 0; i < 20; i++)            /* Newton; converges for x < 1e6 */
        r = 0.5f * (r + x / r);
    return r;
}

/* One texel of the engine's RGB555 page, or -1 for the colour key. */
static int page_texel(int slot, unsigned u, unsigned v)
{
    const unsigned short *page;
    unsigned short c;

    if (!s_tex_base)
        return -1;
    page = (const unsigned short *)MK4_VA(unsigned short,
                                          s_tex_base + (unsigned)slot * MK4_PAGE_BYTES);
    if (!page)
        return -1;
    c = page[((v & 0xff) << 8) | (u & 0xff)];
    return c ? (int)c : -1;
}

/* Note an additive primitive as a light source for the next frame. Its
 * colour is the mean of the texels at its corners and centre, its weight
 * its screen area times that colour's brightness. */
static void note_emitter(const unsigned char *rec, int rect)
{
    unsigned short typ = *(const unsigned short *)(rec + 0x1a);
    const short *xy = (const short *)rec;
    int slot = typ & 0xf;
    float x0, y0, x1, y1, area, r = 0, g = 0, b = 0, lum;
    unsigned us[4], vs[4];
    int i, n = 0;
    Emitter *e;

    /* A full list drops the rest of the frame's emitters (painter order, so
     * possibly a near one); 512 is several times what a busy fight emits. */
    if (!s_dlight || s_nem >= MK4_EMITTERS)
        return;
    if (rect) {
        x0 = xy[0]; y0 = xy[1]; x1 = xy[4]; y1 = xy[5];
        if (x0 > x1) { float t = x0; x0 = x1; x1 = t; }
        if (y0 > y1) { float t = y0; y0 = y1; y1 = t; }
        area = (x1 - x0) * (y1 - y0);
        us[0] = rec[0x0c]; vs[0] = rec[0x0d];
        /* u1/v1 are exclusive (see rect_verts): the last texel is one in */
        us[1] = rec[0x10] > rec[0x0c] ? rec[0x10] - 1u : rec[0x10];
        vs[1] = rec[0x11] > rec[0x0d] ? rec[0x11] - 1u : rec[0x11];
        us[2] = rec[0x0c]; vs[2] = vs[1];
        us[3] = (us[0] + us[1]) / 2; vs[3] = (vs[0] + vs[1]) / 2;
    } else {
        x0 = x1 = xy[0]; y0 = y1 = xy[1];
        for (i = 1; i < 3; i++) {
            if (xy[i * 2] < x0) x0 = xy[i * 2];
            if (xy[i * 2] > x1) x1 = xy[i * 2];
            if (xy[i * 2 + 1] < y0) y0 = xy[i * 2 + 1];
            if (xy[i * 2 + 1] > y1) y1 = xy[i * 2 + 1];
        }
        area = 0.5f * (float)abs((xy[2] - xy[0]) * (xy[5] - xy[1])
                                 - (xy[4] - xy[0]) * (xy[3] - xy[1]));
        for (i = 0; i < 3; i++) { us[i] = rec[0x0c + i * 2]; vs[i] = rec[0x0d + i * 2]; }
        us[3] = (us[0] + us[1] + us[2]) / 3;
        vs[3] = (vs[0] + vs[1] + vs[2]) / 3;
    }
    if (area < 1.0f || x1 < -100 - s_pad_x || x0 > s_w + 100 + s_pad_x
        || y1 < -100 || y0 > s_h + 100)
        return;
    for (i = 0; i < 4; i++) {
        int c = page_texel(slot, us[i], vs[i]);
        if (c < 0)
            continue;
        r += (float)((c >> 10) & 0x1f);
        g += (float)((c >> 5) & 0x1f);
        b += (float)(c & 0x1f);
        n++;
    }
    if (n == 0)
        return;
    r /= 31.0f * n; g /= 31.0f * n; b /= 31.0f * n;
    lum = 0.3f * r + 0.59f * g + 0.11f * b;
    if (lum < 0.08f)
        return;                         /* dark additive: no light */
    e = &s_em[s_nem++];
    e->x = 0.5f * (x0 + x1) + (float)s_pad_x;
    e->y = 0.5f * (y0 + y1);
    e->key = (float)*(const unsigned short *)(rec + 0x12);
    e->w = area * lum;
    e->r = r; e->g = g; e->b = b;
    e->x0 = x0 + (float)s_pad_x; e->y0 = y0;
    e->x1 = x1 + (float)s_pad_x; e->y1 = y1;
}

static unsigned short s_em_order[MK4_EMITTERS];

static int emitter_cmp(const void *a, const void *b)
{
    unsigned short ia = *(const unsigned short *)a;
    unsigned short ib = *(const unsigned short *)b;
    float wa = s_em[ia].w, wb = s_em[ib].w;

    /* ties keep submission order, as the insertion sort did: the same
     * lights on every C library */
    return wa < wb ? 1 : wa > wb ? -1 : (int)ia - (int)ib;
}

/* Cluster last frame's emitters into lights (greedy, biggest first). */
static void build_lights(void)
{
    float acc[MK4_LIGHTS][6];          /* sum w*x, w*y, w*key, w*r, w*g, w*b */
    float wsum[MK4_LIGHTS], bx0[MK4_LIGHTS], by0[MK4_LIGHTS],
          bx1[MK4_LIGHTS], by1[MK4_LIGHTS];
    int i, k;

    s_nlights = 0;
    /* biggest first, so a fireball seeds its own light before its sparks.
     * Sort indices, not the 44-byte records: a busy frame has hundreds. */
    for (i = 0; i < s_nem; i++)
        s_em_order[i] = (unsigned short)i;
    qsort(s_em_order, (size_t)s_nem, sizeof s_em_order[0], emitter_cmp);
    for (i = 0; i < s_nem; i++) {
        const Emitter *e = &s_em[s_em_order[i]];
        for (k = 0; k < s_nlights; k++) {
            float cx = acc[k][0] / wsum[k], cy = acc[k][1] / wsum[k];
            float ck = acc[k][2] / wsum[k];
            float dx = e->x - cx, dy = e->y - cy;
            if (dx * dx + dy * dy < MK4_CLUSTER_PX * MK4_CLUSTER_PX
                && absf(e->key - ck) < MK4_CLUSTER_KEY)
                break;
        }
        if (k == s_nlights) {
            if (s_nlights == MK4_LIGHTS)
                continue;               /* the smallest leftovers go dark */
            s_nlights++;
            memset(acc[k], 0, sizeof acc[k]);
            wsum[k] = 0;
            bx0[k] = e->x0; by0[k] = e->y0; bx1[k] = e->x1; by1[k] = e->y1;
        }
        acc[k][0] += e->w * e->x;
        acc[k][1] += e->w * e->y;
        acc[k][2] += e->w * e->key;
        acc[k][3] += e->w * e->r;
        acc[k][4] += e->w * e->g;
        acc[k][5] += e->w * e->b;
        wsum[k] += e->w;
        if (e->x0 < bx0[k]) bx0[k] = e->x0;
        if (e->y0 < by0[k]) by0[k] = e->y0;
        if (e->x1 > bx1[k]) bx1[k] = e->x1;
        if (e->y1 > by1[k]) by1[k] = e->y1;
    }
    for (k = 0; k < s_nlights; k++) {
        Light *l = &s_lights[k];
        float ext = sqrt_approx((bx1[k] - bx0[k]) * (by1[k] - by0[k]));
        float in = sqrt_approx(wsum[k]) / 60.0f;      /* a fireball is about 0.8 */
        float m;

        if (in > 0.9f) in = 0.9f;
        l->x = acc[k][0] / wsum[k];
        l->y = acc[k][1] / wsum[k];
        l->key = acc[k][2] / wsum[k];
        l->rad = ext * 1.8f + 70.0f;
        if (l->rad > 260.0f) l->rad = 260.0f;
        l->r = acc[k][3] / wsum[k];
        l->g = acc[k][4] / wsum[k];
        l->b = acc[k][5] / wsum[k];
        /* saturate: fire texels are pale at their core */
        m = l->r > l->g ? (l->r > l->b ? l->r : l->b) : (l->g > l->b ? l->g : l->b);
        if (m > 0.0f) { l->r /= m; l->g /= m; l->b /= m; }
        l->r *= l->r; l->g *= l->g; l->b *= l->b;    /* deepen the hue */
        in *= s_dlight_gain;
        l->r *= in; l->g *= in; l->b *= in;
    }
    s_nem = 0;
}

static void upload_lights(void)
{
    GLfloat pos[MK4_LIGHTS * 4], col[MK4_LIGHTS * 3];
    int k;

    memset(pos, 0, sizeof pos);
    memset(col, 0, sizeof col);
    for (k = 0; k < s_nlights; k++) {
        pos[k * 4 + 0] = s_lights[k].x;
        pos[k * 4 + 1] = s_lights[k].y;
        pos[k * 4 + 2] = s_lights[k].key;
        pos[k * 4 + 3] = s_lights[k].rad;
        col[k * 3 + 0] = s_lights[k].r;
        col[k * 3 + 1] = s_lights[k].g;
        col[k * 3 + 2] = s_lights[k].b;
    }
    glUniform4fv(s_hu_lpos, MK4_LIGHTS, pos);
    glUniform3fv(s_hu_lcol, MK4_LIGHTS, col);
    glUniform1i(s_hu_nlight, s_dlight ? s_nlights : 0);
}

static void draw_triangle_hw(const unsigned char *rec)
{
    unsigned short typ = *(const unsigned short *)(rec + 0x1a);
    unsigned short c0 = color_at(rec, 0);
    int slot = typ & 0xf;
    int unshaded = c0 >= 0x7fff && !(typ & 0x10);
    unsigned int m = unshaded ? (typ & 0x180u) : 0u;
    float key;
    DrawState st;
    GlesVert v[3];
    int i;

    memset(&st, 0, sizeof st);
    st.prog = s_hw_prog;
    st.mode = HW_COLOR;
    st.tex = s_col_tex[slot];
    st.pal = s_cur_valid ? s_cur.pal : 0;
    /* The SW dispatch only blends unshaded triangles; shaded ones stay
     * opaque whatever their flags say. */
    hw_blend_for(m, &st);
    set_state(&st);
    if (m == 0x80)
        note_emitter(rec, 0);
    /* solid world geometry takes the dynamic light; effects do not */
    key = m == 0 ? (float)*(const unsigned short *)(rec + 0x12) : UNLIT;

    for (i = 0; i < 3; i++) {
        tri_vert(&v[i], rec, i);
        v[i].key = key;
    }
    if (unshaded) {
        for (i = 0; i < 3; i++)
            white(&v[i]);
    } else if ((typ & 0x10) && s_gouraud) {
        for (i = 0; i < 3; i++)
            hw_color(color_at(rec, i), &v[i]);
    } else {
        /* D3D flat shading takes the first vertex's colour */
        for (i = 0; i < 3; i++)
            hw_color(c0, &v[i]);
    }
    emit(v, 3);
}

/* Rect corners: FlushDrawQueue sorts the two opposite corners in its scratch
 * globals; the record is untouched, so repeat that sort here. */
static void rect_verts(const unsigned char *rec, GlesVert v[6], float reach)
{
    float x0, y0, x1, y1, u0, v0, u1, v1;
    float cu0, cv0, cu1, cv1;
    int i;

    x0 = (float)*(const short *)(rec + 0x00);
    y0 = (float)*(const short *)(rec + 0x02);
    x1 = (float)*(const short *)(rec + 0x08);
    y1 = (float)*(const short *)(rec + 0x0a);
    u0 = (float)rec[0x0c];
    v0 = (float)rec[0x0d];
    u1 = (float)rec[0x10];
    v1 = (float)rec[0x11];
    if (x0 > x1) { float t = x0; x0 = x1; x1 = t; t = u0; u0 = u1; u1 = t; }
    if (y0 > y1) { float t = y0; y0 = y1; y1 = t; t = v0; v0 = v1; v1 = t; }

    /* In widescreen, expand full-frame solid/tint overlays (screen fades,
     * flashes, fatality darkeners) to cover the side wings, while leaving
     * full-frame 4:3 textured artwork (title/VS screens) centred. */
    if (s_pad_x > 0 && x0 <= 2.0f && x1 >= (float)s_w - 2.0f
        && y0 <= 2.0f && y1 >= (float)s_h - 2.0f
        && absf(u1 - u0) <= 2.0f && absf(v1 - v0) <= 2.0f) {
        x0 = -(float)s_pad_x;
        x1 = (float)(s_w + s_pad_x);
    }
    x0 += (float)s_pad_x;
    x1 += (float)s_pad_x;

    v[0].x = x0; v[0].y = y0; v[0].u = u0; v[0].v = v0;
    v[1].x = x1; v[1].y = y0; v[1].u = u1; v[1].v = v0;
    v[2].x = x1; v[2].y = y1; v[2].u = u1; v[2].v = v1;
    v[3].x = x0; v[3].y = y0; v[3].u = u0; v[3].v = v0;
    v[4].x = x1; v[4].y = y1; v[4].u = u1; v[4].v = v1;
    v[5].x = x0; v[5].y = y1; v[5].u = u0; v[5].v = v1;

    /* The software blits step texel u0 .. u1-1 across the rect (u1 is
     * exclusive; a zero-width range is one texel). The hw filter's sample
     * points are held to those texel centres - plus `reach` texels where the
     * blit itself reads past the end (BlitBlend16bpp's 2x2 box) - so the
     * bilinear footprint never pulls in the neighbouring atlas region. */
    cu0 = (u0 < u1 ? u0 : u1) + 0.5f;
    cu1 = (u0 < u1 ? u1 : u0) - 0.5f + reach;
    cv0 = (v0 < v1 ? v0 : v1) + 0.5f;
    cv1 = (v0 < v1 ? v1 : v0) - 0.5f + reach;
    if (cu1 < cu0) cu1 = cu0;
    if (cv1 < cv0) cv1 = cv0;
    for (i = 0; i < 6; i++) {
        v[i].cu0 = cu0; v[i].cv0 = cv0;
        v[i].cu1 = cu1; v[i].cv1 = cv1;
        v[i].key = UNLIT;                   /* 2D: HUD, menus, sprites */
    }
}

/* CLUT page from the colour word, as ScanlineTexBlitPaletted picks it. */
static unsigned clut_page(unsigned short c0)
{
    unsigned r = (c0 >> 10) & 0x1f, g = (c0 >> 5) & 0x1f, b = c0 & 0x1f;
    unsigned avg = (r + g + b) / 3;
    unsigned page = ((avg << 3) & 0xff) >> 4;

    return page > 15 ? 15 : page;
}

static void draw_rect(const unsigned char *rec)
{
    unsigned short typ = *(const unsigned short *)(rec + 0x1a);
    unsigned short c0 = color_at(rec, 0);
    int slot = typ & 0xf;
    int paletted = c0 < 0x7fff;
    unsigned int m = typ & 0x180;
    DrawState st;
    GlesVert v[6];
    int i;

    if (!s_have_tex[slot]) upload_slot(slot);
    if (paletted && !s_have_pal) upload_palette();

    memset(&st, 0, sizeof st);
    st.pal = s_cur_valid ? s_cur.pal : 0;
    if (s_hw) {
        st.prog = s_hw_prog;
        if (paletted) {
            st.mode = HW_CLUT;
            st.tex = s_idx_tex[slot];
            st.pal = s_pal_tex[clut_page(c0)];
            st.blend = BL_OVER;     /* index 0 is the transparency */
            st.alpha = 1.0f;
        } else {
            st.mode = HW_COLOR;
            st.tex = s_col_tex[slot];
            if (m == 0 && (typ & 0x40)) {
                /* BlitBlend16bpp: an OPAQUE 2x2 box average (it never reads
                 * the screen), gated by the next texel */
                st.mode = HW_BOX;
                st.blend = BL_OVER;
                st.alpha = 1.0f;
            } else {
                hw_blend_for(m, &st);
                if (m == 0x80)
                    note_emitter(rec, 1);
            }
        }
    } else {
        st.prog = s_prog;
        if (paletted) {
            st.mode = 1;
            st.tex = s_idx_tex[slot];
            st.pal = s_pal_tex[clut_page(c0)];
            st.blend = BL_NONE;     /* index 0 is the transparency, no blend */
        } else {
            st.tex = s_col_tex[slot];
            /* Modes-3/4 SW table (the Windows SW look), matching the portable
             * FlushDrawQueue: 0x80 additive, 0x100 interlaced, 0x180 alpha. */
            if (m == 0x80) {
                st.mode = 4;        /* texel 0 clear, additive blend */
                st.blend = BL_ADD;
            } else if (m == 0x100) {
                st.mode = 3;        /* checkerboard, texel 0 clear */
                st.blend = BL_NONE;
            } else if (m == 0x180) {
                st.mode = 4;        /* texel 0 clear, 50/50 blend */
                st.blend = BL_HALF;
            } else if (typ & 0x40) {
                st.mode = 2;        /* BlitBlend16bpp: gate + 2x2, opaque */
                st.blend = BL_NONE;
            } else {
                st.mode = 4;        /* ScanlineTexBlit, texel 0 clear */
                st.blend = BL_NONE;
            }
        }
    }
    set_state(&st);

    rect_verts(rec, v, st.mode == HW_BOX ? 1.0f : 0.0f);
    for (i = 0; i < 6; i++) {
        if (s_hw)
            white(&v[i]);
        else if (paletted)
            { v[i].r = 31; v[i].g = 31; v[i].b = 31; }
        else
            flat_color(c0, &v[i]);
    }
    emit(v, 6);
}

/* Optional platform hook: where the 4:3 game frame sits in the drawable
 * (letterboxed when the window is fullscreen). NULL = draw straight to the
 * window with no scaling step. */
void (*mk4_gles_viewport_hook)(int *x, int *y, int *w, int *h);
/* Preferred platform hook: raw drawable size, letting the shared renderer
 * compute 4:3 letterbox or Hor+ widescreen via MK4_VideoComputeViewport. */
void (*mk4_gles_drawable_hook)(int *w, int *h);

/* --- offscreen target and resolve -----------------------------------------
 * With a viewport hook the frame is drawn into a texture and then stretched
 * to the drawable. The sw look draws it at the game's own size (s_w x s_h);
 * the hw look draws it at the window's size times s_ssaa, so edges and
 * filtered texels are resolved at display resolution, and the resolve pass
 * box-filters it back down. Without a hook s_fbo stays 0 and the frame goes
 * straight to the window at the game's size. */
static GLuint s_fbo, s_fbo_tex, s_rprog, s_rvbo;
static GLint  s_ru_step = -1, s_ru_gexp = -1, s_ru_bk = -1;
static int    s_fbo_w, s_fbo_h;
static GLint  s_max_target = MK4_TARGET_CAP;

static const char *RVS_SRC =
    "attribute vec2 a_pos; attribute vec2 a_uv; varying vec2 v_uv;\n"
    "void main(){ v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
/* Four bilinear taps a quarter of an output pixel off centre: a 2x2 box at a
 * 2:1 ratio, a plain bilinear stretch at 1:1 or when magnifying. The bloom
 * glow (u_bloom, scaled by u_bk; 0 without bloom) is added here rather than
 * drawn back into the target: on a tiling GPU (the PiStorm's V3D) going
 * back to the finished target would reload and store the whole frame once
 * more. Gamma follows the port's software blit (pal_sdl.c): exponent
 * 50/gamma, 0x32 neutral. */
static const char *RFS_SRC =
    "precision mediump float; varying vec2 v_uv; uniform sampler2D u_tex;\n"
    "uniform sampler2D u_bloom; uniform float u_bk;\n"
    "uniform vec2 u_step; uniform float u_gexp;\n"
    "void main(){\n"
    "  vec3 c = texture2D(u_tex, v_uv + vec2(-u_step.x, -u_step.y)).rgb\n"
    "         + texture2D(u_tex, v_uv + vec2( u_step.x, -u_step.y)).rgb\n"
    "         + texture2D(u_tex, v_uv + vec2(-u_step.x,  u_step.y)).rgb\n"
    "         + texture2D(u_tex, v_uv + vec2( u_step.x,  u_step.y)).rgb;\n"
    "  c = c * 0.25 + texture2D(u_bloom, v_uv).rgb * u_bk;\n"
    "  gl_FragColor = vec4(pow(c, vec3(u_gexp)), 1.0);\n"
    "}\n";

static void bloom_destroy(void);
/* MK4_DUMP_PPM(_EVERY) is on: see the dump helpers below */
static int  s_keep_on;

static void fbo_destroy(void)
{
    if (s_fbo)     { glDeleteFramebuffers(1, &s_fbo);   s_fbo = 0; }
    if (s_fbo_tex) { glDeleteTextures(1, &s_fbo_tex);   s_fbo_tex = 0; }
    if (s_rprog)   { glDeleteProgram(s_rprog);          s_rprog = 0; }
    if (s_rvbo)    { glDeleteBuffers(1, &s_rvbo);       s_rvbo = 0; }
    s_fbo_w = s_fbo_h = 0;
    bloom_destroy();
}

/* (Re)size the target texture. Returns 0 if the framebuffer is unusable. */
static int fbo_resize(int w, int h)
{
    if (w == s_fbo_w && h == s_fbo_h)
        return 1;
    glBindTexture(GL_TEXTURE_2D, s_fbo_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, s_fbo_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        /* the texture was respecified: no size is current any more, so a
         * fallback resize must not short-circuit */
        s_fbo_w = s_fbo_h = 0;
        return 0;
    }
    s_fbo_w = w;
    s_fbo_h = h;
    s_cur_valid = 0;
    return 1;
}

static void fbo_init(void)
{
    static const float quad[] = {      /* x y u v, triangle strip */
        -1.f, -1.f, 0.f, 0.f,   1.f, -1.f, 1.f, 0.f,
        -1.f,  1.f, 0.f, 1.f,   1.f,  1.f, 1.f, 1.f };
    GLint dims[2] = { 0, 0 }, maxtex = 0, maxrb = 0;

    if (!mk4_gles_viewport_hook && !mk4_gles_drawable_hook)
        return;
    s_rprog = link_program(RVS_SRC, RFS_SRC);
    if (!s_rprog)
        return;
    s_ru_step = glGetUniformLocation(s_rprog, "u_step");
    s_ru_gexp = glGetUniformLocation(s_rprog, "u_gexp");
    s_ru_bk = glGetUniformLocation(s_rprog, "u_bk");
    glUseProgram(s_rprog);
    glUniform1i(glGetUniformLocation(s_rprog, "u_tex"), 0);
    glUniform1i(glGetUniformLocation(s_rprog, "u_bloom"), 1);

    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxtex);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxrb);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
    s_max_target = MK4_TARGET_CAP;
    if (maxtex > 0 && maxtex < s_max_target) s_max_target = maxtex;
    if (maxrb > 0 && maxrb < s_max_target) s_max_target = maxrb;
    if (dims[0] > 0 && dims[0] < s_max_target) s_max_target = dims[0];
    if (dims[1] > 0 && dims[1] < s_max_target) s_max_target = dims[1];

    glGenTextures(1, &s_fbo_tex);
    glBindTexture(GL_TEXTURE_2D, s_fbo_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &s_fbo);
    if (!fbo_resize(s_w, s_h)) {
        MK4_LOG("mk4 gles: offscreen target unavailable, drawing direct");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        fbo_destroy();
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glGenBuffers(1, &s_rvbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_rvbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
}

/* --- bloom -------------------------------------------------------------------
 * The hw look's glow: the bright parts of the frame's light sources (the
 * additive effects, marked in the target's alpha by apply_blend; text and
 * white surfaces stay out) are cut into a quarter-size buffer, blurred with a
 * separable Gaussian, and added back onto the frame. It runs once at the end
 * of the frame, into the offscreen target, so screenshots include it. */
static GLuint s_bl_tex[2], s_bl_fbo[2], s_pprog;
static GLint  s_pu_mode = -1, s_pu_texel = -1, s_pu_k = -1;
static int    s_bl_w, s_bl_h;
static int    s_bloom = 1;              /* MK4_GLES_BLOOM                   */
static float  s_bloom_strength = 0.6f;
static int    s_post_done;
static int    s_bloom_ready;           /* s_bl_tex[0] holds this frame's glow */
static int    s_mask;                  /* alpha holds the glow mask       */

static const char *PFS_SRC =
    "precision mediump float; varying vec2 v_uv; uniform sampler2D u_tex;\n"
    "uniform int u_mode; uniform vec2 u_texel; uniform float u_k;\n"
    "void main(){\n"
    /* 0: 4-tap box downsample + soft threshold at u_k, only where the glow
     * mask (alpha) says a light source is visible */
    "  if (u_mode == 0) {\n"
    "    vec4 c = (texture2D(u_tex, v_uv + u_texel * vec2(-1.0, -1.0))\n"
    "            + texture2D(u_tex, v_uv + u_texel * vec2( 1.0, -1.0))\n"
    "            + texture2D(u_tex, v_uv + u_texel * vec2(-1.0,  1.0))\n"
    "            + texture2D(u_tex, v_uv + u_texel * vec2( 1.0,  1.0))) * 0.25;\n"
    "    float l = max(c.r, max(c.g, c.b));\n"
    "    float w = smoothstep(u_k, 1.0, l) * min(c.a, 1.0);\n"
    "    gl_FragColor = vec4(c.rgb * w, 1.0);\n"
    /* 1: 9-tap Gaussian along u_texel, as 5 linear taps */
    "  } else if (u_mode == 1) {\n"
    "    vec3 c = texture2D(u_tex, v_uv).rgb * 0.2270270;\n"
    "    c += texture2D(u_tex, v_uv + u_texel * 1.3846154).rgb * 0.3162162;\n"
    "    c += texture2D(u_tex, v_uv - u_texel * 1.3846154).rgb * 0.3162162;\n"
    "    c += texture2D(u_tex, v_uv + u_texel * 3.2307692).rgb * 0.0702703;\n"
    "    c += texture2D(u_tex, v_uv - u_texel * 3.2307692).rgb * 0.0702703;\n"
    "    gl_FragColor = vec4(c, 1.0);\n"
    /* 2: add back, scaled by u_k */
    "  } else {\n"
    "    gl_FragColor = vec4(texture2D(u_tex, v_uv).rgb * u_k, 1.0);\n"
    "  }\n"
    "}\n";

static void bloom_destroy(void)
{
    if (s_bl_fbo[0]) glDeleteFramebuffers(2, s_bl_fbo);
    if (s_bl_tex[0]) glDeleteTextures(2, s_bl_tex);
    if (s_pprog) glDeleteProgram(s_pprog);
    if (s_ambi_vbo) { glDeleteBuffers(1, &s_ambi_vbo); s_ambi_vbo = 0; }
    if (s_ambi_fbo) { glDeleteFramebuffers(1, &s_ambi_fbo); s_ambi_fbo = 0; }
    if (s_ambi_tex) { glDeleteTextures(1, &s_ambi_tex); s_ambi_tex = 0; }
    s_bl_fbo[0] = s_bl_fbo[1] = 0;
    s_bl_tex[0] = s_bl_tex[1] = 0;
    s_pprog = 0;
    s_bl_w = s_bl_h = 0;
    s_ambi_pad_x = -1;
    s_ambi_frames = 0;
    s_ambi_mix = 0.0f;
    s_bloom_ready = 0;
}

static int bloom_init(void)
{
    int i;

    if (s_pprog)
        return 1;
    s_pprog = link_program(RVS_SRC, PFS_SRC);
    if (!s_pprog)
        return 0;
    s_pu_mode = glGetUniformLocation(s_pprog, "u_mode");
    s_pu_texel = glGetUniformLocation(s_pprog, "u_texel");
    s_pu_k = glGetUniformLocation(s_pprog, "u_k");
    glUseProgram(s_pprog);
    glUniform1i(glGetUniformLocation(s_pprog, "u_tex"), 0);
    glGenTextures(2, s_bl_tex);
    glGenFramebuffers(2, s_bl_fbo);
    for (i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, s_bl_tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    s_cur_valid = 0;
    return 1;
}

/* Size the two blur buffers to half the game's frame (320x240), whatever
 * the target's size, so the glow keeps its width when the window or the
 * supersampling changes. */
static int bloom_resize(int w, int h)
{
    int i;

    w = w / 2 > 16 ? w / 2 : 16;
    h = h / 2 > 16 ? h / 2 : 16;
    if (w == s_bl_w && h == s_bl_h)
        return 1;
    for (i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, s_bl_tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, NULL);
        glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, s_bl_tex[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            s_bl_w = s_bl_h = 0;
            return 0;
        }
    }
    s_bl_w = w;
    s_bl_h = h;
    return 1;
}

static void post_quad(GLuint src)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, src);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* Ambient pillarbox glow for 4:3 screens (menus, VS/loading screens, ECM
 * cinematics) when running in Hor+ widescreen — YouTube Ambient style:
 * downsamples the 4:3 centre into a tiny 16x12 GL_LINEAR texture flanked by
 * pure-black border columns, so hardware bilinear interpolation produces a
 * silky, banding-free fade to pure black toward the outer screen edges.
 * Hysteresis + strict s_wide_tris == 0 prevents flickering on 3D screens
 * (like character select) that have geometry in the wings. */
static int ambilight_init_fbo(void)
{
    if (s_ambi_fbo)
        return 1;
    glGenTextures(1, &s_ambi_tex);
    glBindTexture(GL_TEXTURE_2D, s_ambi_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 12, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &s_ambi_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_ambi_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, s_ambi_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &s_ambi_fbo);
        glDeleteTextures(1, &s_ambi_tex);
        s_ambi_fbo = 0;
        s_ambi_tex = 0;
        return 0;
    }
    return 1;
}

static void ambilight_pass(void)
{
    if (!s_hw || !s_ambilight || !s_fbo || s_keep_on || s_pad_x <= 0) {
        s_ambi_frames = 0;
        s_ambi_mix = 0.0f;
        return;
    }
    if (s_wide_tris > 0) {
        /* Real 3D widescreen geometry is present: stay completely off. */
        s_ambi_frames = 0;
        s_ambi_mix = 0.0f;
        return;
    }
    if (++s_ambi_frames < 4)
        return;
    s_ambi_mix += 0.08f;
    if (s_ambi_mix > 1.0f)
        s_ambi_mix = 1.0f;

    if (!bloom_init() || !bloom_resize(s_w + 2 * s_pad_x, s_h) || !ambilight_init_fbo())
        return;

    if (!s_ambi_vbo)
        glGenBuffers(1, &s_ambi_vbo);
    if (s_ambi_pad_x != s_pad_x) {
        float ul = (float)s_pad_x / (float)(s_w + 2 * s_pad_x);
        float ur = 1.0f - ul;
        float hx = (float)s_w / (float)(s_w + 2 * s_pad_x);
        /* 16x12 ambient texture layout:
         *   cols 0..1  : pure black
         *   cols 2..13 : 4:3 centre (NDC x in [-0.75 .. +0.75])
         *   cols 14..15: pure black
         * Left wing maps u from 0.5/16 (black) -> 2.5/16 (left edge color).
         * Right wing maps u from 13.5/16 (right edge color) -> 15.5/16 (black). */
        float verts[16 * 4] = {
            /* 0..3: crop 4:3 centre of s_fbo_tex -> blur[0] */
            -1.f,  -1.f, ul,          0.f,    1.f,  -1.f, ur,          0.f,
            -1.f,   1.f, ul,          1.f,    1.f,   1.f, ur,          1.f,
            /* 4..7: downsample blur[0] into cols 2..13 of 16x12 s_ambi_fbo */
            -0.75f,-1.f, 0.0f,        0.f,    0.75f,-1.f, 1.0f,        0.f,
            -0.75f, 1.f, 0.0f,        1.f,    0.75f, 1.f, 1.0f,        1.f,
            /* 8..11: left wing [-1..-hx] -> s_fbo */
            -1.f,  -1.f, 0.5f / 16.f, 0.f,   -hx,   -1.f, 2.5f / 16.f, 0.f,
            -1.f,   1.f, 0.5f / 16.f, 1.f,   -hx,    1.f, 2.5f / 16.f, 1.f,
            /* 12..15: right wing [+hx..+1] -> s_fbo */
             hx,   -1.f, 13.5f/ 16.f, 0.f,    1.f,  -1.f, 15.5f/ 16.f, 0.f,
             hx,    1.f, 13.5f/ 16.f, 1.f,    1.f,   1.f, 15.5f/ 16.f, 1.f
        };
        glBindBuffer(GL_ARRAY_BUFFER, s_ambi_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
        s_ambi_pad_x = s_pad_x;
    }

    glUseProgram(s_pprog);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    /* Step 1: crop 4:3 centre -> blur[0] (half-res) + 1 gentle blur to avoid aliasing */
    glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[1]);
    glViewport(0, 0, s_bl_w, s_bl_h);
    glUniform1i(s_pu_mode, 1);
    glUniform2f(s_pu_texel, 0.0f, 1.5f / (float)s_bl_h);
    glBindBuffer(GL_ARRAY_BUFFER, s_ambi_vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    post_quad(s_fbo_tex);

    glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[0]);
    glUniform2f(s_pu_texel, 1.5f / (float)s_bl_w, 0.0f);
    glBindBuffer(GL_ARRAY_BUFFER, s_rvbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    post_quad(s_bl_tex[1]);

    /* Step 2: downsample into 16x12 s_ambi_fbo with black outer border columns */
    glBindFramebuffer(GL_FRAMEBUFFER, s_ambi_fbo);
    glViewport(0, 0, 16, 12);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform1i(s_pu_mode, 2);
    glUniform1f(s_pu_k, s_ambi_strength * s_ambi_mix);
    glBindBuffer(GL_ARRAY_BUFFER, s_ambi_vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_bl_tex[0]);
    glDrawArrays(GL_TRIANGLE_STRIP, 4, 4);

    /* Step 3: composite silky hardware-interpolated wings onto s_fbo */
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, s_tw, s_th);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glUniform1f(s_pu_k, 1.0f);
    glBindTexture(GL_TEXTURE_2D, s_ambi_tex);
    glDrawArrays(GL_TRIANGLE_STRIP, 8, 4);
    glDrawArrays(GL_TRIANGLE_STRIP, 12, 4);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, s_mask ? GL_TRUE : GL_FALSE);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    s_cur_valid = 0;
}

/* End-of-frame effects on the finished target. Runs once per frame. */
static void post_frame(void)
{
    if (s_post_done)
        return;
    s_post_done = 1;
    flush_batch();
    ambilight_pass();
    if (!s_hw || !s_bloom || !s_fbo || s_keep_on)
        return;
    if (!bloom_init() || !bloom_resize(s_w + 2 * s_pad_x, s_h)) {
        MK4_LOG("mk4 gles: bloom unavailable, turning it off");
        bloom_destroy();
        s_bloom = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
        glViewport(0, 0, s_tw, s_th);
        return;
    }
    glUseProgram(s_pprog);
    glBindBuffer(GL_ARRAY_BUFFER, s_rvbo);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    glDisable(GL_BLEND);

    /* bright pass: target -> blur[0], four taps over each buffer texel */
    glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[0]);
    glViewport(0, 0, s_bl_w, s_bl_h);
    glUniform1i(s_pu_mode, 0);
    glUniform1f(s_pu_k, 0.35f);
    /* taps a quarter of a buffer texel off centre, in target texels: each
     * bilinear tap then averages a 2x2 block of the target at 4:1 */
    glUniform2f(s_pu_texel, 0.25f * (float)s_tw / (float)s_bl_w / (float)s_tw,
                0.25f * (float)s_th / (float)s_bl_h / (float)s_th);
    post_quad(s_fbo_tex);
    /* one separable blur round. Its taps are spread by sqrt(2): a Gaussian
     * twice as wide in variance, the same glow two rounds gave, in half the
     * passes and framebuffer switches. An approximation: the linear-tap
     * offsets were tuned for unit spacing, and the reach is a little
     * shorter; after the 4:1 bright pass the difference does not show */
    glUniform1i(s_pu_mode, 1);
    glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[1]);
    glUniform2f(s_pu_texel, 1.4142136f / (float)s_bl_w, 0.0f);
    post_quad(s_bl_tex[0]);
    glBindFramebuffer(GL_FRAMEBUFFER, s_bl_fbo[0]);
    glUniform2f(s_pu_texel, 0.0f, 1.4142136f / (float)s_bl_h);
    post_quad(s_bl_tex[1]);
    /* MK4_GLES_Resolve adds the glow; screenshots add it to the target */
    s_bloom_ready = 1;
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, s_tw, s_th);

    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    s_cur_valid = 0;
}

/* Add the glow into the target itself, for a screenshot of the target (the
 * resolve pass adds it on the way to the window instead). */
static void bloom_into_target(void)
{
    if (!s_bloom_ready)
        return;
    glUseProgram(s_pprog);
    glBindBuffer(GL_ARRAY_BUFFER, s_rvbo);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, s_tw, s_th);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glUniform1i(s_pu_mode, 2);
    glUniform1f(s_pu_k, s_bloom_strength);
    post_quad(s_bl_tex[0]);
    glDisable(GL_BLEND);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    s_bloom_ready = 0;                  /* now part of the target */
    s_cur_valid = 0;
}

/* Diagnostic: MK4_DUMP_PPM / MK4_DUMP_PPM_EVERY need the finished frame, but
 * they run mid-frame, after begin_frame cleared the target. When either is
 * set, each completed frame is copied (RGBA, top row first) at the end of the
 * frame; MK4_GLES_ReadFrame returns that copy. These dumps are s_w x s_h, so
 * the target stays at the game's size while they are on. */
static unsigned char *s_keep;

/* Query the platform for the output viewport and active Hor+ X padding. */
static void query_viewport(int *vx, int *vy, int *vw, int *vh, int *pad_x)
{
    int dw = 0, dh = 0;

    *vx = 0;
    *vy = 0;
    *vw = s_w;
    *vh = s_h;
    *pad_x = 0;
    if (mk4_gles_drawable_hook) {
        mk4_gles_drawable_hook(&dw, &dh);
        if (dw <= 0 || dh <= 0) {
            *vw = 0;
            *vh = 0;
            return;
        }
        MK4_VideoComputeViewport(dw, dh, s_w, s_h, vx, vy, vw, vh, pad_x);
        if (s_keep_on) {
            /* MK4_DUMP_PPM reads back s_w x s_h; keep 4:3 while dumping. */
            *pad_x = 0;
        }
    } else if (mk4_gles_viewport_hook) {
        mk4_gles_viewport_hook(vx, vy, vw, vh);
    }
}

/* The size the next frame renders at. */
static void choose_target(int *tw, int *th)
{
    int vx, vy, vw, vh, pad;
    int min_w = s_w + 2 * s_pad_x;
    long w, h;

    *tw = min_w;
    *th = s_h;
    if (!s_hw || !s_fbo || s_keep_on || s_ssaa < 1)
        return;
    query_viewport(&vx, &vy, &vw, &vh, &pad);
    w = (long)vw * s_ssaa;
    h = (long)vh * s_ssaa;
    if (w < min_w || h < s_h) {             /* never below the game's size */
        w = min_w;
        h = s_h;
    }
    if (w > s_max_target) { h = h * s_max_target / w; w = s_max_target; }
    if (h > s_max_target) { w = w * s_max_target / h; h = s_max_target; }
    *tw = (int)w;
    *th = (int)h;
}

static void read_target(unsigned char *dst, int w, int h)
{
    int y, row = w * 4;

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    for (y = 0; y < h; y++)                 /* GL rows run bottom-up */
        glReadPixels(0, h - 1 - y, w, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                     dst + y * row);
}

static void keep_frame(void)
{
    if (!s_keep)
        s_keep = (unsigned char *)malloc((size_t)s_w * 4 * s_h);
    if (s_keep)
        read_target(s_keep, s_w, s_h);
}

void MK4_GLES_Flush(void)
{
    post_frame();
}

/* Screenshot: the last finished game frame at the size it was rendered, from
 * the offscreen target (before the resolve's scaling and gamma). RGBA, top
 * row first; *w / *h receive the size. Returns 0 when there is no offscreen
 * target or it does not fit cap. */
int MK4_GLES_GrabFrame(unsigned char *rgba, int cap, int *w, int *h)
{
    if (!s_fbo || !rgba || cap / 4 / s_th < s_tw)
        return 0;
    post_frame();
    bloom_into_target();
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    read_target(rgba, s_tw, s_th);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    *w = s_tw;
    *h = s_th;
    return 1;
}

int MK4_GLES_ReadFrame(unsigned char *rgba)
{
    if (!s_keep || !rgba)
        return 0;
    memcpy(rgba, s_keep, (size_t)s_w * s_h * 4);
    return 1;
}

/* Stretch the finished frame to the window (letterboxed by the platform
 * hook). Call once per frame, just before swapping buffers. */
void MK4_GLES_Resolve(void)
{
    int vx = 0, vy = 0, vw = s_w, vh = s_h, pad = 0;
    float sx, sy;

    post_frame();
    if (!s_fbo)
        return;
    if (s_keep_on) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
        keep_frame();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    query_viewport(&vx, &vy, &vw, &vh, &pad);
    if (vw <= 0 || vh <= 0)                 /* minimised: nothing to show */
        return;
    glViewport(vx, vy, vw, vh);
    glDisable(GL_BLEND);
    glUseProgram(s_rprog);
    /* a quarter output pixel in target texels when shrinking; at 1:1 or
     * when magnifying the taps collapse onto one plain bilinear sample */
    sx = s_tw > vw ? 0.25f * (float)s_tw / (float)vw : 0.0f;
    sy = s_th > vh ? 0.25f * (float)s_th / (float)vh : 0.0f;
    glUniform2f(s_ru_step, sx / (float)s_tw, sy / (float)s_th);
    glUniform1f(s_ru_gexp, 50.0f / (float)s_gamma);
    glUniform1f(s_ru_bk, s_bloom_ready ? s_bloom_strength : 0.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_bloom_ready ? s_bl_tex[0] : s_fbo_tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_fbo_tex);
    glBindBuffer(GL_ARRAY_BUFFER, s_rvbo);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    s_cur_valid = 0;
}

/* --- settings ------------------------------------------------------------- */

static int env_int(const char *name, int dflt)
{
    const char *s = getenv(name);
    return (s && *s) ? atoi(s) : dflt;
}

static void read_settings(void)
{
    const char *look = getenv("MK4_GLES_LOOK");

    s_hw = !(look && (strcmp(look, "sw") == 0 || strcmp(look, "SW") == 0));
#ifdef TARGET_AMIGA
    /* The Amiga screen is 640x480, so 2x is pure antialiasing at twice the
     * fill; on a PiStorm's V3D that halves the frame rate in a fight. */
    s_ssaa = env_int("MK4_GLES_SSAA", 1);
#else
    s_ssaa = env_int("MK4_GLES_SSAA", 2);
#endif
    if (s_ssaa < 1) s_ssaa = 1;
    if (s_ssaa > 4) s_ssaa = 4;
    s_force_filter = env_int("MK4_GLES_FILTER", -1);
    s_force_gouraud = env_int("MK4_GLES_GOURAUD", -1);
    /* hw-look effects: 0 turns one off; a value > 1 is a gain in percent */
    s_dlight = env_int("MK4_GLES_DLIGHT", 1);
    if (s_dlight < 0) s_dlight = 0;
    s_dlight_gain = s_dlight > 1 ? (float)s_dlight / 100.0f : 1.0f;
    s_bloom = env_int("MK4_GLES_BLOOM", 1);
    if (s_bloom < 0) s_bloom = 0;
    s_bloom_strength = s_bloom > 1 ? (float)s_bloom / 100.0f : 0.6f;
    s_ambilight = env_int("MK4_GLES_AMBILIGHT", 1);
    if (s_ambilight < 0) s_ambilight = 0;
    s_ambi_strength = s_ambilight > 1 ? (float)s_ambilight / 100.0f : 0.30f;
}

/* The game's own GRAPHICS options, read every frame as the D3D path read
 * them in Renderer2_BeginFrame_D3D. Env overrides are for comparisons. */
static void read_options(void)
{
    unsigned int filt = *(unsigned int *)MK4_VA(unsigned int, MK4_OPT_FILTER_VA);
    unsigned int shade = *(unsigned int *)MK4_VA(unsigned int, MK4_OPT_SHADE_VA);

    s_filter = s_force_filter >= 0 ? (s_force_filter != 0) : (filt != 0);
    s_gouraud = s_force_gouraud >= 0 ? (s_force_gouraud != 0) : (shade != 0);
}

/* --- vtable ------------------------------------------------------------- */

static int gles_init(int w, int h, int fullscreen)
{
    int i;

    (void)fullscreen;
    s_w = w > 0 ? w : 640;
    s_h = h > 0 ? h : 480;
    s_tw = s_w;
    s_th = s_h;
    read_settings();
    s_565 = (unsigned short *)malloc(MK4_PAGE_TEXELS * sizeof(unsigned short));
    s_la  = (unsigned char *)malloc(MK4_PAGE_TEXELS * 2);
    s_batch = (GlesVert *)malloc(MK4_BATCH_VERTS * sizeof(GlesVert));
    if (!s_565 || !s_la || !s_batch) {
        MK4_LOG("mk4 gles: out of memory for texture staging");
        goto fail;
    }
    s_nverts = 0;
    s_cur_valid = 0;

    s_prog = link_program(VS_SRC, FS_SRC);
    if (!s_prog)
        goto fail;
    s_hw_prog = link_program(HW_VS_SRC, HW_FS_SRC);
    if (!s_hw_prog) {
        MK4_LOG("mk4 gles: hw look unavailable, using the sw look");
        s_hw = 0;
    }
    s_a_pos = 0;
    s_a_uv = 1;
    s_a_col = 2;
    s_u_tex = glGetUniformLocation(s_prog, "u_tex");
    s_u_pal = glGetUniformLocation(s_prog, "u_pal");
    s_u_mode = glGetUniformLocation(s_prog, "u_mode");
    s_u_size = glGetUniformLocation(s_prog, "u_size");
    glUseProgram(s_prog);
    glUniform1i(s_u_tex, 0);
    glUniform1i(s_u_pal, 1);
    glUniform2f(s_u_size, (float)s_w, (float)s_h);
    if (s_hw_prog) {
        s_hu_mode = glGetUniformLocation(s_hw_prog, "u_mode");
        s_hu_size = glGetUniformLocation(s_hw_prog, "u_size");
        s_hu_filter = glGetUniformLocation(s_hw_prog, "u_filter");
        s_hu_alpha = glGetUniformLocation(s_hw_prog, "u_alpha");
        s_hu_lpos = glGetUniformLocation(s_hw_prog, "u_lpos");
        s_hu_lcol = glGetUniformLocation(s_hw_prog, "u_lcol");
        s_hu_nlight = glGetUniformLocation(s_hw_prog, "u_nlight");
        glUseProgram(s_hw_prog);
        glUniform1i(glGetUniformLocation(s_hw_prog, "u_tex"), 0);
        glUniform1i(glGetUniformLocation(s_hw_prog, "u_pal"), 1);
        glUniform2f(s_hu_size, (float)s_w, (float)s_h);
    }

    glGenTextures(MK4_TEX_SLOTS, s_col_tex);
    glGenTextures(MK4_TEX_SLOTS, s_idx_tex);
    glGenTextures(16, s_pal_tex);
    for (i = 0; i < MK4_TEX_SLOTS; i++) {
        glBindTexture(GL_TEXTURE_2D, s_col_tex[i]);
        tex_params(GL_REPEAT);
        glBindTexture(GL_TEXTURE_2D, s_idx_tex[i]);
        tex_params(GL_REPEAT);
    }
    for (i = 0; i < 16; i++) {
        glBindTexture(GL_TEXTURE_2D, s_pal_tex[i]);
        tex_params(GL_CLAMP_TO_EDGE);
    }
    glGenBuffers(1, &s_vbo);

    s_tex_base = *(unsigned int *)MK4_VA(unsigned int, MK4_TEX_BASE_VA);
    s_pal_base = *(unsigned int *)MK4_VA(unsigned int, MK4_PAL_BASE_VA);
    memset(s_have_tex, 0, sizeof s_have_tex);
    s_have_pal = 0;

    s_keep_on = getenv("MK4_DUMP_PPM") || getenv("MK4_DUMP_PPM_EVERY");
    fbo_init();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);

    /* Upload what the engine seeded before the frame starts. Flush any stale
     * driver error first so the check below is about our uploads. */
    while (glGetError() != GL_NO_ERROR) { }
    sync_textures();
    if (glGetError() != GL_NO_ERROR) {
        log_gl("initial texture upload");
        goto fail;
    }
    /* The port consumes the engine's mode-5 software queue. Keep the engine in
     * mode 5 so the game emits SW-semantics records; the GPU is selected by
     * g_mk4Raster, not by the engine mode word. (Pinning mode 2 made the game
     * emit D3D flags that the portable mode-5 decoder misread as interlacing.) */
    *(unsigned int *)MK4_VA(unsigned int, 0x004f4b3cu) = 5;
    *(unsigned int *)MK4_VA(unsigned int, 0x004f4b38u) = 5;
    MK4_LOG("mk4 gles: GLES2 backend ready (%dx%d), SW mode-5 queue, "
            "%s look, ssaa %d", s_w, s_h, s_hw ? "hw" : "sw",
            s_hw && s_fbo && !s_keep_on ? s_ssaa : 1);
    return 1;

fail:
    if (s_prog) { glDeleteProgram(s_prog); s_prog = 0; }
    if (s_hw_prog) { glDeleteProgram(s_hw_prog); s_hw_prog = 0; }
    free(s_565);
    free(s_la);
    free(s_batch);
    s_565 = NULL;
    s_la = NULL;
    s_batch = NULL;
    return 0;
}

/* --- cinematics -------------------------------------------------------------
 * One RGB-555 picture over the whole frame (the ECM player's frames). It is
 * drawn into the current target like the game's own frame, so the resolve
 * scales it and applies the gamma. The program is the resolve program, or one
 * linked from the same sources when there is no offscreen target: no new
 * shader text, so the precompiled Amiga shader binaries still apply. */
static GLuint s_mtex, s_mvbo, s_mprog;
static unsigned short *s_m565;
static int s_mw, s_mh, s_mcap, s_m_pad_x = -1;

static void movie_destroy(void)
{
    if (s_mtex)  { glDeleteTextures(1, &s_mtex);  s_mtex = 0; }
    if (s_mvbo)  { glDeleteBuffers(1, &s_mvbo);   s_mvbo = 0; }
    if (s_mprog) { glDeleteProgram(s_mprog);      s_mprog = 0; }
    free(s_m565);
    s_m565 = NULL;
    s_mw = s_mh = s_mcap = 0;
    s_m_pad_x = -1;
}

static void gles_blit555(const unsigned short *rgb555, int w, int h)
{
    /* x y u v: the picture's top row (v = 0) at the top of the target.
     * In widescreen, pillarbox 4:3 movies inside the wider target. */
    float hx = (float)s_w / (float)(s_w + 2 * s_pad_x);
    float quad[16];
    GLuint prog = s_rprog;
    int i, n = w * h;

    quad[0]  = -hx; quad[1]  = -1.f; quad[2]  = 0.f; quad[3]  = 1.f;
    quad[4]  =  hx; quad[5]  = -1.f; quad[6]  = 1.f; quad[7]  = 1.f;
    quad[8]  = -hx; quad[9]  =  1.f; quad[10] = 0.f; quad[11] = 0.f;
    quad[12] =  hx; quad[13] =  1.f; quad[14] = 1.f; quad[15] = 0.f;

    if (!rgb555 || w <= 0 || h <= 0)
        return;
    flush_batch();
    if (!prog) {
        if (!s_mprog)
            s_mprog = link_program(RVS_SRC, RFS_SRC);
        prog = s_mprog;
        if (!prog)
            return;
    }
    if (s_mcap < n) {
        free(s_m565);
        s_m565 = (unsigned short *)malloc((size_t)n * 2);
        s_mcap = s_m565 ? n : 0;
        if (!s_m565)
            return;
    }
    for (i = 0; i < n; i++)
        s_m565[i] = to565(rgb555[i]);

    if (!s_mtex) {
        glGenTextures(1, &s_mtex);
        glBindTexture(GL_TEXTURE_2D, s_mtex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_mtex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_mtex);
    if (w != s_mw || h != s_mh) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB,
                     GL_UNSIGNED_SHORT_5_6_5, s_m565);
        s_mw = w;
        s_mh = h;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGB,
                        GL_UNSIGNED_SHORT_5_6_5, s_m565);
    }
    if (!s_mvbo)
        glGenBuffers(1, &s_mvbo);
    if (s_m_pad_x != s_pad_x) {
        glBindBuffer(GL_ARRAY_BUFFER, s_mvbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
        s_m_pad_x = s_pad_x;
    }

    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "u_tex"), 0);
    glUniform1i(glGetUniformLocation(prog, "u_bloom"), 1);
    glUniform2f(glGetUniformLocation(prog, "u_step"), 0.0f, 0.0f);
    glUniform1f(glGetUniformLocation(prog, "u_gexp"), 1.0f);
    glUniform1f(glGetUniformLocation(prog, "u_bk"), 0.0f);
    glDisable(GL_BLEND);
    /* keep alpha out of it: with bloom on, alpha is the glow mask */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glBindBuffer(GL_ARRAY_BUFFER, s_mvbo);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(4);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (const void *)8);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, s_mask ? GL_TRUE : GL_FALSE);
    glUseProgram(s_prog);
    s_cur_valid = 0;
}

static void gles_shutdown(void)
{
    s_nverts = 0;
    s_cur_valid = 0;
    s_pad_x = 0;
    MK4_VideoSetClipPadX(0);
    movie_destroy();
    fbo_destroy();
    free(s_keep);
    s_keep = NULL;
    if (s_vbo) { glDeleteBuffers(1, &s_vbo); s_vbo = 0; }
    if (s_prog) { glDeleteProgram(s_prog); s_prog = 0; }
    if (s_hw_prog) { glDeleteProgram(s_hw_prog); s_hw_prog = 0; }
    glDeleteTextures(MK4_TEX_SLOTS, s_col_tex);
    glDeleteTextures(MK4_TEX_SLOTS, s_idx_tex);
    glDeleteTextures(16, s_pal_tex);
    memset(s_have_tex, 0, sizeof s_have_tex);
    s_have_pal = 0;
    free(s_565);
    free(s_la);
    free(s_batch);
    s_565 = NULL;
    s_la = NULL;
    s_batch = NULL;
}

static void gles_begin_frame(int *fb_va, int *pitch, int *unused)
{
    /* Consume the engine's mode-5 queue. Both words stay 5: the game must use
     * SW-semantics records, and g_mk4Raster is what selects the GPU. */
    *(unsigned int *)MK4_VA(unsigned int, 0x004f4b3cu) = 5;  /* current */
    *(unsigned int *)MK4_VA(unsigned int, 0x004f4b38u) = 5;  /* clamped */
    if (fb_va) *fb_va = (int)MK4_GLES_FB_VA;
    if (pitch) *pitch = s_w * 2;
    if (unused) *unused = 0;

    flush_batch();
    s_post_done = 0;
    s_bloom_ready = 0;
    s_wide_tris = 0;
    read_options();
    {
        int vx, vy, vw, vh, pad;

        query_viewport(&vx, &vy, &vw, &vh, &pad);
        if (pad != s_pad_x) {
            s_pad_x = pad;
            MK4_VideoSetClipPadX(s_pad_x);
            glUseProgram(s_prog);
            glUniform2f(s_u_size, (float)(s_w + 2 * s_pad_x), (float)s_h);
            if (s_hw_prog) {
                glUseProgram(s_hw_prog);
                glUniform2f(s_hu_size, (float)(s_w + 2 * s_pad_x), (float)s_h);
            }
        }
    }
    if (s_fbo) {
        int tw, th;

        choose_target(&tw, &th);
        if (!fbo_resize(tw, th) && !fbo_resize(s_w + 2 * s_pad_x, s_h)) {
            MK4_LOG("mk4 gles: offscreen target lost, drawing direct");
            fbo_destroy();
        }
    }
    s_tw = s_fbo ? s_fbo_w : s_w;
    s_th = s_fbo ? s_fbo_h : s_h;
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, s_tw, s_th);
    /* The glow mask lives in alpha only while bloom will read it from the
     * offscreen target. Otherwise alpha is held opaque: the target may be
     * the window itself, and a compositor would show through alpha 0. */
    s_mask = s_hw && s_fbo && s_bloom && !s_keep_on;
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, s_mask ? 0.0f : 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, s_mask ? GL_TRUE : GL_FALSE);
    sync_textures();
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glEnableVertexAttribArray(4);
    if (s_hw_prog) {
        glUseProgram(s_hw_prog);
        glUniform1f(s_hu_filter, s_filter ? 1.0f : 0.0f);
        /* last frame's effects light this frame. begin_frame can run more
         * than once per game frame (the PAL frame start and the engine's
         * BeginFrame); only a frame that drew anything rebuilds the lights */
        if (s_submits) {
            build_lights();
            s_submits = 0;
        }
        upload_lights();
    }
    glUseProgram(s_prog);
    s_cur_valid = 0;
}

static int gles_submit(const unsigned char *rec)
{
    unsigned short typ;

    if (!rec || !s_prog)
        return 0;
    typ = *(const unsigned short *)(rec + 0x1a);
    s_submits++;
    s_st_records++;
    if (typ & 0x20) {
        draw_rect(rec);
    } else {
        int slot = typ & 0xf;

        if (!s_have_tex[slot])
            upload_slot(slot);
        if (s_hw)
            draw_triangle_hw(rec);
        else
            draw_triangle_sw(rec);
    }
    return 1;
}

static void gles_end_frame(void)
{
    flush_batch();
}

static void gles_present(void)
{
    post_frame();
}

static void gles_tex_upload(int slot, const unsigned short *rgb555, int w, int h)
{
    (void)rgb555;
    if (w == 256 && h == 256)
        upload_slot(slot);
}

/* The game's GAMMA (2..0x62, 0x32 neutral), applied in the resolve pass. */
static void gles_gamma(int value)
{
    if (value < 2) value = 2;
    s_gamma = value;
}

static mk4_raster_backend s_backend = {
    "gles2",
    gles_init,
    gles_shutdown,
    gles_begin_frame,
    gles_submit,
    gles_end_frame,
    gles_present,
    gles_tex_upload,
    gles_gamma,
    gles_blit555
};

/* Diagnostic counters since the last call: sorted records drawn, draw calls
 * and 256x256 page uploads (a palette refresh counts 16). */
void MK4_GLES_TakeCounters(unsigned *records, unsigned *draws, unsigned *uploads)
{
    if (records) *records = s_st_records;
    if (draws) *draws = s_st_draws;
    if (uploads) *uploads = s_st_uploads;
    s_st_records = s_st_draws = s_st_uploads = 0;
}

mk4_raster_backend *MK4_GLES_CreateBackend(void)
{
    return &s_backend;
}

#endif /* MK4_HAVE_GLES */
