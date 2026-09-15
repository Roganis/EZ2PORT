/* The JSON edit forms of `.str` and `.scr` - see clipjson.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Reading goes through json.c's tree parser. Writing does not go through a
 * tree: json.c has no writer, and the natural one - build an ez2_json tree,
 * serialise it - would need public node constructors and a second walk for
 * nothing a straight emitter into a growable buffer does not give. The
 * emitter is private to this file; nothing else in the port writes JSON.
 */
#include "clipjson.h"
#include "json.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *ez2_clipjson_strerror(int err)
{
    switch (err) {
    case EZ2_CLIPJSON_OK:         return "ok";
    case EZ2_CLIPJSON_ERR_SYNTAX: return "not JSON";
    case EZ2_CLIPJSON_ERR_FORMAT: return "\"format\" is missing or names another form";
    case EZ2_CLIPJSON_ERR_SHAPE:  return "a field is missing, mistyped or unknown";
    case EZ2_CLIPJSON_ERR_COUNT:  return "a count the binary reader would refuse";
    case EZ2_CLIPJSON_ERR_MEM:    return "out of memory";
    case EZ2_CLIPJSON_ERR_UNWRITABLE: return "no JSON form for this scene";
    default:                      return "unknown error";
    }
}

static char g_detail[256];

const char *ez2_clipjson_detail(void)
{
    return g_detail;
}

/* Record where and why, and hand the code back so a failing check reads
 * `return fail(ERR, "%s: ...", where)`. */
static int fail(int err, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(g_detail, sizeof g_detail, fmt, ap);
    va_end(ap);
    return err;
}

/* ---- floats, both ways ---------------------------------------------------- */

static unsigned bits_of(float f)
{
    unsigned u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static float float_of(unsigned u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

/* The x87 "indefinite" NaN, which is what the authoring tool's own float
 * arithmetic left in 15,893 of the library's 16,009 NaN fields. It is the
 * one NaN with a short name; every other pattern spells its bits out. */
#define NAN_INDEFINITE 0xffc00000u

/* A float's text: a JSON number for a finite value, a quoted string for the
 * rest (clipjson.h). `buf` needs 24 bytes.
 *
 * THE SHORTEST DECIMAL THAT READS BACK TO THE SAME BITS - tried, not
 * assumed: each candidate is pushed back through strtod and a (float) cast,
 * which is exactly the path the reader takes, and the first whose bits agree
 * is kept. Nine digits always suffice for a float32 (clipjson.h says why);
 * the bit-string fallback after the loop is unreachable in theory and is
 * there so that identity can never depend on the theory. */
static void fmt_float(char *buf, float f)
{
    unsigned u = bits_of(f);
    int prec;

    if (isnan(f)) {
        if (u == NAN_INDEFINITE)
            strcpy(buf, "\"nan\"");
        else
            sprintf(buf, "\"nan#0x%08x\"", u);
        return;
    }
    if (isinf(f)) {
        strcpy(buf, f > 0 ? "\"inf\"" : "\"-inf\"");
        return;
    }
    /* An integral value prints as an integer, not as %g's "3e+02": %.0f of a
     * float below 1e9 is at most ten digits and exact. -0.0f prints "-0",
     * which strtod reads back with its sign. */
    if (f == floorf(f) && fabsf(f) < 1e9f) {
        sprintf(buf, "%.0f", (double)f);
        if (bits_of((float)strtod(buf, 0)) == u)
            return;
    }
    for (prec = 1; prec <= 9; prec++) {
        sprintf(buf, "%.*g", prec, (double)f);
        if (bits_of((float)strtod(buf, 0)) == u)
            return;
    }
    sprintf(buf, "\"0x%08x\"", u);
}

/* The inverse: a NUMBER node, or a STRING node in one of the forms above.
 * Returns 1, or 0 for a string it does not understand. */
static int read_float(const ez2_json *v, float *out)
{
    const char *s;

    if (v == 0)
        return 0;
    if (v->type == EZ2_JSON_NUMBER) {
        *out = (float)v->number;
        return 1;
    }
    if (v->type != EZ2_JSON_STRING || v->string == 0)
        return 0;
    s = v->string;
    if (strcmp(s, "inf") == 0)  { *out = float_of(0x7f800000u); return 1; }
    if (strcmp(s, "-inf") == 0) { *out = float_of(0xff800000u); return 1; }
    if (strcmp(s, "nan") == 0)  { *out = float_of(NAN_INDEFINITE); return 1; }
    if (strncmp(s, "nan#", 4) == 0)
        s += 4;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && strlen(s) == 10) {
        char *end;
        unsigned long u = strtoul(s + 2, &end, 16);
        if (*end == 0) {
            *out = float_of((unsigned)u);
            return 1;
        }
    }
    return 0;
}

/* ---- the emitter ---------------------------------------------------------- */

typedef struct Out {
    char  *p;
    size_t n, cap;
    int    oom;
} Out;

static void put(Out *o, const char *s, size_t len)
{
    if (o->oom)
        return;
    if (o->n + len + 1 > o->cap) {
        size_t cap = o->cap ? o->cap : 4096;
        char *bigger;
        while (o->n + len + 1 > cap)
            cap *= 2;
        bigger = (char *)realloc(o->p, cap);
        if (bigger == 0) {
            o->oom = 1;
            return;
        }
        o->p = bigger;
        o->cap = cap;
    }
    memcpy(o->p + o->n, s, len);
    o->n += len;
    o->p[o->n] = 0;
}

static void puts_(Out *o, const char *s)
{
    put(o, s, strlen(s));
}

static void putf(Out *o, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    int k;

    va_start(ap, fmt);
    k = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (k < 0)
        return;
    if ((size_t)k >= sizeof buf)
        k = (int)sizeof buf - 1;      /* nothing here formats that long */
    put(o, buf, (size_t)k);
}

/* A quoted string. The names in the library are plain ASCII with no
 * control characters (both formats, all files, swept 2026-09-15), so only
 * the two JSON escapes and the control range are handled; a byte above 0x7f
 * passes through untouched, because json.c's reader keeps such a byte
 * verbatim and a \u escape would come back as UTF-8, two bytes for one. */
static void put_string(Out *o, const char *s)
{
    put(o, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            char e[2] = { '\\', (char)c };
            put(o, e, 2);
        } else if (c < 0x20) {
            putf(o, "\\u%04x", c);
        } else {
            put(o, s, 1);
        }
    }
    put(o, "\"", 1);
}

