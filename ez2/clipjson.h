/* The JSON edit forms of `.str` and `.scr` (MODDING.md section 2.1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A theme author edits a clip or a scene as text and never sees the binary
 * layout: `ez2asset to-json` turns a file into JSON, the author edits it,
 * `ez2asset from-json` writes it back through the writers in str.h / scr.h.
 * The runtime format stays the original's (section 5, decision 3) - this is
 * an EDIT form, and what proves it is that every v148 `.str` and every SCR0
 * `.scr` in the library comes back BYTE-IDENTICAL through parse -> JSON ->
 * parse -> encode (tools/ez2roundtrip.c --json, ctest str_scr_json_roundtrip).
 *
 * ---- the .str form ---------------------------------------------------------
 *
 *   {
 *     "format": "str",
 *     "variant": "v148",
 *     "fps": 60,
 *     "frame_count": 300,
 *     "layers": [
 *       {
 *         "textures": ["title.bmp", "title2.bmp"],
 *         "keys": [
 *           {"framenum": 0, "frametype": 0, "pos": [320, 240],
 *            "uv0": [0, 0, 256, 256], "uv1": [0, 0, 256, 256],
 *            "quad": [-128, 128, 128, -128, -128, -128, 128, 128],
 *            "texture_id": 0, "anim_type": 0, "anim_delta": "inf",
 *            "rotation": 0, "color": [255, 255, 255, 255],
 *            "src_blend": 5, "dst_blend": 6, "stage_mode": 0}
 *         ]
 *       }
 *     ]
 *   }
 *
 * The field names are ez2_str_key's own, so str.h is the field guide (the uv
 * rect is [u, v, WIDTH, HEIGHT]; the quad is all four x then all four y;
 * rotation is 1024 per turn; colour is 0..255). `variant` is informational -
 * the writer writes v148 whatever it says (decision 4) - and defaults to
 * "v148" when absent. A VCMF clip additionally carries `subtype` and a
 * per-layer `rects` array (an entry is [x0, y0, x1, y1] or null - str.h's
 * ez2_str_rect); neither appears for an STRM clip, and a VCMF clip is still
 * unwritable. A key's numeric fields default to 0 when absent, so a hand-
 * written key need only name what it sets; an UNKNOWN field name is an error
 * (a misspelt "colour" must not silently become white).
 *
 * ---- the .scr form ---------------------------------------------------------
 *
 *   {
 *     "format": "scr",
 *     "head": [1, 1],
 *     "sections": [
 *       [
 *         {"tick": 0, "type": "loop", "name": "back"},
 *         {"tick": 600, "type": "flag", "name": "sun.bmp",
 *          "deco": [154, 153, 153, 62, 0, 0, 0, 0, ... 28 bytes ...]},
 *         {"tick": 1200, "type": "control"}
 *       ],
 *       [], [], [], [], [], [], [], [], []
 *     ]
 *   }
 *
 * Exactly TEN sections, each an array of records in playing order - section
 * i drives clip player i (scr.h). A record's `type` is the ez2_scr_rectype
 * name in lower case: "control", "clip", "loop", "flag", "cloth" (the number
 * 1..5 is accepted too). `name` is absent for a control record; `deco` is the
 * 28 parameter bytes of a flag/cloth record, kept as bytes for the reason
 * scr.h gives (the two types disagree on what the words are, and the last
 * word is uninitialised memory in 35 shipped records) - absent means zero.
 * `head` is the two words after the magic, {1, 1} when absent; `"vcqf": true`
 * marks a DJMAX scene. A headerless (EZ2DJ 1st) scene has no section
 * structure and no SCR0 form, so ez2_scr_to_json refuses it exactly as
 * ez2_scr_encode does.
 *
 * ---- floats ----------------------------------------------------------------
 *
 * A FLOAT IS WRITTEN AS THE SHORTEST DECIMAL THAT READS BACK TO THE SAME
 * BITS. The writer tries 1..9 significant digits and keeps the first that
 * does (0.1f is "0.1", 123456.79f is "123456.79", 0.00012f is "0.00012"), and
 * nine always suffice: a float32 has 24 bits of mantissa, so a 9-digit
 * decimal is within 5e-9 of it, while the nearest other float is at least
 * 3e-8 away - strtod's double is far closer to the decimal than that, so the
 * final (float) cast lands on the original. It is checked per value while
 * writing, never assumed, and tools/ez2roundtrip.c --json proves it over
 * every float in the library. THE NON-FINITE VALUES ARE STRINGS, because
 * JSON has no number for them and the library has 339,604 of them:
 *
 *     "inf", "-inf"        the two infinities (every still layer's anim_delta
 *                          is +inf - str.h's ez2_str_cell guard)
 *     "nan"                the NaN with bits 0xffc00000 - the x87 "indefinite"
 *                          the authoring tool's own arithmetic produced, in
 *                          15,893 of the library's 16,009 NaN fields
 *     "nan#0xHHHHHHHH"     any other NaN, by its bits (the other 116 are
 *                          0xffffffff - uninitialised memory)
 *     "0xHHHHHHHH"         accepted on read for any float at all, as the
 *                          escape hatch; the writer never needs it
 *
 * Integers are JSON integers. A record's tick is written SIGNED - the
 * engine's sequencer compares it against a signed frame counter (scr.h), so
 * -80 is the honest spelling of the u32 0xffffffb0 and reads back to the
 * same word; the binary reader is what folds such a tick to 0 on parse, not
 * this form. The head words are unsigned. */
