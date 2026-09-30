/* EZ2AC `.scr` - the background scene timeline.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "scr.h"
#include "clipjson.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *ez2_scr_strerror(int err)
{
    switch (err) {
    case EZ2_SCR_OK:        return "ok";
    case EZ2_SCR_ERR_SHORT: return "too short";
    case EZ2_SCR_ERR_EMPTY: return "no .str references found";
    case EZ2_SCR_ERR_TYPE:  return "unknown record type";
    case EZ2_SCR_ERR_TRUNC: return "a section runs past the end of the file";
    case EZ2_SCR_ERR_MEM:   return "out of memory";
    case EZ2_SCR_ERR_UNWRITABLE: return "no writable form for this scene";
    case EZ2_SCR_ERR_IO:    return "cannot write the file";
    default:                return "unknown error";
    }
}

static int lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static int name_char(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ' ||
           c == '.' || c == '&' || c == '\'' || c == '(' || c == ')' ||
           c == '+' || c == '!' || c == '~' || c == '@' || c == '#' ||
           c == '$' || c == '%' || c == '=' || c == '[' || c == ']';
}

/* Is the last extension of this name one a scene record can reference?
 * ".str" is the norm; ".bmp" occurs (bg/frantic/sdfdsfsdf.scr names
 * "back-tile.bmp" directly); no extension at all occurs too, in both the
 * legacy files and at least one SCR0 file (bg/rdm/old.error/rdm.scr names
 * "BACK"). Anything else is not a record, it is stray text. */
static int ext_ok(const unsigned char *d, size_t o, size_t len)
{
    size_t i;
    int dot = -1;

    for (i = 0; i < len; i++)
        if (d[o + i] == '.')
            dot = (int)i;
    if (dot < 0)
        return 1;                               /* bare stem */
    if (len - (size_t)dot != 4)
        return 0;
    return (lower(d[o + dot + 1]) == 's' && lower(d[o + dot + 2]) == 't' &&
            lower(d[o + dot + 3]) == 'r') ||
           (lower(d[o + dot + 1]) == 'b' && lower(d[o + dot + 2]) == 'm' &&
            lower(d[o + dot + 3]) == 'p');
}

/* Does a scene-record name start here? Returns its length, or 0. */
static size_t name_at(const unsigned char *d, size_t n, size_t o)
{
    size_t len = 0;

    while (o + len < n && len < EZ2_SCR_NAME && d[o + len] != 0) {
        if (!name_char(d[o + len]))
            return 0;
        len++;
    }
    if (o + len >= n || d[o + len] != 0)
        return 0;                               /* unterminated */
    if (len < 3)
        return 0;
    return ext_ok(d, o, len) ? len : 0;
}

/* ---- the structural walk, read off the parser @0x41b680 --------------------
 *
 * The engine's fix-up pass walks TEN sections, each `[u32 size][u32 count]`
 * followed by `count` records, and dispatches on the record's second word:
 *
 *     type 1      8 bytes, no name        falls straight to the next record
 *     type 2, 3   136 bytes, name at +8   strcat ".str", loadStr  @0x402de0
 *     type 4, 5   164 bytes, name at +36  strcat ".bmp", loadTex  @0x408d00
 *
 * Anything else is a hard error there (it logs and returns 0), and is here.
 *
 * VERIFIED, not inferred: walking every SCR0 file in the shipped tree this way
 * lands EXACTLY on the last byte in 294 of 294. A size-based heuristic cannot
 * make that claim, which is why this replaced one.
 *
 * The `size` word is the tool's, and the engine never checks it - it overwrites
 * the header with pointers instead. Just as well: it is computed with 144 for
 * a type-4/5 record where the engine advances 164, so it is short by exactly
 * 20 per such record in 23 of the library's 2,940 section headers. Do not
 * validate against it. */
static int rec_size(unsigned int type)
{
    switch (type) {
    case 1:            return 8;
    case 2: case 3:    return 8 + 128;
    case 4: case 5:    return 8 + 156;
    default:           return 0;         /* not a record type */
    }
}

