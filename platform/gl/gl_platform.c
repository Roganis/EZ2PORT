/* The platform layer on OpenGL 3.3 core.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ---------------------------------------------------------------------------
 * WHY THIS EXISTS, AND WHAT IT DOES DIFFERENTLY FROM THE SDL_Renderer BACKEND
 *
 * KGraphics is a fixed-function MULTITEXTURE Direct3D7 device
 * (../../../docs/PORTING.md section 7). Two of its behaviours are simply
 * outside SDL_Renderer's model, and both are load-bearing:
 *
 *   1. Eleven of m408130's sixteen combiner recipes program a SECOND texture
 *      stage with its own UV set and ops - MODULATE2X, ADDSIGNED,
 *      BLENDTEXTUREALPHA, D3DTA_COMPLEMENT - that a single-texture blit cannot
 *      express.
 *   2. setBlend takes an arbitrary D3DBLEND source/destination PAIR. SDL
 *      accepts a fixed set and REJECTS most composed modes, which is how the
 *      screen fade came out inverted on the software renderer.
 *
 * GL answers both directly: glBlendFuncSeparate takes any pair, and the
 * fragment shader below is a general emulator of the two-stage fixed-function
 * pipeline rather than sixteen hand-written special cases.
 *
 * THE SHADER IS PARAMETERISED, NOT SPECIALISED. combiner.h holds the sixteen
 * recipes as the ordered list of SetTextureStageState calls each one makes -
 * because D3D's stage state is persistent and the recipes rely on that. The
 * state block those writes accumulate into is handed to one shader as
 * uniforms. Sixteen shader variants would have been sixteen chances to
 * transcribe a recipe wrong; this way the data is the data. (On OpenGL 2.1,
 * gl21.c writes a program from the same state block instead.)
 * ---------------------------------------------------------------------------
 */
#include "../platform.h"
#include "../../ez2/scenetrace.h"
#include "../common/ezinspect.h"
#include "../common/ezanchor.h"
#include "../common/ezlate.h"
#include "combiner.h"
#include "glfuncs.h"
#include "gl21.h"

#include "../../ez2/abm.h"
#ifdef EZ2_HAVE_VIDEO
#include "../../media/image.h"   /* ez2_image_decode_file: PNG/JPG for DJMAX BGA */
#endif
#include "../../ez2/dds.h"
#include "../../ez2/textspec.h"
#include "../../ez2/thread.h"
#include "../../ez2/ttf.h"

#include <SDL3/SDL.h>

#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* DESIGN SPACE - the game's own coordinate system, and a constant forever.
 * The CANVAS below may be wider; see ../platform.h and ../../WIDESCREEN.md. */
#define EZ_SCREEN_W 640
#define EZ_SCREEN_H 480
#define MAX_STAGES  4

struct EzTexture {
    GLuint     id;         /* owned unless `parent` is set */
    EzTexture *parent;     /* non-null for an atlas sub-rect (loadTXG) */
    int        tex_w, tex_h;   /* the whole image */
    float      u0, v0, u1, v1; /* this sub-rect, normalised */
    int        w, h;           /* this sub-rect, in pixels */
    int        smooth;         /* linear + mipmaps: an HD pack or native-text
                                * texture, which is where WRAP can show */
    int        wrap;           /* the wrap mode currently set on `id` */
    char       name[160];      /* the game path it was loaded as, for the
                                * screen oracle's draw record (ezoracle.h) */
    float      ox, oy;         /* a theme's standing offset (ezTextureSetOffset) */
    int        anchor;         /* a theme's widescreen anchor + 1; 0 = the draw's own */
    char       file[1024];     /* the file that answered, for the hot reload */
    char       text[160];      /* a native-text plate: its manifest key
                                * (ezTextureTextPixels); empty otherwise */
};

/* One texture stage's state, exactly the fields m408130 writes. */
typedef struct {
    int color_op, color_arg1, color_arg2;
    int alpha_op, alpha_arg1, alpha_arg2;
    int texcoord_index;
} StageState;

static SDL_Window   *g_window;
static SDL_GLContext g_ctx;
static GLuint        g_prog, g_vao, g_vbo, g_white;
static StageState    g_stage_state[MAX_STAGES];
static int           g_gl21;       /* no 3.3 here: gl21.c's programs draw */
static float         g_screen_w, g_screen_h, g_ysign = 1.0f;
static EzTexture    *g_stage_tex[MAX_STAGES];
static int           g_flipY;
static int           g_src_blend = 5, g_dst_blend = 6;   /* SRCALPHA/INVSRCALPHA */
static int           g_out_x, g_out_y, g_out_w, g_out_h; /* the letterbox */

/* The canvas and the anchor transform live in ../common/ezanchor.c - one
 * copy for every backend. This file only reads them, through ez_canvas_w/h
 * and ez_xf_x/ez_xf_y, and hears about changes in ezPlatformCanvasChanged. */
static int   g_clip_on;
static int   g_clip[4];       /* x, y, w, h in canvas coordinates */

static GLint u_ysign;          /* -1 in a flipped offscreen pass (g_target_flip) */
static GLint u_screen, u_colorop, u_colorarg1, u_colorarg2;
static GLint u_alphaop, u_alphaarg1, u_alphaarg2, u_stagecount;
/* COVERAGE INTO COLOUR. A texture from the HD pack or the native text has a
 * SOFT alpha edge, where the game's own 24-bit art has a hard keyed one.
 * The cabinet's blends mostly never read the source alpha: the credit box
 * and the title logo draw ADDITIVE (2/2), a mask draws DESTCOLOR (9/6),
 * ZERO/SRCCOLOR (1/3). Sample such a texture as stored and the colour the
 * pack tool painted UNDER a half-transparent edge texel (its bleed, so the
 * filter never sees the key's black) adds at full strength: a coloured
 * line round the FREE PLAY box's rounded ends (the owner, 2026-09-05).
 * Multiplying the sampled colour by its alpha - premultiplying - makes
 * every blend see colour times coverage, which for a hard-keyed game
 * texture changes nothing (alpha is 0 or 1) and for a soft edge is the
 * only correct reading. NOT under a SRCALPHA blend, which applies the
 * coverage itself; there it would apply twice. */
static GLint u_premul;
static int   g_premul;
static GLint u_tex0, u_tex1;

/* THE DRAW'S OWN UV RECT, INSET BY HALF A TEXEL - the sub-rect a sampler may
 * not leave. See uv_clamp_for() below for why an atlas needs it. */
static GLint u_clamp;
static float g_clamp[2][4];
static int   g_clamp_dirty;

/* ---- shaders ------------------------------------------------------------ */

static const char *kVertexSrc =
"#version 330 core\n"
"layout(location = 0) in vec2 aPos;\n"
"layout(location = 1) in vec4 aColor;\n"
"layout(location = 2) in vec2 aUV0;\n"
"layout(location = 3) in vec2 aUV1;\n"
"uniform vec2 uScreen;\n"
"uniform float uYSign;\n"
"out vec4 vColor;\n"
"out vec2 vUV0;\n"
"out vec2 vUV1;\n"
"void main() {\n"
"    /* The original's 2D vertices are XYZRHW - already in screen space - so\n"
"       this is a plain orthographic map, not a camera. y is flipped because\n"
"       GL's origin is bottom-left and the game's is top-left. */\n"
"    vec2 ndc = vec2(aPos.x / uScreen.x * 2.0 - 1.0,\n"
"                    uYSign * (1.0 - aPos.y / uScreen.y * 2.0));\n"
"    gl_Position = vec4(ndc, 0.0, 1.0);\n"
"    vColor = aColor;\n"
"    vUV0 = aUV0;\n"
"    vUV1 = aUV1;\n"
"}\n";

/* The fixed-function emulator. Two stages, evaluated in order, each producing
 * `current` for the next - which is exactly what D3DTA_CURRENT means. */
static const char *kFragmentSrc =
"#version 330 core\n"
"in vec4 vColor;\n"
"in vec2 vUV0;\n"
"in vec2 vUV1;\n"
"out vec4 FragColor;\n"
"uniform sampler2D uTex0;\n"
"uniform sampler2D uTex1;\n"
"uniform int uColorOp[2];\n"
"uniform int uColorArg1[2];\n"
"uniform int uColorArg2[2];\n"
"uniform int uAlphaOp[2];\n"
"uniform int uAlphaArg1[2];\n"
"uniform int uAlphaArg2[2];\n"
"uniform int uStageCount;\n"
"uniform int uPremul;\n"
"uniform vec4 uClamp[2];\n"
"\n"
"vec4 pickArg(int arg, vec4 texc, vec4 diffuse, vec4 current) {\n"
"    int base = arg & 0x7;\n"
"    vec4 v = diffuse;\n"
"    if (base == 1) v = current;\n"
"    else if (base == 2) v = texc;\n"
"    /* ALPHAREPLICATE first, then COMPLEMENT - D3D applies them in that\n"
"       order, and mode 7 relies on it. */\n"
"    if ((arg & 0x20) != 0) v = vec4(v.a);\n"
"    if ((arg & 0x10) != 0) v = vec4(1.0) - v;\n"
"    return v;\n"
"}\n"
"\n"
"vec3 doColorOp(int op, vec3 a1, vec3 a2, float texAlpha, float difAlpha) {\n"
"    if (op == 2)  return a1;\n"                       /* SELECTARG1 */
"    if (op == 3)  return a2;\n"                       /* SELECTARG2 */
"    if (op == 4)  return a1 * a2;\n"                  /* MODULATE */
"    if (op == 5)  return clamp(a1 * a2 * 2.0, 0.0, 1.0);\n"   /* MODULATE2X */
"    if (op == 7)  return clamp(a1 + a2, 0.0, 1.0);\n"         /* ADD */
"    if (op == 8)  return clamp(a1 + a2 - 0.5, 0.0, 1.0);\n"   /* ADDSIGNED */
"    if (op == 12) return mix(a2, a1, difAlpha);\n"    /* BLENDDIFFUSEALPHA */
"    if (op == 13) return mix(a2, a1, texAlpha);\n"    /* BLENDTEXTUREALPHA */
"    return a1;\n"
"}\n"
"\n"
"float doAlphaOp(int op, float a1, float a2, float texAlpha, float difAlpha) {\n"
"    if (op == 2)  return a1;\n"
"    if (op == 3)  return a2;\n"
"    if (op == 4)  return a1 * a2;\n"
"    if (op == 5)  return clamp(a1 * a2 * 2.0, 0.0, 1.0);\n"
"    if (op == 7)  return clamp(a1 + a2, 0.0, 1.0);\n"
"    if (op == 8)  return clamp(a1 + a2 - 0.5, 0.0, 1.0);\n"
"    if (op == 12) return mix(a2, a1, difAlpha);\n"
"    if (op == 13) return mix(a2, a1, texAlpha);\n"
"    return a1;\n"
"}\n"
"\n"
"void main() {\n"
"    vec4 current = vColor;\n"
"    for (int s = 0; s < 2; s++) {\n"
"        if (s >= uStageCount) break;\n"
"        if (uColorOp[s] == 1) break;\n"                /* DISABLE ends it */
"        /* NEVER SAMPLE OUTSIDE THE DRAW'S OWN UV RECT: a .str layer names a\n"
"           CELL of a merged atlas, and half a texel past its edge is another\n"
"           sprite. uClamp is that rect inset by half a texel, or the whole\n"
"           plane when the draw repeats. */\n"
"        vec2 uv = (s == 0) ? clamp(vUV0, uClamp[0].xy, uClamp[0].zw)\n"
"                           : clamp(vUV1, uClamp[1].xy, uClamp[1].zw);\n"
"        vec4 texc = (s == 0) ? texture(uTex0, uv) : texture(uTex1, uv);\n"
"        /* THE COLOUR KEY. A keyed texel (the .abm border colour, decoded\n"
"           to alpha 0) is not drawn at all in the original - DirectDraw's\n"
"           source colour key drops it before blending, whatever the blend\n"
"           factors say - so a clip posed ONE/ZERO (fish.str in Babydance's\n"
"           scene) does not paint its black corners. Same here. */\n"
"        if (s == 0 && texc.a <= 0.0) discard;\n"
"        if (uPremul == 1) texc.rgb *= texc.a;\n"
"        vec4 a1c = pickArg(uColorArg1[s], texc, vColor, current);\n"
"        vec4 a2c = pickArg(uColorArg2[s], texc, vColor, current);\n"
"        vec4 a1a = pickArg(uAlphaArg1[s], texc, vColor, current);\n"
"        vec4 a2a = pickArg(uAlphaArg2[s], texc, vColor, current);\n"
"        vec3 rgb = doColorOp(uColorOp[s], a1c.rgb, a2c.rgb, texc.a, vColor.a);\n"
"        float a  = (uAlphaOp[s] == 1) ? current.a\n"
"                 : doAlphaOp(uAlphaOp[s], a1a.a, a2a.a, texc.a, vColor.a);\n"
"        current = vec4(rgb, a);\n"
"    }\n"
"    FragColor = current;\n"
"}\n";

/* The canvas's size and which way up it is drawn, into the program - or kept
 * for whichever program the next draw takes (gl21_draw_state). */
static void set_screen(float w, float h)
{
    g_screen_w = w;
    g_screen_h = h;
    if (!g_gl21) {
        glUseProgram(g_prog);
        glUniform2f(u_screen, w, h);
    }
}

static void set_ysign(float s)
{
    g_ysign = s;
    if (!g_gl21) {
        glUseProgram(g_prog);
        glUniform1f(u_ysign, s);
    }
}

static GLuint compile(GLenum kind, const char *src, const char *what)
{
    GLuint s = glCreateShader(kind);
    GLint ok = 0;

    glShaderSource(s, 1, &src, 0);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetShaderInfoLog(s, (GLsizei)sizeof log, &n, log);
        SDL_Log("ez2gl: %s shader failed:\n%.*s", what, (int)n, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static void clamp_none(void)            /* no clamp until a draw asks for one */
{
    int i, j;

    for (i = 0; i < 2; i++)
        for (j = 0; j < 4; j++)
            g_clamp[i][j] = (j < 2) ? -1.0e9f : 1.0e9f;
}

static int build_program(void)
{
    GLuint vs = compile(GL_VERTEX_SHADER, kVertexSrc, "vertex");
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFragmentSrc, "fragment");
    GLint ok = 0;

    if (!vs || !fs)
        return 0;
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetProgramInfoLog(g_prog, (GLsizei)sizeof log, &n, log);
        SDL_Log("ez2gl: link failed:\n%.*s", (int)n, log);
        return 0;
    }

    glUseProgram(g_prog);
    u_screen     = glGetUniformLocation(g_prog, "uScreen");
    u_ysign      = glGetUniformLocation(g_prog, "uYSign");
    u_colorop    = glGetUniformLocation(g_prog, "uColorOp");
    u_colorarg1  = glGetUniformLocation(g_prog, "uColorArg1");
    u_colorarg2  = glGetUniformLocation(g_prog, "uColorArg2");
    u_alphaop    = glGetUniformLocation(g_prog, "uAlphaOp");
    u_alphaarg1  = glGetUniformLocation(g_prog, "uAlphaArg1");
    u_alphaarg2  = glGetUniformLocation(g_prog, "uAlphaArg2");
    u_stagecount = glGetUniformLocation(g_prog, "uStageCount");
    u_premul     = glGetUniformLocation(g_prog, "uPremul");
    u_clamp      = glGetUniformLocation(g_prog, "uClamp");
    u_tex0       = glGetUniformLocation(g_prog, "uTex0");
    u_tex1       = glGetUniformLocation(g_prog, "uTex1");
    glUniform1i(u_tex0, 0);
    glUniform1i(u_tex1, 1);
    clamp_none();
    glUniform4fv(u_clamp, 2, &g_clamp[0][0]);
    set_ysign(1.0f);
    set_screen((float)ez_canvas_w(), (float)ez_canvas_h());
    return 1;
}

/* ---- state -------------------------------------------------------------- */

/* D3D's defaults at device creation. Stage 0 modulates the texture against
 * whatever came before; every later stage is off. */
static void reset_stage_state(void)
{
    int i;
    for (i = 0; i < MAX_STAGES; i++) {
        g_stage_state[i].color_op   = (i == 0) ? OP_MODULATE : OP_DISABLE;
        g_stage_state[i].color_arg1 = TA_TEXTURE;
        g_stage_state[i].color_arg2 = TA_CURRENT;
        g_stage_state[i].alpha_op   = (i == 0) ? OP_SELECTARG1 : OP_DISABLE;
        g_stage_state[i].alpha_arg1 = TA_TEXTURE;
        g_stage_state[i].alpha_arg2 = TA_CURRENT;
        g_stage_state[i].texcoord_index = i;
    }
}

static int g_stage_uploaded;       /* 0 = the next upload goes whatever */

static void upload_stage_state(void)
{
    GLint cop[2], ca1[2], ca2[2], aop[2], aa1[2], aa2[2];
    int i, count = 0;

    if (g_gl21)
        return;                 /* the draw reads the state block itself */

    for (i = 0; i < 2; i++) {
        cop[i] = g_stage_state[i].color_op;
        ca1[i] = g_stage_state[i].color_arg1;
        ca2[i] = g_stage_state[i].color_arg2;
        aop[i] = g_stage_state[i].alpha_op;
        aa1[i] = g_stage_state[i].alpha_arg1;
        aa2[i] = g_stage_state[i].alpha_arg2;
        if (g_stage_state[i].color_op != OP_DISABLE)
            count = i + 1;
    }
    {
        /* seven uniforms a call, and a call a draw: only what changed goes
         * (the values live in the one program, so they hold) */
        static GLint last[6][2], last_count = -1;
        GLint now[6][2];

        memcpy(now[0], cop, sizeof cop); memcpy(now[1], ca1, sizeof ca1);
        memcpy(now[2], ca2, sizeof ca2); memcpy(now[3], aop, sizeof aop);
        memcpy(now[4], aa1, sizeof aa1); memcpy(now[5], aa2, sizeof aa2);
        if (last_count == count && memcmp(last, now, sizeof now) == 0 && g_stage_uploaded)
            return;
        memcpy(last, now, sizeof now);
        last_count = count;
        g_stage_uploaded = 1;
    }
    glUniform1iv(u_colorop,   2, cop);
    glUniform1iv(u_colorarg1, 2, ca1);
    glUniform1iv(u_colorarg2, 2, ca2);
    glUniform1iv(u_alphaop,   2, aop);
    glUniform1iv(u_alphaarg1, 2, aa1);
    glUniform1iv(u_alphaarg2, 2, aa2);
    glUniform1i(u_stagecount, count);
}

static int g_combiner_mode = -1;   /* the last recipe, for the oracle's draw record */

void ezSetCombiner(int mode)
{
    const CombinerRecipe *r;
    int i;

    if (mode < 0 || mode >= 16)
        return;                 /* the original's switch has no default either */
    g_combiner_mode = mode;
    r = &kRecipes[mode];
    for (i = 0; i < r->count; i++) {
        const CombinerWrite *w = &r->writes[i];
        StageState *s = &g_stage_state[w->stage];
        switch (w->state) {
        case TSS_COLOROP:       s->color_op   = w->value; break;
        case TSS_COLORARG1:     s->color_arg1 = w->value; break;
        case TSS_COLORARG2:     s->color_arg2 = w->value; break;
        case TSS_ALPHAOP:       s->alpha_op   = w->value; break;
        case TSS_ALPHAARG1:     s->alpha_arg1 = w->value; break;
        case TSS_ALPHAARG2:     s->alpha_arg2 = w->value; break;
        case TSS_TEXCOORDINDEX: s->texcoord_index = w->value; break;
        default: break;
        }
    }
    upload_stage_state();
}

/* 2.1: the program for the state as it stands, bound. */
static int gl21_draw_state(void)
{
    Gl21Stages st;
    int i;

    for (i = 0; i < 2; i++) {
        st.color_op[i]   = g_stage_state[i].color_op;
        st.color_arg1[i] = g_stage_state[i].color_arg1;
        st.color_arg2[i] = g_stage_state[i].color_arg2;
        st.alpha_op[i]   = g_stage_state[i].alpha_op;
        st.alpha_arg1[i] = g_stage_state[i].alpha_arg1;
        st.alpha_arg2[i] = g_stage_state[i].alpha_arg2;
    }
    st.premul = g_premul;
    return gl21_use(&st, g_screen_w, g_screen_h, g_ysign, &g_clamp[0][0]);
}

