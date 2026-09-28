/* Tests for the .str and .scr parsers.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: every fixture is built here, so no game data is needed and
 * none is committed. As with test_abm.c, the cases are not invented - each is
 * a variant that occurs in the game's 7,289 .str and 314 .scr files, and the
 * comments name the file that forced it.
 */
#include "../ez2/scr.h"
#include "../ez2/str.h"

#include "../ez2/file.h"
#include "../ez2/vfs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* ---- little-endian builders --------------------------------------------- */

static unsigned char buf[8192];
static size_t at;

static void put32(unsigned int v)
{
    buf[at++] = (unsigned char)v;         buf[at++] = (unsigned char)(v >> 8);
    buf[at++] = (unsigned char)(v >> 16); buf[at++] = (unsigned char)(v >> 24);
}

static void putf(float f)
{
    unsigned int u;
    memcpy(&u, &f, sizeof u);
    put32(u);
}

static void putname(const char *s, size_t field)
{
    size_t l = strlen(s);
    memset(buf + at, 0, field);
    memcpy(buf + at, s, l < field ? l : field - 1);
    at += field;
}

static void zeros(size_t n) { memset(buf + at, 0, n); at += n; }

/* ---- .str --------------------------------------------------------------- */

/* v148: "STRM" + 148, 16 bytes of padding, then layers. 10,579 files. */
static void test_str_v148(void)
{
    ez2_str s;
    int i;

    at = 0;
    memcpy(buf + at, "STRM", 4); at += 4;
    put32(148); put32(60); put32(240); put32(2);
    zeros(16);

    /* layer 0: empty. Real files do this - system/Warning_Short.str's first
     * layer has no textures and no keyframes, which is exactly why the header
     * looked 8 bytes longer than it is. */
    put32(0);            /* textures */
    put32(0);            /* keyframes */

    /* layer 1: one texture, one keyframe */
    put32(1);
    putname("warning.bmp", 128);
    put32(1);
    put32(7);            /* framenum   */
    put32(1);            /* frametype  */
    putf(320.0f); putf(240.0f);                      /* pos  */
    putf(0.0f); putf(0.0f); putf(64.0f); putf(32.0f); /* uv0: offset + SIZE */
    putf(1.0f); putf(2.0f); putf(3.0f); putf(4.0f);   /* uv1  */
    for (i = 0; i < 8; i++) putf((float)(i + 1));     /* quad */
    putf(5.0f);          /* textureId  */
    put32(3);            /* animType   */
    putf(0.5f);          /* animDelta  */
    putf(256.0f);        /* rotation - a LUT index, 1024 = a full turn */
    putf(255.0f); putf(128.0f); putf(64.0f); putf(32.0f);   /* RGBA 0..255 */
    put32(5); put32(6);  /* src/dst blend */
    put32(2);            /* stage mode */

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "v148 .str parses");
    check(s.variant == EZ2_STR_V148, "v148 variant detected");
    check(s.fps == 60 && s.frame_count == 240 && s.layer_count == 2,
          "v148 header fields");
    if (s.layer_count == 2) {
        ez2_str_key *k = &s.layers[1].keys[0];
        check(s.layers[0].texture_count == 0 && s.layers[0].key_count == 0,
              "an empty first layer is a layer, not a header mis-read");
        check(strcmp(s.layers[1].textures[0], "warning.bmp") == 0,
              "texture name");
        check(k->framenum == 7 && k->frametype == 1, "keyframe ints");
        check(k->pos[0] == 320.0f && k->pos[1] == 240.0f, "keyframe position");
        check(k->uv0[2] == 64.0f && k->uv0[3] == 32.0f,
              "uv rect is [u,v,WIDTH,HEIGHT] - offset and size, not corners");
        check(k->quad[0] == 1.0f && k->quad[7] == 8.0f, "draw quad");
        check(k->rotation == 256.0f, "rotation is a 1024-step LUT index");
        check(k->color[0] == 255.0f && k->color[3] == 32.0f, "colour is 0..255");
        check(k->src_blend == 5 && k->dst_blend == 6, "blend pair");
        check(k->stage_mode == 2, "stage mode");
    }
    ez2_str_free(&s);
}