/* Where the name sits inside a record, or 0 for one that carries none. */
static int rec_name_off(unsigned int type)
{
    switch (type) {
    case 2: case 3:    return 8;
    case 4: case 5:    return 36;        /* ebp = record + 0x24 @0x41b751 */
    default:           return 0;
    }
}

/* `deco` is the 28 parameter bytes of a type-4/5 record (scr.h), or null. */
static int push_event(ez2_scr *out, int *cap, unsigned int tick,
                      unsigned int type, int section,
                      const unsigned char *name, size_t namelen,
                      const unsigned char *deco)
{
    ez2_scr_event *e;

    if (out->count == *cap) {
        ez2_scr_event *bigger = (ez2_scr_event *)realloc(
            out->events, (size_t)*cap * 2 * sizeof *out->events);
        if (bigger == 0)
            return 0;
        out->events = bigger;
        *cap *= 2;
    }
    e = &out->events[out->count++];
    /* EVERY BYTE DEFINED: the name field past its NUL was left as realloc
     * found it, so two parses of one file differed in bytes nothing reads -
     * and the editor's undo and save compare scenes byte for byte */
    memset(e, 0, sizeof *e);
    e->tick    = tick;
    e->type    = type;
    e->section = section;
    if (namelen >= EZ2_SCR_NAME)
        namelen = EZ2_SCR_NAME - 1;
    memcpy(e->name, name, namelen);
    e->name[namelen] = 0;
    if (deco)
        memcpy(e->deco, deco, sizeof e->deco);
    else
        memset(e->deco, 0, sizeof e->deco);
    return 1;
}

static int parse_sections(const unsigned char *d, size_t n, ez2_scr *out,
                          int *cap, size_t start)
{
    size_t o = start;                    /* SCR0: 12; VCQF: 8 (see below) */
    int sec;

    for (sec = 0; sec < EZ2_SCR_SECTIONS; sec++) {
        unsigned int count;
        int i;

        if (o + 8 > n)
            return EZ2_SCR_ERR_SHORT;
        count = ez2_rd32(d + o + 4);         /* the size word at +0 is ignored */
        o += 8;
        if (count > 0x100000)
            return EZ2_SCR_ERR_TRUNC;
        out->section_count[sec] = (int)count;

        for (i = 0; i < (int)count; i++) {
            unsigned int tick, type;
            int size, noff;
            size_t len = 0;

            if (o + 8 > n)
                return EZ2_SCR_ERR_TRUNC;
            tick = ez2_rd32(d + o);
            type = ez2_rd32(d + o + 4);
            /* A TICK IS SIGNED, AND FOUR RECORDS IN THE LIBRARY ARE NEGATIVE:
             * three in ChronoBreakers at -80 and one in OUTLAW at -1. Read
             * unsigned they become 4.29 BILLION, which is never `<=` the
             * current frame, so those clips never played and the scene's
             * length came out as 71,582,786 seconds. The engine's sequencer
             * compares a signed frame counter against the record's own tick
             * (@0x45c6a0, scr.h), so a tick before zero is simply due at
             * once - which is what clamping to 0 reproduces. None of EZ2's
             * own 293 SCR0 files carries one, so this is VCQF's alone. */
            if ((int)tick < 0)
                tick = 0;
            size = rec_size(type);
            if (size == 0)
                return EZ2_SCR_ERR_TYPE;
            if (o + (size_t)size > n)
                return EZ2_SCR_ERR_TRUNC;

            noff = rec_name_off(type);
            if (noff) {
                const unsigned char *nm = d + o + noff;
                size_t room = (size_t)size - (size_t)noff;
                while (len < room && nm[len] != 0)
                    len++;
                if (!push_event(out, cap, tick, type, sec, nm, len,
                                noff == 36 ? d + o + 8 : 0))
                    return EZ2_SCR_ERR_MEM;
            } else if (!push_event(out, cap, tick, type, sec,
                                   (const unsigned char *)"", 0, 0)) {
                return EZ2_SCR_ERR_MEM;
            }
            o += (size_t)size;
        }
    }
    return EZ2_SCR_OK;
}