static void draw_arrays(GLenum what, GLint first, GLsizei n)
{
    if (!g_gl21 || gl21_draw_state())
        glDrawArrays(what, first, n);
}

/* 2.1: every recipe's program built before the first frame, plain and
 * premultiplied, or an old driver stops mid-song to compile one. */
static int gl21_build_all(void)
{
    int mode, premul;

    clamp_none();
    set_ysign(1.0f);
    set_screen((float)ez_canvas_w(), (float)ez_canvas_h());
    for (mode = -1; mode < 16; mode++) {        /* -1: before any recipe */
        reset_stage_state();
        ezSetCombiner(mode);
        for (premul = 0; premul < 2; premul++) {
            g_premul = premul;
            if (!gl21_draw_state())
                return 0;
        }
    }
    g_combiner_mode = -1;
    g_premul = 0;
    SDL_Log("ez2gl: OpenGL 2.1 renderer, %d programs", gl21_count());
    return 1;
}

/* D3DBLEND -> GL. Every pair the engine can ask for is expressible, which is
 * the whole point of moving off SDL_Renderer. */
static GLenum gl_blend(int f)
{
    switch (f) {
    case 1:  return GL_ZERO;
    case 2:  return GL_ONE;
    case 3:  return GL_SRC_COLOR;
    case 4:  return GL_ONE_MINUS_SRC_COLOR;
    case 5:  return GL_SRC_ALPHA;
    case 6:  return GL_ONE_MINUS_SRC_ALPHA;
    case 7:  return GL_DST_ALPHA;
    case 8:  return GL_ONE_MINUS_DST_ALPHA;
    case 9:  return GL_DST_COLOR;
    case 10: return GL_ONE_MINUS_DST_COLOR;
    case 11: return GL_SRC_ALPHA_SATURATE;
    default: return GL_ONE;
    }
}

static int g_blend_ok;              /* the pair below is the one applied */

void ezGetBlend(int *srcFactor, int *dstFactor)
{
    if (srcFactor) *srcFactor = g_src_blend;
    if (dstFactor) *dstFactor = g_dst_blend;
}

void ezSetBlend(int srcFactor, int dstFactor)
{
    int premul;

    if (!(g_blend_ok && srcFactor == g_src_blend && dstFactor == g_dst_blend)) {
        glEnable(GL_BLEND);
        glBlendFuncSeparate(gl_blend(srcFactor), gl_blend(dstFactor),
                            gl_blend(srcFactor), gl_blend(dstFactor));
        g_blend_ok = 1;                 /* the same pair again binds nothing */
    }
    g_src_blend = srcFactor;
    g_dst_blend = dstFactor;
    /* D3DBLEND_SRCALPHA = 5, SRCALPHASAT = 11: the blend reads the coverage
     * itself. Everything else gets it folded into the colour (u_premul). */
    premul = !(srcFactor == 5 || srcFactor == 11);
    {
        /* EZ2_NO_PREMUL=1 turns it off, to compare */
        static int off = -1;
        if (off < 0) off = getenv("EZ2_NO_PREMUL") != 0;
        if (off) premul = 0;
    }
    if (premul != g_premul) {
        g_premul = premul;
        if (g_prog && !g_gl21)
            glUniform1i(u_premul, g_premul);
    }
}

void ezBindTexture(int stage, EzTexture *t)
{
    if (stage < 0 || stage >= MAX_STAGES)
        return;
    g_stage_tex[stage] = t;
}

void ezSetFlipY(int on) { g_flipY = on; }

void ezPushShiftY(float dy)
{
    ezPushPlace(ez_xf_w(1.0f), ez_xf_x(0.0f), ez_xf_y(g_flipY ? -dy : dy));
}


/* THE TEXTURES BOUND FOR DRAWING, remembered so a draw that keeps them binds
 * nothing (bind_stages). Every other bind and every delete goes through these
 * two and drops the memory: a deleted texture's binding reverts to 0, and its
 * name can come back as the next texture's. */
static GLuint g_tex_bound[2];
static int    g_tex_bound_ok;

static void bind_tex2d(GLuint id)
{
    glBindTexture(GL_TEXTURE_2D, id);
    g_tex_bound_ok = 0;
}

static void delete_tex(GLsizei n, const GLuint *ids)
{
    glDeleteTextures(n, ids);
    g_tex_bound_ok = 0;
}

/* THE VERTICES, STREAMED (PERF-REVIEW.md S1). Every quad re-bound the vertex
 * array and its buffer and re-specified the buffer for its 160 bytes - an
 * allocation in the driver per draw, which the cabinet's Windows GL is slow
 * at. Now the quads go one after another into one megabyte, orphaned only
 * when it is full (so a write never lands where a queued draw still reads),
 * and the array stays bound while nothing else has bound one. */
#define STREAM_BYTES ((GLsizeiptr)1 << 20)
#define VERTEX_BYTES ((GLsizeiptr)(10 * sizeof(GLfloat)))
static GLsizeiptr g_stream_used, g_stream_cap;
static int        g_vao_ok;

/* `bytes` of vertices into the stream; the first one's number, to draw. */
static GLint stream_put(const GLfloat *v, GLsizeiptr bytes)
{
    GLint first;

    if (!g_vao_ok) {
        if (g_vao)
            glBindVertexArray(g_vao);
        glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
        g_vao_ok = 1;
    }
    if (g_stream_cap == 0 || g_stream_used + bytes > g_stream_cap) {
        glBufferData(GL_ARRAY_BUFFER, STREAM_BYTES, 0, GL_STREAM_DRAW);
        g_stream_cap = STREAM_BYTES;
        g_stream_used = 0;
    }
    {
        void *dst = !glMapBufferRange ? 0 :
                    glMapBufferRange(GL_ARRAY_BUFFER, (GLintptr)g_stream_used, bytes,
                                     GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT |
                                     GL_MAP_INVALIDATE_RANGE_BIT);
        if (dst) {
            memcpy(dst, v, (size_t)bytes);
            glUnmapBuffer(GL_ARRAY_BUFFER);
        } else {
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)g_stream_used, bytes, v);
        }
    }
    first = (GLint)(g_stream_used / VERTEX_BYTES);
    g_stream_used += bytes;
    return first;
}

/* What the caches above remember, forgotten: a frame's start (an embedding
 * host - ez2edit's own UI - draws on this context between frames) and the
 * state reset after a foreign renderer. */
static void gl_cache_forget(void)
{
    g_tex_bound_ok = 0;
    g_vao_ok = 0;
    g_blend_ok = 0;
    gl21_forget();
}

/* ---- lifecycle ---------------------------------------------------------- */

static void make_white_texture(void)
{
    unsigned char px[4] = { 255, 255, 255, 255 };
    glGenTextures(1, &g_white);
    bind_tex2d(g_white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static int g_target_open;           /* an offscreen pass (ezCanvasTargetBegin) */
static int g_tsave_out[4];          /* the window's rect while one is open */
/* WHETHER AN OFFSCREEN PASS RENDERS UPSIDE DOWN to match the window. A
 * triangle edge exactly on a row of pixel centres (a 3-pixel bar from y
 * 231.5 to 234.5 in bg/Complex/b3.str) covers the rows GL's tie rule
 * picks, and Mesa draws a WINDOW framebuffer internally y-inverted, so the
 * window and a plain framebuffer object break that tie in opposite
 * directions and the bar lands a row apart. Whether a driver inverts is
 * not something GL can be asked, so ezPlatformInit measures it once
 * (calibrate_target_flip) and a target renders the way that matches.
 * Flipped, the target's first row is the canvas's TOP - which is also
 * the way round an ImGui image wants it. */
static int g_target_flip;

static void update_letterbox(void)
{
    int ww = ez_canvas_w(), wh = ez_canvas_h();
    double sx, sy, s;
    int ow, oh;

    SDL_GetWindowSizeInPixels(g_window, &ww, &wh);
    sx = (double)ww / ez_canvas_w();
    sy = (double)wh / ez_canvas_h();
    s  = sx < sy ? sx : sy;
    ow = (int)(ez_canvas_w() * s);
    oh = (int)(ez_canvas_h() * s);
    if (g_target_open) {
        /* the window moved under an offscreen pass: the pass keeps its rect
         * and the window's new one is what End puts back */
        g_tsave_out[0] = (ww - ow) / 2; g_tsave_out[1] = (wh - oh) / 2;
        g_tsave_out[2] = ow;            g_tsave_out[3] = oh;
        return;
    }
    g_out_w = ow;
    g_out_h = oh;
    g_out_x = (ww - g_out_w) / 2;
    g_out_y = (wh - g_out_h) / 2;
    glViewport(g_out_x, g_out_y, g_out_w, g_out_h);
}

/* ---- the canvas -----------------------------------------------------------
 * The anchor stack and the transform are ../common/ezanchor.c's; every draw
 * below runs its coordinates through ez_xf_x/ez_xf_y as the LAST step, after
 * the flip and after the original's one-pixel bias, so design space is
 * exactly what the caller passed. At canvas 640x480 both are the identity.
 * ezSetCanvas calls back here once the dimensions have moved. */

void ezPlatformCanvasChanged(void)
{
    if (g_prog || g_gl21)
        set_screen((float)ez_canvas_w(), (float)ez_canvas_h());
    if (g_window)
        update_letterbox();
}

static EzCanvasTarget *g_embed;      /* ezPlatformEmbed, below */

void ezSetWindowSize(int w, int h)
{
    int cw = 0, ch = 0;

    if (g_window == 0 || w <= 0 || h <= 0 || g_embed)
        return;                         /* embedded: the window is the host's */
    /* Already that size = nothing to ask the WM for. The settings page calls
     * this on every value step, most of which change no dimension. */
    SDL_GetWindowSize(g_window, &cw, &ch);
    if (cw == w && ch == h)
        return;
    SDL_SetWindowSize(g_window, w, h);
    update_letterbox();
}

/* EXCLUSIVE FULLSCREEN (Fullscreen = exclusive, PERF-REVIEW.md P5): a
 * display mode the window's size - on the cabinet's CRT, 640x480 at its own
 * refresh - so the swap goes to the screen. SDL3's plain fullscreen is the
 * desktop's mode, a borderless window the compositor (DWM) presents, with
 * its own frame of latency and jitter. 0 = the desktop's mode again. */
static void fullscreen_mode(int exclusive)
{
    SDL_DisplayMode m;
    int w = 0, h = 0;

    if (!exclusive) {
        SDL_SetWindowFullscreenMode(g_window, 0);
        return;
    }
    SDL_GetWindowSize(g_window, &w, &h);
    if (SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(g_window), w, h,
                                            0.0f, false, &m) &&
        SDL_SetWindowFullscreenMode(g_window, &m))
        SDL_Log("ez2gl: exclusive fullscreen %dx%d at %.2f Hz", m.w, m.h,
                (double)m.refresh_rate);
    else
        SDL_Log("ez2gl: no exclusive mode near %dx%d (%s) - the desktop's", w, h,
                SDL_GetError());
}

void ezSetFullscreen(int on)
{
    if (g_window == 0 || g_embed)
        return;
    fullscreen_mode(on >= 2);
    if (!!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) == !!on)
        return;
    SDL_SetWindowFullscreen(g_window, on ? true : false);
    /* The drawable size changes with it, and the letterbox is computed from
     * the drawable size - so it has to be recomputed here or the frame keeps
     * the old window's scale. */
    update_letterbox();
}

/* The clip, in canvas coordinates, scaled into the letterbox. GL's scissor
 * origin is bottom-left, hence the flip on y. */
static void clip_apply(void)
{
    double sx = (double)g_out_w / ez_canvas_w();
    double sy = (double)g_out_h / ez_canvas_h();

    if (!g_clip_on) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(g_out_x + (int)(g_clip[0] * sx),
              g_out_y + (g_target_open && g_target_flip
                         ? (int)(g_clip[1] * sy)
                         : (int)((ez_canvas_h() - g_clip[1] - g_clip[3]) * sy)),
              (int)(g_clip[2] * sx), (int)(g_clip[3] * sy));
}

void ezSetClipRect(int x, int y, int w, int h)
{
    g_clip[0] = x; g_clip[1] = y; g_clip[2] = w; g_clip[3] = h;
    g_clip_on = (w > 0 && h > 0);
    clip_apply();
}

void ezClearClip(void)
{
    g_clip_on = 0;
    clip_apply();
}

static void bind_stages(void);

/* One 8x8 probe for calibrate_target_flip: a white bar whose top and
 * bottom edges sit on pixel centres (y 2.5 .. 5.5), drawn with a plain
 * replace into whatever framebuffer is bound, and which of the eight rows
 * it covered, as a mask in canvas order (bit 0 = the top row). */
static unsigned probe_rows(int flip)
{
    static const float ys[4] = { 5.5f, 2.5f, 5.5f, 2.5f };
    static const float xs[4] = { 1.0f, 1.0f, 7.0f, 7.0f };
    GLfloat v[4 * 10];
    unsigned char px[8 * 8 * 4];
    unsigned mask = 0;
    int i, r;

    glViewport(0, 0, 8, 8);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    set_screen(8.0f, 8.0f);
    set_ysign(flip ? -1.0f : 1.0f);
    ezSetBlend(2, 1);                           /* ONE / ZERO */
    for (i = 0; i < 4; i++) {
        GLfloat *p = v + i * 10;
        p[0] = xs[i]; p[1] = ys[i];
        p[2] = p[3] = p[4] = p[5] = 1.0f;
        p[6] = p[7] = p[8] = p[9] = 0.5f;
    }
    bind_stages();
    draw_arrays(GL_TRIANGLE_STRIP, stream_put(v, (GLsizeiptr)sizeof v), 4);
    glReadPixels(0, 0, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (r = 0; r < 8; r++) {
        int gl_row = flip ? r : 7 - r;          /* canvas row r, in GL's rows */
        if (px[(gl_row * 8 + 4) * 4] > 127)
            mask |= 1u << r;
    }
    set_ysign(1.0f);
    set_screen((float)ez_canvas_w(), (float)ez_canvas_h());
    return mask;
}

/* g_target_flip, measured: the probe in the window against the probe in a
 * framebuffer object drawn both ways round (see g_target_flip). Runs once,
 * at init, before anything is drawn, so the window's pixels it touches
 * are undefined anyway and ezBeginFrame clears them. */
static void calibrate_target_flip(void)
{
    GLuint fbo = 0, tex = 0;
    unsigned win, up, down;

    win = probe_rows(0);
    glGenTextures(1, &tex);
    bind_tex2d(tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        up = probe_rows(0);
        down = probe_rows(1);
        g_target_flip = (up != win && down == win);
        if (up != win && down != win)
            SDL_Log("ez2gl: offscreen canvas matches the window neither way round "
                    "(rows %02x, %02x against %02x)", up, down, win);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    delete_tex(1, &tex);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* ---- embedded (platform.h ezPlatformEmbed, EZ2EDIT-ROADMAP.md 7b) ------- */
static EzEmbedYield    g_embed_yield;
static void           *g_embed_ctx;
static int             g_embed_quit;

void ezPlatformEmbed(EzCanvasTarget *target, EzEmbedYield yield, void *ctx)
{
    g_embed = target;
    g_embed_yield = yield;
    g_embed_ctx = ctx;
    g_embed_quit = 0;
}

int  ezPlatformEmbedded(void) { return g_embed != 0; }
void ezPlatformEmbedQuit(int on) { g_embed_quit = on; }

int ezFullscreenAuto(void)
{
    const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    double aspect = m && m->h > 0 ? (double)m->w / m->h : 0.0;

    return aspect > 1.2 && aspect < 1.4 ? 2 : 1;
}

/* IN FRONT, WHEN IT STARTS FULLSCREEN. Windows gives the front only to a
 * program the one in front has started, and after an update the game that
 * starts this one has closed its window already: whatever stood behind it - a
 * message box, the taskbar - is in front by then, and the new game came up
 * under it without the keyboard. So it is asked for the firm way
 * (SDL_HINT_FORCE_RAISEWINDOW), again every half second until the window has
 * had it once or ten seconds are over; after that whoever leaves the game is
 * let go. A window on a desktop, and other systems, are left alone. */
#ifdef _WIN32
static Uint64 g_front_until, g_front_next;

/* Windows' own word for it: SDL's comes with a message, which can be late. */
__declspec(dllimport) void *__stdcall GetForegroundWindow(void);

static int in_front(void)
{
    void *own = SDL_GetPointerProperty(SDL_GetWindowProperties(g_window),
                                       SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0);

    return (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS) || (own && GetForegroundWindow() == own);
}

static void front_watch(void)
{
    const Uint64 now = SDL_GetTicks();

    if (!g_front_until)
        return;
    if (in_front()) {
        g_front_until = 0;
        return;
    }
    if (now >= g_front_until) {
        SDL_Log("ez2gl: another program keeps the front");
        g_front_until = 0;
        return;
    }
    if (now < g_front_next)
        return;
    g_front_next = now + 500;
    SDL_Log("ez2gl: started behind another program - coming to the front");
    SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
    SDL_RaiseWindow(g_window);
    SDL_ResetHint(SDL_HINT_FORCE_RAISEWINDOW);
}

static void front_start(void)
{
    SDL_PumpEvents();
    g_front_until = SDL_GetTicks() + 10000;
    front_watch();
}
#else
static void front_watch(void) {}
static void front_start(void) {}
#endif

int ezPlatformInit(int width, int height, int fullscreen)
{
    if (g_embed)
        return 1;                       /* the host's window and context */
    if (width <= 0)  width  = ez_canvas_w();
    if (height <= 0) height = ez_canvas_h();

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("ezPlatformInit: SDL_Init: %s", SDL_GetError());
        return 0;
    }
    if (fullscreen == EZ_FULLSCREEN_AUTO)
        fullscreen = ezFullscreenAuto();
    /* Controllers, opened here rather than left to whoever binds them: without
     * the joystick subsystem up, SDL sends no ADDED events either, so a pad
     * plugged in later would never be noticed. A machine with none is the
     * normal case and this quietly finds nothing. */
    ezPadRescan();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    /* EZ2_HIDDEN=1: never shown - an offline render (ez2play --bga-out
     * --fast) draws into its own target and needs no window on screen. */
    g_window = SDL_CreateWindow("EZ2PORT", width, height,
                                SDL_WINDOW_OPENGL |
                                (fullscreen ? SDL_WINDOW_FULLSCREEN : 0) |
                                (getenv("EZ2_HIDDEN") && atoi(getenv("EZ2_HIDDEN"))
                                     ? SDL_WINDOW_HIDDEN : 0));
    if (!g_window) {
        SDL_Log("ezPlatformInit: CreateWindow: %s", SDL_GetError());
        SDL_Quit();
        return 0;
    }
    if (fullscreen >= 2)
        fullscreen_mode(1);
    /* OpenGL 3.3, or 2.1 where the card stops there. EZ2_GL=2.1 asks for the
     * second on any card, to compare the two. */
    g_gl21 = getenv("EZ2_GL") && strcmp(getenv("EZ2_GL"), "2.1") == 0;
    g_ctx = g_gl21 ? 0 : SDL_GL_CreateContext(g_window);
    if (!g_ctx) {
        if (!g_gl21)
            SDL_Log("ez2gl: no OpenGL 3.3 (%s) - trying 2.1", SDL_GetError());
        g_gl21 = 1;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, 0);
        g_ctx = SDL_GL_CreateContext(g_window);
    }
    if (!g_ctx) {
        SDL_Log("ezPlatformInit: GL 2.1 context: %s", SDL_GetError());
        SDL_DestroyWindow(g_window);
        SDL_Quit();
        return 0;
    }
    if (!ez2_gl_load(g_gl21)) {
        SDL_Log("ezPlatformInit: could not load the GL entry points (%s)",
                glGetString ? (const char *)glGetString(GL_RENDERER) : "?");
        return 0;
    }
    SDL_Log("ez2gl: %s / %s", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    /* Vsync ON until told otherwise: the cabinet's trace showed 230
     * unsynchronised frames a second on a 60 Hz CRT, torn and uneven,
     * which is what "feels like 30" was. ezSetVsync applies the settings
     * file after this; EZ2_VSYNC=0|1 overrides both. */
    ezSetVsync(1);

    if (!(g_gl21 ? gl21_build_all() : build_program()))
        return 0;

    if (!g_gl21) {                      /* 2.1 has the one array, always bound */
        glGenVertexArrays(1, &g_vao);
        glBindVertexArray(g_vao);
    }
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    /* pos(2) colour(4) uv0(2) uv1(2) = 10 floats */
    {
        const GLsizei stride = 10 * (GLsizei)sizeof(GLfloat);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, (void *)0);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride,
                              (void *)(2 * sizeof(GLfloat)));
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                              (void *)(6 * sizeof(GLfloat)));
        glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride,
                              (void *)(8 * sizeof(GLfloat)));
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glEnableVertexAttribArray(3);
    }

    if (fullscreen && !(SDL_GetWindowFlags(g_window) & SDL_WINDOW_HIDDEN))
        front_start();
    make_white_texture();
    reset_stage_state();
    upload_stage_state();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    calibrate_target_flip();
    ezSetBlend(5, 6);
    update_letterbox();
    return 1;
}

