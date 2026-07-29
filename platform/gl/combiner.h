/* The sixteen fixed-function combiner recipes, transcribed from
 * KGraphics::m408130 @0x408130 (../../../src/kgraphics2.cpp, MATCHED).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * WHY THIS IS A TABLE OF WRITES AND NOT A TABLE OF STATES.
 *
 * D3D's texture stage state is PERSISTENT: SetTextureStageState changes one
 * field and leaves the rest alone. m408130's recipes exploit that - mode 3,
 * for example, never sets stage 0's ALPHAARG1, so whatever the last recipe put
 * there is still in force. Modelling each mode as a complete state block would
 * be a different program from the one the game runs.
 *
 * So this mirrors the original exactly: each mode is the ORDERED LIST OF CALLS
 * that mode makes, applied onto a state block that survives between draws.
 * Reading the two side by side, they are the same data.
 *
 * The enum values are the decomp's own (../../../include/icom.h).
 */
#ifndef EZ2_GL_COMBINER_H
#define EZ2_GL_COMBINER_H

/* D3DTEXTURESTAGESTATETYPE */
#define TSS_COLOROP        1
#define TSS_COLORARG1      2
#define TSS_COLORARG2      3
#define TSS_ALPHAOP        4
#define TSS_ALPHAARG1      5
#define TSS_ALPHAARG2      6
#define TSS_TEXCOORDINDEX 11

/* D3DTEXTUREOP */
#define OP_DISABLE            1
#define OP_SELECTARG1         2
#define OP_SELECTARG2         3
#define OP_MODULATE           4
#define OP_MODULATE2X         5
#define OP_ADD                7
#define OP_ADDSIGNED          8
#define OP_BLENDDIFFUSEALPHA 12
#define OP_BLENDTEXTUREALPHA 13

/* D3DTA_ argument selectors and their modifier bits */
#define TA_DIFFUSE        0
#define TA_CURRENT        1
#define TA_TEXTURE        2
#define TA_COMPLEMENT     0x10
#define TA_ALPHAREPLICATE 0x20

typedef struct CombinerWrite {
    unsigned char stage;
    unsigned char state;
    short         value;
} CombinerWrite;

/* One entry per mode; the writes are in the order the original makes them. */
typedef struct CombinerRecipe {
    const CombinerWrite *writes;
    int                  count;
} CombinerRecipe;

#define W(s, t, v) { (unsigned char)(s), (unsigned char)(t), (short)(v) }

static const CombinerWrite kMode0[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_MODULATE),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAARG1, TA_TEXTURE),
    W(0, TSS_ALPHAOP,   OP_MODULATE),
    W(0, TSS_ALPHAARG2, TA_DIFFUSE),
    W(1, TSS_COLOROP,   OP_DISABLE),
    W(1, TSS_ALPHAOP,   OP_DISABLE)
};

/* Modes 1 and 2 program the same thing - the original has one block for both. */
static const CombinerWrite kMode1[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_MODULATE),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAARG1, TA_TEXTURE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG1),
    W(1, TSS_COLOROP,   OP_DISABLE),
    W(1, TSS_ALPHAOP,   OP_DISABLE)
};

static const CombinerWrite kMode3[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_ADD),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG2),
    W(0, TSS_ALPHAARG2, TA_DIFFUSE),
    W(1, TSS_COLOROP,   OP_DISABLE),
    W(1, TSS_ALPHAOP,   OP_DISABLE)
};

static const CombinerWrite kMode4[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_BLENDTEXTUREALPHA),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG2),
    W(0, TSS_ALPHAARG2, TA_DIFFUSE),
    W(1, TSS_COLOROP,   OP_DISABLE),
    W(1, TSS_ALPHAOP,   OP_DISABLE)
};

static const CombinerWrite kMode5[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_MODULATE),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG2),
    W(0, TSS_ALPHAARG2, TA_DIFFUSE),
    W(1, TSS_TEXCOORDINDEX, 1),
    W(1, TSS_COLORARG1, TA_TEXTURE),
    W(1, TSS_COLOROP,   OP_MODULATE),
    W(1, TSS_COLORARG2, TA_CURRENT),
    W(1, TSS_ALPHAARG1, TA_TEXTURE),
    W(1, TSS_ALPHAOP,   OP_SELECTARG1)
};

