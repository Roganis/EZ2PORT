/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * gl21.h says what this is. The arithmetic is gl_platform.c's fragment shader,
 * line for line; tests/gl21_same.py holds the two to the same picture. */
#include "gl21.h"

#include <SDL3/SDL.h>
#include <string.h>

typedef struct {
    Gl21Stages st;
    GLuint     prog;                    /* 0 = it did not build */
    GLint      u_screen, u_ysign, u_clamp;
    float      screen[2], ysign, clamp[8];
} Program;

#define MAX_PROGRAMS 128
static Program  g_p[MAX_PROGRAMS];
static int      g_n;
static Program *g_now;                  /* the one bound, 0 = not known */
static GLuint   g_vs;

static const char *kVertex =
"#version 120\n"
"attribute vec2 aPos;\n"
"attribute vec4 aColor;\n"
"attribute vec2 aUV0;\n"
"attribute vec2 aUV1;\n"
"uniform vec2 uScreen;\n"
"uniform float uYSign;\n"
"varying vec4 vColor;\n"
"varying vec2 vUV0;\n"
"varying vec2 vUV1;\n"
"void main() {\n"
"    vec2 ndc = vec2(aPos.x / uScreen.x * 2.0 - 1.0,\n"
"                    uYSign * (1.0 - aPos.y / uScreen.y * 2.0));\n"
"    gl_Position = vec4(ndc, 0.0, 1.0);\n"
"    vColor = aColor;\n"
"    vUV0 = aUV0;\n"
"    vUV1 = aUV1;\n"
"}\n";

/* What the state means, and nothing more: a stage that is off, and all after
 * it, read alike whatever was left in them, or one picture's worth of recipes
 * would make a program for every order they came in. */
static Gl21Stages settled(const Gl21Stages *in)
{
    Gl21Stages st;
    int s;

    memset(&st, 0, sizeof st);          /* compared with memcmp */
    st.premul = in->premul != 0;
    for (s = 0; s < 2; s++) {
        st.color_op[s] = 1;
        st.alpha_op[s] = 1;
    }
    for (s = 0; s < 2 && in->color_op[s] != 1; s++) {
        st.color_op[s]   = in->color_op[s];
        st.color_arg1[s] = in->color_arg1[s];
        st.color_arg2[s] = in->color_arg2[s];
        st.alpha_op[s]   = in->alpha_op[s];
        if (in->alpha_op[s] != 1) {
            st.alpha_arg1[s] = in->alpha_arg1[s];
            st.alpha_arg2[s] = in->alpha_arg2[s];
        }
    }
    return st;
}

/* D3DTA: the source, ALPHAREPLICATE, then COMPLEMENT. */
static const char *arg_text(int arg, char *out, size_t cap)
{
    const char *base = (arg & 7) == 1 ? "current" : (arg & 7) == 2 ? "texc" : "vColor";

    SDL_snprintf(out, cap, "%s%s%s%s", (arg & 0x10) ? "(vec4(1.0) - " : "(",
                 (arg & 0x20) ? "vec4(" : "", base, (arg & 0x20) ? ".a))" : ")");
    return out;
}

/* D3DTOP on `a1` and `a2`, which are both vec3s or both floats. */
static const char *op_text(int op)
{
    switch (op) {
    case 3:  return "a2";
    case 4:  return "a1 * a2";
    case 5:  return "clamp(a1 * a2 * 2.0, 0.0, 1.0)";
    case 7:  return "clamp(a1 + a2, 0.0, 1.0)";
    case 8:  return "clamp(a1 + a2 - 0.5, 0.0, 1.0)";
    case 12: return "mix(a2, a1, vColor.a)";
    case 13: return "mix(a2, a1, texc.a)";
    default: return "a1";
    }
}