void ezPlatformShutdown(void)
{
    if (g_embed)
        return;                         /* they are the host's */
    ezTexturePrefetchOn(0);
    if (g_gl21 && g_ctx)                /* more than at the start = built mid-game */
        SDL_Log("ez2gl: %d programs at the end", gl21_count());
    if (g_ctx)    { SDL_GL_DestroyContext(g_ctx); g_ctx = 0; }
    if (g_window) { SDL_DestroyWindow(g_window);  g_window = 0; }
    SDL_Quit();
}

#include "../common/ezinput.h"
#include "../common/ezoracle.h"

static int g_quit_requested;
static int g_closed;        /* the window or the system said close: for good */
static EzEventHook g_event_hook;
static void       *g_event_ctx;
static int         g_esc_quits = 1, g_f12_inspects = 1;

void ezPlatformSetEventHook(EzEventHook fn, void *ctx)
{
    g_event_hook = fn;
    g_event_ctx = ctx;
}

void ezPlatformSetQuitKeys(int escape_quits, int f12_inspects)
{
    g_esc_quits = escape_quits;
    g_f12_inspects = f12_inspects;
}

void *ezPlatformWindow(void)    { return g_window; }
void *ezPlatformGLContext(void) { return g_ctx; }

/* The quick restart and the way to the test menu (platform.h). `since` is when
 * the four buttons came together, 0 while any is up; `spent` holds it off until
 * they have been let go. */
static struct {
    int    is, fx_a, fx_b;
    Uint64 since;
    int    spent;
} g_combo[] = {
    { EZ_RESTART_TITLE,    EZ_IN_EFFECT1, EZ_IN_EFFECT4, 0, 0 },
    { EZ_RESTART_TESTMENU, EZ_IN_EFFECT2, EZ_IN_EFFECT3, 0, 0 }
};
static int g_restart_on, g_restart, g_in_test_menu;

void ezPlatformRestartEnable(int on)
{
    g_restart_on = on;
    g_restart = 0;
    g_combo[0].since = g_combo[1].since = 0;
}

void ezPlatformInTestMenu(int on) { g_in_test_menu = on; }

int ezPlatformRestarting(void) { return g_restart && !g_closed; }

int ezPlatformRestartTake(void)
{
    int was = ezPlatformRestarting() ? g_restart : EZ_RESTART_NONE;

    g_restart = 0;
    return was;
}

static void restart_watch(void)
{
    const Uint64 now = SDL_GetTicks();
    const int starts = ez2_input_down_raw(EZ_IN_START) && ez2_input_down_raw(EZ_IN_P2_START);
    int i;

    if (!g_restart_on)
        return;
    for (i = 0; i < 2; i++) {
        if (!starts || !ez2_input_down_raw(g_combo[i].fx_a) ||
            !ez2_input_down_raw(g_combo[i].fx_b)) {
            g_combo[i].since = 0;
            g_combo[i].spent = 0;
        } else if (!g_combo[i].since) {
            g_combo[i].since = now ? now : 1;
        } else if (!g_combo[i].spent && now - g_combo[i].since >= EZ_RESTART_HOLD_MS) {
            g_combo[i].spent = 1;
            if (!g_restart && !(g_in_test_menu && g_combo[i].is == EZ_RESTART_TESTMENU))
                g_restart = g_combo[i].is;
        }
    }
}

int ezPlatformQuitRequested(void)
{
    if (g_embed)
        return g_embed_quit;
    return g_quit_requested;
}

static int g_card_armed, g_card_taps;

void ezCardKeyArm(int on) { g_card_armed = on; }
int  ezCardKeyTake(void) { return g_card_taps > 0 ? g_card_taps-- : 0; }

int ezPlatformPump(void)
{
    SDL_Event e;
    int running = 1;

    if (g_embed)
        return !g_embed_quit;           /* the host pumps; the session hears only its stop */

    front_watch();
    while (SDL_PollEvent(&e)) {
        /* The editor's hook sees it first; the quit and the window's own
         * events are acted on here whatever it answers. */
        if (g_event_hook && g_event_hook(&e, g_event_ctx) &&
            e.type != SDL_EVENT_QUIT &&
            !(e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST))
            continue;
        if (e.type == SDL_EVENT_QUIT) {
            g_closed = 1;
        } else if (e.type == SDL_EVENT_KEY_DOWN ||
                   e.type == SDL_EVENT_KEY_UP) {
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE && g_esc_quits)
                running = 0;
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F12 &&
                g_f12_inspects)
                ezInspectToggle();      /* the inspector (ezinspect.h) */
            if (g_card_armed && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
                e.key.scancode == SDL_SCANCODE_F9)
                g_card_taps++;
            /* The event carries the time it ARRIVED, which is what judgement
             * needs - see platform.h. SDL timestamps in nanoseconds. */
            ez2_input_stamp_ns(e.key.timestamp);
            ez2_input_key(e.key.scancode, e.type == SDL_EVENT_KEY_DOWN,
                          (unsigned int)(e.key.timestamp / 1000000u));
        } else if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ||
                   e.type == SDL_EVENT_JOYSTICK_BUTTON_UP ||
                   e.type == SDL_EVENT_JOYSTICK_HAT_MOTION ||
                   e.type == SDL_EVENT_JOYSTICK_AXIS_MOTION ||
                   e.type == SDL_EVENT_JOYSTICK_ADDED ||
                   e.type == SDL_EVENT_JOYSTICK_REMOVED ||
                   e.type == SDL_EVENT_MOUSE_MOTION) {
            /* The device half, on the SAME timestamped path the keyboard
             * takes - a pad button must not be judged worse than a key just
             * because it arrived through a different queue. */
            ez2_pad_event(&e);
        } else if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            update_letterbox();
        }
    }
    /* After the queue is drained: the virtual turntable steps, and a
     * synthesised scratch hold that has run out is released. */
    ez2_pad_frame((unsigned int)SDL_GetTicks());
    {
        Uint64 ns = SDL_GetTicksNS();

        ez2_input_stamp_ns(ns);
        ez2_input_settle((unsigned int)(ns / 1000000u));
    }
    restart_watch();
    /* A CLOSE ENDS EVERY SCREEN, not the one that heard it: most screens pump
     * once more to say how they ended, and a close forgotten by then only
     * skipped to the next. Escape is one screen's - it is the way back out of
     * the test menu's pages and of a credit. */
    if (g_closed || ez2_oracle_quit_requested())
        running = 0;
    if (!running)
        g_quit_requested = 1;
    return running && !g_restart;
}

unsigned int ezTimeMs(void)     { return (unsigned int)SDL_GetTicks(); }
double       ezTimeMsF(void)    { return (double)SDL_GetTicksNS() / 1e6; }
void ezSleepMs(unsigned int ms) { SDL_Delay(ms); }
void ezSleepPreciseMs(double ms)
{
    if (ms > 0.0)
        SDL_DelayPrecise((Uint64)(ms * 1e6));
}


/* ---- frame -------------------------------------------------------------- */

/* EZ2_TRACE_FRAMES=1: every two seconds, the frames since, the mean and
 * worst wall time per frame, and how much of the mean was the SWAP (the
 * vsync wait and the GPU) against the rest (the game's own work and the
 * event pump). A cabinet at 30 fps says with these two numbers whether
 * the machine is out of CPU or out of GPU, from its log. */
static int    g_trace_frames = -1;
static Uint64 g_tf_last_begin, g_tf_window_start, g_tf_sum, g_tf_max, g_tf_swap;
static unsigned g_tf_count;
/* ezTraceClock: the steps of the time a shown frame was drawn for */
static double   g_tc_last = -1.0, g_tc_min, g_tc_max, g_tc_sum, g_tc_sq;
static unsigned g_tc_count;

/* THE HISTORIES (BENCHMARK-ROADMAP.md P1, P2): the last presents and the
 * last clock steps, kept ALWAYS - a few stores a frame - so the test menu's
 * tools and the performance overlay read what has been happening, not only
 * what happened since they opened. Written and read on the game thread
 * only. ez2/framestats.h works the figures out. */
static double   g_fh_int[EZ_FRAME_HISTORY], g_fh_swap[EZ_FRAME_HISTORY],
                g_fh_work[EZ_FRAME_HISTORY];
static unsigned g_fh_head, g_fh_count;
static Uint64   g_fh_last_ret;
static unsigned long long g_fh_seq;
static double   g_ch_step[EZ_FRAME_HISTORY];
static unsigned g_ch_head, g_ch_count;
static unsigned long long g_ch_seq;

static void frame_history_push(Uint64 call_ns, Uint64 ret_ns)
{
    if (g_fh_last_ret && ret_ns > g_fh_last_ret) {
        unsigned i = g_fh_head;

        g_fh_int[i]  = (double)(ret_ns - g_fh_last_ret) / 1e6;
        g_fh_swap[i] = (double)(ret_ns - call_ns) / 1e6;
        g_fh_work[i] = call_ns > g_fh_last_ret
                     ? (double)(call_ns - g_fh_last_ret) / 1e6 : 0.0;
        g_fh_head = (i + 1) % EZ_FRAME_HISTORY;
        if (g_fh_count < EZ_FRAME_HISTORY)
            g_fh_count++;
        g_fh_seq++;
    }
    g_fh_last_ret = ret_ns;
}

static int history_copy(const double *ring, unsigned head, unsigned count,
                        double *out, int max)
{
    int n = (int)count < max ? (int)count : max, k;

    if (!out)
        return n;
    for (k = 0; k < n; k++)
        out[k] = ring[(head + EZ_FRAME_HISTORY - (unsigned)n + (unsigned)k) %
                      EZ_FRAME_HISTORY];
    return n;
}

int ezFrameHistory(double *interval_ms, double *swap_ms, double *work_ms, int max)
{
    history_copy(g_fh_swap, g_fh_head, g_fh_count, swap_ms, max);
    history_copy(g_fh_work, g_fh_head, g_fh_count, work_ms, max);
    return history_copy(g_fh_int, g_fh_head, g_fh_count, interval_ms, max);
}

int ezClockHistory(double *step_ms, int max)
{
    return history_copy(g_ch_step, g_ch_head, g_ch_count, step_ms, max);
}

void ezSystemInfo(EzSystemInfo *out)
{
    const char *s;

    if (!out)
        return;
    memset(out, 0, sizeof *out);
    SDL_strlcpy(out->os, SDL_GetPlatform(), sizeof out->os);
    out->cpu_cores = SDL_GetNumLogicalCPUCores();
    out->ram_mb = SDL_GetSystemRAM();
    if (!g_window)
        return;
    if ((s = (const char *)glGetString(GL_VENDOR)) != 0)
        SDL_strlcpy(out->gpu_vendor, s, sizeof out->gpu_vendor);
    if ((s = (const char *)glGetString(GL_RENDERER)) != 0)
        SDL_strlcpy(out->gpu_renderer, s, sizeof out->gpu_renderer);
    if ((s = (const char *)glGetString(GL_VERSION)) != 0)
        SDL_strlcpy(out->gl_version, s, sizeof out->gl_version);
    {
        SDL_DisplayID d = SDL_GetDisplayForWindow(g_window);
        const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(d);

        if ((s = SDL_GetDisplayName(d)) != 0)
            SDL_strlcpy(out->display, s, sizeof out->display);
        if (m) {
            out->mode_w = m->w;
            out->mode_h = m->h;
            out->mode_hz = (m->refresh_rate_numerator > 0 && m->refresh_rate_denominator > 0)
                         ? (double)m->refresh_rate_numerator / m->refresh_rate_denominator
                         : (double)m->refresh_rate;
        }
    }
    SDL_GetWindowSizeInPixels(g_window, &out->window_w, &out->window_h);
    if (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN)
        out->fullscreen = SDL_GetWindowFullscreenMode(g_window) ? 2 : 1;
}

unsigned long long ezFrameHistorySeq(void)
{
    return g_fh_seq;
}

unsigned long long ezClockHistorySeq(void)
{
    return g_ch_seq;
}

void ezFrameHistoryReset(void)
{
    g_fh_seq = 0;
    g_fh_head = g_fh_count = 0;
    g_fh_last_ret = 0;
    g_ch_head = g_ch_count = 0;
}

void ezTraceClock(double ms)
{
    double d;

    if (ms < 0.0 || g_tc_last < 0.0) {
        g_tc_last = ms;
        return;
    }
    d = ms - g_tc_last;
    g_tc_last = ms;
    g_ch_step[g_ch_head] = d;
    g_ch_seq++;
    g_ch_head = (g_ch_head + 1) % EZ_FRAME_HISTORY;
    if (g_ch_count < EZ_FRAME_HISTORY)
        g_ch_count++;
    if (g_trace_frames <= 0)
        return;
    if (g_tc_count == 0 || d < g_tc_min) g_tc_min = d;
    if (g_tc_count == 0 || d > g_tc_max) g_tc_max = d;
    g_tc_sum += d;
    g_tc_sq += d * d;
    g_tc_count++;
}

static int g_vsync = -1;
static int g_hard_sync = 1;        /* ezSetHardSync; EZ2_GL_HARD_SYNC wins */

void ezSetHardSync(int on)
{
    g_hard_sync = on != 0;
}

void ezSetVsync(int on)
{
    const char *vs = getenv("EZ2_VSYNC");

    if (vs && vs[0])
        on = atoi(vs) != 0;
    if (!g_window || g_embed)
        return;
    if (!SDL_GL_SetSwapInterval(on ? 1 : 0)) {
        SDL_Log("ez2gl: swap interval %d refused: %s", on, SDL_GetError());
        g_vsync = 0;
        return;
    }
    if (g_vsync != on)
        SDL_Log("ez2gl: vsync %s", on ? "on" : "off");
    g_vsync = on ? 1 : 0;
}

int ezVsyncActive(void)
{
    return g_vsync > 0;
}

double ezDisplayRefreshHz(void)
{
    const SDL_DisplayMode *m;
    const char *force = getenv("EZ2_REFRESH_HZ");

    /* EZ2_REFRESH_HZ: the pacer's refresh as given - a display that reports
     * the wrong rate, or a 60 Hz cabinet's pacing tried on a faster screen */
    if (force && atof(force) > 1.0)
        return atof(force);
    if (!g_window)
        return 0.0;
    m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_window));
    if (!m || m->refresh_rate <= 0.0f)
        return 0.0;
    /* the exact rate where the mode gives it: a 59.94 Hz CRT mode rounds to
     * 59.94 in `refresh_rate`, and the pacer's timeline free-runs on this
     * (PERF-REVIEW.md P5) - the rational is what the scan really is */
    if (m->refresh_rate_numerator > 0 && m->refresh_rate_denominator > 0)
        return (double)m->refresh_rate_numerator / (double)m->refresh_rate_denominator;
    return (double)m->refresh_rate;
}

void ezPresentNote(char *buf, int cap)
{
    double hz = 0.0;
    int pct = 0;
    int full = g_window && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN);

    ez2_late_screen(&hz, &pct);
    SDL_snprintf(buf, (size_t)cap, "%s, %.2f Hz reported, %.2f measured, %d%% of swaps waited",
                 !full ? "window" : SDL_GetWindowFullscreenMode(g_window) ? "exclusive" : "borderless",
                 ezDisplayRefreshHz(), hz, pct);
}

static void ez_drawlist_begin(void);

void ezBeginFrame(void)
{
    gl_cache_forget();
    if (g_embed) {
        /* EMBEDDED: into the host's target, no pump and no window clear;
         * the watcher still runs, so a manifest edit re-lays the screen */
        int cw = 640, ch = 480;
        ez2_scenetrace_frame();
        ezInspectFrame();
        ez_drawlist_begin();
        ezGetCanvas(&cw, &ch);
        ezCanvasTargetBegin(g_embed, cw, ch);
        return;
    }
    ez2_scenetrace_frame();
    ezInspectFrame();
    if (ez2_oracle_on())
        ez2_oracle_begin();
    ez_drawlist_begin();                /* the draw list is one pass */
    if (g_trace_frames < 0)
        g_trace_frames = getenv("EZ2_TRACE_FRAMES") != 0;
    if (g_trace_frames) {
        Uint64 now = SDL_GetTicksNS();
        if (g_tf_last_begin) {
            Uint64 dt = now - g_tf_last_begin;
            g_tf_sum += dt;
            if (dt > g_tf_max) g_tf_max = dt;
            g_tf_count++;
        } else {
            g_tf_window_start = now;
        }
        g_tf_last_begin = now;
        if (now - g_tf_window_start >= 2000000000ull && g_tf_count) {
            unsigned shown = 0, skipped = 0, missed = 0;

            ez2_late_stats(&shown, &skipped, &missed);
            ezLogf("frames: %u in %.1f s - %.1f fps, mean %.1f ms (swap %.1f, rest %.1f), worst %.1f ms, presented %u, skipped %u, missed %u\n",
                   g_tf_count, (now - g_tf_window_start) / 1e9,
                   g_tf_count * 1e9 / (double)(now - g_tf_window_start),
                   g_tf_sum / 1e6 / g_tf_count, g_tf_swap / 1e6 / g_tf_count,
                   (g_tf_sum - g_tf_swap) / 1e6 / g_tf_count, g_tf_max / 1e6,
                   shown, skipped, missed);
            if (g_tc_count) {
                /* how evenly the picture moved: every step one refresh is
                 * a smooth scroll, a spread is judder at any frame rate */
                double m = g_tc_sum / g_tc_count, v = g_tc_sq / g_tc_count - m * m;

                ezLogf("clock: %u steps, mean %.2f ms, spread %.2f ms, min %.2f, max %.2f\n",
                       g_tc_count, m, v > 0.0 ? SDL_sqrt(v) : 0.0, g_tc_min, g_tc_max);
                g_tc_count = 0;
                g_tc_sum = g_tc_sq = 0.0;
            }
            g_tf_window_start = now; g_tf_sum = g_tf_max = g_tf_swap = 0; g_tf_count = 0;
        }
    }
    ezPlatformPump();
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* The inspector draws here, over everything the screen drew and BEFORE the
 * screen's own screenshot (every screen shoots between ezEndFrame and
 * ezPresent), so a --shot carries the overlay too. */
static void (*g_overlay)(void);

void ezOverlayHook(void (*draw)(void)) { g_overlay = draw; }

void ezEndFrame(void)
{
    if (!g_embed && g_overlay)
        g_overlay();
    if (!g_embed)
        ezPerfDraw();       /* the performance overlay (ezperf.c), if set */
    ezInspectDraw();
    if (g_embed)
        ezCanvasTargetEnd();
}

int ezPresentDue(void)
{
    return g_embed ? 1 : ez2_late_due(SDL_GetTicksNS());
}

/* The scene tracer's `slow`: a frame that came more than 22 ms after the last. */
static void trace_slow(Uint64 t1)
{
    static Uint64 last;

    if (!ez2_scenetrace_on())
        return;
    if (last && t1 - last > 22000000u) {
        char f[48];

        snprintf(f, sizeof f, "\"ms\":%.1f", (double)(t1 - last) / 1e6);
        ez2_scenetrace_event("slow", f);
    }
    last = t1;
}