/* "STRM 1.0.0 \0" in place of magic + version. One file: bg/2ndjewel/765.str. */
static void test_str_ascii(void)
{
    ez2_str s;

    at = 0;
    memcpy(buf + at, "STRM 1.0.0 ", 11); at += 11;
    buf[at++] = 0;
    put32(60); put32(100); put32(1);
    zeros(16);
    put32(1); putname("a.bmp", 128);
    put32(0);

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "ascii-magic .str parses");
    check(s.variant == EZ2_STR_ASCII, "ascii variant detected");
    check(s.layer_count == 1 && s.frame_count == 100, "ascii header fields");
    ez2_str_free(&s);
}

/* Legacy: no magic, a 12-byte header whose first word is layerCount + 1, and
 * 88-byte keyframes that put the QUAD BEFORE THE UV and carry no uv1,
 * textureId, animType or rotation. 13 files, e.g. bg/Reggaerm/noname0004.str.
 *
 * The field order here is the one derived from that file, where it yields
 * pos (320,240) and a centred 512x512 quad. Any other alignment yields noise. */
static void test_str_legacy(void)
{
    ez2_str s;
    int i;

    at = 0;
    put32(2);            /* layerCount + 1 */
    put32(0); put32(0);
    put32(1); putname("coolbakb", 128);
    put32(1);
    put32(0); put32(0);                              /* framenum, frametype */
    putf(320.0f); putf(240.0f);                      /* pos */
    putf(-256.0f); putf(256.0f); putf(256.0f); putf(-256.0f);   /* quad x */
    putf(-256.0f); putf(-256.0f); putf(256.0f); putf(256.0f);   /* quad y */
    for (i = 0; i < 4; i++) putf(0.0f);              /* uv */
    for (i = 0; i < 4; i++) putf(255.0f);            /* RGBA */
    put32(2); put32(1);                              /* src=ONE dst=ZERO */

    check(ez2_str_parse(buf, at, &s) == EZ2_STR_OK, "legacy .str parses");
    check(s.variant == EZ2_STR_LEGACY, "legacy variant detected");
    check(s.layer_count == 1, "legacy layer count is the first word minus one");
    if (s.layer_count == 1 && s.layers[0].key_count == 1) {
        ez2_str_key *k = &s.layers[0].keys[0];
        check(k->pos[0] == 320.0f && k->pos[1] == 240.0f, "legacy position");
        check(k->quad[0] == -256.0f && k->quad[4] == -256.0f,
              "legacy quad comes BEFORE the uv rect, unlike v148");
        check(k->color[0] == 255.0f, "legacy colour");
        check(k->src_blend == 2 && k->dst_blend == 1, "legacy blend pair");
        check(k->uv1[0] == k->uv0[0],
              "legacy uv1 mirrors uv0 so a renderer needs no special case");
    } else {
        check(0, "legacy layer contents");
    }
    ez2_str_free(&s);
}

static void test_str_rejection(void)
{
    ez2_str s;

    at = 0;
    memcpy(buf + at, "STRM", 4); at += 4;
    put32(148); put32(60); put32(10); put32(1);
    zeros(16);
    put32(1);            /* claims a texture ... */
    zeros(64);           /* ... but only half its name is present */
    check(ez2_str_parse(buf, at, &s) == EZ2_STR_ERR_TRUNC,
          "a truncated .str is rejected, not read past the end");

    at = 0;
    memcpy(buf + at, "NOPE", 4); at += 4;
    put32(1); put32(2); put32(3);
    zeros(24);
    check(ez2_str_parse(buf, at, &s) == EZ2_STR_ERR_MAGIC,
          "a file matching no variant is rejected");
}

/* ---- .scr --------------------------------------------------------------- */

static void put_scr_named(unsigned tick, unsigned type, const char *name)
{
    put32(tick); put32(type); putname(name, 128);
}

static void put_scr_control(unsigned tick, unsigned type)
{
    put32(tick); put32(type);
}

static void put_scr_bmp(unsigned tick, unsigned type, const char *name)
{
    /* A type-4/5 record: the name sits at +36, not +8, and the whole record
     * is 164 bytes. @0x41b751 addresses it through ebp = record + 0x24. */
    size_t base = at;

    put32(tick); put32(type);
    while (at < base + 36)
        buf[at++] = 0;
    putname(name, 156 - 28);
    while (at < base + 164)
        buf[at++] = 0;
}