static void put_float(Out *o, float f)
{
    char buf[24];
    fmt_float(buf, f);
    puts_(o, buf);
}

static void put_floats(Out *o, const float *v, int count)
{
    int i;
    put(o, "[", 1);
    for (i = 0; i < count; i++) {
        if (i)
            put(o, ", ", 2);
        put_float(o, v[i]);
    }
    put(o, "]", 1);
}

static int finish(Out *o, char **out, size_t *n)
{
    if (o->oom || o->p == 0) {
        free(o->p);
        return EZ2_CLIPJSON_ERR_MEM;
    }
    *out = o->p;
    *n = o->n;
    return EZ2_CLIPJSON_OK;
}

/* ---- .str -> JSON ----------------------------------------------------------- */

/* One keyframe on one line, every field named as ez2_str_key names it. A key
 * has fourteen fields; a clip has up to thousands of keys; one line each is
 * what keeps a diff of an edit readable. */
static void put_key(Out *o, const ez2_str_key *k)
{
    puts_(o, "        {");
    putf(o, "\"framenum\": %d, \"frametype\": %d, \"pos\": ", k->framenum, k->frametype);
    put_floats(o, k->pos, 2);
    puts_(o, ", \"uv0\": ");
    put_floats(o, k->uv0, 4);
    puts_(o, ", \"uv1\": ");
    put_floats(o, k->uv1, 4);
    puts_(o, ", \"quad\": ");
    put_floats(o, k->quad, 8);
    puts_(o, ", \"texture_id\": ");
    put_float(o, k->texture_id);
    putf(o, ", \"anim_type\": %d, \"anim_delta\": ", k->anim_type);
    put_float(o, k->anim_delta);
    puts_(o, ", \"rotation\": ");
    put_float(o, k->rotation);
    puts_(o, ", \"color\": ");
    put_floats(o, k->color, 4);
    putf(o, ", \"src_blend\": %d, \"dst_blend\": %d, \"stage_mode\": %d}",
         k->src_blend, k->dst_blend, k->stage_mode);
}