void ezPresent(void)
{
    Uint64 t0 = SDL_GetTicksNS(), t1;

    if (g_embed) {
        /* the frame is done: back to the host until it wants the next */
        ezSoundHold(0);
        if (g_embed_yield)
            g_embed_yield(g_embed_ctx);
        return;
    }

    /* The late present (ezlate.h): under vsync the play loop's swap is
     * made only when the refresh is near, and a pass that is early keeps
     * its input path running instead of blocking here. */
    if (!ez2_late_gate(t0))
        return;
    if (ez2_oracle_on()) {
        /* the frame as drawn, read back BEFORE the swap and handed over
         * top-down, the way the original's back buffer is dumped */
        unsigned char *px = 0;
        if (ez2_oracle_wants_pixels()) {
            px = (unsigned char *)malloc((size_t)g_out_w * (size_t)g_out_h * 4);
            if (px) {
                unsigned char *tmp = (unsigned char *)malloc((size_t)g_out_w * 4);
                int y;
                glReadPixels(g_out_x, g_out_y, g_out_w, g_out_h, GL_RGBA,
                             GL_UNSIGNED_BYTE, px);
                if (tmp) {
                    for (y = 0; y < g_out_h / 2; y++) {
                        unsigned char *a = px + (size_t)y * (size_t)g_out_w * 4;
                        unsigned char *b = px + (size_t)(g_out_h - 1 - y) * (size_t)g_out_w * 4;
                        memcpy(tmp, a, (size_t)g_out_w * 4);
                        memcpy(a, b, (size_t)g_out_w * 4);
                        memcpy(b, tmp, (size_t)g_out_w * 4);
                    }
                    free(tmp);
                }
            }
        }
        SDL_GL_SwapWindow(g_window);
        ez2_oracle_frame(px, g_out_w, g_out_h);
        free(px);
        t1 = SDL_GetTicksNS();
        trace_slow(t1);
        ezSoundHold(0);
        ez2_late_swapped(t0, t1);
        frame_history_push(t0, t1);
        if (g_trace_frames > 0)
            g_tf_swap += t1 - t0;
        return;
    }
    SDL_GL_SwapWindow(g_window);
    {
        /* HARD SYNC (PERF-REVIEW.md P5, HardSync in settings.ini): wait for
         * the frame after the swap - RetroArch's "hard GPU sync". On a
         * driver whose swap only queues (the cabinet's AMD GL returns in
         * 0.2 ms), the late present's timeline then sits on the frame's real
         * finish every refresh instead of free-running, and the queue stays
         * empty. Costs the wait; under the late present that is the margin.
         * A cabinet experiment until 2026-10-03, when with exclusive
         * fullscreen it "solved the framerate completely": on by default.
         * And on every screen under vsync since 2026-10-04: the menus' swap
         * returned at once too, their pacer's sleep was all that held them,
         * and it ran them at 58 fps on the 60 Hz CRT (core.c frame_pace). */
        static int env = -2;

        if (env == -2) {
            const char *e = getenv("EZ2_GL_HARD_SYNC");
            env = e && e[0] ? e[0] != '0' : -1;
        }
        if ((env >= 0 ? env : g_hard_sync) && (ez2_late_on() || g_vsync > 0))
            glFinish();
    }
    t1 = SDL_GetTicksNS();
    trace_slow(t1);
    ezSoundHold(0);
    ez2_late_swapped(t0, t1);
    frame_history_push(t0, t1);
    if (g_trace_frames > 0)
        g_tf_swap += t1 - t0;
}

void ezSetOutputRect(const int *ltrb)
{
    if (ltrb == 0) {
        update_letterbox();
        return;
    }
    g_out_x = ltrb[0];
    g_out_y = ltrb[1];
    g_out_w = ltrb[2] - ltrb[0];
    g_out_h = ltrb[3] - ltrb[1];
    glViewport(g_out_x, g_out_y, g_out_w, g_out_h);
}

/* ---- the offscreen canvas (platform.h, EZ2EDIT-ROADMAP.md P2) --------------
 * EVERY DRAW ALREADY GOES THROUGH THE OUTPUT RECT: the viewport, the clip's
 * and ezFillRect's scissor, the screenshot and the luma all read g_out_*.
 * So a target is only a framebuffer bound with the output rect set to the
 * whole of it, and the window's rect put back afterwards - no draw path
 * learns anything new, which is what keeps the picture the game's. */

struct EzCanvasTarget {
    GLuint fbo, tex;
    int    w, h;
    int    linear;          /* ezCanvasTargetFilter */
};

static EzCanvasTarget *g_target;          /* the pass in progress, or 0 */
static int g_tsave_clip_on, g_tsave_clip[4];

EzCanvasTarget *ezCanvasTargetNew(void)
{
    return (EzCanvasTarget *)calloc(1, sizeof(EzCanvasTarget));
}

void ezCanvasTargetFree(EzCanvasTarget *t)
{
    if (!t)
        return;
    if (t == g_target)
        ezCanvasTargetEnd();
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    if (t->tex) delete_tex(1, &t->tex);
    free(t);
}

unsigned int ezCanvasTargetGL(const EzCanvasTarget *t)
{
    return t ? t->tex : 0;
}

unsigned char *ezCanvasTargetPixels(const EzCanvasTarget *t, int *w, int *h)
{
    unsigned char *px, *out;
    size_t row;
    int y;
    GLint prev = 0;

    if (!t || !t->fbo || t->w <= 0 || t->h <= 0)
        return 0;
    row = (size_t)t->w * 4;
    px = (unsigned char *)malloc(row * (size_t)t->h);
    out = (unsigned char *)malloc(row * (size_t)t->h);
    if (!px || !out) {
        free(px);
        free(out);
        return 0;
    }
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    for (y = 0; y < t->h; y++)             /* top-down, whichever way it was drawn */
        memcpy(out + (size_t)y * row, px + (size_t)(g_target_flip ? y : t->h - 1 - y) * row, row);
    free(px);
    *w = t->w;
    *h = t->h;
    return out;
}

void ezCanvasTargetFilter(EzCanvasTarget *t, int linear)
{
    if (!t || t->linear == !!linear)
        return;
    t->linear = !!linear;
    if (t->tex) {
        bind_tex2d(t->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t->linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t->linear ? GL_LINEAR : GL_NEAREST);
    }
}

int ezCanvasTargetTopDown(void)
{
    return g_target_flip;
}

/* The target's texture and framebuffer at w x h (made, or made again at a
 * new size), its framebuffer left bound. 0 when GL refuses it. */