/* THE STRUCTURE IS TEN SECTIONS, and this builds one the way the engine reads
 * it: magic, two spare words, then ten `[u32 size][u32 count]` headers each
 * followed by its own records. The reader that this replaced scanned for
 * plausible names instead, so a file like this one - where section 2 holds the
 * .bmp records - was reported as a single flat list. */
static void put_section(unsigned count) { put32(0); put32(count); }

static void test_scr(void)
{
    ez2_scr s;
    int i;

    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1);                                  /* 12-byte header */

    put_section(0);                                      /* section 0: empty */

    put_section(4);                                      /* section 1 */
    put_scr_named(582, 3, "whibg.str");
    put_scr_named(1094, 2, "coolbg.str");
    /* An 8-byte control record between two named ones. The interleaving is
     * what makes the stride variable, and the TYPE is what resolves it. */
    put_scr_control(1465, 1);
    put_scr_named(1512, 3, "logic01.str");

    put_section(1);                                      /* section 2 */
    put_scr_bmp(2000, 4, "back-tile.bmp");

    for (i = 3; i < EZ2_SCR_SECTIONS; i++)
        put_section(0);

    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK, "SCR0 parses");
    check(s.has_magic == 1, "SCR0 magic detected");
    check(s.count == 5,
          "every record is reported, control ones included - the type says "
          "what each is, so nothing has to be dropped to keep the stride");
    if (s.count == 5) {
        check(s.events[0].tick == 582 && s.events[0].type == 3 &&
              strcmp(s.events[0].name, "whibg.str") == 0, "first event");
        check(s.events[2].type == EZ2_SCR_CONTROL &&
              s.events[2].name[0] == 0,
              "a control record has a type and no name");
        check(s.events[3].tick == 1512 &&
              strcmp(s.events[3].name, "logic01.str") == 0,
              "the record after a control record is found at the right offset");
        check(s.events[4].type == EZ2_SCR_FLAG &&
              strcmp(s.events[4].name, "back-tile.bmp") == 0,
              "a type-4 record - the waving-flag decoration - names a .bmp, "
              "and its name is at +36 not +8");
        check(s.events[0].section == 1 && s.events[4].section == 2,
              "and every event knows WHICH of the ten sections it came from - "
              "which the scanning reader could not report at all");
    }
    check(s.section_count[0] == 0 && s.section_count[1] == 4 &&
          s.section_count[2] == 1,
          "the per-section counts come straight from the headers");
    ez2_scr_free(&s);

    /* An unknown record type is a hard error in the original - it logs and
     * returns 0 @0x41b8c8 - rather than something to skip past. */
    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1);
    put_section(1);
    put_scr_control(0, 9);
    for (i = 1; i < EZ2_SCR_SECTIONS; i++)
        put_section(0);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_TYPE,
          "an unknown record type is refused, not skipped");
}

/* Legacy: no SCR0 magic, and the name is a bare stem with no extension.
 * bg/freedom/freedom.scr names "BLACKBG". */
static void test_scr_legacy(void)
{
    ez2_scr s;

    at = 0;
    put32(6); put32(0); put32(0);
    put_scr_named(0, 2, "BLACKBG");
    put_scr_named(300, 2, "IBASCENE");

    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK, "legacy .scr parses");
    check(s.has_magic == 0, "legacy .scr has no magic");
    check(s.count == 2, "bare stems are found when there is no extension");
    if (s.count == 2) {
        check(strcmp(s.events[0].name, "BLACKBG") == 0, "bare stem name");
        check(s.events[0].section == -1,
              "a headerless file cannot report a section, and says so");
    }
    ez2_scr_free(&s);
}