int ez2_str_to_json(const ez2_str *s, char **out, size_t *n)
{
    Out o;
    int i, j;

    if (s == 0 || out == 0 || n == 0)
        return EZ2_CLIPJSON_ERR_SHAPE;
    if (s->layer_count < 0 || (s->layer_count > 0 && s->layers == 0))
        return EZ2_CLIPJSON_ERR_COUNT;
    memset(&o, 0, sizeof o);

    puts_(&o, "{\n  \"format\": \"str\",\n");
    putf(&o, "  \"variant\": \"%s\",\n", ez2_str_variant_name(s->variant));
    putf(&o, "  \"fps\": %d,\n  \"frame_count\": %d,\n", s->fps, s->frame_count);
    if (s->variant == EZ2_STR_VCMF)
        putf(&o, "  \"subtype\": %d,\n", s->subtype);
    puts_(&o, "  \"layers\": [");
    for (i = 0; i < s->layer_count; i++) {
        const ez2_str_layer *L = &s->layers[i];
        int any_rect = 0;

        if (L->texture_count < 0 || L->key_count < 0 ||
            (L->texture_count && L->textures == 0) || (L->key_count && L->keys == 0)) {
            free(o.p);
            return EZ2_CLIPJSON_ERR_COUNT;
        }
        puts_(&o, i ? ",\n    {\n" : "\n    {\n");
        puts_(&o, "      \"textures\": [");
        for (j = 0; j < L->texture_count; j++) {
            if (j)
                put(&o, ", ", 2);
            put_string(&o, L->textures[j]);
            if (L->rects && L->rects[j].valid)
                any_rect = 1;
        }
        puts_(&o, "],\n");
        /* a VCMF layer's per-cell sub-rects (str.h) - only when one is set,
         * so an STRM clip never shows a field its format does not have */
        if (any_rect) {
            puts_(&o, "      \"rects\": [");
            for (j = 0; j < L->texture_count; j++) {
                const ez2_str_rect *r = &L->rects[j];
                if (j)
                    put(&o, ", ", 2);
                if (r->valid)
                    putf(&o, "[%d, %d, %d, %d]", r->x0, r->y0, r->x1, r->y1);
                else
                    puts_(&o, "null");
            }
            puts_(&o, "],\n");
        }
        puts_(&o, "      \"keys\": [");
        for (j = 0; j < L->key_count; j++) {
            puts_(&o, j ? ",\n" : "\n");
            put_key(&o, &L->keys[j]);
        }
        puts_(&o, L->key_count ? "\n      ]\n    }" : "]\n    }");
    }
    puts_(&o, s->layer_count ? "\n  ]\n}\n" : "]\n}\n");
    return finish(&o, out, n);
}

/* ---- .scr -> JSON ----------------------------------------------------------- */

/* The ez2_scr_rectype names, lower case, indexed by the type number. */
static const char *const rectype_name[6] = {
    0, "control", "clip", "loop", "flag", "cloth"
};