static int target_storage(EzCanvasTarget *t, int w, int h)
{
    if (!t->fbo || t->w != w || t->h != h) {
        if (!t->tex)
            glGenTextures(1, &t->tex);
        bind_tex2d(t->tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t->linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t->linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (!t->fbo)
            glGenFramebuffers(1, &t->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            SDL_Log("ez2gl: canvas target %dx%d incomplete", w, h);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            t->w = t->h = 0;
            return 0;
        }
        t->w = w;
        t->h = h;
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    }
    return 1;
}

int ezCanvasTargetBegin(EzCanvasTarget *t, int w, int h)
{
    if (!t || g_target || !g_ctx || w <= 0 || h <= 0)
        return 0;
    if (!target_storage(t, w, h))
        return 0;
    g_target = t;
    g_target_open = 1;
    if (g_target_flip)
        set_ysign(-1.0f);
    g_tsave_out[0] = g_out_x; g_tsave_out[1] = g_out_y;
    g_tsave_out[2] = g_out_w; g_tsave_out[3] = g_out_h;
    g_tsave_clip_on = g_clip_on;
    memcpy(g_tsave_clip, g_clip, sizeof g_clip);
    g_out_x = 0; g_out_y = 0; g_out_w = w; g_out_h = h;
    glViewport(0, 0, w, h);
    g_clip_on = 0;
    clip_apply();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    return 1;
}

int ezCanvasGrab(EzCanvasTarget *t, int *w_out, int *h_out)
{
    GLint prev = 0;
    GLuint src;
    int x = g_out_x, y = g_out_y, w = g_out_w, h = g_out_h, flip;

    if (!t || t == g_target || !g_ctx || w <= 0 || h <= 0 || !glBlitFramebuffer)
        return 0;
    src = g_target ? g_target->fbo : 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    if (!target_storage(t, w, h)) {
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
        return 0;
    }
    /* The window's rows (and an unflipped target's) run bottom-up: the
     * blit turns them over, so the copy's first row is the canvas's top. */
    flip = !(g_target && g_target_flip);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, t->fbo);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(x, y, x + w, y + h, 0, flip ? h : 0, w, flip ? 0 : h,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    clip_apply();
    if (w_out)
        *w_out = w;
    if (h_out)
        *h_out = h;
    return 1;
}

void ezCanvasTargetEnd(void)
{
    if (!g_target)
        return;
    /* opaque, as the window shows it (platform.h) */
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_target = 0;
    g_target_open = 0;
    if (g_target_flip)
        set_ysign(1.0f);
    g_out_x = g_tsave_out[0]; g_out_y = g_tsave_out[1];
    g_out_w = g_tsave_out[2]; g_out_h = g_tsave_out[3];
    glViewport(g_out_x, g_out_y, g_out_w, g_out_h);
    g_clip_on = g_tsave_clip_on;
    memcpy(g_clip, g_tsave_clip, sizeof g_clip);
    clip_apply();
}

/* ---- textures ----------------------------------------------------------- */

/* `lw`/`lh` is the LOGICAL size the draws see - the original's, for an HD
 * pack texture that holds more texels than the art it stands in for -
 * and `smooth` picks linear filtering with mipmaps for it. */
static EzTexture *texture_from_rgba_ex(const unsigned char *rgba, int w, int h,
                                       int lw, int lh, int smooth)
{
    EzTexture *t = (EzTexture *)calloc(1, sizeof *t);

    if (!t)
        return 0;
    glGenTextures(1, &t->id);
    bind_tex2d(t->id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, rgba);
    if (smooth) {
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    } else {
    /* LINEAR, AS THE CABINET FILTERS. This was nearest, "a fixed 640x480
     * arcade target with per-pixel art" - and at 640x480 the two cannot be
     * told apart, since nothing is magnified. The device init @0x405f80
     * sets D3DTSS_MINFILTER and MAGFILTER to LINEAR (../../src/obj405f80.cpp
     * :169), so on the cabinet a sprite drawn bigger than its texels is
     * bilinear. The port draws every screen at the window's size - 2.25x
     * at 1440x1080 - and nearest there is the blockiness every "rough"
     * report was about, the title logo first (the owner, 2026-09-05).
     * No mipmaps, as the original has none. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    /* WRAP, because the engine asks for it and the art relies on it.
     * Obj405F80::v2 @0x406170 (../../../src/obj405f80.cpp:160) sets
     * D3DTSS_ADDRESSU and ADDRESSV - stage states 0xd and 0xe - to 1,
     * D3DTADDRESS_WRAP, at bring-up. Clamping instead breaks every layer
     * whose uv rect is bigger than 1: the title's scanline asks for ten
     * vertical repeats of a 32x32 texture (uv0 = [0, 0, 1, 10]) and got one
     * squashed copy with its bottom row smeared down the screen. */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    t->tex_w = w;
    t->tex_h = h;
    t->w = lw > 0 ? lw : w;
    t->h = lh > 0 ? lh : h;
    t->u0 = t->v0 = 0.0f;
    t->u1 = t->v1 = 1.0f;
    t->smooth = smooth;
    t->wrap = GL_REPEAT;
    return t;
}

static EzTexture *texture_from_rgba(const unsigned char *rgba, int w, int h)
{
    return texture_from_rgba_ex(rgba, w, h, w, h, 0);
}

/* The HD pack's version of a resolved game texture, at the original's
 * logical size, or NULL when the pack has none (platform.h). The pack's
 * files carry real alpha (32-bit .abm), so the colour key is not punched
 * unless the file turns out to be flat 24-bit art. */
/* The HD pack's pixels for a resolved game texture, decoded and keyed as the
 * pack means them, with the original's logical size; 0 when the pack has
 * none. The caller frees `img`. */
static int path_is_dds(const char *p)
{
    size_t n = strlen(p);
    return n > 4 && (strcmp(p + n - 4, ".dds") == 0 || strcmp(p + n - 4, ".DDS") == 0);
}

/* A TEXTURE IN TWO HALVES. texture_decode is everything up to the pixels -
 * the paths, the files, the decoding, a text plate's rendering - and touches
 * no GL, no window and nothing a second thread may not read; texture_upload is
 * the GL call. ezTextureLoad does both in a row; the prefetch (platform.h)
 * does the first on its own thread. */
typedef struct {
    int out_w, canvas_w;        /* the window and canvas a text plate's scale
                                 * comes from, taken on the main thread */
    int prefetch;               /* on the prefetch's thread: the session's
                                 * cache of plates is the main thread's */
} TexEnv;

typedef struct {
    unsigned char *rgba;        /* or, with `dds.data` set, the compressed one */
    ez2_dds        dds;
    int            borrowed;    /* `rgba` is the plate cache's: not to free */
    int            w, h, lw, lh, smooth;
    char           text[160];   /* EzTexture's `text` and `file` */
    char           file[1024];
} TexData;

static void tex_data_free(TexData *d)
{
    if (!d->borrowed)
        free(d->rgba);
    d->rgba = 0;
    if (d->dds.data)
        ez2_dds_free(&d->dds);
    memset(&d->dds, 0, sizeof d->dds);
}

/* The pixels handed over: `rgba` is the TexData's from here on. */
static int tex_data_set(TexData *d, unsigned char *rgba, int w, int h,
                        int lw, int lh, int smooth)
{
    d->rgba = rgba;
    d->w = w; d->h = h; d->lw = lw; d->lh = lh;
    d->smooth = smooth;
    return rgba != 0;
}

/* A DDS pack texture goes straight to the GPU: every BC3 level uploaded as it
 * is, no decode, a quarter of the bytes of raw RGBA in VRAM too. The
 * filtering and wrap are texture_from_rgba_ex's `smooth` case. */
static int dds_read(const char *hd, int lw, int lh, TexData *out)
{
    FILE *f = fopen(hd, "rb");
    unsigned char *bytes;
    long sz;
    size_t n;

    if (!f)
        return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    if (!ez2_dds_parse(bytes, n, &out->dds)) {
        SDL_Log("hd pack: %s is not a BC3 .dds", hd);
        free(bytes);
        return 0;
    }
    free(bytes);
    out->lw = lw;
    out->lh = lh;
    return 1;
}

static EzTexture *texture_upload(const TexData *data)
{
    const ez2_dds *d = &data->dds;
    EzTexture *t;
    int level;

    if (!d->data) {
        t = data->rgba ? texture_from_rgba_ex(data->rgba, data->w, data->h,
                                              data->lw, data->lh, data->smooth) : 0;
        if (t)
            SDL_strlcpy(t->text, data->text, sizeof t->text);
        return t;
    }
    t = (EzTexture *)calloc(1, sizeof *t);
    if (!t)
        return 0;
    glGenTextures(1, &t->id);
    bind_tex2d(t->id);
    for (level = 0; level < d->mips; level++) {
        int w, h;
        size_t off, len = ez2_dds_level(d, level, &w, &h, &off);
        glCompressedTexImage2D(GL_TEXTURE_2D, level, 0x83F3 /* COMPRESSED_RGBA_S3TC_DXT5_EXT */,
                               w, h, 0, (GLsizei)len, d->data + off);
    }
    glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, d->mips - 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d->mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    t->tex_w = d->width;
    t->tex_h = d->height;
    t->w = data->lw > 0 ? data->lw : d->width;
    t->h = data->lh > 0 ? data->lh : d->height;
    t->u0 = t->v0 = 0.0f;
    t->u1 = t->v1 = 1.0f;
    t->smooth = 1;
    t->wrap = GL_REPEAT;
    return t;
}

static int hd_pack_image(const char *resolved, ez2_image *img, int *lw_out, int *lh_out)
{
    char hd[1024];
    unsigned char *bytes, head[0x36];
    size_t n;
    long sz;
    FILE *f;
    int lw = 0, lh = 0, bpp = 0, ver;

    if (!ezPathHdResolve(resolved, hd, (int)sizeof hd))
        return 0;
    f = fopen(resolved, "rb");
    if (f) {
        n = fread(head, 1, sizeof head, f);
        fclose(f);
        if (n == sizeof head && ez2_abm_probe(head, n, &lw, &lh, &bpp, &ver) != EZ2_ABM_OK)
            lw = lh = bpp = 0;
        if (lh < 0) lh = -lh;
    }
    if (path_is_dds(hd)) {
        /* decoded in software for the over-base composite; its alpha is real */
        memset(img, 0, sizeof *img);
        if (!ez2_dds_read_rgba(hd, &img->rgba, &img->width, &img->height))
            return 0;
        img->has_alpha = 1;
        img->bpp = 32;
        /* A PACK COPY WITH NO TRANSPARENT TEXEL OF A PLATE THE GAME KEYS IS
         * KEYED HERE. The cabinet drops every exact-black texel (loadTexture
         * @0x408d00 keys on zero, ez2/abm.c), so the option panel's word
         * strips - effector_bg_on and its family, black outside the icon and
         * the words - show the panel through. hdpack.py keys before it
         * upscales, but the copies of these strips in the pack came out
         * alpha 255 edge to edge (measured 2026-09-12: effector_bg_on.dds
         * min alpha 255 over the whole 1024x128), and the words rendered over
         * an opaque black strip drew a black box on the select screen ("some
         * translation text seems to have no transparency under it - the FX2
         * and FX3 functions", the owner, cabinet 2026-09-12). Only when the
         * game's own file is keyed (no alpha channel) and the copy has no
         * alpha at all; the BC3 of a black block is exact black, so the key
         * is the cabinet's own zero with a texel of tolerance for the
         * compressor. An (8,8,8) plate stays opaque, as on the cabinet. */
        if (bpp > 0 && bpp < 32) {
            size_t n = (size_t)img->width * (size_t)img->height * 4, k;
            int any_clear = 0;

            for (k = 3; k < n; k += 4)
                if (img->rgba[k] != 255) { any_clear = 1; break; }
            if (!any_clear) {
                for (k = 0; k < n; k += 4) {
                    unsigned char *q = img->rgba + k;
                    int d = q[0] > q[1] ? q[0] : q[1];

                    if (q[2] > d) d = q[2];
                    if (d <= 2)
                        q[3] = 0;
                }
            }
        }
        if (lw_out) *lw_out = lw > 0 ? lw : img->width;
        if (lh_out) *lh_out = lh > 0 ? lh : img->height;
        return 1;
    }
    f = fopen(hd, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    if (ez2_abm_decode(bytes, n, img) != EZ2_ABM_OK) {
        SDL_Log("hd pack: %s is not an .abm", hd);
        free(bytes);
        return 0;
    }
    free(bytes);
    if (!img->has_alpha && img->bpp < 32)
        ez2_image_punch_key(img, 0);
    *lw_out = lw > 0 ? lw : img->width;
    *lh_out = lh > 0 ? lh : img->height;
    return 1;
}

/* A LIFTED PLATE: art the words were taken out of (tools/textlift.py), the
 * words rendered back over the pack's upscaled copy - or over the game's
 * own file, keyed, when the pack has no copy. */
/* THE RENDERED PLATES, KEPT FOR THE SESSION (PERF-REVIEW.md M4). A native
 * text plate is a font rasterisation at twice its tile or more, and every
 * screen entry and song-select row did it again. The finished pixels are
 * kept by what made them - the plate, its scale, the text's generation
 * (a language or a manifest changing bumps it) and, for a plate drawn over
 * the game's bitmap, that file's time and size - within TEXT_CACHE_BYTES,
 * the longest unused going first. The texture is uploaded from them. */
#define TEXT_CACHE_SLOTS 192
#define TEXT_CACHE_BYTES (48u << 20)
typedef struct {
    char           key[1400];
    unsigned char *rgba;
    int            w, h, lw, lh;
    size_t         bytes;
    unsigned long  used;
} TextCacheEntry;
static TextCacheEntry g_tc[TEXT_CACHE_SLOTS];
static size_t         g_tc_bytes;
static unsigned long  g_tc_clock;

static const TextCacheEntry *text_cache_get(const char *key)
{
    int i;

    for (i = 0; i < TEXT_CACHE_SLOTS; i++)
        if (g_tc[i].rgba && strcmp(g_tc[i].key, key) == 0) {
            g_tc[i].used = ++g_tc_clock;
            return &g_tc[i];
        }
    return 0;
}

static void text_cache_put(const char *key, const unsigned char *rgba,
                           int w, int h, int lw, int lh)
{
    size_t bytes = (size_t)w * (size_t)h * 4;
    int i, slot = -1;

    if (bytes > TEXT_CACHE_BYTES / 4 || strlen(key) >= sizeof g_tc[0].key)
        return;
    for (;;) {
        int oldest = -1;

        for (i = 0; i < TEXT_CACHE_SLOTS && slot < 0; i++)
            if (!g_tc[i].rgba)
                slot = i;
        if (slot >= 0 && g_tc_bytes + bytes <= TEXT_CACHE_BYTES)
            break;
        for (i = 0; i < TEXT_CACHE_SLOTS; i++)
            if (g_tc[i].rgba && (oldest < 0 || g_tc[i].used < g_tc[oldest].used))
                oldest = i;
        if (oldest < 0)
            return;
        g_tc_bytes -= g_tc[oldest].bytes;
        free(g_tc[oldest].rgba);
        g_tc[oldest].rgba = 0;
        if (slot < 0)
            slot = oldest;
    }
    g_tc[slot].rgba = (unsigned char *)malloc(bytes);
    if (!g_tc[slot].rgba)
        return;
    memcpy(g_tc[slot].rgba, rgba, bytes);
    snprintf(g_tc[slot].key, sizeof g_tc[slot].key, "%s", key);
    g_tc[slot].w = w; g_tc[slot].h = h; g_tc[slot].lw = lw; g_tc[slot].lh = lh;
    g_tc[slot].bytes = bytes;
    g_tc[slot].used = ++g_tc_clock;
    g_tc_bytes += bytes;
}

static int text_cache_take(const char *key, TexData *d)
{
    const TextCacheEntry *c = text_cache_get(key);

    if (!c)
        return 0;
    d->borrowed = 1;
    return tex_data_set(d, c->rgba, c->w, c->h, c->lw, c->lh, 1);
}

static int texture_over_base_render(const char *resolved, const char *rel,
                                    const char *key, const TexEnv *env, TexData *d);

static int texture_over_base(const char *resolved, const char *rel,
                             const TexEnv *env, TexData *d)
{
    char key[1400];
    struct stat st;

    if (stat(resolved, &st) != 0) {
        st.st_mtime = 0;
        st.st_size = 0;
    }
    snprintf(key, sizeof key, "b|%u|%d|%ld|%ld|%s|%s", ez2_textspec_generation(),
             env->out_w, (long)st.st_mtime, (long)st.st_size, resolved, rel);
    if (!env->prefetch && text_cache_take(key, d))
        return 1;
    return texture_over_base_render(resolved, rel, key, env, d);
}

static int texture_over_base_render(const char *resolved, const char *rel,
                                    const char *key, const TexEnv *env, TexData *d)
{
    ez2_image img;
    int lw, lh, have = 0;
    unsigned char *rgba;

    if (ezHdPack() && hd_pack_image(resolved, &img, &lw, &lh)) {
        have = 1;
        /* a pack copy upscaled with the words in it: clean them here */
        if (ez2_textspec_clean_pack(rel))
            ez2_textspec_clean(rel, img.rgba, img.width, img.height, lw, lh);
    }
    if (!have) {
        FILE *f = fopen(resolved, "rb");
        unsigned char *bytes;
        long sz;
        size_t n;

        if (!f)
            return 0;
        fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        if (sz <= 0) { fclose(f); return 0; }
        bytes = (unsigned char *)malloc((size_t)sz);
        if (!bytes) { fclose(f); return 0; }
        n = fread(bytes, 1, (size_t)sz, f);
        fclose(f);
        if (ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) { free(bytes); return 0; }
        free(bytes);
        if (!img.has_alpha)
            ez2_image_punch_key(&img, 0);
        lw = img.width; lh = img.height;
        /* the game's own words are still in it: clean the manifest's boxes,
         * then scale it up so the words render sharp at the window */
        ez2_textspec_clean(rel, img.rgba, img.width, img.height, lw, lh);
        {
            int k = env->out_w > 0 ? (env->out_w + env->canvas_w - 1) / env->canvas_w : 1;
            unsigned char *big;
            /* NEVER BELOW 2. At a 640-wide output the ratio is 1 and the words
             * were rasterised at the plate's own 256x64, then drawn through
             * the game's magnified quad: "the translated text under PRESS
             * START is still too pixelated" (the owner, cabinet 2026-09-12,
             * no HD pack). Rendering at twice the tile and letting the GPU
             * minify is what the pack path already gets for free. */
            if (k < 2) k = 2;
            if (k > 4) k = 4;
            if (k > 1 && (big = ez2_textspec_upscale(img.rgba, img.width, img.height, k)) != 0) {
                free(img.rgba);
                img.rgba = big; img.width *= k; img.height *= k;
            }
        }
    }
    rgba = ez2_textspec_render_over(rel, img.rgba, img.width, img.height, lw, lh);
    if (rgba) {
        if (!env->prefetch)
            text_cache_put(key, rgba, img.width, img.height, lw, lh);
        tex_data_set(d, rgba, img.width, img.height, lw, lh, 1);
    }
    ez2_image_free(&img);
    return rgba != 0;
}

/* THE FILE THAT ANSWERED THE LAST LOAD, for the inspector's hot reload
 * (ezinspect.h): a theme's file, the tree's, or nothing for a plate the
 * manifest renders and a texture built from pixels. */
static char g_last_file[1024];

static int texture_from_hd_pack(const char *resolved, TexData *d)
{
    char hd[1024];
    unsigned char *bytes, head[0x36];
    size_t n;
    long sz;
    FILE *f;
    ez2_image img;
    int lw = 0, lh = 0, bpp, ver;

    if (!ezPathHdResolve(resolved, hd, (int)sizeof hd))
        return 0;
    SDL_strlcpy(d->file, hd, sizeof d->file);
    f = fopen(resolved, "rb");
    if (f) {
        n = fread(head, 1, sizeof head, f);
        fclose(f);
        if (n == sizeof head && ez2_abm_probe(head, n, &lw, &lh, &bpp, &ver) != EZ2_ABM_OK)
            lw = lh = 0;
        if (lh < 0) lh = -lh;
    }
    if (path_is_dds(hd))
        return dds_read(hd, lw, lh, d);
    f = fopen(hd, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    if (ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) {
        SDL_Log("hd pack: %s is not an .abm", hd);
        free(bytes);
        return 0;
    }
    free(bytes);
    /* A PACK FILE'S ALPHA IS THE WHOLE STORY. hdpack.py writes 32-bit with
     * the alpha it means - a cutout's edge, or 255 everywhere for art that
     * had no key - and the upscaler drives dark texels to exact zero where
     * the game's own art never has one (its masks are (8,8,8) on white).
     * Punching the game's key into such a file cut holes in every mask of
     * the pack once the key stopped depending on the border (the owner,
     * 2026-09-05). So the key is punched only into a 24-bit file in the
     * pack, which is hand-dropped game-style art, never into the tool's. */
    if (!img.has_alpha && img.bpp < 32)
        ez2_image_punch_key(&img, 0);
    return tex_data_set(d, img.rgba, img.width, img.height, lw, lh, 1);
}

static EzTexture *texture_load_inner(const char *path);
static int pf_take(const char *path, EzTexture **t);
static void pf_forget(void);

/* EZ2_TRACE_TEXTURES, read once (a getenv per load and per branch of it). */
static int trace_textures(void)
{
    static int on = -1;

    if (on < 0)
        on = getenv("EZ2_TRACE_TEXTURES") != 0;
    return on;
}

/* The timed wrapper: with EZ2_TRACE_TEXTURES the cost of each load prints
 * beside its name, which is how a hitch is attributed to the loads behind
 * it rather than guessed at. */
/* THE HOT RELOAD (ezinspect.h): the texture loaded again by the name it was
 * asked as - every layer, the theme's file or the tree's, the plate rule -
 * and the NEW GL contents moved into the OLD handle, which every clip cell
 * and screen keeps holding; the old contents go with the temporary. The
 * name, the offset and the sub-rect status stay. */
static int texture_reload(void *handle)
{
    EzTexture *t = (EzTexture *)handle, *n;
    GLuint old_id;

    if (!t || t->parent || !t->name[0])
        return 0;
    pf_forget();                        /* a file changed under it */
    g_last_file[0] = 0;
    n = texture_load_inner(t->name);
    if (!n || n->parent) {
        if (n) ezTextureFree(n);
        return 0;
    }
    old_id = t->id;
    t->id = n->id;
    t->tex_w = n->tex_w; t->tex_h = n->tex_h;
    t->u0 = n->u0; t->v0 = n->v0; t->u1 = n->u1; t->v1 = n->v1;
    t->w = n->w; t->h = n->h;
    t->smooth = n->smooth; t->wrap = n->wrap;
    SDL_strlcpy(t->text, n->text, sizeof t->text);
    SDL_strlcpy(t->file, g_last_file, sizeof t->file);
    free(n);                            /* its GL id now lives in t */
    if (old_id)
        delete_tex(1, &old_id);
    return 1;
}

int ezTextureReloadFrom(EzTexture *t, const char *name)
{
    if (!t || !name || !name[0] || t->parent)
        return 0;
    SDL_strlcpy(t->name, name, sizeof t->name);
    if (!texture_reload(t))
        return 0;
    ezInspectTextureClose(t);
    if (t->file[0])
        ezInspectTextureOpen(t, t->name, t->file);
    return 1;
}

EzTexture *ezTextureLoad(const char *path)
{
    EzTexture *t = 0;
    Uint64 t0 = 0;
    int trace = trace_textures();

    if (trace)
        t0 = SDL_GetTicksNS();
    g_last_file[0] = 0;
    if (!pf_take(path, &t))
        t = texture_load_inner(path);
    else if (trace)
        fprintf(stderr, "texture: %s (made ahead)\n", path);
    if (t && path)
        SDL_strlcpy(t->name, path, sizeof t->name);
    if (t && !t->parent && g_last_file[0]) {
        SDL_strlcpy(t->file, g_last_file, sizeof t->file);
        ezInspectSetTextureReloader(texture_reload);
        ezInspectTextureOpen(t, t->name, t->file);
    }
    if (trace)
        fprintf(stderr, "  took %.2f ms at %.1f s\n",
                (double)(SDL_GetTicksNS() - t0) / 1e6,
                (double)SDL_GetTicksNS() / 1e9);
    return t;
}

/* ART THE SCREENS ASK FOR WITHOUT EXPECTING IT, so that its absence is not a
 * line in the log for each of three hundred songs: the song wheel's small disc
 * (a user song has none there) and a tier's big one, the label file of a bank of the port's own
 * (after the game's 47; the label is drawn instead) and the three pictures
 * TT_DiscCur.str names that no version of the data has. EZ2_TRACE_TEXTURES=1
 * still says so. */
static int art_is_optional(const char *path)
{
    static const char *const kAsked[] = { "system/discsmall/", "system/disc/",
                                          "system/songselect/tt_disccur" };
    static const char kBank[] = "system/songselect/sortimage/category_";
    char low[1024];
    const char *at;
    size_t i;

    for (i = 0; path[i] && i + 1 < sizeof low; i++)
        low[i] = path[i] == '\\' ? '/' : (char)SDL_tolower((unsigned char)path[i]);
    low[i] = 0;
    for (i = 0; i < SDL_arraysize(kAsked); i++)
        if (SDL_strstr(low, kAsked[i]))
            return 1;
    at = SDL_strstr(low, kBank);
    return at && SDL_atoi(at + sizeof kBank - 1) > 47;
}

/* A SECOND PLATE OVER THE SAME ART: `dir/x.bmp#p1` is the file x with the words
 * the manifest has under `dir/x_p1.abm`, and x itself when it has none. Takes
 * the mark off `path`, into `as` (empty: there is none). */
static void texture_variant(char *path, char *as, size_t n)
{
    char *at = SDL_strrchr(path, '#');

    as[0] = 0;
    if (!at || at - path < 4 ||
        (SDL_strncasecmp(at - 4, ".bmp", 4) != 0 && SDL_strncasecmp(at - 4, ".abm", 4) != 0))
        return;
    SDL_strlcpy(as, at + 1, n);
    *at = 0;
}

static void variant_rel(char *rel, size_t n, const char *as)
{
    char *dot = as[0] ? SDL_strrchr(rel, '.') : 0;
    char to[1024];

    if (!dot)
        return;
    SDL_snprintf(to, sizeof to, "%.*s_%s%s", (int)(dot - rel), rel, as, dot);
    if (ez2_textspec_has(to))
        SDL_strlcpy(rel, to, n);
}

/* A plate the manifest sets whole, at the window's scale. */
static int texture_plate(const char *rel, const TexEnv *env, TexData *d)
{
    int scale = 1, tw, th, lw, lh;
    unsigned char *rgba;
    char key[1400];

    if (env->out_w > 0)
        scale = (env->out_w + env->canvas_w - 1) / env->canvas_w;
    if (scale < 2) scale = 2;           /* see texture_over_base: never at 1x */
    if (scale > 4) scale = 4;
    snprintf(key, sizeof key, "t|%u|%d|%s", ez2_textspec_generation(), scale, rel);
    if (!env->prefetch && text_cache_take(key, d)) {
        SDL_strlcpy(d->text, rel, sizeof d->text);
        return 1;
    }
    rgba = ez2_textspec_render(rel, scale, &tw, &th, &lw, &lh);
    if (!rgba)
        return 0;
    if (!env->prefetch)
        text_cache_put(key, rgba, tw, th, lw, lh);
    SDL_strlcpy(d->text, rel, sizeof d->text);
    return tex_data_set(d, rgba, tw, th, lw, lh, 1);
}

static int texture_decode(const char *asked, const TexEnv *env, TexData *d)
{
    char resolved[1024], path[1024], as[16];
    unsigned char *bytes;
    size_t n = 0;
    ez2_image img;
    FILE *f;
    long sz;

    SDL_strlcpy(path, asked, sizeof path);
    texture_variant(path, as, sizeof as);
    if (ezPathResolve(path, resolved, (int)sizeof resolved) == 0)
        SDL_strlcpy(resolved, path, sizeof resolved);

    f = fopen(resolved, "rb");
    if (!f) {
        /* A path that is not under the asset root falls through as a literal,
         * which is what a tool given a full filename hands us - and the
         * .bmp -> .abm rule has to apply there too, or the rule only works for
         * paths the game itself built. */
        char swapped[1024];

        if (ezPathBmpToAbm(resolved, swapped, (int)sizeof swapped)) {
            SDL_strlcpy(resolved, swapped, sizeof resolved);
            f = fopen(resolved, "rb");
        }
    }
    if (!f) {
        /* A PLATE THE MANIFEST NAMES NEEDS NO FILE. The port's own labels -
         * the CUSTOM bank on the category strip, the CUSTOM SONG badge -
         * have no game file to stand in for, and were rendered once as
         * 640-space bitmaps: blurry where every other label is native
         * (the owner, 2026-09-05). Such an entry renders here as any
         * other; the game's file only ever decided the texture EXISTS, and
         * the manifest can say that too. */
        if (ez2_textspec_count()) {
            char rel[1024];
            /* the requested name itself when the path is not under the
             * root - which it is not, when no file resolved it there */
            if (!(ezPathAssetRel(resolved, rel, (int)sizeof rel) && ez2_textspec_has(rel)))
                SDL_strlcpy(rel, path, sizeof rel);
            if (ez2_textspec_has(rel)) {
                int ok = texture_plate(rel, env, d);

                if (trace_textures())
                    fprintf(stderr, "texture: %s\n  text: %s (no file behind it)\n",
                            rel, ok ? "rendered" : "entry but no face");
                if (ok)
                    return 1;
            }
        }
        if (trace_textures() || !art_is_optional(resolved))
            SDL_Log("ezTextureLoad: %s: cannot open", resolved);
        return 0;
    }
    /* EZ2_TRACE_TEXTURES=1 lists every texture as it is loaded - what a
     * screen really draws from, which is what an HD pack should cover. */
    if (trace_textures())
        fprintf(stderr, "texture: %s\n", resolved);
    /* NATIVE TEXT FIRST (ez2/textspec.h): a plain-text plate the manifest
     * covers is rasterised at the window's scale and uploaded at its tile
     * size - sharp at any window, translated by a strings file. The game
     * tree's file still decides that the texture exists. */
    if (ez2_textspec_count()) {
        char rel[1024];
        if (ezPathAssetRel(resolved, rel, (int)sizeof rel) && ez2_textspec_has(rel)) {
            variant_rel(rel, sizeof rel, as);
            if (ez2_textspec_over_base(rel)) {
                int ok = texture_over_base(resolved, rel, env, d);

                if (trace_textures())
                    fprintf(stderr, "  text over base: %s\n", ok ? "rendered" : "no base or face");
                if (ok) { fclose(f); return 1; }
                /* a lifted plate with no base is the game's own bitmap,
                 * never its words alone */
                goto no_native;
            }
            {
                int ok = texture_plate(rel, env, d);

                if (trace_textures())
                    fprintf(stderr, "  text: %s\n", ok ? "rendered" : "entry but no face");
                if (ok) { fclose(f); return 1; }
            }
        }
    }
no_native:
#ifdef EZ2_HAVE_VIDEO
    /* DJMAX BGA frames are PNG/JPG, not .abm (scene/bga.c plays .vcq/.vce
     * clips whose textures are these). Decode them through the ffmpeg image
     * path and upload as straight RGBA - no colour key, the alpha is real. */
    {
        const char *ext = strrchr(resolved, '.');
        if (ext && (SDL_strcasecmp(ext, ".png") == 0 ||
                    SDL_strcasecmp(ext, ".jpg") == 0 ||
                    SDL_strcasecmp(ext, ".jpeg") == 0)) {
            unsigned char *rgba = 0;
            int iw = 0, ih = 0;
            fclose(f);
            SDL_strlcpy(d->file, resolved, sizeof d->file);
            if (ez2_image_decode_file(resolved, &rgba, &iw, &ih) && rgba)
                return tex_data_set(d, rgba, iw, ih, iw, ih, 0);
            return 0;
        }
    }
#endif
    /* the HD pack next - the game tree's file is still what decides
     * whether the texture exists and how big it is in 640-space */
    if (ezHdPack()) {
        int ok = texture_from_hd_pack(resolved, d);

        if (trace_textures())
            fprintf(stderr, "  hd pack: %s\n", ok ? "used" : "no counterpart");
        if (ok) {
            fclose(f);
            return 1;
        }
    }
    SDL_strlcpy(d->file, resolved, sizeof d->file);
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);

    /* Textures are .abm, not .bmp - there is not one .bmp in the asset tree.
     * The colour key stands in for the alpha channel 16- and 24-bit .abm do
     * not have; see docs/PORTING.md section 8. */
    if (ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) {
        SDL_Log("ezTextureLoad: %s is not an .abm", resolved);
        free(bytes);
        return 0;
    }
    free(bytes);
    /* BLACK ONLY, because that is all the engine keys. KGraphics::loadTexture
     * @0x408d00 (../../../src/loadtexture.cpp, matched) sets the key on every
     * texture it loads and sets it to ZERO:
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * There is no white key in the original, and the white heuristic here was
     * punching bright art out of its own texture: the title corridor's lit
     * floor panels are near-white, so on the frames whose border happened to
     * sample white the panels went transparent and the screen flickered
     * black. 807 of the 34,210 shipped system textures key on white and
     * nothing else - every one of them was being cut against a colour the
     * game never cuts on. */
    ez2_image_punch_key(&img, 0);

    return tex_data_set(d, img.rgba, img.width, img.height, img.width, img.height, 0);
}

static TexEnv tex_env(int prefetch)
{
    TexEnv e;

    e.out_w = g_out_w;
    e.canvas_w = ez_canvas_w();
    e.prefetch = prefetch;
    return e;
}

static EzTexture *texture_load_inner(const char *path)
{
    TexEnv env = tex_env(0);
    TexData d;
    EzTexture *t = 0;

    memset(&d, 0, sizeof d);
    if (texture_decode(path, &env, &d))
        t = texture_upload(&d);
    SDL_strlcpy(g_last_file, d.file, sizeof g_last_file);
    tex_data_free(&d);
    return t;
}

/* ---- the prefetch (platform.h) ------------------------------------------ */

#define PF_MAX    2048
#define PF_KEPT     0x40000000          /* + its place in the kept list */
#define PF_UNWANTED 0x7fffffff
enum { PF_FREE, PF_QUEUED, PF_WORKING, PF_READY };

typedef struct {
    char    *path;
    char    *key;               /* pf_key of it */
    int      state;
    int      rank;              /* its place in the list, PF_UNWANTED if none */
    int      keep;              /* its place in the kept list + 1, 0 if none */
    int      ok;                /* PF_READY: there are pixels; 0 = no such file */
    int      full;              /* no room for it until the list changes */
    TexEnv   env;
    TexData  d;
    size_t   bytes;
} PfItem;

/* Everything here is under `lock`; the thread decodes outside it, into a
 * TexData of its own, and only the main thread takes one. The list comes from
 * the main thread or from the files' reader (ez2play/warm.c), which stops
 * before this does. */
static struct {
    SDL_Thread    *thread;
    SDL_Mutex     *lock;
    SDL_Condition *work, *idle;
    PfItem        *it;
    unsigned       hash[PF_MAX];    /* of each item's key, 0 for a free one */
    size_t         bytes, kept;     /* the list's pictures, and the kept ones */
    char         **keep;            /* the kept list, */
    int            keep_n, keep_gone;   /* and whether some must be asked again */
    int            quit, busy;
} g_pf;

static unsigned pf_hash(const char *s)
{
    unsigned h = 2166136261u;

    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1;
}

/* One name for a file however it is asked for: under the root or in full, in
 * any case, either slash, .bmp for the .abm. */
static void pf_key(const char *path, char *key, size_t n)
{
    char rel[1024];
    size_t i;

    if (ezPathAssetRel(path, rel, (int)sizeof rel))
        path = rel;
    for (i = 0; path[i] && i + 1 < n; i++)
        key[i] = path[i] == '\\' ? '/' : (char)SDL_tolower((unsigned char)path[i]);
    key[i] = 0;
    if (i > 4 && strcmp(key + i - 4, ".bmp") == 0)
        memcpy(key + i - 4, ".abm", 4);
}

static PfItem *pf_find(const char *path)
{
    char key[1024];
    unsigned h;
    int i;

    pf_key(path, key, sizeof key);
    h = pf_hash(key);

    for (i = 0; i < PF_MAX; i++)
        if (g_pf.hash[i] == h &&
            strcmp(g_pf.it[i].key, key) == 0)
            return &g_pf.it[i];
    return 0;
}

static void pf_drop(PfItem *p)
{
    if (p->keep) {
        g_pf.kept -= p->bytes;
        g_pf.keep_gone = 1;
    } else {
        g_pf.bytes -= p->bytes;
    }
    g_pf.hash[p - g_pf.it] = 0;
    tex_data_free(&p->d);
    free(p->path);
    free(p->key);
    memset(p, 0, sizeof *p);
}

/* Room for `bytes` more at `rank`, by dropping what is wanted less. */
static int pf_room(size_t bytes, int rank)
{
    while (g_pf.bytes + bytes > EZ_PREFETCH_BYTES) {
        PfItem *last = 0;
        int i;

        for (i = 0; i < PF_MAX; i++)
            if (g_pf.it[i].state == PF_READY && g_pf.it[i].bytes && !g_pf.it[i].keep &&
                g_pf.it[i].rank > rank && (!last || g_pf.it[i].rank > last->rank))
                last = &g_pf.it[i];
        if (!last)
            return 0;
        if (last->rank == PF_UNWANTED) {
            pf_drop(last);
        } else {
            g_pf.bytes -= last->bytes;
            tex_data_free(&last->d);
            last->bytes = 0;
            last->state = PF_QUEUED;
            last->full = 1;
        }
    }
    return 1;
}

static int SDLCALL pf_run(void *arg)
{
    (void)arg;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(g_pf.lock);
    while (!g_pf.quit) {
        PfItem *p = 0;
        TexData d;
        TexEnv env;
        size_t bytes;
        int i, ok;

        for (i = 0; i < PF_MAX; i++)
            if (g_pf.it[i].state == PF_QUEUED && !g_pf.it[i].full &&
                (!p || g_pf.it[i].rank < p->rank))
                p = &g_pf.it[i];
        if (!p) {
            if (trace_textures())
                fprintf(stderr, "prefetch: all made, %.1f MB, and %.1f MB kept\n",
                        (double)g_pf.bytes / 1048576.0, (double)g_pf.kept / 1048576.0);
            SDL_WaitCondition(g_pf.work, g_pf.lock);
            continue;
        }
        p->state = PF_WORKING;          /* it, and its path, stay put now */
        env = p->env;
        g_pf.busy = 1;
        SDL_UnlockMutex(g_pf.lock);
        memset(&d, 0, sizeof d);
        ok = texture_decode(p->path, &env, &d);
        bytes = !ok ? 0 : d.dds.data ? d.dds.size : (size_t)d.w * (size_t)d.h * 4;
        SDL_LockMutex(g_pf.lock);
        g_pf.busy = 0;
        SDL_BroadcastCondition(g_pf.idle);
        if (!ok)
            tex_data_free(&d);
        if (p->keep && g_pf.kept + bytes > EZ_PREFETCH_KEEP_BYTES)
            p->keep = 0;                /* past the limit: like any other */
        if (trace_textures())
            fprintf(stderr, "prefetch: %.2f MB%s %s\n", (double)bytes / 1048576.0,
                    p->keep ? " kept" : "", p->key);
        if (ok && !p->keep && !pf_room(bytes, p->rank)) {
            tex_data_free(&d);
            p->state = PF_QUEUED;
            p->full = 1;
        } else {
            p->state = PF_READY;
            p->ok = ok;
            p->d = d;
            p->bytes = bytes;
            *(p->keep ? &g_pf.kept : &g_pf.bytes) += bytes;
        }
    }
    SDL_UnlockMutex(g_pf.lock);
    return 0;
}

/* What the thread reads is about to change (ez2/thread.h), or a file did:
 * stopped, and everything it made forgotten. */
static void pf_forget(void)
{
    int i;

    if (!g_pf.thread)
        return;
    SDL_LockMutex(g_pf.lock);
    for (i = 0; i < PF_MAX; i++)
        if (g_pf.it[i].state == PF_QUEUED)
            pf_drop(&g_pf.it[i]);
    while (g_pf.busy)
        SDL_WaitCondition(g_pf.idle, g_pf.lock);
    for (i = 0; i < PF_MAX; i++)
        if (g_pf.it[i].state != PF_FREE && g_pf.it[i].state != PF_WORKING)
            pf_drop(&g_pf.it[i]);
    SDL_UnlockMutex(g_pf.lock);
}

static void pf_keep_free(void)
{
    while (g_pf.keep_n > 0)
        free(g_pf.keep[--g_pf.keep_n]);
    free(g_pf.keep);
    g_pf.keep = 0;
}

void ezTexturePrefetchOn(int on)
{
    if (on && !g_pf.thread) {
        ez2_ttf_threads();
        (void)trace_textures();         /* its getenv, on this thread */
        g_pf.quit = g_pf.busy = 0;
        g_pf.it = (PfItem *)calloc(PF_MAX, sizeof *g_pf.it);
        g_pf.lock = SDL_CreateMutex();
        g_pf.work = SDL_CreateCondition();
        g_pf.idle = SDL_CreateCondition();
        if (g_pf.it && g_pf.lock && g_pf.work && g_pf.idle)
            g_pf.thread = SDL_CreateThread(pf_run, "ez2prefetch", 0);
        ez2_before_change_set(EZ2_READER_TEXTURES, g_pf.thread ? pf_forget : 0);
        if (g_pf.thread)
            return;
        on = 0;
    } else if (!on && g_pf.thread) {
        pf_forget();
        SDL_LockMutex(g_pf.lock);
        g_pf.quit = 1;
        SDL_BroadcastCondition(g_pf.work);
        SDL_UnlockMutex(g_pf.lock);
        SDL_WaitThread(g_pf.thread, 0);
        g_pf.thread = 0;
        ez2_before_change_set(EZ2_READER_TEXTURES, 0);
    }
    if (!on) {
        SDL_DestroyCondition(g_pf.work);
        SDL_DestroyCondition(g_pf.idle);
        SDL_DestroyMutex(g_pf.lock);
        pf_keep_free();
        free(g_pf.it);
        memset(&g_pf, 0, sizeof g_pf);
    }
}

/* `path` in a place no longer wanted; 0 when there is none left. */
static PfItem *pf_add(const char *path, const TexEnv *env, int *spare)
{
    char key[1024];
    PfItem *p;

    while (*spare < PF_MAX && g_pf.it[*spare].state != PF_FREE) {
        if (g_pf.it[*spare].state != PF_WORKING && g_pf.it[*spare].rank == PF_UNWANTED)
            pf_drop(&g_pf.it[*spare]);
        else
            (*spare)++;
    }
    if (*spare == PF_MAX)
        return 0;
    p = &g_pf.it[*spare];
    pf_key(path, key, sizeof key);
    p->path = strdup(path);
    p->key = strdup(key);
    if (!p->path || !p->key) {
        free(p->path);
        free(p->key);
        p->path = p->key = 0;
        return 0;
    }
    g_pf.hash[*spare] = pf_hash(key);
    p->env = *env;
    p->state = PF_QUEUED;
    return p;
}

void ezTexturePrefetchKeep(const char *const *paths, int n)
{
    char **keep;
    int i;

    if (!g_pf.thread)
        return;
    keep = n > 0 ? (char **)calloc((size_t)n, sizeof *keep) : 0;
    SDL_LockMutex(g_pf.lock);
    for (i = 0; i < PF_MAX; i++)        /* the last list's: ordinary ones now */
        if (g_pf.it[i].keep) {
            g_pf.it[i].keep = 0;
            g_pf.kept -= g_pf.it[i].bytes;
            g_pf.bytes += g_pf.it[i].bytes;
        }
    pf_keep_free();
    g_pf.keep = keep;
    for (i = 0; keep && i < n; i++)
        if ((keep[g_pf.keep_n] = strdup(paths[i])) != 0)
            g_pf.keep_n++;
    g_pf.keep_gone = 1;                 /* asked with the next list */
    SDL_UnlockMutex(g_pf.lock);
}

void ezTexturePrefetch(const char *const *paths, int n)
{
    TexEnv env = tex_env(1);
    PfItem **have;
    int i, k, spare = 0;

    if (!g_pf.thread)
        return;
    have = n > 0 ? (PfItem **)calloc((size_t)n, sizeof *have) : 0;
    if (!have)
        n = 0;
    SDL_LockMutex(g_pf.lock);
    for (i = 0; i < PF_MAX; i++) {
        PfItem *p = &g_pf.it[i];

        p->rank = p->keep ? PF_KEPT + p->keep - 1 : PF_UNWANTED;
        p->full = 0;
        /* made for another window size: made again if it is wanted */
        if (p->state == PF_READY &&
            (p->env.out_w != env.out_w || p->env.canvas_w != env.canvas_w))
            pf_drop(p);
        else if (p->keep && p->state == PF_QUEUED)
            p->env = env;
    }
    for (k = 0; k < n; k++) {
        PfItem *p = have[k] = paths[k] ? pf_find(paths[k]) : 0;

        if (p && p->rank >= PF_KEPT)
            p->rank = k;
        if (p && p->state == PF_QUEUED)
            p->env = env;
    }
    for (k = 0; k < n; k++) {
        PfItem *p;

        if (have[k] || !paths[k] || pf_find(paths[k]))
            continue;                   /* the last: named twice */
        p = pf_add(paths[k], &env, &spare);
        if (!p)
            break;
        p->rank = k;
    }
    for (k = 0; g_pf.keep_gone && k < g_pf.keep_n; k++) {
        PfItem *p = pf_find(g_pf.keep[k]);

        if (!p) {
            p = pf_add(g_pf.keep[k], &env, &spare);
            if (!p)
                break;
            p->rank = PF_KEPT + k;
        }
        if (!p->keep) {
            p->keep = k + 1;
            g_pf.bytes -= p->bytes;
            g_pf.kept += p->bytes;
            if (p->rank == PF_UNWANTED)
                p->rank = PF_KEPT + k;
        }
    }
    g_pf.keep_gone = 0;
    for (i = 0; i < PF_MAX; i++)
        if (g_pf.it[i].state == PF_QUEUED && g_pf.it[i].rank == PF_UNWANTED)
            pf_drop(&g_pf.it[i]);
    SDL_BroadcastCondition(g_pf.work);
    SDL_UnlockMutex(g_pf.lock);
    free(have);
}

int ezTextureReady(const char *path)
{
    const PfItem *p;
    int r;

    if (!g_pf.thread || !path)
        return -1;
    SDL_LockMutex(g_pf.lock);
    p = pf_find(path);
    r = !p || p->full || p->env.out_w != g_out_w || p->env.canvas_w != ez_canvas_w() ? -1
      : p->state == PF_READY;
    SDL_UnlockMutex(g_pf.lock);
    return r;
}

/* The prefetched pixels for `path`, uploaded: 1 with the texture (0 for a
 * file known to be missing) in `*t`, 0 when they are not there. They stay for
 * the next time: a row scrolled away and back. The lock is held over the
 * upload - the thread is decoding without it. */
static int pf_take(const char *path, EzTexture **t)
{
    PfItem *p;
    int hit = 0;

    if (!g_pf.thread || !path)
        return 0;
    SDL_LockMutex(g_pf.lock);
    p = pf_find(path);
    if (p && p->state == PF_READY && p->env.out_w == g_out_w &&
        p->env.canvas_w == ez_canvas_w()) {
        *t = p->ok ? texture_upload(&p->d) : 0;
        SDL_strlcpy(g_last_file, p->d.file, sizeof g_last_file);
        hit = 1;
    }
    SDL_UnlockMutex(g_pf.lock);
    return hit;
}

int ezOutputHeight(void) { return g_out_h; }

EzTexture *ezTextureFromPixels(const void *rgba, int w, int h)
{
    if (!rgba || w <= 0 || h <= 0)
        return 0;
    {
        EzTexture *t = texture_from_rgba((const unsigned char *)rgba, w, h);
        if (t)
            SDL_strlcpy(t->name, "pixels", sizeof t->name);
        return t;
    }
}

void ezTextureUpdate(EzTexture *t, const void *rgba)
{
    if (!t || !rgba || t->id == 0)
        return;
    bind_tex2d(t->id);
    /* glTexSubImage2D, not glTexImage2D: this is the per-frame call and it
     * must not reallocate the storage. */
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, t->w, t->h, GL_RGBA,
                    GL_UNSIGNED_BYTE, rgba);
}

EzTexture *ezTextureSub(EzTexture *atlas, int x, int y, int w, int h)
{
    EzTexture *t;

    if (!atlas)
        return 0;
    t = (EzTexture *)calloc(1, sizeof *t);
    if (!t)
        return 0;
    t->id     = atlas->id;
    t->parent = atlas->parent ? atlas->parent : atlas;
    SDL_strlcpy(t->name, t->parent->name, sizeof t->name);
    t->tex_w  = atlas->tex_w;
    t->tex_h  = atlas->tex_h;
    t->w = w;
    t->h = h;
    t->u0 = (float)x / (float)atlas->tex_w;
    t->v0 = (float)y / (float)atlas->tex_h;
    t->u1 = (float)(x + w) / (float)atlas->tex_w;
    t->v1 = (float)(y + h) / (float)atlas->tex_h;
    return t;
}

void ezTextureSetOffset(EzTexture *t, float x, float y)
{
    if (t) {
        t->ox = x;
        t->oy = y;
    }
}

void ezTextureSetAnchor(EzTexture *t, int anchor_plus_one)
{
    if (t)
        t->anchor = anchor_plus_one;
}

const char *ezTextureName(const EzTexture *t)
{
    return t ? t->name : "";
}

void ezTextureOffset(const EzTexture *t, float *x, float *y)
{
    *x = t ? t->ox : 0.0f;
    *y = t ? t->oy : 0.0f;
}

void ezTextureUV(const EzTexture *t, float *u0, float *v0, float *u1, float *v1)
{
    if (!t) {
        if (u0) *u0 = 0.0f;
        if (v0) *v0 = 0.0f;
        if (u1) *u1 = 1.0f;
        if (v1) *v1 = 1.0f;
        return;
    }
    if (u0) *u0 = t->u0;
    if (v0) *v0 = t->v0;
    if (u1) *u1 = t->u1;
    if (v1) *v1 = t->v1;
}

unsigned char *ezTexturePixels(const EzTexture *t, int *w, int *h)
{
    const EzTexture *base = t && t->parent ? t->parent : t;
    GLint tw = 0, th = 0, prev = 0;
    unsigned char *all, *out;
    int x0, y0, cw, ch, y;

    if (w) *w = 0;
    if (h) *h = 0;
    if (!base || !base->id)
        return 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    bind_tex2d(base->id);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
    all = tw > 0 && th > 0 ? (unsigned char *)malloc((size_t)tw * (size_t)th * 4) : 0;
    if (all) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, all);
    }
    bind_tex2d((GLuint)prev);
    if (!all)
        return 0;
    /* an atlas piece: just the piece (its uv rect in the parent) */
    x0 = (int)(t->u0 * (float)tw + 0.5f);
    y0 = (int)(t->v0 * (float)th + 0.5f);
    cw = (int)((t->u1 - t->u0) * (float)tw + 0.5f);
    ch = (int)((t->v1 - t->v0) * (float)th + 0.5f);
    if (!t->parent || cw <= 0 || ch <= 0 || x0 < 0 || y0 < 0 || x0 + cw > tw || y0 + ch > th) {
        if (w) *w = tw;
        if (h) *h = th;
        return all;
    }
    out = (unsigned char *)malloc((size_t)cw * (size_t)ch * 4);
    if (out)
        for (y = 0; y < ch; y++)
            memcpy(out + (size_t)y * cw * 4, all + ((size_t)(y0 + y) * tw + x0) * 4, (size_t)cw * 4);
    free(all);
    if (out) {
        if (w) *w = cw;
        if (h) *h = ch;
    }
    return out;
}