void ez2_scr_free(ez2_scr *s)
{
    if (s == 0)
        return;
    free(s->events);
    s->events = 0;
    s->count = 0;
}

int ez2_scr_copy(const ez2_scr *src, ez2_scr *out)
{
    memset(out, 0, sizeof *out);
    if (src == 0)
        return EZ2_SCR_OK;
    *out = *src;
    out->events = 0;
    out->count = 0;
    if (src->count <= 0 || src->events == 0)
        return EZ2_SCR_OK;
    out->events = (ez2_scr_event *)malloc((size_t)src->count * sizeof *out->events);
    if (out->events == 0)
        return EZ2_SCR_ERR_MEM;
    memcpy(out->events, src->events, (size_t)src->count * sizeof *out->events);
    out->count = src->count;
    return EZ2_SCR_OK;
}

int ez2_scr_parse(const unsigned char *data, size_t n, ez2_scr *out)
{
    /* The JSON form (ez2/clipjson.h) - see ez2_str_parse. */
    if (ez2_clipjson_probe((const char *)data, n) == EZ2_CLIPJSON_SCR)
        return ez2_scr_from_json((const char *)data, n, out) == 0
               ? EZ2_SCR_OK : EZ2_SCR_ERR_TYPE;
    size_t o;
    int cap = 64, rc;

    memset(out, 0, sizeof *out);
    if (n < 12)
        return EZ2_SCR_ERR_SHORT;

    /* SCR0 (EZ2) and VCQF (DJMAX) are the same ten-section sequencer - the
     * DJMax.exe loader @0x4011a4 dispatches both to identical code, skipping
     * 8 bytes after "SCR0" but only 4 after "VCQF" (so its sections start at
     * offset 8, not 12). The records, types and name field are identical; the
     * clips a VCQF names are `.vce` (VCMF) rather than `.str`, which the
     * consumer resolves. */
    out->has_magic = (memcmp(data, "SCR0", 4) == 0);
    out->is_vcqf   = (memcmp(data, "VCQF", 4) == 0);

    out->events = (ez2_scr_event *)malloc((size_t)cap * sizeof *out->events);
    if (out->events == 0)
        return EZ2_SCR_ERR_MEM;

    if (out->has_magic || out->is_vcqf) {
        out->head[0] = ez2_rd32(data + 4);
        out->head[1] = out->is_vcqf ? 0 : ez2_rd32(data + 8);
        rc = parse_sections(data, n, out, &cap, out->is_vcqf ? 8 : 12);
        if (rc != EZ2_SCR_OK) {
            ez2_scr_free(out);
            return rc;
        }
        return EZ2_SCR_OK;               /* an empty scene is a valid scene */
    }

    /* THE EZ2DJ 1st FORMAT - all twelve of the library's headerless files
     * walk as it (scr.h). They used to take the name scan below, whose
     * events carry section -1, which the player skips: twelve songs drew no
     * background at all (B1). */
    if (ez2_scr1_sniff(data, n)) {
        ez2_scr1 s1;

        ez2_scr_free(out);
        rc = ez2_scr1_parse(data, n, &s1);
        if (rc != EZ2_SCR_OK)
            return rc;
        rc = ez2_scr_from_1st(&s1, out);
        ez2_scr1_free(&s1);
        return rc;
    }

    /* A HEADERLESS FILE THAT IS NOT EVEN THAT - none shipped - keeps the old
     * heuristic: find a plausible name and read the two words in front of
     * it. It cannot report sections, and does not pretend to. */
    for (o = 8; o < n; o++) {
        size_t len = name_at(data, n, o);
        unsigned int type;

        if (len == 0)
            continue;

        /* The type word is the second check, and it is what lets the name rule
         * above stay loose enough for bare stems: a real record's type is a
         * small enum, while four bytes of ASCII read as a u32 never is. */
        type = ez2_rd32(data + o - 4);
        if (type > 255)
            continue;

        if (!push_event(out, &cap, ez2_rd32(data + o - 8), type, -1,
                        data + o, len, 0)) {
            ez2_scr_free(out);
            return EZ2_SCR_ERR_MEM;
        }
        o += len;                /* a substring inside a name cannot re-match */
    }

    if (out->count == 0) {
        ez2_scr_free(out);
        return EZ2_SCR_ERR_EMPTY;
    }
    return EZ2_SCR_OK;
}