int ez2_scr_to_json(const ez2_scr *s, char **out, size_t *n)
{
    Out o;
    int i, sec;

    if (s == 0 || out == 0 || n == 0)
        return EZ2_CLIPJSON_ERR_SHAPE;
    /* the same refusal as ez2_scr_encode, for the same reason: a headerless
     * scene's events were found by scanning for names and carry no section,
     * and "grouped by section" is the whole shape of this form */
    if (!s->has_magic && !s->is_vcqf)
        return EZ2_CLIPJSON_ERR_UNWRITABLE;
    if (s->count < 0 || (s->count > 0 && s->events == 0))
        return EZ2_CLIPJSON_ERR_COUNT;
    for (i = 0; i < s->count; i++)
        if (s->events[i].section < 0 || s->events[i].section >= EZ2_SCR_SECTIONS)
            return EZ2_CLIPJSON_ERR_UNWRITABLE;
    memset(&o, 0, sizeof o);

    puts_(&o, "{\n  \"format\": \"scr\",\n");
    if (s->is_vcqf)
        puts_(&o, "  \"vcqf\": true,\n");
    putf(&o, "  \"head\": [%u, %u],\n", s->head[0], s->head[1]);
    puts_(&o, "  \"sections\": [\n");
    /* ten passes, one per section, as the encoder walks: the events of a
     * parsed file are already in that order, and a scene built in memory
     * need not be */
    for (sec = 0; sec < EZ2_SCR_SECTIONS; sec++) {
        int first = 1;

        puts_(&o, "    [");
        for (i = 0; i < s->count; i++) {
            const ez2_scr_event *e = &s->events[i];
            int k;

            if (e->section != sec)
                continue;
            puts_(&o, first ? "\n      {" : ",\n      {");
            first = 0;
            /* signed: the engine's sequencer compares a signed frame counter
             * against it (scr.h), so -80 is what a tick before zero means,
             * and 4294967216 is not */
            putf(&o, "\"tick\": %d, \"type\": ", (int)e->tick);
            if (e->type >= 1 && e->type <= 5)
                putf(&o, "\"%s\"", rectype_name[e->type]);
            else
                putf(&o, "%u", e->type);   /* the encoder will refuse it, by name */
            if (e->type != EZ2_SCR_CONTROL) {
                puts_(&o, ", \"name\": ");
                put_string(&o, e->name);
            }
            if (EZ2_SCR_IS_BMP(e->type)) {
                puts_(&o, ", \"deco\": [");
                for (k = 0; k < (int)sizeof e->deco; k++)
                    putf(&o, k ? ", %u" : "%u", e->deco[k]);
                put(&o, "]", 1);
            }
            put(&o, "}", 1);
        }
        puts_(&o, first ? "]" : "\n    ]");
        puts_(&o, sec + 1 < EZ2_SCR_SECTIONS ? ",\n" : "\n");
    }
    puts_(&o, "  ]\n}\n");
    return finish(&o, out, n);
}

/* ---- JSON -> the structs: the field readers --------------------------------- */

/* Every reader takes `where`, the document path of the object it is in, and
 * spells the failing field out in full for ez2_clipjson_detail. */

/* Are all of `obj`'s member names in `allowed` (NULL-terminated)? A misspelt
 * field is an error, not a silently defaulted one. */
static int check_keys(const ez2_json *obj, const char *where,
                      const char *const *allowed)
{
    const ez2_json *m;

    for (m = obj->first; m; m = m->next) {
        const char *const *a;
        for (a = allowed; *a; a++)
            if (m->key && strcmp(m->key, *a) == 0)
                break;
        if (*a == 0)
            return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: unknown field \"%s\"",
                        where, m->key ? m->key : "?");
    }
    return EZ2_CLIPJSON_OK;
}

/* An integer field: absent is 0; present must be an integral number that
 * fits a 32-bit word, signed or unsigned - the binary fields are u32 read as
 * int, so 4294967295 and -1 are the same file byte for byte. */
static int get_int(const ez2_json *obj, const char *key, const char *where,
                   int *out)
{
    const ez2_json *m = ez2_json_get(obj, key);
    double v;

    *out = 0;
    if (m == 0)
        return EZ2_CLIPJSON_OK;
    if (m->type != EZ2_JSON_NUMBER)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.%s: a number expected", where, key);
    v = m->number;
    if (v != floor(v) || v < -2147483648.0 || v > 4294967295.0)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.%s: an integer expected", where, key);
    *out = v < 0 ? (int)v : (int)(unsigned)v;
    return EZ2_CLIPJSON_OK;
}

static int get_u32(const ez2_json *obj, const char *key, const char *where,
                   unsigned *out)
{
    int v, rc = get_int(obj, key, where, &v);
    *out = (unsigned)v;
    return rc;
}

/* A float field: absent is 0; present is a number or one of the strings. */
static int get_float(const ez2_json *obj, const char *key, const char *where,
                     float *out)
{
    const ez2_json *m = ez2_json_get(obj, key);

    *out = 0.0f;
    if (m == 0)
        return EZ2_CLIPJSON_OK;
    if (!read_float(m, out))
        return fail(EZ2_CLIPJSON_ERR_SHAPE,
                    "%s.%s: a number, \"inf\", \"-inf\", \"nan\" or \"nan#0x...\" expected",
                    where, key);
    return EZ2_CLIPJSON_OK;
}