unsigned char *ezTextureTextPixels(const EzTexture *t, int *w, int *h)
{
    int scale, lw, lh;

    if (w) *w = 0;
    if (h) *h = 0;
    if (!t || t->parent || !t->text[0] || t->w <= 0)
        return 0;
    scale = t->tex_w / t->w;           /* the scale the plate was uploaded at */
    return ez2_textspec_render_alpha(t->text, scale < 1 ? 1 : scale, w, h, &lw, &lh);
}

void ezTextureGLSize(const EzTexture *t, int *w, int *h)
{
    const EzTexture *base = t && t->parent ? t->parent : t;
    GLint tw = 0, th = 0, prev = 0;

    if (base && base->id) {
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
        bind_tex2d(base->id);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
        bind_tex2d((GLuint)prev);
    }
    if (w) *w = tw;
    if (h) *h = th;
}

unsigned int ezTextureGL(const EzTexture *t)
{
    if (!t)
        return 0;
    return t->parent ? t->parent->id : t->id;
}

void ezTextureFree(EzTexture *t)
{
    if (!t)
        return;
    ezInspectTextureClose(t);
    if (t->parent == 0 && t->id)
        delete_tex(1, &t->id);
    free(t);
}

void ezTextureSize(EzTexture *t, int *w, int *h)
{
    if (w) *w = t ? t->w : 0;
    if (h) *h = t ? t->h : 0;
}

/* ---- drawing ------------------------------------------------------------ */