/* ---- the writer ----------------------------------------------------------- */

static void wr32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;         p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* WHAT THE AUTHORING TOOL PUTS IN THE SECTION'S `size` WORD, which is not
 * what the engine advances by. Every one of the library's 2,940 section
 * headers sums its records with 8 / 136 / 144 - the 144 for a type-4/5 record
 * that actually occupies 164 bytes, as if the tool sized it as a type-2/3
 * record plus its 8-byte tail and forgot the 20-byte gap before the name. It
 * is only VISIBLE in the 23 sections that hold such a record (scr.h), but
 * the arithmetic is uniform, so a writer that summed the true sizes would
 * break byte identity on those 13 files and would not be what the tool
 * writes. The engine never reads the word (it overwrites it with a pointer),
 * so reproducing the wrong number costs nothing at runtime. */
static unsigned int rec_size_as_authored(unsigned int type)
{
    return (type == 4 || type == 5) ? 144 : (unsigned int)rec_size(type);
}

int ez2_scr_encode(const ez2_scr *s, unsigned char **out, size_t *n)
{
    size_t total, o, start;
    unsigned char *d;
    int i, sec;

    if (s == 0 || out == 0 || n == 0)
        return EZ2_SCR_ERR_UNWRITABLE;
    /* A headerless scene's events carry no section (they were found by
     * scanning for names), and the 1st format is a different file entirely
     * (scr.h): there is nothing to lay them into. */
    if (!s->has_magic && !s->is_vcqf)
        return EZ2_SCR_ERR_UNWRITABLE;
    if (s->count < 0 || (s->count > 0 && s->events == 0))
        return EZ2_SCR_ERR_UNWRITABLE;

    start = s->is_vcqf ? 8 : 12;
    total = start + EZ2_SCR_SECTIONS * 8;
    for (i = 0; i < s->count; i++) {
        const ez2_scr_event *e = &s->events[i];
        int size = rec_size(e->type);

        if (size == 0)
            return EZ2_SCR_ERR_TYPE;
        if (e->section < 0 || e->section >= EZ2_SCR_SECTIONS)
            return EZ2_SCR_ERR_UNWRITABLE;
        total += (size_t)size;
    }

    /* calloc: a name's 128-byte field is zero past its NUL in every shipped
     * record, and a control record's tail does not exist. */
    d = (unsigned char *)calloc(total, 1);
    if (d == 0)
        return EZ2_SCR_ERR_MEM;

    memcpy(d, s->is_vcqf ? "VCQF" : "SCR0", 4);
    wr32(d + 4, s->head[0]);
    if (!s->is_vcqf)
        wr32(d + 8, s->head[1]);
    o = start;

    /* Ten passes over the event list, one per section, keep the events in
     * the order the file listed them - which is the order the sequencer's
     * cursor walks (scr.h) - without asking the caller to sort. */
    for (sec = 0; sec < EZ2_SCR_SECTIONS; sec++) {
        unsigned char *hdr = d + o;
        unsigned int count = 0, size = 0;

        o += 8;
        for (i = 0; i < s->count; i++) {
            const ez2_scr_event *e = &s->events[i];
            int rsz, noff;

            if (e->section != sec)
                continue;
            rsz  = rec_size(e->type);
            noff = rec_name_off(e->type);
            wr32(d + o, e->tick);
            wr32(d + o + 4, e->type);
            if (noff) {
                size_t len = strlen(e->name);
                if (len > EZ2_SCR_NAME - 1)
                    len = EZ2_SCR_NAME - 1;
                memcpy(d + o + noff, e->name, len);
            }
            if (noff == 36)
                memcpy(d + o + 8, e->deco, sizeof e->deco);
            o += (size_t)rsz;
            count++;
            size += rec_size_as_authored(e->type);
        }
        wr32(hdr, size);
        wr32(hdr + 4, count);
    }

    *out = d;
    *n = total;
    return EZ2_SCR_OK;
}