/* An array of exactly `count` floats: absent is all zero. */
static int get_floats(const ez2_json *obj, const char *key, const char *where,
                      float *out, int count)
{
    const ez2_json *m = ez2_json_get(obj, key), *e;
    int i;

    memset(out, 0, (size_t)count * sizeof *out);
    if (m == 0)
        return EZ2_CLIPJSON_OK;
    if (m->type != EZ2_JSON_ARRAY || m->count != count)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.%s: %d numbers expected",
                    where, key, count);
    for (i = 0, e = m->first; e; e = e->next, i++)
        if (!read_float(e, &out[i]))
            return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.%s[%d]: a number expected",
                        where, key, i);
    return EZ2_CLIPJSON_OK;
}

/* A bounded copy into a fixed name field. The binary reader forces a NUL at
 * [127], so a longer name would not survive the writer either. */
static int get_name(const ez2_json *v, const char *where, char *out, size_t cap)
{
    const char *s = ez2_json_text(v);

    if (s == 0)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: a string expected", where);
    if (strlen(s) >= cap)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: a name is at most %d characters",
                    where, (int)cap - 1);
    strcpy(out, s);
    return EZ2_CLIPJSON_OK;
}

/* Parse and confirm the top-level "format"; `*root` is the caller's to free. */
static int parse_root(const char *text, size_t n, const char *want, ez2_json **root)
{
    const char *err = 0, *fmt;

    g_detail[0] = 0;
    *root = ez2_json_parse(text, n, &err);
    if (*root == 0)
        return fail(EZ2_CLIPJSON_ERR_SYNTAX, "%s", err ? err : "parse error");
    if ((*root)->type != EZ2_JSON_OBJECT)
        return fail(EZ2_CLIPJSON_ERR_FORMAT, "the document is not an object");
    fmt = ez2_json_str(*root, "format", 0);
    if (fmt == 0)
        return fail(EZ2_CLIPJSON_ERR_FORMAT, "no \"format\" field");
    if (strcmp(fmt, want) != 0)
        return fail(EZ2_CLIPJSON_ERR_FORMAT, "\"format\" is \"%s\", not \"%s\"", fmt, want);
    return EZ2_CLIPJSON_OK;
}

ez2_clipjson_kind ez2_clipjson_probe(const char *text, size_t n)
{
    ez2_json *root = ez2_json_parse(text, n, 0);
    const char *fmt = ez2_json_str(root, "format", "");
    ez2_clipjson_kind k = strcmp(fmt, "str") == 0 ? EZ2_CLIPJSON_STR
                        : strcmp(fmt, "scr") == 0 ? EZ2_CLIPJSON_SCR
                        : EZ2_CLIPJSON_NONE;

    ez2_json_free(root);
    return k;
}

/* ---- JSON -> .str ----------------------------------------------------------- */

static const char *const str_keys[] = {
    "format", "variant", "fps", "frame_count", "subtype", "layers", 0
};
static const char *const layer_keys[] = { "textures", "rects", "keys", 0 };
static const char *const key_keys[] = {
    "framenum", "frametype", "pos", "uv0", "uv1", "quad", "texture_id",
    "anim_type", "anim_delta", "rotation", "color", "src_blend", "dst_blend",
    "stage_mode", 0
};

static int read_key(const ez2_json *obj, const char *where, ez2_str_key *k)
{
    int rc;

    if (obj->type != EZ2_JSON_OBJECT)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: an object expected", where);
    if ((rc = check_keys(obj, where, key_keys)) != 0) return rc;
    if ((rc = get_int(obj, "framenum", where, &k->framenum)) != 0) return rc;
    if ((rc = get_int(obj, "frametype", where, &k->frametype)) != 0) return rc;
    if ((rc = get_floats(obj, "pos", where, k->pos, 2)) != 0) return rc;
    if ((rc = get_floats(obj, "uv0", where, k->uv0, 4)) != 0) return rc;
    if ((rc = get_floats(obj, "uv1", where, k->uv1, 4)) != 0) return rc;
    if ((rc = get_floats(obj, "quad", where, k->quad, 8)) != 0) return rc;
    if ((rc = get_float(obj, "texture_id", where, &k->texture_id)) != 0) return rc;
    if ((rc = get_int(obj, "anim_type", where, &k->anim_type)) != 0) return rc;
    if ((rc = get_float(obj, "anim_delta", where, &k->anim_delta)) != 0) return rc;
    if ((rc = get_float(obj, "rotation", where, &k->rotation)) != 0) return rc;
    if ((rc = get_floats(obj, "color", where, k->color, 4)) != 0) return rc;
    if ((rc = get_int(obj, "src_blend", where, &k->src_blend)) != 0) return rc;
    if ((rc = get_int(obj, "dst_blend", where, &k->dst_blend)) != 0) return rc;
    if ((rc = get_int(obj, "stage_mode", where, &k->stage_mode)) != 0) return rc;
    return EZ2_CLIPJSON_OK;
}