/* WRAP OR CLAMP, DECIDED BY THE DRAW'S OWN UVs - and it only matters for a
 * SMOOTH texture.
 *
 * The engine asks for D3DTADDRESS_WRAP globally (Obj405F80::v2 @0x406170) and
 * the art relies on it: the title's scanline asks for ten vertical repeats of
 * a 32x32 texture. With GL_NEAREST that costs nothing at a texture's edge -
 * a texel is a texel. With GL_LINEAR, which is what an HD pack texture is
 * sampled with, the sample at u = 1 blends the LAST column with the FIRST,
 * and the two have nothing to do with each other: the song select's disc
 * grew a one-pixel dark line down it, at 52 of 255 where its neighbours were
 * 88 and 78, that the un-packed screen does not have.
 *
 * Clamping outright is not the fix - it would flatten the scanline's ten
 * repeats into one. A draw whose UVs stay inside [0, 1] cannot be relying on
 * the wrap, so it takes CLAMP_TO_EDGE; anything reaching outside keeps
 * REPEAT. The mode is cached on the texture, so a run of draws in one mode
 * costs one call. */
#define GL_CLAMP_TO_EDGE_ 0x812F

static void wrap_for(EzTexture *t, float u0, float v0, float u1, float v1)
{
    int want;
    const float eps = 1.0f / 4096.0f;

    /* An atlas sub-rect shares the parent's GL object, so the flag and the
     * cached mode live there too (ezTextureSub copies neither). */
    if (t && t->parent)
        t = t->parent;
    /* EVERY texture, not only the pack's and the text's. The game's own
     * art was left on REPEAT because it was filtered nearest at 1:1, where
     * the wrap cannot show; it has been LINEAR since the cabinet-filtering
     * change, and a sprite with a transparent gap and an opaque far edge
     * then draws that edge as a thin line along its border - the bleed of
     * the last texel into the first (the owner, 2026-09-05, on background
     * frames that no longer come from the pack). */
    if (t == 0)
        return;
    want = (u0 >= -eps && u1 >= -eps && v0 >= -eps && v1 >= -eps &&
            u0 <= 1.0f + eps && u1 <= 1.0f + eps &&
            v0 <= 1.0f + eps && v1 <= 1.0f + eps)
           ? GL_CLAMP_TO_EDGE_ : GL_REPEAT;
    if (want == t->wrap)
        return;
    bind_tex2d(t->id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, want);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, want);
    t->wrap = want;
}

/* HALF A TEXEL PAST A CELL'S EDGE IS THE NEXT SPRITE.
 *
 * A `.str` layer does not name a texture, it names a RECT of one: the BGA's
 * art ships as merged atlases - BeMyBaby's `_merged0000.abm` is a 64x64 sheet
 * holding four 32x32 cells - and a pose key's uv0 is `0, 0, 0.4966, 0.495`,
 * or bluntly `0, 0, 0.5, 0.5` (scene06.str). At 640x480, drawn 1:1, the
 * sample lands on a texel centre and the number past the edge never matters.
 * Magnified - the port draws every screen at the window's size - GL_LINEAR
 * reads the two texels either side of the rect's boundary, and one of them
 * belongs to the neighbouring cell. `_merged0000`'s bottom-left cell starts
 * with a bright row at y = 32, so the cell above it grew a WHITE line along
 * its lower edge; a dark neighbour gives a black one. That is the "strange
 * line at the edge of the texture" on Be My Baby's turtle (the owner,
 * 2026-09-12).
 *
 * GL_CLAMP_TO_EDGE cannot help: the cell's edge is not the texture's. So the
 * sampler is clamped to the DRAW'S OWN rect instead, inset by half a texel so
 * the filter's second tap stays inside it too - the same thing CLAMP_TO_EDGE
 * does for a whole texture, applied to the rect the key actually asked for.
 * A draw that reaches outside [0, 1] is repeating on purpose (the title's
 * scanline) and gets no clamp at all.
 *
 * The rect is per STAGE, because the two stages can hold textures of
 * different sizes, and it is cached: a run of draws in one rect costs no
 * upload. */
static void uv_clamp_stage(int stage, EzTexture *t,
                           float u0, float v0, float u1, float v1)
{
    const float eps = 1.0f / 4096.0f;
    float lo_u, hi_u, lo_v, hi_v, du, dv;
    float *c = g_clamp[stage];
    static int off = -1;        /* EZ2_NO_UVCLAMP=1 turns it off, to compare */

    if (off < 0) off = getenv("EZ2_NO_UVCLAMP") != 0;
    if (u1 < u0) { float s = u0; u0 = u1; u1 = s; }
    if (v1 < v0) { float s = v0; v0 = v1; v1 = s; }

    if (off || t == 0 || t->tex_w <= 0 || t->tex_h <= 0 ||
        u0 < -eps || v0 < -eps || u1 > 1.0f + eps || v1 > 1.0f + eps) {
        lo_u = lo_v = -1.0e9f;
        hi_u = hi_v =  1.0e9f;
    } else {
        du = 0.5f / (float)t->tex_w;
        dv = 0.5f / (float)t->tex_h;
        lo_u = u0 + du; hi_u = u1 - du;
        lo_v = v0 + dv; hi_v = v1 - dv;
        /* A rect narrower than one texel collapses onto its own centre
         * rather than inverting. */
        if (hi_u < lo_u) lo_u = hi_u = (u0 + u1) * 0.5f;
        if (hi_v < lo_v) lo_v = hi_v = (v0 + v1) * 0.5f;
    }
    if (c[0] == lo_u && c[1] == lo_v && c[2] == hi_u && c[3] == hi_v)
        return;
    c[0] = lo_u; c[1] = lo_v; c[2] = hi_u; c[3] = hi_v;
    g_clamp_dirty = 1;
}

static void uv_clamp_for(float u0, float v0, float u1, float v1)
{
    uv_clamp_stage(0, g_stage_tex[0], u0, v0, u1, v1);
    uv_clamp_stage(1, g_stage_tex[1], u0, v0, u1, v1);
    if (g_clamp_dirty && g_prog && !g_gl21) {
        glUniform4fv(u_clamp, 2, &g_clamp[0][0]);
        g_clamp_dirty = 0;
    }
}

static void bind_stages(void)
{
    int i;

    /* bound already, as the last draw left them (PERF-REVIEW.md S1): the
     * cache is dropped by every other bind and delete (bind_tex2d,
     * delete_tex) and by the state reset after a foreign renderer */
    if (g_tex_bound_ok &&
        g_tex_bound[0] == (g_stage_tex[0] ? g_stage_tex[0]->id : g_white) &&
        g_tex_bound[1] == (g_stage_tex[1] ? g_stage_tex[1]->id : g_white))
        return;
    for (i = 0; i < 2; i++) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)i);
        /* An unbound stage samples opaque white, which is what a null D3D
         * texture behaves like for these recipes. */
        g_tex_bound[i] = g_stage_tex[i] ? g_stage_tex[i]->id : g_white;
        glBindTexture(GL_TEXTURE_2D, g_tex_bound[i]);
    }
    glActiveTexture(GL_TEXTURE0);
    g_tex_bound_ok = 1;
}

/* ---- a foreign renderer on this context ----------------------------------
 * scene/scenehost.c lends the context to EZ2DEMOSCENE (wgpu's GL backend),
 * which binds its own programs, framebuffers, samplers and buffers and
 * turns on depth, culling and sRGB writes. Nothing here caches GL state
 * except in the g_ variables, so putting the port back is re-issuing
 * what those say. */

void *ezPlatformGLGetProc(const char *name)
{
    return (void *)SDL_GL_GetProcAddress(name);
}

void ezPlatformGLStateReset(void)
{
    static const GLenum off[] = {
        GL_DEPTH_TEST, GL_CULL_FACE, GL_STENCIL_TEST, GL_FRAMEBUFFER_SRGB,
        GL_RASTERIZER_DISCARD, GL_SAMPLE_ALPHA_TO_COVERAGE,
        GL_POLYGON_OFFSET_FILL, GL_PRIMITIVE_RESTART_FIXED_INDEX, GL_DEPTH_CLAMP,
    };
    size_t i;

    if (!g_prog && !g_gl21)
        return;
    while (glGetError() != GL_NO_ERROR)
        ;                               /* not ours to report */
    glBindFramebuffer(GL_FRAMEBUFFER, g_target ? g_target->fbo : 0);
    glViewport(g_out_x, g_out_y, g_out_w, g_out_h);
    for (i = 0; i < (g_gl21 ? 3 : sizeof off / sizeof off[0]); i++)
        glDisable(off[i]);              /* 2.1 knows the first three */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    gl_cache_forget();
    ezSetBlend(g_src_blend, g_dst_blend);
    clip_apply();
    if (!g_gl21) {
        glUseProgram(g_prog);
        glBindVertexArray(g_vao);
    }
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    for (i = 0; i < 2 && glBindSampler; i++)
        glBindSampler((GLuint)i, 0);
    bind_stages();
}

/* ---- GPU timing ---------------------------------------------------------- */

#define GPU_TIMER_SLOTS 4

struct EzGpuTimer {
    GLuint q[GPU_TIMER_SLOTS];
    int    pending[GPU_TIMER_SLOTS];   /* ended, result not read yet */
    int    next, open;                 /* the slot to use; the one running + 1 */
    double last_ms;
};

EzGpuTimer *ezGpuTimerNew(void)
{
    EzGpuTimer *t = (EzGpuTimer *)calloc(1, sizeof *t);

    if (!t)
        return 0;
    if (glGenQueries)                   /* 2.1: it never has a time to give */
        glGenQueries(GPU_TIMER_SLOTS, t->q);
    t->last_ms = -1.0;
    return t;
}

void ezGpuTimerFree(EzGpuTimer *t)
{
    if (!t)
        return;
    if (glDeleteQueries)
        glDeleteQueries(GPU_TIMER_SLOTS, t->q);
    free(t);
}

/* Collect every finished query, oldest first, without waiting. */
static void gpu_timer_poll(EzGpuTimer *t)
{
    int k;

    for (k = 0; k < GPU_TIMER_SLOTS; k++) {
        int i = (t->next + k) % GPU_TIMER_SLOTS;
        GLint ready = 0;
        GLuint64 ns = 0;

        if (!t->pending[i])
            continue;
        glGetQueryObjectiv(t->q[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready)
            continue;
        glGetQueryObjectui64v(t->q[i], GL_QUERY_RESULT, &ns);
        t->pending[i] = 0;
        t->last_ms = (double)ns / 1e6;
    }
}

void ezGpuTimerBegin(EzGpuTimer *t)
{
    if (!t || t->open || !glBeginQuery)
        return;
    gpu_timer_poll(t);
    if (t->pending[t->next])
        return;                          /* all in flight: skip this one */
    glBeginQuery(GL_TIME_ELAPSED, t->q[t->next]);
    t->open = t->next + 1;
}

void ezGpuTimerEnd(EzGpuTimer *t)
{
    if (!t || !t->open)
        return;
    glEndQuery(GL_TIME_ELAPSED);
    t->pending[t->open - 1] = 1;
    t->next = t->open % GPU_TIMER_SLOTS;
    t->open = 0;
}

double ezGpuTimerMs(EzGpuTimer *t)
{
    if (!t)
        return -1.0;
    gpu_timer_poll(t);
    return t->last_ms;
}

static void flip_edges(float *top, float *bottom)
{
    if (g_flipY) {
        float t = 479.0f - *bottom;
        float b = 479.0f - *top;
        *top = t;
        *bottom = b;
    }
}

static void argb_floats(unsigned int argb, float *r, float *g, float *b, float *a)
{
    *a = (float)((argb >> 24) & 0xff) / 255.0f;
    *r = (float)((argb >> 16) & 0xff) / 255.0f;
    *g = (float)((argb >>  8) & 0xff) / 255.0f;
    *b = (float)( argb        & 0xff) / 255.0f;
}

/* One quad as a triangle strip, the same primitive drawRect @0x40a4c0 uses
 * (D3DPT_TRIANGLESTRIP, four vertices). */
/* THE DRAW LIST (platform.h ezDrawListEnable): the textured quads of the
 * pass in progress, for the theme editor's hit boxes. Kept beside the
 * oracle's record, which sees the same draws. */
typedef EzDrawNote DrawNote;    /* platform.h - the editor reads them as they are */
static int       g_dl_on;
static DrawNote *g_dl;
static int       g_dl_n, g_dl_cap;
static char      g_dl_tag[160];

static void ez_drawlist_begin(void)
{
    g_dl_n = 0;
}

void ezDrawListClear(void)
{
    g_dl_n = 0;
}

int ezDrawListGet(const EzDrawNote **out)
{
    if (out)
        *out = g_dl;
    return g_dl_n;
}

void ezDrawListEnable(int on)
{
    g_dl_on = on;
}

void ezDrawListTag(const char *game_path)
{
    snprintf(g_dl_tag, sizeof g_dl_tag, "%s", game_path ? game_path : "");
}

static int note_wanted(void)
{
    return g_dl_on || ez2_oracle_on();
}

static void note_draw(const float *xy, const float *uv, const unsigned int *c4)
{
    if (ez2_oracle_on())
        ez2_oracle_draw(5, g_stage_tex[0] ? g_stage_tex[0]->name : 0,
                        g_stage_tex[1] ? g_stage_tex[1]->name : 0,
                        g_combiner_mode, g_src_blend, g_dst_blend, xy, uv, c4, 4);
    if (g_dl_on && g_stage_tex[0] && g_stage_tex[0]->name[0]) {
        DrawNote *d;

        if (g_dl_n == g_dl_cap) {
            int nc = g_dl_cap ? g_dl_cap * 2 : 256;
            DrawNote *nd = (DrawNote *)realloc(g_dl, (size_t)nc * sizeof *nd);
            if (!nd)
                return;
            g_dl = nd;
            g_dl_cap = nc;
        }
        d = &g_dl[g_dl_n++];
        snprintf(d->tex, sizeof d->tex, "%s", g_stage_tex[0]->name);
        snprintf(d->clip, sizeof d->clip, "%s", g_dl_tag);
        memcpy(d->xy, xy, sizeof d->xy);
    }
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            fputc('\\', f);
        if ((unsigned char)*s >= 0x20)
            fputc(*s, f);
    }
    fputc('"', f);
}

int ezDrawListWrite(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i, k;

    if (!f)
        return 0;
    for (i = 0; i < g_dl_n; i++) {
        fputs("{\"tex\":", f);
        json_str(f, g_dl[i].tex);
        fputs(",\"clip\":", f);
        json_str(f, g_dl[i].clip);
        fputs(",\"xy\":[", f);
        for (k = 0; k < 8; k++)
            fprintf(f, "%s%.1f", k ? "," : "", g_dl[i].xy[k]);
        fputs("]}\n", f);
    }
    fclose(f);
    return 1;
}

/* A TEXTURE A THEME ANCHORED (ezTextureSetAnchor) is drawn under that
 * anchor, whatever the screen pushed: the anchor is applied by ez_xf_x as
 * the last step of the draw, so a push around the draw is all it takes. */
static int anchor_push(void)
{
    if (g_stage_tex[0] && g_stage_tex[0]->anchor > 0) {
        ezPushAnchor(g_stage_tex[0]->anchor - 1);
        return 1;
    }
    return 0;
}

static void draw_quad_raw(float l, float t, float r, float b,
                          float u0, float v0, float u1, float v1,
                          unsigned int argb);

static void draw_quad(float l, float t, float r, float b,
                      float u0, float v0, float u1, float v1,
                      unsigned int argb)
{
    int pushed = anchor_push();

    draw_quad_raw(l, t, r, b, u0, v0, u1, v1, argb);
    if (pushed)
        ezPopAnchor();
}

static void draw_quad_raw(float l, float t, float r, float b,
                          float u0, float v0, float u1, float v1,
                          unsigned int argb)
{
    GLfloat v[4 * 10];
    float cr, cg, cb, ca;
    int i;
    const float xs[4] = { l, l, r, r };
    const float ys[4] = { b, t, b, t };
    const float us[4] = { u0, u0, u1, u1 };
    const float vs[4] = { v1, v0, v1, v0 };

    wrap_for(g_stage_tex[0], u0, v0, u1, v1);
    wrap_for(g_stage_tex[1], u0, v0, u1, v1);
    uv_clamp_for(u0, v0, u1, v1);
    if (note_wanted()) {
        float xy[8], uv[8];
        unsigned int c4[4];
        for (i = 0; i < 4; i++) {
            xy[i * 2] = xs[i]; xy[i * 2 + 1] = ys[i];
            uv[i * 2] = us[i]; uv[i * 2 + 1] = vs[i];
            c4[i] = argb;
        }
        note_draw(xy, uv, c4);
    }
    argb_floats(argb, &cr, &cg, &cb, &ca);
    for (i = 0; i < 4; i++) {
        GLfloat *p = v + i * 10;
        p[0] = ez_xf_x(xs[i]); p[1] = ez_xf_y(ys[i]);
        p[2] = cr; p[3] = cg; p[4] = cb; p[5] = ca;
        p[6] = us[i]; p[7] = vs[i];
        p[8] = us[i]; p[9] = vs[i];
    }

    bind_stages();
    draw_arrays(GL_TRIANGLE_STRIP, stream_put(v, (GLsizeiptr)sizeof v), 4);
}

/* A copy of the picture before, put back over it at so much: a clip's rows are
 * masks, sums and plain ones, and no one factor in each of them fades them all. */
#ifndef GL_TEXTURE_SWIZZLE_A
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#endif

static EzCanvasTarget g_through;

int ezSeeThroughBegin(void)
{
    if (!ezCanvasGrab(&g_through, 0, 0))
        return 0;
    bind_tex2d(g_through.tex);              /* the window's alpha says nothing */
    if (g_gl21) {                           /* no swizzle: the copy itself made opaque */
        GLint prev = 0;

        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
        glBindFramebuffer(GL_FRAMEBUFFER, g_through.fbo);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
        clip_apply();
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    }
    return 1;
}

void ezSeeThroughEnd(float back)
{
    static EzTexture tex;                   /* no name: nothing records the draw */
    GLfloat v[4 * 10];
    int i;

    tex.id = g_through.tex;
    tex.tex_w = tex.w = g_through.w;
    tex.tex_h = tex.h = g_through.h;
    tex.u1 = tex.v1 = 1.0f;
    ezSetCombiner(0);
    ezSetBlend(5, 6);                       /* SRCALPHA / INVSRCALPHA */
    ezBindTexture(0, &tex);
    ezBindTexture(1, 0);
    wrap_for(&tex, 0.0f, 0.0f, 1.0f, 1.0f);
    uv_clamp_for(0.0f, 0.0f, 1.0f, 1.0f);
    for (i = 0; i < 4; i++) {
        GLfloat *p = v + i * 10;

        p[6] = p[8] = (float)(i >> 1);
        p[7] = p[9] = (float)!(i & 1);
        p[0] = p[6] * (float)ez_canvas_w();
        p[1] = p[7] * (float)ez_canvas_h();
        p[2] = p[3] = p[4] = 1.0f;
        p[5] = back < 0.0f ? 0.0f : back > 1.0f ? 1.0f : back;
    }
    bind_stages();
    draw_arrays(GL_TRIANGLE_STRIP, stream_put(v, (GLsizeiptr)sizeof v), 4);
    ezBindTexture(0, 0);
}

void ezDrawQuad(const float *xy8, const float *uv4, unsigned int argb)
{
    unsigned int c4[4];

    c4[0] = c4[1] = c4[2] = c4[3] = argb;
    ezDrawQuadColors(xy8, uv4, c4);
}

static void quad_colors_raw(const float *xy8, const float *uv4,
                            const unsigned int *argb4);

void ezDrawQuadColors(const float *xy8, const float *uv4,
                      const unsigned int *argb4)
{
    int pushed = anchor_push();

    quad_colors_raw(xy8, uv4, argb4);
    if (pushed)
        ezPopAnchor();
}