int ez2_scr_write(const char *path, const ez2_scr *s)
{
    unsigned char *d;
    size_t n, put;
    FILE *f;
    int rc;

    if (path == 0)
        return EZ2_SCR_ERR_IO;
    rc = ez2_scr_encode(s, &d, &n);
    if (rc != EZ2_SCR_OK)
        return rc;
    f = fopen(path, "wb");
    if (f == 0) {
        free(d);
        return EZ2_SCR_ERR_IO;
    }
    put = fwrite(d, 1, n, f);
    free(d);
    if (fclose(f) != 0 || put != n)
        return EZ2_SCR_ERR_IO;
    return EZ2_SCR_OK;
}

void ez2_scr_state_at(const ez2_scr *s, unsigned int tick, int *out)
{
    int i;

    if (out == 0)
        return;
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        out[i] = -1;
    if (s == 0)
        return;

    /* One forward pass. The events are stored in section order and, within a
     * section, in the order the file lists them - which is the order the
     * cursor walks, so "the last one whose tick has arrived" is just the last
     * one seen. A type-1 record clears its section, exactly as @0x402890 does
     * to the player. */
    for (i = 0; i < s->count; i++) {
        const ez2_scr_event *e = &s->events[i];

        if (e->section < 0 || e->section >= EZ2_SCR_SECTIONS)
            continue;
        if (e->tick > tick)
            continue;
        out[e->section] = (e->type == EZ2_SCR_CONTROL) ? -1 : i;
    }
}

int ez2_scr_asset_name(const char *record_name, const char *ext,
                       char *out, size_t n)
{
    const char *dot;
    size_t stem, elen;

    if (record_name == 0 || ext == 0 || out == 0 || n == 0)
        return 0;

    dot = strchr(record_name, '.');
    stem = dot ? (size_t)(dot - record_name) : strlen(record_name);
    elen = strlen(ext);
    if (stem + elen + 1 > n)
        return 0;

    memcpy(out, record_name, stem);
    memcpy(out + stem, ext, elen + 1);
    return 1;
}

/* ---- the EZ2DJ 1st background format (header comment in scr.h) ----------- */

/* Copy a NUL-terminated name out of a fixed-size payload, defensively: the
 * engine strcpy()s and trusts the file; a port clamps at the payload edge. */
static void scr1_name(const unsigned char *p, size_t payload, char *out)
{
    size_t k;

    for (k = 0; k < payload && k < EZ2_SCR_NAME - 1 && p[k] != 0; k++)
        out[k] = (char)p[k];
    out[k] = 0;
}

static int scr1_walk(const unsigned char *d, size_t n, ez2_scr1 *out)
{
    size_t o;
    int frames, i, j;

    if (d == 0 || n < 4)
        return EZ2_SCR_ERR_SHORT;
    if (n >= 4 && memcmp(d, "SCR0", 4) == 0)
        return EZ2_SCR_ERR_SHORT;    /* the other parser's file */

    frames = (int)ez2_rd32(d);
    if (frames < 0 || (unsigned)frames > n / 12)
        return EZ2_SCR_ERR_TRUNC;    /* 12 = the smallest possible frame */
    o = 4;

    if (out != 0) {
        out->frame_count = frames;
        out->frames = (ez2_scr1_frame *)calloc(frames ? (size_t)frames : 1,
                                               sizeof *out->frames);
        if (out->frames == 0)
            return EZ2_SCR_ERR_MEM;
    }

    for (i = 0; i < frames; i++) {
        ez2_scr1_frame *fr = out ? &out->frames[i] : 0;

        if (o + 8 > n)
            goto trunc;
        if (fr != 0) {
            fr->a = (int)ez2_rd32(d + o);
            fr->b = (int)ez2_rd32(d + o + 4);
        }
        o += 8;

        for (j = 0; j < 3; j++) {
            int kind;

            if (o + 4 > n)
                goto trunc;
            kind = (int)ez2_rd32(d + o);
            o += 4;
            if (fr != 0)
                fr->sub[j].kind = kind;

            if (kind == 1 || kind == 2) {
                size_t payload = (kind == 1) ? 0x84 : 0x80;

                if (o + payload > n)
                    goto trunc;
                if (fr != 0)
                    scr1_name(d + o, payload, fr->sub[j].name);
                o += payload;
            } else if (kind == 3 || kind == 4 || kind == 6) {
                if (o + 8 + 0x80 > n)
                    goto trunc;
                if (fr != 0) {
                    memcpy(fr->sub[j].prefix, d + o, 8);
                    scr1_name(d + o + 8, 0x80, fr->sub[j].name);
                }
                o += 8 + 0x80;
            } else if (kind != 0 && kind != 5) {
                if (out != 0)
                    ez2_scr1_free(out);
                return EZ2_SCR_ERR_TYPE;
            }
        }
    }
    return EZ2_SCR_OK;

trunc:
    if (out != 0)
        ez2_scr1_free(out);
    return EZ2_SCR_ERR_TRUNC;
}