static int read_layer(const ez2_json *obj, int index, ez2_str_layer *L)
{
    const ez2_json *tex, *rects, *keys, *e;
    char where[64];
    int rc, j;

    snprintf(where, sizeof where, "layers[%d]", index);
    if (obj->type != EZ2_JSON_OBJECT)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: an object expected", where);
    if ((rc = check_keys(obj, where, layer_keys)) != 0)
        return rc;

    tex = ez2_json_get(obj, "textures");
    if (tex == 0 || tex->type != EZ2_JSON_ARRAY)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.textures: an array expected", where);
    /* the binary reader's own limits (str.c), so what this builds encodes */
    if (tex->count > 4096)
        return fail(EZ2_CLIPJSON_ERR_COUNT, "%s.textures: more than 4096", where);
    L->texture_count = tex->count;
    if (tex->count) {
        L->textures = (char (*)[EZ2_STR_NAME])calloc((size_t)tex->count, EZ2_STR_NAME);
        L->rects = (ez2_str_rect *)calloc((size_t)tex->count, sizeof *L->rects);
        if (L->textures == 0 || L->rects == 0)
            return EZ2_CLIPJSON_ERR_MEM;
    }
    for (j = 0, e = tex->first; e; e = e->next, j++) {
        char w2[80];
        snprintf(w2, sizeof w2, "%s.textures[%d]", where, j);
        if ((rc = get_name(e, w2, L->textures[j], EZ2_STR_NAME)) != 0)
            return rc;
    }

    rects = ez2_json_get(obj, "rects");
    if (rects) {
        if (rects->type != EZ2_JSON_ARRAY || rects->count != tex->count)
            return fail(EZ2_CLIPJSON_ERR_SHAPE,
                        "%s.rects: one entry per texture expected", where);
        for (j = 0, e = rects->first; e; e = e->next, j++) {
            ez2_str_rect *r = &L->rects[j];
            const ez2_json *c;
            int v[4], k;

            if (e->type == EZ2_JSON_NULL)
                continue;
            if (e->type != EZ2_JSON_ARRAY || e->count != 4)
                return fail(EZ2_CLIPJSON_ERR_SHAPE,
                            "%s.rects[%d]: [x0, y0, x1, y1] or null expected", where, j);
            for (k = 0, c = e->first; c; c = c->next, k++) {
                if (c->type != EZ2_JSON_NUMBER || c->number != floor(c->number))
                    return fail(EZ2_CLIPJSON_ERR_SHAPE,
                                "%s.rects[%d][%d]: an integer expected", where, j, k);
                v[k] = (int)c->number;
            }
            r->valid = 1;
            r->x0 = v[0]; r->y0 = v[1]; r->x1 = v[2]; r->y1 = v[3];
        }
    }

    keys = ez2_json_get(obj, "keys");
    if (keys == 0 || keys->type != EZ2_JSON_ARRAY)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.keys: an array expected", where);
    if (keys->count > 1000000)
        return fail(EZ2_CLIPJSON_ERR_COUNT, "%s.keys: more than 1000000", where);
    L->key_count = keys->count;
    if (keys->count) {
        L->keys = (ez2_str_key *)calloc((size_t)keys->count, sizeof *L->keys);
        if (L->keys == 0)
            return EZ2_CLIPJSON_ERR_MEM;
    }
    for (j = 0, e = keys->first; e; e = e->next, j++) {
        char w2[80];
        snprintf(w2, sizeof w2, "%s.keys[%d]", where, j);
        if ((rc = read_key(e, w2, &L->keys[j])) != 0)
            return rc;
    }
    return EZ2_CLIPJSON_OK;
}