static void test_scr_rejection(void)
{
    ez2_scr s;
    int i;

    /* THE GUARD MOVED. It used to be "a name whose preceding word is not a
     * small enum is not a record", which is what a scanning reader needs. A
     * structural walk does not scan, so a bad type is simply a bad type - the
     * original treats it the same way, logging and returning 0 @0x41b8c8. */
    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1);
    put_section(1);
    put32(0);            /* tick */
    put32(0x12345678);   /* type - far too large to be the real enum */
    putname("ghost.str", 128);
    for (i = 1; i < EZ2_SCR_SECTIONS; i++)
        put_section(0);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_TYPE,
          "a record whose type is not one of the five is refused");

    /* A section claiming more records than the file holds must not be walked
     * off the end. */
    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1);
    put_section(4);
    put_scr_named(0, 2, "only-one.str");
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_TRUNC,
          "a count that runs past the end of the file is refused");

    /* TEN EMPTY SECTIONS IS A VALID SCENE, and the old reader called it an
     * error because it had no way to tell "nothing declared" from "nothing
     * found". The structure can tell. */
    at = 0;
    memcpy(buf + at, "SCR0", 4); at += 4;
    put32(1); put32(1);
    for (i = 0; i < EZ2_SCR_SECTIONS; i++)
        put_section(0);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK && s.count == 0,
          "a scene declaring ten empty sections is valid, not empty-in-error");
    ez2_scr_free(&s);

    /* A headerless file with nothing name-like in it still has nowhere to go. */
    at = 0;
    put32(6); put32(0); put32(0);
    zeros(64);
    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_ERR_EMPTY,
          "a headerless file with no names IS reported empty");
}


/* THE ENGINE SETS THE EXTENSION, IT DOES NOT APPEND IT (@0x413000). The
 * render-path sweep found this: 590 of the library's 15,395 clip references
 * are bare stems - bg/rdm/ alone names 130 - and passing a name through
 * unchanged loses every one of them. */
static void test_asset_name(void)
{
    char out[64];

    check(ez2_scr_asset_name("WAVE.str", ".str", out, sizeof out) &&
          strcmp(out, "WAVE.str") == 0,
          "a name that already carries the extension is unchanged");
    check(ez2_scr_asset_name("BACK", ".str", out, sizeof out) &&
          strcmp(out, "BACK.str") == 0,
          "and a bare stem gains it - which is the whole point");
    check(ez2_scr_asset_name("back-tile.bmp", ".bmp", out, sizeof out) &&
          strcmp(out, "back-tile.bmp") == 0,
          "a hyphen is not a dot");
    check(ez2_scr_asset_name("wave.str", ".bmp", out, sizeof out) &&
          strcmp(out, "wave.bmp") == 0,
          "a DIFFERENT extension replaces rather than appends - which is what "
          "lets a texture name be tried as .bmp and then as .abm");
    check(ez2_scr_asset_name("a.b.str", ".str", out, sizeof out) &&
          strcmp(out, "a.str") == 0,
          "it cuts at the FIRST dot, not the last - faithful to @0x413000 "
          "even though it looks like a bug");
    check(ez2_scr_asset_name("x", ".str", out, 4) == 0,
          "a result that will not fit is refused rather than truncated");
    check(ez2_scr_asset_name(0, ".str", out, sizeof out) == 0,
          "and a null name is refused");
}

/* ---- the whole shipped library, when it is there ------------------------
 *
 * THE SYNTHETIC FIXTURES ABOVE ARE VARIANTS SOMEBODY NOTICED. This walks every
 * file instead, because three separate sweeps in this project each found a
 * defect that hand-picked cases had missed, and because the variant SPLIT is a
 * fact worth pinning: if a future change to the magic tests silently reclassed
 * a family, the counts move and nothing else would say so.
 *
 * The magic tests are also the port's own strictness, not the game's: `STRM`
 * appears nowhere in the binary, so the original cannot be comparing it. Ours
 * agreeing with the data on every file is what justifies keeping it. */
typedef struct sweep {
    int str_total, str_v148, str_ascii, str_legacy, str_bad;
    int scr_total, scr_magic, scr_legacy, scr_bad;
    int scr1_ok;   /* headerless files that walk as the 1st format */
    int scr1_scene;/* ...and parse into a scene with every event placed */
    /* AND WHETHER THE ART A CLIP NAMES CAN BE FOUND. Parsing is only half of
     * getting a clip on the screen: the other half is turning each texture
     * NAME into a file, and that rule is not obvious - a clip may name
     * `back` with no extension at all, or `fire.bmp` where the tree ships
     * `FIRE.abm`. scene/bga.c resolves it by setting the extension to .bmp,
     * then falling back to .abm, then looking the leaf up case-insensitively;
     * this sweep calls the SAME two library functions, so it cannot drift
     * from the renderer.
     *
     * The count is not expected to be zero. 4,258 of 127,441 references
     * across 540 files name art the tree simply does not ship - spot-checked
     * (bg/stayrm/dance2.str wants girldance1xxxx and bg/stayrm holds no such
     * file), so the cabinet has the same gaps. What the assertion pins is the
     * RULE: break the .abm fallback or the case-insensitive lookup and this
     * jumps by an order of magnitude, which nothing else here would catch. */
    int tex_total, tex_missing, tex_files_missing;
} sweep;