static void quad_colors_raw(const float *xy8, const float *uv4,
                            const unsigned int *argb4)
{
    /* The caller hands the corners round the quad (TL, TR, BR, BL); a strip
     * wants TL, TR, BL, BR. This is that permutation and the UVs that go with
     * it, kept here so no caller has to know. */
    static const int kStrip[4] = { 0, 1, 3, 2 };
    GLfloat v[4 * 10];
    float cr, cg, cb, ca;
    float u0, v0, u1, v1, us[4], vs[4];
    int i;

    if (!xy8 || !uv4 || !argb4)
        return;

    u0 = uv4[0];
    v0 = uv4[1];
    u1 = uv4[0] + uv4[2];       /* the rect is an offset and a SIZE */
    v1 = uv4[1] + uv4[3];
    us[0] = u0; vs[0] = v0;     /* TL */
    us[1] = u1; vs[1] = v0;     /* TR */
    us[2] = u1; vs[2] = v1;     /* BR */
    us[3] = u0; vs[3] = v1;     /* BL */

    wrap_for(g_stage_tex[0], u0, v0, u1, v1);
    wrap_for(g_stage_tex[1], u0, v0, u1, v1);
    uv_clamp_for(u0, v0, u1, v1);
    if (note_wanted()) {
        float xy[8], uv[8];
        unsigned int c4[4];
        for (i = 0; i < 4; i++) {
            float y = xy8[i * 2 + 1];
            if (g_flipY)
                y = 479.0f - y;
            xy[i * 2] = xy8[i * 2] - 1.0f; xy[i * 2 + 1] = y - 1.0f;
            uv[i * 2] = us[i]; uv[i * 2 + 1] = vs[i];
            c4[i] = argb4[i];
        }
        note_draw(xy, uv, c4);
    }
    for (i = 0; i < 4; i++) {
        int c = kStrip[i];
        GLfloat *p = v + i * 10;
        float y = xy8[c * 2 + 1];

        argb_floats(argb4[c], &cr, &cg, &cb, &ca);

        /* flip_edges works on a top/bottom PAIR; an arbitrary quad has no such
         * pair, so the same mirror is applied per vertex. */
        if (g_flipY)
            y = 479.0f - y;

        p[0] = ez_xf_x(xy8[c * 2] - 1.0f);
        p[1] = ez_xf_y(y - 1.0f);
        p[2] = cr; p[3] = cg; p[4] = cb; p[5] = ca;
        p[6] = us[c]; p[7] = vs[c];
        p[8] = us[c]; p[9] = vs[c];
    }

    bind_stages();
    draw_arrays(GL_TRIANGLE_STRIP, stream_put(v, (GLsizeiptr)sizeof v), 4);
}

#ifndef GL_LINES
#define GL_LINES 0x0001
#endif

void ezDrawLine(float x0, float y0, float x1, float y1,
                unsigned int c0, unsigned int c1)
{
    GLfloat v[2 * 10];
    float cr, cg, cb, ca;
    float xs[2], ys[2];
    int i;

    xs[0] = x0; ys[0] = y0;
    xs[1] = x1; ys[1] = y1;
    for (i = 0; i < 2; i++) {
        if (g_flipY)
            ys[i] = 479.0f - ys[i];
        xs[i] -= 1.0f;
        ys[i] -= 1.0f;
    }
    if (ez2_oracle_on()) {
        float xy[8] = { 0 }, uv[8] = { 0 };
        unsigned int c4[4] = { c0, c1, 0, 0 };

        xy[0] = xs[0]; xy[1] = ys[0]; xy[2] = xs[1]; xy[3] = ys[1];
        /* type 2 with two vertices: what the original's DrawPrimitive
         * hook records for a D3DPT_LINELIST. */
        ez2_oracle_draw(2, 0, 0, g_combiner_mode, g_src_blend, g_dst_blend,
                        xy, uv, c4, 2);
    }
    for (i = 0; i < 2; i++) {
        GLfloat *p = v + i * 10;

        argb_floats(i ? c1 : c0, &cr, &cg, &cb, &ca);
        p[0] = ez_xf_x(xs[i]); p[1] = ez_xf_y(ys[i]);
        p[2] = cr; p[3] = cg; p[4] = cb; p[5] = ca;
        p[6] = 0.0f; p[7] = 0.0f;
        p[8] = 0.0f; p[9] = 0.0f;
    }
    ezBindTexture(0, 0);
    uv_clamp_for(0.0f, 0.0f, 1.0f, 1.0f);
    bind_stages();
    draw_arrays(GL_LINES, stream_put(v, (GLsizeiptr)sizeof v), 2);
}

void ezDrawRect(float left, float top, float right, float bottom,
                unsigned int argb)
{
    flip_edges(&top, &bottom);
    /* The original writes every coordinate one pixel low. */
    draw_quad(left - 1.0f, top - 1.0f, right - 1.0f, bottom - 1.0f,
              0.0f, 0.0f, 1.0f, 1.0f, argb);
}

void ezDrawRectV(float left, float top, float right, float bottom,
                 unsigned int top_argb, unsigned int bottom_argb)
{
    GLfloat v[4 * 10];
    float tr, tg, tb, ta, br, bg, bb, ba;
    int i;
    float l, r, t, b;
    const float xs[4] = { 0, 0, 1, 1 };
    const float tops[4] = { 0, 1, 0, 1 };      /* which vertices are the top edge */

    flip_edges(&top, &bottom);
    if (note_wanted()) {
        /* the original's strip: (l,b) (l,t) (r,b) (r,t), colour by row */
        float xy[8] = { left - 1.0f, bottom - 1.0f, left - 1.0f, top - 1.0f,
                        right - 1.0f, bottom - 1.0f, right - 1.0f, top - 1.0f };
        float uv[8] = { 0, 1, 0, 0, 1, 1, 1, 0 };
        unsigned int c4[4] = { bottom_argb, top_argb, bottom_argb, top_argb };
        note_draw(xy, uv, c4);
    }
    l = ez_xf_x(left - 1.0f);  r = ez_xf_x(right - 1.0f);
    t = ez_xf_y(top - 1.0f);   b = ez_xf_y(bottom - 1.0f);
    argb_floats(top_argb, &tr, &tg, &tb, &ta);
    argb_floats(bottom_argb, &br, &bg, &bb, &ba);
    for (i = 0; i < 4; i++) {
        GLfloat *p = v + i * 10;
        int is_top = (int)tops[i];
        p[0] = xs[i] ? r : l;
        p[1] = is_top ? t : b;
        /* flip_edges swapped top and bottom on a flipped backend, so the
         * colours have to follow the EDGE, not the vertex slot */
        if (g_flipY) is_top = !is_top;
        p[2] = is_top ? tr : br; p[3] = is_top ? tg : bg;
        p[4] = is_top ? tb : bb; p[5] = is_top ? ta : ba;
        p[6] = xs[i]; p[7] = (float)!is_top;
        p[8] = xs[i]; p[9] = (float)!is_top;
    }
    uv_clamp_for(0.0f, 0.0f, 1.0f, 1.0f);
    bind_stages();
    draw_arrays(GL_TRIANGLE_STRIP, stream_put(v, (GLsizeiptr)sizeof v), 4);
}

void ezDrawTex(EzTexture *t, float x, float y, float w, float h,
               unsigned int argb)
{
    float top, bottom;

    if (!t)
        return;
    if (w == 0.0f) w = (float)t->w;
    if (h == 0.0f) h = (float)t->h;

    top = y;
    bottom = y + h;
    flip_edges(&top, &bottom);

    draw_quad(x - 1.0f, top - 1.0f, x + w - 1.0f, bottom - 1.0f,
              t->u0, t->v0, t->u1, t->v1, argb);
}

/* The DirectDraw COLORFILL path: it writes the back buffer and does NOT go
 * through the 3D pipeline, so no blending and no combiner. A scissored clear
 * is the closest GL equivalent to a blit. */
void ezFillRect(int x, int y, int w, int h, unsigned int argb)
{
    float r, g, b, a;
    int top, height;
    double sx, sy;
    float fx0, fx1, fy0, fy1;

    if (ez2_oracle_on()) {
        /* the DirectDraw COLORFILL: a blit, recorded as type 0 with the
         * rectangle it was asked for, zero meaning the whole screen */
        int fw = w ? w : ez_canvas_w(), fh = h ? h : ez_canvas_h();
        float xy[8] = { (float)x, (float)(y + fh), (float)x, (float)y,
                        (float)(x + fw), (float)(y + fh), (float)(x + fw), (float)y };
        unsigned int c4[4] = { argb, argb, argb, argb };
        ez2_oracle_draw(0, 0, 0, -1, 0, 0, xy, 0, c4, 4);
    }

    /* A zero width or height is "the whole screen" (m40a6a0 substitutes
     * m_width/m_height), or the whole CANVAS under EZ_ANCHOR_CANVAS - which
     * is what a full-screen fill or a fade wants in 16:9. The rule is
     * resolved in ezanchor.c so both backends agree on it. */
    ez_fill_default_size(&w, &h);

    /* m40a6a0 mirrors about y = 480, one line off from drawRect's 479, and the
     * mirrored rectangle comes out inverted - see the SDL backend's note. */
    if (g_flipY) {
        int t2 = 480 - y, b2 = (480 - y) - h;
        if (t2 == b2)
            return;
        top = b2 < t2 ? b2 : t2;
        height = b2 < t2 ? t2 - b2 : b2 - t2;
    } else {
        top = y;
        height = h;
    }

    argb_floats(argb, &r, &g, &b, &a);
    sx = (double)g_out_w / ez_canvas_w();
    sy = (double)g_out_h / ez_canvas_h();

    /* The anchor, in canvas pixels, before the scissor's own scaling. */
    fx0 = ez_xf_x((float)x);
    fx1 = ez_xf_x((float)(x + w));
    fy0 = ez_xf_y((float)top);
    fy1 = ez_xf_y((float)(top + height));

    glEnable(GL_SCISSOR_TEST);
    /* GL's scissor origin is bottom-left. */
    glScissor(g_out_x + (int)(fx0 * sx),
              g_out_y + (g_target_open && g_target_flip
                         ? (int)(fy0 * sy)
                         : (int)(((float)ez_canvas_h() - fy1) * sy)),
              (int)((fx1 - fx0) * sx), (int)((fy1 - fy0) * sy));
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
    /* This function drives the scissor itself, so it restores whatever clip
     * was in force rather than simply turning the test off. */
    clip_apply();
}

/* A 3x5 bitmap font: digits, upper case and a few symbols.
 *
 * Deliberately minimal. drawTextf's real strings are CP949 Korean as well as
 * ASCII (src/testinput.cpp) and will need a real font with a real encoding;
 * this covers a HUD - numbers, a grade, a judgement name - and says so rather
 * than pretending to be that font. Unmapped characters draw nothing.
 *
 * Each glyph is 5 rows of 3 bits, top row first, bit 2 = leftmost column. */
static const unsigned char kFont[][5] = {
    {0,0,0,0,0},                         /* space */
    {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
    {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},
    {7,5,7,5,5}, {6,5,6,5,6}, {7,4,4,4,7}, {6,5,5,5,6}, {7,4,7,4,7},
    {7,4,7,4,4}, {7,4,5,5,7}, {5,5,7,5,5}, {7,2,2,2,7}, {1,1,1,5,7},
    {5,5,6,5,5}, {4,4,4,4,7}, {5,7,7,5,5}, {5,7,7,7,5}, {7,5,5,5,7},
    {7,5,7,4,4}, {7,5,5,7,1}, {7,5,6,5,5}, {7,4,7,1,7}, {7,2,2,2,2},
    {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5}, {5,5,7,2,2},
    {7,1,2,4,7},
    {0,2,0,2,0},                         /* : */
    {5,1,2,4,5},                         /* % */
    {0,0,7,0,0},                         /* - */
    {0,0,0,0,2},                         /* . */
    {1,1,2,4,4},                         /* / */
    {0,2,7,2,0}                          /* + */
};

static int glyph_index(int c)
{
    if (c == ' ')                return 0;
    if (c >= '0' && c <= '9')    return 1 + (c - '0');
    if (c >= 'A' && c <= 'Z')    return 11 + (c - 'A');
    if (c >= 'a' && c <= 'z')    return 11 + (c - 'a');
    switch (c) {
    case ':': return 37;
    case '%': return 38;
    case '-': return 39;
    case '.': return 40;
    case '/': return 41;
    case '+': return 42;
    default:  return -1;
    }
}

static int g_text_scale = 2;

void ezSetTextScale(int scale)
{
    g_text_scale = scale > 0 ? scale : 1;
}

int ezGetTextScale(void)
{
    return g_text_scale;
}

static EzTextDecode g_text_decode;
static void        *g_text_ctx;

void ezSetTextFont(EzTextDecode fn, void *ctx)
{
    g_text_decode = fn;
    g_text_ctx    = ctx;
}

void ezDrawText(int x, int y, const char *utf8, unsigned int argb)
{
    int px = x, s = g_text_scale;
    const char *p;

    if (!utf8)
        return;
    /* Text is drawn as untextured quads, so it needs the combiner in a state
     * where the diffuse colour reaches the framebuffer. */
    ezSetCombiner(0);
    ezBindTexture(0, 0);
    ezBindTexture(1, 0);

    /* An application-supplied font wins: it is the game's own, and it has the
     * characters this one does not. */
    if (g_text_decode) {
        const char *q = utf8;
        EzTextGlyph gl;

        while (g_text_decode(g_text_ctx, &q, &gl)) {
            int row, col;

            for (row = 0; gl.bits && row < gl.h; row++)
                for (col = 0; col < gl.w; col++)
                    if (gl.bits[row * gl.stride + (col >> 3)] &
                        (unsigned char)(1u << (col & 7)))
                        ezDrawRect((float)(px + col * s), (float)(y + row * s),
                                   (float)(px + col * s + s),
                                   (float)(y + row * s + s), argb);
            px += gl.advance * s;
        }
        return;
    }

    for (p = utf8; *p; p++) {
        int gi = glyph_index((unsigned char)*p);
        int row, col;

        if (gi >= 0) {
            for (row = 0; row < 5; row++)
                for (col = 0; col < 3; col++)
                    if (kFont[gi][row] & (1 << (2 - col)))
                        ezDrawRect((float)(px + col * s), (float)(y + row * s),
                                   (float)(px + col * s + s),
                                   (float)(y + row * s + s), argb);
        }
        px += 4 * s;
    }
}

/* The glyphs of `utf8` walked once: `plot` gets every lit pixel at scale 1
 * (null to measure only). Returns the width at scale 1; `*rows` the height. */
static int text_walk(const char *utf8, int *rows,
                     void (*plot)(void *ctx, int x, int y), void *ctx)
{
    int px = 0, h = 5;
    const char *p;

    if (g_text_decode) {
        const char *q = utf8;
        EzTextGlyph gl;

        while (g_text_decode(g_text_ctx, &q, &gl)) {
            int row, col;

            if (gl.h > h)
                h = gl.h;
            for (row = 0; plot && gl.bits && row < gl.h; row++)
                for (col = 0; col < gl.w; col++)
                    if (gl.bits[row * gl.stride + (col >> 3)] &
                        (unsigned char)(1u << (col & 7)))
                        plot(ctx, px + col, row);
            px += gl.advance;
        }
    } else {
        for (p = utf8; *p; p++) {
            int gi = glyph_index((unsigned char)*p), row, col;

            for (row = 0; plot && gi >= 0 && row < 5; row++)
                for (col = 0; col < 3; col++)
                    if (kFont[gi][row] & (1 << (2 - col)))
                        plot(ctx, px + col, row);
            px += 4;
        }
    }
    if (rows)
        *rows = h;
    return px;
}

typedef struct text_canvas {
    unsigned char *rgba;
    int w, h, s;
} text_canvas;

static void text_plot(void *ctx, int x, int y)
{
    text_canvas *c = (text_canvas *)ctx;
    int dx, dy;

    for (dy = 0; dy < c->s; dy++)
        for (dx = 0; dx < c->s; dx++) {
            int X = x * c->s + dx, Y = y * c->s + dy;

            if (X >= 0 && X < c->w && Y >= 0 && Y < c->h)
                memset(c->rgba + ((size_t)Y * (size_t)c->w + (size_t)X) * 4, 0xff, 4);
        }
}

EzTexture *ezTextTexture(const char *utf8, int *w, int *h)
{
    text_canvas c;
    EzTexture *t;
    int rows = 0, cols;

    if (!utf8 || !utf8[0])
        return 0;
    cols = text_walk(utf8, &rows, 0, 0);
    if (cols <= 0 || rows <= 0)
        return 0;
    c.s = g_text_scale;
    c.w = cols * c.s;
    c.h = rows * c.s;
    c.rgba = (unsigned char *)calloc((size_t)c.w * (size_t)c.h, 4);
    if (!c.rgba)
        return 0;
    text_walk(utf8, 0, text_plot, &c);
    t = ezTextureFromPixels(c.rgba, c.w, c.h);
    free(c.rgba);
    if (t && w) *w = c.w;
    if (t && h) *h = c.h;
    return t;
}

/* Every fourth pixel is plenty: this measures whether a frame is lit and
 * whether it changed, not what it contains. */
int ezFrameLuma(void)
{
    unsigned char *px;
    size_t i, n;
    unsigned long long sum = 0;
    unsigned long count = 0;

    if (g_out_w <= 0 || g_out_h <= 0)
        return -1;
    n = (size_t)g_out_w * (size_t)g_out_h * 4;
    px = (unsigned char *)malloc(n);
    if (px == 0)
        return -1;
    glReadPixels(g_out_x, g_out_y, g_out_w, g_out_h, GL_RGBA,
                 GL_UNSIGNED_BYTE, px);
    for (i = 0; i + 2 < n; i += 16) {
        sum += (299u * px[i] + 587u * px[i + 1] + 114u * px[i + 2]) / 1000u;
        count++;
    }
    free(px);
    return count ? (int)(sum / count) : -1;
}

unsigned char *ezScreenPixels(int *w, int *h)
{
    unsigned char *px, *out;
    size_t i, n, row;
    int y;

    n = (size_t)g_out_w * (size_t)g_out_h * 4;
    px = (unsigned char *)malloc(n);
    out = (unsigned char *)malloc(n);
    if (!px || !out) {
        free(px);
        free(out);
        return 0;
    }
    glReadPixels(g_out_x, g_out_y, g_out_w, g_out_h, GL_RGBA,
                 GL_UNSIGNED_BYTE, px);

    /* The swap chain ignores framebuffer alpha, so the WINDOW shows these
     * pixels opaque - but a translucent last draw (the fade rect) leaves
     * decayed alpha in the buffer, and a BMP that keeps it reads as a
     * washed-out frame in any alpha-aware viewer. A screenshot is of the
     * screen; force it opaque. */
    for (i = 3; i < n; i += 4)
        px[i] = 0xff;

    /* GL hands back bottom-up; flip into top-down rows - unless this is a
     * flipped offscreen pass, whose rows are top-down already. */
    row = (size_t)g_out_w * 4;
    for (y = 0; y < g_out_h; y++)
        memcpy(out + (size_t)y * row,
               px + (size_t)(g_target_open && g_target_flip ? y : g_out_h - 1 - y) * row, row);
    free(px);
    *w = g_out_w;
    *h = g_out_h;
    return out;
}

int ezScreenShot(const char *path)
{
    unsigned char *px;
    SDL_Surface *s;
    int ok, y, w, h;

    if (!(px = ezScreenPixels(&w, &h)))
        return 0;
    s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ABGR8888);
    if (!s) { free(px); return 0; }
    for (y = 0; y < h; y++)
        memcpy((unsigned char *)s->pixels + (size_t)y * (size_t)s->pitch,
               px + (size_t)y * (size_t)w * 4, (size_t)w * 4);
    free(px);

    ok = SDL_SaveBMP(s, path);
    SDL_DestroySurface(s);
    return ok;
}

/* ---- not yet implemented ------------------------------------------------ */
/* Each of these owes the address it replaces; see platform.h. */

void ezSetCamera(const float *eye3, const float *at3, const float *up3)
{ (void)eye3; (void)at3; (void)up3; }
void ezSetProjection(float n, float f, float fov) { (void)n; (void)f; (void)fov; }

/* Audio lives in gl_audio.c and input in gl_input.c. */

/* Reporting "no board" is COMPLETE, not a placeholder: the original already
 * gates all 24 port instructions on the flag at 0x4200f4. */
int  ezCabinetPresent(void)              { return 0; }
int  ezCabinetRead(int port)             { (void)port; return 0xff; }
void ezCabinetWrite(int port, int value) { (void)port; (void)value; }