int ez2_str_from_json(const char *text, size_t n, ez2_str *out)
{
    ez2_json *root;
    const ez2_json *layers, *e;
    const char *variant;
    int rc, i;

    if (out == 0)
        return EZ2_CLIPJSON_ERR_SHAPE;
    memset(out, 0, sizeof *out);
    rc = parse_root(text, n, "str", &root);
    if (rc != 0)
        goto done;
    if ((rc = check_keys(root, "the clip", str_keys)) != 0)
        goto done;

    variant = ez2_json_str(root, "variant", "v148");
    if (strcmp(variant, "v148") == 0)        out->variant = EZ2_STR_V148;
    else if (strcmp(variant, "ascii") == 0)  out->variant = EZ2_STR_ASCII;
    else if (strcmp(variant, "legacy") == 0) out->variant = EZ2_STR_LEGACY;
    else if (strcmp(variant, "vcmf") == 0)   out->variant = EZ2_STR_VCMF;
    else {
        rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "variant: \"%s\" is not one", variant);
        goto done;
    }
    if ((rc = get_int(root, "fps", "the clip", &out->fps)) != 0) goto done;
    if ((rc = get_int(root, "frame_count", "the clip", &out->frame_count)) != 0) goto done;
    if ((rc = get_int(root, "subtype", "the clip", &out->subtype)) != 0) goto done;

    layers = ez2_json_get(root, "layers");
    if (layers == 0 || layers->type != EZ2_JSON_ARRAY) {
        rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "layers: an array expected");
        goto done;
    }
    if (layers->count > 4096) {
        rc = fail(EZ2_CLIPJSON_ERR_COUNT, "layers: more than 4096");
        goto done;
    }
    /* calloc'd, so ez2_str_free is safe on a half-built clip: every pointer
     * it would free is null until the layer that owns it is read */
    if (layers->count) {
        out->layers = (ez2_str_layer *)calloc((size_t)layers->count, sizeof *out->layers);
        if (out->layers == 0) {
            rc = EZ2_CLIPJSON_ERR_MEM;
            goto done;
        }
    }
    out->layer_count = layers->count;
    for (i = 0, e = layers->first; e; e = e->next, i++)
        if ((rc = read_layer(e, i, &out->layers[i])) != 0)
            goto done;

done:
    ez2_json_free(root);
    if (rc != 0) {
        if (rc == EZ2_CLIPJSON_ERR_MEM)
            fail(rc, "out of memory");
        ez2_str_free(out);
    }
    return rc;
}

/* ---- JSON -> .scr ----------------------------------------------------------- */

static const char *const scr_keys[] = { "format", "vcqf", "head", "sections", 0 };
static const char *const event_keys[] = { "tick", "type", "name", "deco", 0 };

static int read_event(const ez2_json *obj, int sec, int index, ez2_scr_event *ev)
{
    const ez2_json *t, *d;
    char where[64];
    int rc, k;

    snprintf(where, sizeof where, "sections[%d][%d]", sec, index);
    if (obj->type != EZ2_JSON_OBJECT)
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s: an object expected", where);
    if ((rc = check_keys(obj, where, event_keys)) != 0)
        return rc;
    ev->section = sec;
    /* not clamped: a negative tick is the u32 the engine reads as "due at
     * once", and it is the binary READER's job to fold it (scr.c does, so a
     * parsed file never carries one and identity is unaffected either way) */
    if ((rc = get_u32(obj, "tick", where, &ev->tick)) != 0)
        return rc;

    t = ez2_json_get(obj, "type");
    if (t && t->type == EZ2_JSON_STRING) {
        for (k = 1; k <= 5; k++)
            if (strcmp(t->string, rectype_name[k]) == 0)
                break;
        if (k > 5)
            return fail(EZ2_CLIPJSON_ERR_SHAPE,
                        "%s.type: \"control\", \"clip\", \"loop\", \"flag\" or \"cloth\" expected",
                        where);
        ev->type = (unsigned)k;
    } else if (t && t->type == EZ2_JSON_NUMBER && t->number == floor(t->number) &&
               t->number >= 0 && t->number <= 4294967295.0) {
        ev->type = (unsigned)t->number;
    } else {
        return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.type: a record type expected", where);
    }

    t = ez2_json_get(obj, "name");
    if (t) {
        char w2[80];
        snprintf(w2, sizeof w2, "%s.name", where);
        if ((rc = get_name(t, w2, ev->name, EZ2_SCR_NAME)) != 0)
            return rc;
    }

    d = ez2_json_get(obj, "deco");
    if (d) {
        const ez2_json *c;
        if (d->type != EZ2_JSON_ARRAY || d->count != (int)sizeof ev->deco)
            return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.deco: %d bytes expected",
                        where, (int)sizeof ev->deco);
        for (k = 0, c = d->first; c; c = c->next, k++) {
            if (c->type != EZ2_JSON_NUMBER || c->number != floor(c->number) ||
                c->number < 0 || c->number > 255)
                return fail(EZ2_CLIPJSON_ERR_SHAPE, "%s.deco[%d]: a byte expected",
                            where, k);
            ev->deco[k] = (unsigned char)c->number;
        }
    }
    return EZ2_CLIPJSON_OK;
}