/* scene/bga.c's resolution, through the same two entry points it uses. */
static int tex_resolves(const char *dir, const char *name)
{
    char leaf[EZ2_STR_NAME + 8], full[4096];

    if (ez2_scr_asset_name(name, ".bmp", leaf, sizeof leaf) &&
        ez2_vfs_child(dir, leaf, full, sizeof full))
        return 1;
    if (ez2_scr_asset_name(name, ".abm", leaf, sizeof leaf) &&
        ez2_vfs_child(dir, leaf, full, sizeof full))
        return 1;
    return ez2_vfs_child(dir, name, full, sizeof full);
}

static void sweep_dir(const char *dir, sweep *sw)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        char path[4096];
        struct stat st;
        const char *dot;

        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            sweep_dir(path, sw);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (!dot)
            continue;

        if (strcasecmp(dot, ".str") == 0) {
            size_t n;
            unsigned char *b = ez2_file_read(path, &n);
            ez2_str s;
            sw->str_total++;
            if (!b) { sw->str_bad++; continue; }
            if (ez2_str_parse(b, n, &s) != EZ2_STR_OK) {
                sw->str_bad++;
            } else {
                int L, t, miss = 0;

                if (s.variant == EZ2_STR_V148)        sw->str_v148++;
                else if (s.variant == EZ2_STR_ASCII)  sw->str_ascii++;
                else                                  sw->str_legacy++;
                for (L = 0; L < s.layer_count; L++)
                    for (t = 0; t < s.layers[L].texture_count; t++) {
                        sw->tex_total++;
                        if (!tex_resolves(dir, s.layers[L].textures[t])) {
                            sw->tex_missing++;
                            miss++;
                        }
                    }
                if (miss)
                    sw->tex_files_missing++;
                ez2_str_free(&s);
            }
            free(b);
        } else if (strcasecmp(dot, ".scr") == 0) {
            size_t n;
            unsigned char *b = ez2_file_read(path, &n);
            ez2_scr s;
            sw->scr_total++;
            if (!b) { sw->scr_bad++; continue; }
            if (ez2_scr_parse(b, n, &s) != EZ2_SCR_OK) {
                sw->scr_bad++;
            } else {
                if (s.has_magic) {
                    sw->scr_magic++;
                } else {
                    int q, bad = 0;

                    sw->scr_legacy++;
                    if (ez2_scr1_sniff(b, n))
                        sw->scr1_ok++;
                    for (q = 0; q < s.count; q++)
                        if (s.events[q].section < 0)
                            bad = 1;
                    if (s.is_1st && !bad && s.count > 0)
                        sw->scr1_scene++;
                }
                ez2_scr_free(&s);
            }
            free(b);
        }
    }
    closedir(d);
}