static void fragment_text(const Gl21Stages *st, char *out, size_t cap)
{
    char one[64], two[64], line[256];
    int s;

    SDL_strlcpy(out,
        "#version 120\n"
        "varying vec4 vColor;\n"
        "varying vec2 vUV0;\n"
        "varying vec2 vUV1;\n"
        "uniform sampler2D uTex0;\n"
        "uniform sampler2D uTex1;\n"
        "uniform vec4 uClamp[2];\n"
        "void main() {\n"
        "    vec4 current = vColor;\n", cap);
    for (s = 0; s < 2 && st->color_op[s] != 1; s++) {
        SDL_snprintf(line, sizeof line,
            "    {\n"
            "        vec4 texc = texture2D(uTex%d, clamp(vUV%d, uClamp[%d].xy, uClamp[%d].zw));\n"
            "        vec3 rgb;\n"
            "        float a = current.a;\n", s, s, s, s);
        SDL_strlcat(out, line, cap);
        if (s == 0)
            SDL_strlcat(out, "        if (texc.a <= 0.0) discard;\n", cap);
        if (st->premul)
            SDL_strlcat(out, "        texc.rgb *= texc.a;\n", cap);
        SDL_snprintf(line, sizeof line,
            "        { vec3 a1 = %s.rgb, a2 = %s.rgb; rgb = %s; }\n",
            arg_text(st->color_arg1[s], one, sizeof one),
            arg_text(st->color_arg2[s], two, sizeof two), op_text(st->color_op[s]));
        SDL_strlcat(out, line, cap);
        if (st->alpha_op[s] != 1) {
            SDL_snprintf(line, sizeof line,
                "        { float a1 = %s.a, a2 = %s.a; a = %s; }\n",
                arg_text(st->alpha_arg1[s], one, sizeof one),
                arg_text(st->alpha_arg2[s], two, sizeof two), op_text(st->alpha_op[s]));
            SDL_strlcat(out, line, cap);
        }
        SDL_strlcat(out, "        current = vec4(rgb, a);\n    }\n", cap);
    }
    SDL_strlcat(out, "    gl_FragColor = current;\n}\n", cap);
}

static GLuint compile(GLenum kind, const char *src)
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
        SDL_Log("ez2gl: 2.1 shader failed:\n%.*s\n%s", (int)n, log, src);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static void build(Program *p, const Gl21Stages *st)
{
    char text[4096];
    GLuint fs;
    GLint ok = 0;

    memset(p, 0, sizeof *p);
    p->st = *st;
    if (!g_vs && !(g_vs = compile(GL_VERTEX_SHADER, kVertex)))
        return;
    fragment_text(st, text, sizeof text);
    if (!(fs = compile(GL_FRAGMENT_SHADER, text)))
        return;
    p->prog = glCreateProgram();
    glAttachShader(p->prog, g_vs);
    glAttachShader(p->prog, fs);
    /* 3.3's `layout(location = n)`, said before the link */
    glBindAttribLocation(p->prog, 0, "aPos");
    glBindAttribLocation(p->prog, 1, "aColor");
    glBindAttribLocation(p->prog, 2, "aUV0");
    glBindAttribLocation(p->prog, 3, "aUV1");
    glLinkProgram(p->prog);
    glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
    glDeleteShader(fs);                 /* goes with the program */
    if (!ok) {
        char log[2048];
        GLsizei n = 0;

        glGetProgramInfoLog(p->prog, (GLsizei)sizeof log, &n, log);
        SDL_Log("ez2gl: 2.1 link failed:\n%.*s", (int)n, log);
        glDeleteProgram(p->prog);
        p->prog = 0;
        return;
    }
    glUseProgram(p->prog);
    p->u_screen = glGetUniformLocation(p->prog, "uScreen");
    p->u_ysign  = glGetUniformLocation(p->prog, "uYSign");
    p->u_clamp  = glGetUniformLocation(p->prog, "uClamp");
    glUniform1i(glGetUniformLocation(p->prog, "uTex0"), 0);
    glUniform1i(glGetUniformLocation(p->prog, "uTex1"), 1);
}

int gl21_use(const Gl21Stages *in, float screen_w, float screen_h,
             float ysign, const float *clamp)
{
    const Gl21Stages st = settled(in);
    Program *p = g_now;

    if (!p || memcmp(&p->st, &st, sizeof st) != 0) {
        int i;

        for (i = 0; i < g_n && memcmp(&g_p[i].st, &st, sizeof st) != 0; i++)
            ;
        p = &g_p[i < MAX_PROGRAMS ? i : MAX_PROGRAMS - 1];
        if (i == g_n) {
            if (i >= MAX_PROGRAMS) {    /* full: the last one makes room */
                if (p->prog)
                    glDeleteProgram(p->prog);
            } else {
                g_n++;
            }
            build(p, &st);
        }
        if (!p->prog)
            return 0;
        glUseProgram(p->prog);
        g_now = p;
    }
    if (p->screen[0] != screen_w || p->screen[1] != screen_h) {
        glUniform2f(p->u_screen, screen_w, screen_h);
        p->screen[0] = screen_w;
        p->screen[1] = screen_h;
    }
    if (p->ysign != ysign) {
        glUniform1f(p->u_ysign, ysign);
        p->ysign = ysign;
    }
    if (memcmp(p->clamp, clamp, sizeof p->clamp) != 0) {
        glUniform4fv(p->u_clamp, 2, clamp);
        memcpy(p->clamp, clamp, sizeof p->clamp);
    }
    return 1;
}

void gl21_forget(void) { g_now = 0; }
int  gl21_count(void)  { return g_n; }