int ez2_scr_from_json(const char *text, size_t n, ez2_scr *out)
{
    ez2_json *root;
    const ez2_json *sections, *head, *s;
    int rc, sec, total = 0;

    if (out == 0)
        return EZ2_CLIPJSON_ERR_SHAPE;
    memset(out, 0, sizeof *out);
    rc = parse_root(text, n, "scr", &root);
    if (rc != 0)
        goto done;
    if ((rc = check_keys(root, "the scene", scr_keys)) != 0)
        goto done;

    out->is_vcqf = ez2_json_bool(root, "vcqf", 0);
    out->has_magic = !out->is_vcqf;
    /* {1, 1} is what a scene built from nothing carries (scr.h) */
    out->head[0] = 1;
    out->head[1] = 1;
    head = ez2_json_get(root, "head");
    if (head) {
        const ez2_json *c;
        int k;
        if (head->type != EZ2_JSON_ARRAY || head->count != 2) {
            rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "head: two words expected");
            goto done;
        }
        for (k = 0, c = head->first; c; c = c->next, k++) {
            if (c->type != EZ2_JSON_NUMBER || c->number != floor(c->number) ||
                c->number < 0 || c->number > 4294967295.0) {
                rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "head[%d]: a word expected", k);
                goto done;
            }
            out->head[k] = (unsigned)c->number;
        }
    }
    if (out->is_vcqf)
        out->head[1] = 0;            /* a VCQF has one word; the reader says 0 */

    sections = ez2_json_get(root, "sections");
    if (sections == 0 || sections->type != EZ2_JSON_ARRAY) {
        rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "sections: an array expected");
        goto done;
    }
    /* up to ten, the rest implied empty - a hand-written scene that uses one
     * player need not spell out nine `[]`s; more than ten has no player */
    if (sections->count > EZ2_SCR_SECTIONS) {
        rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "sections: at most %d", EZ2_SCR_SECTIONS);
        goto done;
    }
    for (sec = 0, s = sections->first; s; s = s->next, sec++) {
        if (s->type != EZ2_JSON_ARRAY) {
            rc = fail(EZ2_CLIPJSON_ERR_SHAPE, "sections[%d]: an array expected", sec);
            goto done;
        }
        if (s->count > 0x100000) {
            rc = fail(EZ2_CLIPJSON_ERR_COUNT, "sections[%d]: more than 1048576 records", sec);
            goto done;
        }
        out->section_count[sec] = s->count;
        total += s->count;
    }
    out->events = (ez2_scr_event *)calloc(total ? (size_t)total : 1, sizeof *out->events);
    if (out->events == 0) {
        rc = EZ2_CLIPJSON_ERR_MEM;
        goto done;
    }
    for (sec = 0, s = sections->first; s; s = s->next, sec++) {
        const ez2_json *e;
        int i;
        for (i = 0, e = s->first; e; e = e->next, i++) {
            if ((rc = read_event(e, sec, i, &out->events[out->count])) != 0)
                goto done;
            out->count++;
        }
    }

done:
    ez2_json_free(root);
    if (rc != 0) {
        if (rc == EZ2_CLIPJSON_ERR_MEM)
            fail(rc, "out of memory");
        ez2_scr_free(out);
    }
    return rc;
}
