/* Text plates: a plate's font, style and placement - never its words
 * (EZ2EDIT-ROADMAP.md step 8, MODDING.md decision 8, TEXT.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * tools/editor/text.py in C (retired in step 9; what the two agreed on is
 * golden in tests/test_plates.py). The
 * plates are the port's native-text manifests (text/manifest.ini,
 * manifest.songs.ini, manifest.lift.ini - the first to name a texture
 * wins); a theme's text/manifest.ini restyles their lines by key or
 * literal (ez2_textspec_overlay). A line:
 *
 *     line = KEY | x,baseline,cap | face[+oblique] | rrggbb[/halo] | align | max_width
 *
 * where KEY names a string (strings.ini, strings.<lang>.ini) or is a
 * "literal". The preview is the loader's own renderer (ez2/textspec.h),
 * called in-process with the edited lines as a scratch overlay - what
 * `ez2asset plate` does.
 */
#ifndef EZ2EDIT_PLATES_H
#define EZ2EDIT_PLATES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_plate_line {
    char   key[96];          /* "" when a literal */
    char   lit[160];
    int    is_lit;
    double x, baseline, cap;
    char   face[16];         /* bold light cjk cjkbold */
    int    oblique;
    char   colour[8];        /* rrggbb, lower case */
    char   halo[8];          /* "" for none */
    char   align[8];         /* left center right */
    int    max_width;
    int    themed;           /* in plate(): the theme restyled it */
} ez2_plate_line;

typedef struct ez2_plate {
    char section[512];                  /* the texture, as the manifest spells it */
    char size[32], mask[512], base[32]; /* "" when the manifest has none */
    int  has_size, has_mask, has_base;
    ez2_plate_line *lines;
    int  nlines;
} ez2_plate;

/* every plate of the port's manifests, sorted by norm()ed path */
int  ez2_plates_list(const char *text_dir, ez2_plate **out);
void ez2_plates_free(ez2_plate *p, int n);
/* one plate: the default lines, and the effective ones (the theme's
 * restyles applied, `themed` set); 0 when the texture has no plate */
int  ez2_plate_get(const char *text_dir, const char *theme, const char *rel,
                   ez2_plate *def, ez2_plate *eff, int *theme_has);
void ez2_plate_free(ez2_plate *p);

int  ez2_plate_parse_line(const char *value, ez2_plate_line *out);
void ez2_plate_format_line(const ez2_plate_line *l, char *out, size_t n);
/* the words a key shows (strings.ini, then strings.<lang>.ini), or "" */
const char *ez2_plate_word(const char *text_dir, const char *lang, const char *key);
/* settings.ini's Language= for a theme (the settings beside its themes/), or "" */
void ez2_plate_lang(const char *theme, char *out, size_t n);

/* only restyles of the plate's own words, checked as text.py checks them */
int  ez2_plate_check(const ez2_plate *def, const ez2_plate_line *lines, int n, char *err, size_t errn);
/* <theme>/text/manifest.ini: the lines that differ from the port's own
 * (or with n < 0 the plate's section removed); 1, or 0 with why */
int  ez2_plate_save(const char *text_dir, const char *theme, const char *rel,
                    const ez2_plate_line *lines, int n, char *err, size_t errn);
/* one section of a theme text manifest replaced, or removed (n < 0),
 * keeping the rest of the file - the copy deleted when no section is left */
int  ez2_plate_write_section(const char *file, const char *section, const ez2_plate_line *lines, int n);

/* The plate rendered as the loader renders it - the manifests, then the
 * theme's text/manifest.ini (or `overlay` in its place when given) - `scale`
 * times its tile; a `base =` plate over its art (`base_file`, the texture
 * it replaces). Top-down RGBA, malloc'd, *w by *h; 0 with why. */
unsigned char *ez2_plate_render(const char *text_dir, const char *lang, const char *overlay,
                                const char *rel, const char *base_file, int scale,
                                int *w, int *h, char *err, size_t errn);

#ifdef __cplusplus
}
#endif

#endif