#ifndef EZ2_CLIPJSON_H
#define EZ2_CLIPJSON_H

#include <stddef.h>

#include "scr.h"
#include "str.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Serialise. `*out` receives a malloc'd NUL-terminated text of `*n` bytes
 * (the NUL not counted) that the caller frees. Returns 0, or a negative
 * ez2_clipjson_err; the two refusals (a headerless scene) come back as
 * EZ2_CLIPJSON_ERR_UNWRITABLE. */
int ez2_str_to_json(const ez2_str *s, char **out, size_t *n);
int ez2_scr_to_json(const ez2_scr *s, char **out, size_t *n);

/* Deserialise `text` (need not be NUL-terminated) into a clip / scene that
 * the caller frees with ez2_str_free / ez2_scr_free on success. Returns 0,
 * or a negative ez2_clipjson_err - and on an error ez2_clipjson_detail()
 * says WHERE, in the document's own terms ("layers[2].keys[7].pos: 2 numbers
 * expected"), which is what a hand editor needs. */
int ez2_str_from_json(const char *text, size_t n, ez2_str *out);
int ez2_scr_from_json(const char *text, size_t n, ez2_scr *out);

/* Which form a document is, from its top-level "format" field: EZ2_CLIPJSON_STR,
 * EZ2_CLIPJSON_SCR, or EZ2_CLIPJSON_NONE for anything else (including a
 * document that does not parse). `ez2asset from-json` picks the output kind
 * by this rather than by the output name. */
typedef enum ez2_clipjson_kind {
    EZ2_CLIPJSON_NONE = 0,
    EZ2_CLIPJSON_STR,
    EZ2_CLIPJSON_SCR
} ez2_clipjson_kind;

ez2_clipjson_kind ez2_clipjson_probe(const char *text, size_t n);

enum ez2_clipjson_err {
    EZ2_CLIPJSON_OK          =  0,
    EZ2_CLIPJSON_ERR_SYNTAX  = -1,   /* not JSON - detail carries the parser's word */
    EZ2_CLIPJSON_ERR_FORMAT  = -2,   /* "format" is missing or names the other form */
    EZ2_CLIPJSON_ERR_SHAPE   = -3,   /* a field is missing, mistyped or unknown */
    EZ2_CLIPJSON_ERR_COUNT   = -4,   /* a count the binary reader would refuse */
    EZ2_CLIPJSON_ERR_MEM     = -5,
    EZ2_CLIPJSON_ERR_UNWRITABLE = -6 /* no JSON form: a headerless scene */
};

const char *ez2_clipjson_strerror(int err);

/* The last from_json error's location and reason, or "" - a static buffer,
 * overwritten by the next call (the tools are single-threaded). */
const char *ez2_clipjson_detail(void);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_CLIPJSON_H */