static const CombinerWrite kMode6[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE | TA_COMPLEMENT),
    W(0, TSS_COLOROP,   OP_MODULATE),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG2),
    W(0, TSS_ALPHAARG2, TA_DIFFUSE),
    W(1, TSS_TEXCOORDINDEX, 1),
    W(1, TSS_COLORARG1, TA_TEXTURE | TA_COMPLEMENT),
    W(1, TSS_COLOROP,   OP_MODULATE),
    W(1, TSS_COLORARG2, TA_CURRENT),
    W(1, TSS_ALPHAARG1, TA_TEXTURE),
    W(1, TSS_ALPHAOP,   OP_SELECTARG1)
};

static const CombinerWrite kMode7[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_SELECTARG1),
    W(0, TSS_ALPHAARG1, TA_TEXTURE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG1),
    W(1, TSS_TEXCOORDINDEX, 1),
    W(1, TSS_COLORARG1, TA_TEXTURE | TA_ALPHAREPLICATE),
    W(1, TSS_COLOROP,   OP_MODULATE),
    W(1, TSS_COLORARG2, TA_CURRENT),
    W(1, TSS_ALPHAARG1, TA_TEXTURE),
    W(1, TSS_ALPHAOP,   OP_SELECTARG1)
};

static const CombinerWrite kMode8[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_MODULATE),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAARG1, TA_TEXTURE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG1),
    W(1, TSS_TEXCOORDINDEX, 1),
    W(1, TSS_COLORARG1, TA_TEXTURE),
    W(1, TSS_COLOROP,   OP_ADD),
    W(1, TSS_COLORARG2, TA_CURRENT),
    W(1, TSS_ALPHAARG1, TA_TEXTURE),
    W(1, TSS_ALPHAOP,   OP_SELECTARG1)
};

/* Modes 9..15 share stage 0 and differ only in stage 1's colour op. */
#define STAGE0_MODULATE_DIFFUSEALPHA \
    W(0, TSS_TEXCOORDINDEX, 0),      \
    W(0, TSS_COLORARG1, TA_TEXTURE), \
    W(0, TSS_COLOROP,   OP_MODULATE),\
    W(0, TSS_COLORARG2, TA_DIFFUSE), \
    W(0, TSS_ALPHAOP,   OP_SELECTARG2), \
    W(0, TSS_ALPHAARG2, TA_DIFFUSE)

#define STAGE1_TAIL(arg1, op)        \
    W(1, TSS_TEXCOORDINDEX, 1),      \
    W(1, TSS_COLORARG1, arg1),       \
    W(1, TSS_COLOROP,   op),         \
    W(1, TSS_COLORARG2, TA_CURRENT), \
    W(1, TSS_ALPHAARG1, TA_TEXTURE), \
    W(1, TSS_ALPHAOP,   OP_SELECTARG1)

static const CombinerWrite kMode9[]  = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE, OP_BLENDTEXTUREALPHA) };
static const CombinerWrite kMode10[] = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE, OP_BLENDDIFFUSEALPHA) };
static const CombinerWrite kMode11[] = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE, OP_ADD) };
static const CombinerWrite kMode12[] = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE | TA_COMPLEMENT, OP_ADD) };
static const CombinerWrite kMode14[] = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE, OP_MODULATE2X) };
static const CombinerWrite kMode15[] = { STAGE0_MODULATE_DIFFUSEALPHA,
    STAGE1_TAIL(TA_TEXTURE, OP_ADDSIGNED) };

/* 13 is the odd one out: its stage 0 ADDs and selects the texture's alpha. */
static const CombinerWrite kMode13[] = {
    W(0, TSS_TEXCOORDINDEX, 0),
    W(0, TSS_COLORARG1, TA_TEXTURE),
    W(0, TSS_COLOROP,   OP_ADD),
    W(0, TSS_COLORARG2, TA_DIFFUSE),
    W(0, TSS_ALPHAARG1, TA_TEXTURE),
    W(0, TSS_ALPHAOP,   OP_SELECTARG1),
    STAGE1_TAIL(TA_TEXTURE, OP_MODULATE)
};

#undef W
#undef STAGE0_MODULATE_DIFFUSEALPHA
#undef STAGE1_TAIL

#define RECIPE(a) { a, (int)(sizeof (a) / sizeof (a)[0]) }

static const CombinerRecipe kRecipes[16] = {
    RECIPE(kMode0),  RECIPE(kMode1),  RECIPE(kMode1),  RECIPE(kMode3),
    RECIPE(kMode4),  RECIPE(kMode5),  RECIPE(kMode6),  RECIPE(kMode7),
    RECIPE(kMode8),  RECIPE(kMode9),  RECIPE(kMode10), RECIPE(kMode11),
    RECIPE(kMode12), RECIPE(kMode13), RECIPE(kMode14), RECIPE(kMode15)
};

#undef RECIPE

#endif /* EZ2_GL_COMBINER_H */