int ez2_scr1_parse(const unsigned char *data, size_t n, ez2_scr1 *out)
{
    if (out == 0)
        return EZ2_SCR_ERR_SHORT;
    memset(out, 0, sizeof *out);
    return scr1_walk(data, n, out);
}

void ez2_scr1_free(ez2_scr1 *s)
{
    if (s == 0)
        return;
    free(s->frames);
    s->frames = 0;
    s->frame_count = 0;
}

int ez2_scr1_sniff(const unsigned char *data, size_t n)
{
    return scr1_walk(data, n, 0) == EZ2_SCR_OK;
}

/* ---- the EZ2DJ 1st format as a scene (header comment in scr.h) ----------- */

int ez2_scr_from_1st(const ez2_scr1 *in, ez2_scr *out)
{
    int cap = 64, sec, f;

    if (in == 0 || out == 0)
        return EZ2_SCR_ERR_SHORT;
    memset(out, 0, sizeof *out);
    out->events = (ez2_scr_event *)malloc((size_t)cap * sizeof *out->events);
    if (out->events == 0)
        return EZ2_SCR_ERR_MEM;
    out->is_1st = 1;
    out->head[0] = out->head[1] = 1;

    /* Section by section, each in the walker's order - which is the order
     * ez2_scr_state_at reads a section's records in. */
    for (sec = 0; sec < 3; sec++) {
        for (f = 0; f < in->frame_count; f++) {
            const ez2_scr1_frame *fr = &in->frames[f];
            const ez2_scr1_sub *sb = &fr->sub[sec];
            long t = (long)fr->a * 0xc0 + fr->b - 0xc + 1;   /* `<`: one past */
            unsigned int type;
            char name[EZ2_SCR_NAME];
            size_t len = 0;

            if (t < 0)
                t = 0;
            if (sb->kind == 1 || sb->kind == 2) {
                type = sb->kind == 1 ? EZ2_SCR_CLIP : EZ2_SCR_LOOP;
                snprintf(name, sizeof name, "%s.str", sb->name);
                len = strlen(name);
            } else {
                type = EZ2_SCR_CONTROL;
                name[0] = 0;
            }
            if (!push_event(out, &cap, (unsigned int)t, type, sec,
                            (const unsigned char *)name, len, 0)) {
                ez2_scr_free(out);
                return EZ2_SCR_ERR_MEM;
            }
            out->section_count[sec]++;
        }
    }
    return EZ2_SCR_OK;
}

void ez2_scr_retime(ez2_scr *s, double (*chart_ms)(void *ctx, unsigned int tick),
                    void *ctx)
{
    int i;

    if (s == 0 || s->is_1st != 1 || chart_ms == 0)
        return;
    for (i = 0; i < s->count; i++) {
        double fr = chart_ms(ctx, s->events[i].tick) * 0.06;   /* ms -> 1/60 s */
        unsigned int t = (unsigned int)fr;

        if ((double)t < fr)
            t++;                          /* the first frame at or after it */
        s->events[i].tick = t;
    }
    s->is_1st = 2;
}