static void test_real_library(void)
{
    const char *root = getenv("EZ2_ROOT");
    char bg[4096];
    sweep sw;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped .str/.scr are not swept\n");
        return;
    }
    memset(&sw, 0, sizeof sw);
    /* THE WHOLE ROOT, not just bg/. There are 3,297 more .str outside it,
     * and scoping a sweep to where you expect the files is how a sweep ends
     * up agreeing with your expectations. */
    snprintf(bg, sizeof bg, "%s", root);
    sweep_dir(bg, &sw);

    if (sw.str_total == 0 && sw.scr_total == 0) {
        printf("skip: no bg/ tree under EZ2_ROOT\n");
        return;
    }
    printf("      .str %d: v148 %d, ascii %d, legacy %d, unparsed %d\n",
           sw.str_total, sw.str_v148, sw.str_ascii, sw.str_legacy, sw.str_bad);
    printf("      .scr %d: SCR0 %d, legacy %d, unparsed %d\n",
           sw.scr_total, sw.scr_magic, sw.scr_legacy, sw.scr_bad);

    check(sw.str_bad == 0, "EVERY shipped .str parses");
    check(sw.scr_bad == 0, "EVERY shipped .scr parses");
    check(sw.str_legacy > 0 && sw.str_ascii > 0,
          "and the rare variants are really there - the headerless legacy "
          "files and the single ASCII-magic one, which a parser that only "
          "handled the common case would drop in silence");
    check(sw.scr_legacy > 0,
          "so are the headerless .scr - the game checks SCR0 (an immediate "
          "@0x41b68c) and these are what it checks AGAINST");
    printf("      1st-format walk: %d of %d headerless\n",
           sw.scr1_ok, sw.scr_legacy);
    check(sw.scr1_ok == sw.scr_legacy,
          "and EVERY headerless .scr walks cleanly as the EZ2DJ 1st "
          "background format (@0x41b0c0) - the two classifications agree");
    check(sw.scr1_scene == sw.scr_legacy,
          "and every one of them now parses as a playable scene - sections "
          "0..2, none at -1 (B1: twelve songs drew no background)");

    printf("      textures: %d refs, %d unresolved across %d files (%.1f%%)\n",
           sw.tex_total, sw.tex_missing, sw.tex_files_missing,
           sw.tex_total ? 100.0 * sw.tex_missing / sw.tex_total : 0.0);
    check(sw.tex_total > 100000,
          "the sweep really did walk every layer's texture list");
    /* Measured 3.3% on the shipped tree. A tenth of the references failing
     * is art the tree does not carry; a THIRD of them failing is the
     * resolution rule broken, and the two are far enough apart that one
     * threshold separates them. */
    check(sw.tex_missing * 10 < sw.tex_total,
          "and under a tenth of the art a clip names fails to resolve - "
          "the .bmp/.abm fallback and the case-insensitive lookup both work");
}

/* The 1st format, synthetic: two frames exercising every payload family. */
static void test_scr1(void)
{
    ez2_scr1 s;
    size_t k;

    at = 0;
    put32(2);
    /* frame 0: a=0 b=0; kind 2 "BLACKBG" (0x80), kind 0, kind 5 */
    put32(0); put32(0);
    put32(2);
    k = at; memset(buf + at, 0, 0x80); strcpy((char *)buf + at, "BLACKBG");
    at = k + 0x80;
    put32(0);
    put32(5);
    /* frame 1: a=6 b=190; kind 1 "INTRO" (0x84), kind 3 prefix+name, kind 0 */
    put32(6); put32(190);
    put32(1);
    k = at; memset(buf + at, 0, 0x84); strcpy((char *)buf + at, "INTRO");
    at = k + 0x84;
    put32(3);
    put32(0x11223344); put32(0x55667788);
    k = at; memset(buf + at, 0, 0x80); strcpy((char *)buf + at, "DECOR");
    at = k + 0x80;
    put32(0);

    check(ez2_scr1_parse(buf, at, &s) == EZ2_SCR_OK, "a 1st-format buffer parses");
    check(s.frame_count == 2, "both frames counted");
    if (s.frame_count == 2) {
        check(s.frames[0].a == 0 && s.frames[0].b == 0 &&
              s.frames[1].a == 6 && s.frames[1].b == 190,
              "the two raw frame words come through untouched");
        check(s.frames[0].sub[0].kind == 2 &&
              strcmp(s.frames[0].sub[0].name, "BLACKBG") == 0,
              "a kind-2 clip name (0x80 payload)");
        check(s.frames[0].sub[1].kind == 0 && s.frames[0].sub[2].kind == 5 &&
              s.frames[0].sub[1].name[0] == 0,
              "kinds 0 and 5 carry nothing");
        check(s.frames[1].sub[0].kind == 1 &&
              strcmp(s.frames[1].sub[0].name, "INTRO") == 0,
              "a kind-1 clip name (0x84 payload)");
        check(s.frames[1].sub[1].kind == 3 &&
              strcmp(s.frames[1].sub[1].name, "DECOR") == 0 &&
              s.frames[1].sub[1].prefix[0] == 0x44,
              "a kind-3 record keeps its 8 skipped bytes and its name");
    }
    ez2_scr1_free(&s);

    check(ez2_scr1_sniff(buf, at), "and the sniffer agrees");
    check(ez2_scr1_parse(buf, at - 1, &s) == EZ2_SCR_ERR_TRUNC,
          "one byte short is a truncation, not a crash");
    buf[4 + 8] = 7;   /* frame 0's first sub-record kind -> unknown */
    check(ez2_scr1_parse(buf, at, &s) == EZ2_SCR_ERR_TYPE,
          "the kinds the original rejects are rejected");
    at = 0; put32(0x30524353);   /* "SCR0" little-endian */
    check(ez2_scr1_parse(buf, at, &s) == EZ2_SCR_ERR_SHORT,
          "an SCR0 buffer is refused - it belongs to the other parser");
}

static double ten_ms_a_tick(void *ctx, unsigned int tick)
{
    (void)ctx;
    return tick * 10.0;
}

/* B1 - the 1st format AS A SCENE: the walker m41b370 @0x41b370 fires a frame
 * at `a * 0xc0 + b - 0xc < t` on the chart clock, and the draw m45c890
 * @0x45c890 shows only the slots whose CURRENT payload is kind 1 or 2. */
static void test_scr1_scene(void)
{
    ez2_scr s;
    size_t k;
    int live[EZ2_SCR_SECTIONS], i, sec_ok = 1;

    /* test_scr1's two frames, rebuilt */
    at = 0;
    put32(2);
    put32(0); put32(0);
    put32(2);
    k = at; memset(buf + at, 0, 0x80); strcpy((char *)buf + at, "BLACKBG");
    at = k + 0x80;
    put32(0);
    put32(5);
    put32(6); put32(190);
    put32(1);
    k = at; memset(buf + at, 0, 0x84); strcpy((char *)buf + at, "INTRO");
    at = k + 0x84;
    put32(3);
    put32(0x11223344); put32(0x55667788);
    k = at; memset(buf + at, 0, 0x80); strcpy((char *)buf + at, "DECOR");
    at = k + 0x80;
    put32(0);

    check(ez2_scr_parse(buf, at, &s) == EZ2_SCR_OK && s.is_1st == 1,
          "a headerless 1st-format file parses as a SCENE - it used to take "
          "the name scan, whose section -1 events the player skips");
    for (i = 0; i < s.count; i++)
        if (s.events[i].section < 0 || s.events[i].section > 2)
            sec_ok = 0;
    check(s.count == 6 && sec_ok,
          "three sections, one record each per frame");
    if (s.count == 6) {
        check(s.events[0].section == 0 && s.events[0].type == EZ2_SCR_LOOP &&
              strcmp(s.events[0].name, "BLACKBG.str") == 0 &&
              s.events[0].tick == 0,
              "kind 2 is a LOOPING clip, the name strcat'd with .str, and a "
              "frame at 0:0 fires at once (clamped)");
        check(s.events[1].section == 0 && s.events[1].type == EZ2_SCR_CLIP &&
              s.events[1].tick == 6 * 192 + 190 - 12 + 1,
              "kind 1 is a ONE-SHOT, at measure*192 + beat - 12, one past for "
              "the strict `<`");
        check(s.events[2].section == 1 && s.events[2].type == EZ2_SCR_CONTROL &&
              s.events[3].section == 1 && s.events[3].type == EZ2_SCR_CONTROL,
              "kind 0 and kind 3 leave a slot DARK while their frame is "
              "current - m45c890 ticks only kinds 1 and 2");
        check(s.events[4].section == 2 && s.events[4].type == EZ2_SCR_CONTROL,
              "and so does kind 5");
    }
    ez2_scr_state_at(&s, 1400, live);
    check(live[0] == 1 && live[1] == -1 && live[2] == -1,
          "after the second frame only slot 0 draws, its one-shot");

    ez2_scr_retime(&s, ten_ms_a_tick, 0);
    check(s.is_1st == 2 && s.events[1].tick == (unsigned)(1331 * 10 * 0.06 + 0.999),
          "retimed to 60 Hz frames on the chart's own map, rounded up");
    ez2_scr_retime(&s, ten_ms_a_tick, 0);
    check(s.events[1].tick == (unsigned)(1331 * 10 * 0.06 + 0.999),
          "and only once");
    ez2_scr_free(&s);
}

int main(void)
{
    test_asset_name();
    test_real_library();
    test_str_v148();
    test_str_ascii();
    test_str_legacy();
    test_str_rejection();
    test_scr();
    test_scr_legacy();
    test_scr_rejection();
    test_scr1();
    test_scr1_scene();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
