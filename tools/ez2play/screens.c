/* ez2play/screens.c - the manifest screens: one runner for every flavour
 * screen that is a clip, a timer and a key (ez2/screenspec.h, MODDING.md 2.4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The manifest says WHAT: the clips by family, their cells and offsets, the
 * sounds, and the phases with their ticks and keys. This says HOW, once, the
 * way the six C screens it replaces did: a black frame, the phase's clip at
 * its age (or its last frame held), the credit plate where the manifest asks
 * for it, a fade-out when the phase says so, START or any play key read only
 * after the phase's minimum, and the frame pacer between frames. The C
 * screens remain as the fallback for a tree with no screens/ folder, and
 * they are what the manifests were transcribed from - the addresses are in
 * the .ini files' own comments. */
#include "ez2play.h"

#include "../../ez2/screenspec.h"
#include "../../ez2/util.h"
#include "../../platform/common/ezinspect.h"
#include "../../ez2/textspec.h"
#include "../../ez2/ttf.h"

#include <stdlib.h>

/* The family a mode's variant paths are picked by: cv2, catch, radio or
 * the default. */
static const char *family_of(const char *mode_name)
{
    ez2_mode m = mode_name ? ez2_mode_from_name(mode_name) : EZ2_MODE_UNKNOWN;

    if (m == EZ2_MODE_CV2)   return "cv2";
    if (m == EZ2_MODE_CATCH) return "catch";
    if (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO) return "radio";
    return "";
}

/* The default manifest beside the executable, then the FIRST theme that
 * carries one overlays its art (ez2/theme.h; a theme's timing keys are
 * refused by the reader and counted). */
/* ---- MANIFEST HOT RELOAD (MODDING.md 2.6) --------------------------------
 *
 * The screen that is up holds an ACTIVE spec - the runner's, the title's,
 * the mode select's, or one of the four C screens' - and every asset it
 * opened through the helpers here is on a REGISTRY with what it was asked
 * for: a path-keyed literal, or a role with its fallback and its %s
 * argument. The frame pacer (core.c) ticks this every frame; every thirty
 * frames the manifest files the spec was read from are stat'ed, and when
 * one moved the spec is re-read IN PLACE (its storage is the screen's, so
 * every pointer into it stays good) and the registry is walked: an asset
 * whose role now names another path is re-read under the same handle
 * (ezTextureReloadFrom, ez2_bga_clip_reload_from), and every asset takes
 * its position again. The runner's text plates are re-rendered. Timing
 * keys change in place too, since the runner reads them from the spec each
 * frame - which is what editing the port's own manifests wants; a theme's
 * copy is still refused those. */
#define REG_MAX 512
typedef struct {
    void *h;
    int   kind;                         /* 0 texture, 1 clip, 2 sound */
    int   is_role;
    char  key[EZ2_SCREEN_ROLE];         /* the literal, or the role */
    char  fallback[EZ2_SCREEN_PATH];
    char  arg[64];
    char  mode[32];
    char  ref[EZ2_SCREEN_PATH + 64];    /* the path it was opened from */
} RegEntry;

static struct {
    ez2_screen_spec *spec;
    char  file[64];
    char  root[1024];
    struct { char f[1024]; unsigned long long m; } w[8];
    int   nw;
    RegEntry reg[REG_MAX];
    int   nreg;
    void (*on_change)(void);            /* the runner's plate re-render */
    long  frame;
} g_act;

/* the files the last screen_spec_for read, in order */
static struct { char f[1024]; unsigned long long m; } g_read[8];
static int g_nread;

/* A watched file's stamp: a hash of its bytes, 0 when it cannot be read.
 * NOT its mtime: stat gives whole seconds, so a manifest saved twice inside
 * one second (the editor's drag right after another write, a script) kept
 * its stamp and the running screen never re-laid itself - ez2edit_step7b's
 * flaky `live-relays`. A manifest is a few KB, read twice a second. */
static unsigned long long file_stamp(const char *file)
{
    FILE *f = fopen(file, "rb");
    unsigned long long h = 1469598103934665603ULL;     /* FNV-1a */
    int c;

    if (!f)
        return 0;
    while ((c = getc(f)) != EOF) {
        h ^= (unsigned char)c;
        h *= 1099511628211ULL;
    }
    fclose(f);
    return h ? h : 1;
}

static void note_read(const char *path)
{
    if (g_nread < 8) {
        snprintf(g_read[g_nread].f, sizeof g_read[0].f, "%s", path);
        g_read[g_nread].m = file_stamp(path);
        g_nread++;
    }
}

/* The clip player's question (scene/bga.h): a theme's position for a
 * texture a clip loaded, from the active spec's roles. */
static int spec_texture_offset(const char *path, float *x, float *y)
{
    return g_act.spec ? ez2_screen_role_offset(g_act.spec, path, x, y) : 0;
}

void screen_spec_activate(ez2_screen_spec *spec, const char *file)
{
    int i;
    ez2_bga_set_texture_offset_hook(spec_texture_offset);
    g_act.spec = spec;
    snprintf(g_act.file, sizeof g_act.file, "%s", file ? file : "");
    for (i = 0; i < g_nread; i++) {
        snprintf(g_act.w[i].f, sizeof g_act.w[i].f, "%s", g_read[i].f);
        g_act.w[i].m = g_read[i].m;
    }
    g_act.nw = g_nread;
    g_act.nreg = 0;
    g_act.on_change = 0;
}

void screen_spec_set_root(const char *root)
{
    snprintf(g_act.root, sizeof g_act.root, "%s", root ? root : "");
}

/* A THEME'S WIDESCREEN ANCHOR (decision 9) for a registered handle: a
 * named role's own `anchor =` (a `base.leaf` texture role falls back to its
 * base's), or the path-keyed role matching what was opened. 0 clears it, so
 * a reload that dropped the key restores the screen's own anchor. */
static void apply_anchor(const ez2_screen_spec *s, const RegEntry *e)
{
    int a = 0;

    if (!s || e->kind == 2)
        return;
    if (!e->is_role) {
        a = ez2_screen_role_anchor(s, e->ref);
    } else if (e->kind == 1) {
        const ez2_screen_clip *c = ez2_screen_clip_get(s, e->key);
        a = c ? c->anchor : 0;
    } else {
        const ez2_screen_texture *t = ez2_screen_texture_get(s, e->key);
        if (!(t && t->anchor)) {
            char base[EZ2_SCREEN_ROLE];
            char *dot;
            snprintf(base, sizeof base, "%s", e->key);
            dot = strchr(base, '.');
            if (dot) {
                *dot = 0;
                t = ez2_screen_texture_get(s, base);
            }
        }
        a = t ? t->anchor : 0;
    }
    if (e->kind == 0)
        ezTextureSetAnchor((EzTexture *)e->h, a);
    else
        ez2_bga_clip_set_anchor((ez2_bga_clip *)e->h, a);
}

static void reg_add(void *h, int kind, int is_role, const char *key,
                    const char *fallback, const char *arg, const char *mode,
                    const char *ref)
{
    RegEntry *e;
    if (!h || g_act.nreg >= REG_MAX)
        return;
    e = &g_act.reg[g_act.nreg++];
    e->h = h;
    e->kind = kind;
    e->is_role = is_role;
    snprintf(e->key, sizeof e->key, "%s", key ? key : "");
    snprintf(e->fallback, sizeof e->fallback, "%s", fallback ? fallback : "");
    snprintf(e->arg, sizeof e->arg, "%s", arg ? arg : "");
    snprintf(e->mode, sizeof e->mode, "%s", mode ? mode : "");
    snprintf(e->ref, sizeof e->ref, "%s", ref ? ref : "");
    apply_anchor(g_act.spec, e);
}

int screen_spec_for(const char *file, ez2_screen_spec *spec)
{
    char path[2048], rel[300];
    int i, have = 0;

    g_nread = 0;
    snprintf(rel, sizeof rel, "screens/%s", file);
    snprintf(path, sizeof path, "%s/screens/%s", g_exe_dir[0] ? g_exe_dir : ".", file);
    if (ez2_screenspec_load(path, spec)) {
        have = 1;
        ezInspectWatchManifest(path);
        note_read(path);
    }
    for (i = 0; i < ez2_theme_count(); i++) {
        if (ez2_theme_find_in(i, rel, path, sizeof path)) {
            int applied;
            /* A SCREEN THE PORT DOES NOT SHIP IS THE THEME'S OWN - a custom
             * screen its flow file inserts (ez2/flowspec.h) - and the first
             * theme carrying it is read in FULL, phases and all; a later
             * theme's copy overlays its art as for any screen. The art-only
             * rule guards the port's screens, not a theme's. */
            if (!have) {
                have = ez2_screenspec_load(path, spec);
                ezInspectWatchManifest(path);
                note_read(path);
                if (have)
                    printf("theme: %s - a custom screen\n", path);
                continue;
            }
            applied = ez2_screenspec_overlay(path, spec);
            ezInspectWatchManifest(path);
            note_read(path);
            printf("theme: %s - %d art key%s applied%s\n", path, applied,
                   applied == 1 ? "" : "s",
                   spec->refused ? " (timing keys ignored: a theme may not change them)" : "");
            break;
        }
    }
    return have;
}

/* A sound the manifest names as the ctor does (.wav) where the tree ships
 * .ssf - the same spelling gap every C screen bridged by hand. */
static EzSound *open_sound(const char *root, const char *ref)
{
    char path[2048], alt[EZ2_SCREEN_PATH + 8];
    size_t n;

    if (!ref || !ref[0])
        return 0;
    if (ez2_vfs_resolve(root, ref, path, sizeof path))
        return ezSoundLoad(path);
    n = strlen(ref);
    if (n > 4 && ez2_ci_equal(ref + n - 4, ".wav")) {
        snprintf(alt, sizeof alt, "%.*s.ssf", (int)(n - 4), ref);
        if (ez2_vfs_resolve(root, alt, path, sizeof path))
            return ezSoundLoad(path);
    }
    return 0;
}

/* Start the phase's sound, if it names one that opened. */
static void phase_sound(const ez2_screen_spec *spec, EzSound *const *snd, int phase)
{
    const ez2_screen_sound *d = ez2_screen_sound_get(spec, spec->phase[phase].sound);

    if (d && snd[d - spec->sound])
        ezSoundPlay(snd[d - spec->sound], d->loop);
}

/* ---- the roles a C screen asks for ------------------------------------- */

const char *screen_clip_ref(const ez2_screen_spec *s, const char *mode_name,
                            const char *role, const char *fallback)
{
    const ez2_screen_clip *c = ez2_screen_clip_get(s, role);
    const char *p = c ? ez2_screen_variant_path(c->path, c->npath, family_of(mode_name)) : 0;
    return p && p[0] ? p : fallback;
}

const char *screen_sound_ref(const ez2_screen_spec *s, const char *mode_name,
                             const char *role, const char *fallback)
{
    const ez2_screen_sound *d = ez2_screen_sound_get(s, role);
    const char *p = d ? ez2_screen_variant_path(d->path, d->npath, family_of(mode_name)) : 0;
    return p && p[0] ? p : fallback;
}

const char *screen_texture_ref(const ez2_screen_spec *s, const char *mode_name,
                               const char *role, const char *fallback)
{
    const ez2_screen_texture *t = ez2_screen_texture_get(s, role);
    const char *p = t ? ez2_screen_variant_path(t->path, t->npath, family_of(mode_name)) : 0;
    return p && p[0] ? p : fallback;
}

const char *screen_movie_ref(const ez2_screen_spec *s, const char *mode_name,
                             const char *role, const char *fallback)
{
    const ez2_screen_movie *mv = ez2_screen_movie_get(s, role);
    const char *p = mv ? ez2_screen_variant_path(mv->path, mv->npath, family_of(mode_name)) : 0;
    return p && p[0] ? p : fallback;
}

void screen_clip_xy(const ez2_screen_spec *s, const char *role, float *x, float *y)
{
    const ez2_screen_clip *c = ez2_screen_clip_get(s, role);
    *x = c ? c->x : 0.0f;
    *y = c ? c->y : 0.0f;
}

void screen_texture_xy(const ez2_screen_spec *s, const char *role,
                       float dx, float dy, float *x, float *y)
{
    const ez2_screen_texture *t = ez2_screen_texture_get(s, role);
    *x = t && t->has_xy ? t->x : dx;
    *y = t && t->has_xy ? t->y : dy;
}

/* A clip by role: the manifest's path (or the code's), resolved and opened,
 * with the role's cells stored. `arg` fills a `%s` in the path, or is 0. */
/* The cells a role sets on its clip, stored (again) into the handle. */
static void clip_set_cells(const ez2_screen_clip *c, ez2_bga_clip *clip, const char *mode_name)
{
    int k;
    for (k = 0; c && k < c->ncell; k++) {
        ez2_mode m = mode_name ? ez2_mode_from_name(mode_name) : EZ2_MODE_UNKNOWN;
        char img[EZ2_SCREEN_PATH + 16];
        if (strstr(c->cell[k].path, "%02d")) {
            if ((int)m < 0) continue;
            snprintf(img, sizeof img, c->cell[k].path, (int)m + 1);
        } else {
            snprintf(img, sizeof img, "%s", c->cell[k].path);
        }
        ez2_bga_clip_set_texture(clip, c->cell[k].layer, 0, img);
    }
}

/* A role's path with its argument filled in. */
static void role_ref(const char *ref, const char *arg, char *out, size_t n)
{
    if (arg && ref && strstr(ref, "%s"))
        snprintf(out, n, ref, arg);
    else if (arg && ref && strstr(ref, "%d"))
        snprintf(out, n, ref, atoi(arg));
    else
        snprintf(out, n, "%s", ref ? ref : "");
}

ez2_bga_clip *screen_clip_open(const ez2_screen_spec *s, const char *root,
                               const char *mode_name, const char *role,
                               const char *fallback, const char *arg)
{
    const char *ref = screen_clip_ref(s, mode_name, role, fallback);
    const ez2_screen_clip *c = ez2_screen_clip_get(s, role);
    char full[EZ2_SCREEN_PATH + 64], path[2048];
    ez2_bga_clip *clip;
    int k;

    if (!ref || !ref[0])
        return 0;
    role_ref(ref, arg, full, sizeof full);
    if (root && root[0])
        screen_spec_set_root(root);
    if (!ez2_vfs_resolve(root, full, path, sizeof path) ||
        (clip = ez2_bga_clip_open(path)) == 0)
        return 0;
    if (c && c->has_xy)
        ez2_bga_clip_set_offset(clip, c->x, c->y);
    reg_add(clip, 1, 1, role, fallback, arg, mode_name, full);
    for (k = 0; c && k < c->ncell; k++) {
        ez2_mode m = mode_name ? ez2_mode_from_name(mode_name) : EZ2_MODE_UNKNOWN;
        char img[EZ2_SCREEN_PATH + 16];
        if (strstr(c->cell[k].path, "%02d")) {
            if ((int)m < 0) continue;
            snprintf(img, sizeof img, c->cell[k].path, (int)m + 1);
        } else {
            snprintf(img, sizeof img, "%s", c->cell[k].path);
        }
        ez2_bga_clip_set_texture(clip, c->cell[k].layer, 0, img);
    }
    return clip;
}

EzSound *screen_sound_open(const ez2_screen_spec *s, const char *root,
                           const char *mode_name, const char *role,
                           const char *fallback)
{
    const char *ref = screen_sound_ref(s, mode_name, role, fallback);
    EzSound *snd = open_sound(root, ref);

    if (root && root[0])
        screen_spec_set_root(root);
    if (snd)
        reg_add(snd, 2, 1, role, fallback, 0, mode_name, ref);
    return snd;
}

/* A sound's file for a ref the way open_sound finds it - the .wav asked,
 * the .ssf shipped. */
static int sound_file_for(const char *root, const char *ref, char *out, size_t n)
{
    size_t len;
    char alt[EZ2_SCREEN_PATH + 8];

    if (!ref || !ref[0])
        return 0;
    if (ez2_vfs_resolve(root, ref, out, n))
        return 1;
    len = strlen(ref);
    if (len > 4 && ez2_ci_equal(ref + len - 4, ".wav")) {
        snprintf(alt, sizeof alt, "%.*s.ssf", (int)(len - 4), ref);
        return ez2_vfs_resolve(root, alt, out, n);
    }
    return 0;
}

/* A texture by role, registered for the hot reload. `role` may be
 * `base.leaf` with `arg` = leaf: the role's own path if it has one, else
 * the base role's pattern (or `fallback`) with the argument filled in -
 * the mode select's plates. */
EzTexture *screen_texture_open(const ez2_screen_spec *s, const char *mode_name,
                               const char *role, const char *fallback,
                               const char *arg)
{
    char base[EZ2_SCREEN_ROLE], full[EZ2_SCREEN_PATH + 64];
    const char *own = screen_texture_ref(s, mode_name, role, 0), *ref;
    const char *dot;
    EzTexture *t;
    float x, y;

    snprintf(base, sizeof base, "%s", role);
    if (arg && (dot = strchr(base, '.')) != 0)
        base[dot - base] = 0;
    ref = own ? own : screen_texture_ref(s, mode_name, base, fallback);
    /* the argument fills a pattern the manifest's own path still holds
     * (`Time_%d`); a `plate.<leaf>` role's own full path has none, and
     * role_ref copies it unchanged */
    role_ref(own ? own : ref, arg, full, sizeof full);
    t = ezTextureLoad(full);
    if (t && (ez2_screen_texture_get(s, role) ? ez2_screen_texture_get(s, role)->has_xy : 0)) {
        screen_texture_xy(s, role, 0.0f, 0.0f, &x, &y);
        (void)x; (void)y;               /* positions are the screen's to read */
    }
    reg_add(t, 0, 1, role, fallback, arg, mode_name, full);
    return t;
}

/* How many times a screen has re-laid itself from a changed manifest -
 * read by the editor running the session in-process (EZ2EDIT-ROADMAP.md
 * 7b) to tell a live re-lay from a screen that reads its layout once. */
int g_screen_relays;

/* THE TICK, from the frame pacer. */
void screen_spec_tick(void)
{
    int i, moved = 0, refreshed = 0;

    if (!g_act.spec || g_act.nw == 0)
        return;
    if (++g_act.frame % 30)
        return;
    /* a cabinet watches nothing until the inspector is up (PERF-REVIEW.md
     * M3): a manifest re-read twice a second is for someone editing it */
    if (!ezInspectWatching())
        return;
    for (i = 0; i < g_act.nw; i++) {
        unsigned long long m = file_stamp(g_act.w[i].f);
        if (m != 0 && m != g_act.w[i].m) {
            g_act.w[i].m = m;
            moved = 1;
        }
    }
    if (!moved)
        return;
    {
        char file[64];
        ez2_screen_spec *spec = g_act.spec;
        RegEntry reg[REG_MAX];
        int nreg = g_act.nreg;
        void (*on_change)(void) = g_act.on_change;

        snprintf(file, sizeof file, "%s", g_act.file);
        memcpy(reg, g_act.reg, (size_t)nreg * sizeof reg[0]);
        if (!screen_spec_for(file, spec))
            return;
        screen_spec_activate(spec, file);         /* fresh watch times */
        memcpy(g_act.reg, reg, (size_t)nreg * sizeof reg[0]);
        g_act.nreg = nreg;
        g_act.on_change = on_change;
        for (i = 0; i < nreg; i++) {
            RegEntry *e = &g_act.reg[i];
            char full[EZ2_SCREEN_PATH + 64];
            float x = 0, y = 0;
            int has = 0;

            if (e->is_role) {
                if (e->kind == 2) {
                    snprintf(full, sizeof full, "%s",
                             screen_sound_ref(spec, e->mode, e->key, e->fallback));
                } else if (e->kind == 1) {
                    const ez2_screen_clip *c = ez2_screen_clip_get(spec, e->key);
                    role_ref(screen_clip_ref(spec, e->mode, e->key, e->fallback), e->arg,
                             full, sizeof full);
                    if (c && c->has_xy) { x = c->x; y = c->y; has = 1; }
                } else {
                    char base[EZ2_SCREEN_ROLE];
                    const char *own = screen_texture_ref(spec, e->mode, e->key, 0), *dot;
                    snprintf(base, sizeof base, "%s", e->key);
                    if (e->arg[0] && (dot = strchr(base, '.')) != 0)
                        base[dot - base] = 0;
                    role_ref(own ? own : screen_texture_ref(spec, e->mode, base, e->fallback),
                             e->arg, full, sizeof full);
                }
            } else {
                snprintf(full, sizeof full, "%s", screen_role_ref(spec, e->key));
                has = ez2_screen_role_offset(spec, full, &x, &y);
            }
            if (strcmp(full, e->ref) != 0) {
                int ok = 0;
                if (e->kind == 0)
                    ok = ezTextureReloadFrom((EzTexture *)e->h, full);
                else if (e->kind == 2) {
                    char path[2048];
                    if (sound_file_for(g_act.root, full, path, sizeof path))
                        ok = ezSoundReloadFrom((EzSound *)e->h, path);
                } else {
                    char path[2048];
                    if (ez2_vfs_resolve(g_act.root, full, path, sizeof path))
                        ok = ez2_bga_clip_reload_from((ez2_bga_clip *)e->h, path);
                }
                printf("manifest: %s -> %s%s\n", e->key, full, ok ? "" : " (could not reload)");
                if (ok) {
                    snprintf(e->ref, sizeof e->ref, "%s", full);
                    refreshed++;
                }
            }
            apply_anchor(spec, e);
            if (e->kind == 2)
                ;                               /* a sound has no position */
            else if (e->kind == 0)
                ezTextureSetOffset((EzTexture *)e->h, has ? x : 0.0f, has ? y : 0.0f);
            else {
                ez2_bga_clip_set_offset((ez2_bga_clip *)e->h, has ? x : 0.0f, has ? y : 0.0f);
                if (e->is_role)
                    clip_set_cells(ez2_screen_clip_get(spec, e->key), (ez2_bga_clip *)e->h, e->mode);
                ez2_bga_clip_refresh_offsets((ez2_bga_clip *)e->h);
            }
        }
        if (on_change)
            on_change();
        printf("manifest: %s reloaded while the screen was up (%d asset%s re-read)\n",
               file, refreshed, refreshed == 1 ? "" : "s");
        g_screen_relays++;
    }
}

/* A screen's spec on the heap (a spec is ~180 KB, screenspec.h), replacing
 * the one a previous visit loaded; null when there is no manifest. */
ez2_screen_spec *screen_spec_reload(ez2_screen_spec *old, const char *file)
{
    ez2_screen_spec *s = (ez2_screen_spec *)malloc(sizeof *s);

    free(old);
    if (s == 0)
        return 0;
    if (!screen_spec_for(file, s)) {
        free(s);
        screen_spec_activate(0, 0);
        return 0;
    }
    screen_spec_activate(s, file);
    return s;
}

/* The path a C screen should use for a literal it was written with: the
 * manifest's, when a role keyed by that path exists (screenspec.h), else
 * the literal itself. */
const char *screen_role_ref(const ez2_screen_spec *s, const char *literal)
{
    const char *p = s ? ez2_screen_any_ref(s, literal) : 0;
    return p ? p : literal;
}

/* ---- native text plates ------------------------------------------------- */

/* A plate rendered once with the port's face (ez2/ttf.h, the same rule as
 * core.c's conversion screen): white ink, the alpha from the ink, in a
 * screen-wide strip whose top is the plate's y. The words are the strings
 * file's for `string`, else the literal. 0 when no face is installed - the
 * caller then prints the pixel font. */
typedef struct { EzTexture *tex; int h; const char *words; } TextPlate;

static const char *plate_words(const ez2_screen_text *t)
{
    const char *s = t->key[0] ? ez2_textspec_string(t->key) : 0;
    return s && s[0] ? s : t->text;
}

static void plate_render(const ez2_screen_text *t, TextPlate *out)
{
    static char font[1024];
    static int have_font = -1;
    int W = 640, H = (int)(t->size * 2.0f) + 8, i, ax;
    unsigned char *rgb, *rgba;

    memset(out, 0, sizeof *out);
    out->words = plate_words(t);
    out->h = H;
    if (!out->words || !out->words[0])
        return;
    if (have_font < 0)
        have_font = ez2_ttf_find(font, sizeof font) ? 1 : 0;
    if (!have_font)
        return;
    rgb = (unsigned char *)calloc((size_t)W * (size_t)H * 3, 1);
    rgba = (unsigned char *)malloc((size_t)W * (size_t)H * 4);
    if (!rgb || !rgba) { free(rgb); free(rgba); return; }
    ax = (int)t->x;
    if (ez2_ttf_render_at(font, out->words, rgb, W, H, ax, H - (int)(t->size * 0.5f) - 4,
                          t->size, t->align == 1 ? 1 : t->align == 2 ? 0 : 2)) {
        for (i = 0; i < W * H; i++) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = rgb[i * 3];
        }
        out->tex = ezTextureFromPixels(rgba, W, H);
    }
    free(rgb);
    free(rgba);
}

static void plate_draw(const ez2_screen_text *t, const TextPlate *p)
{
    if (p->tex)
        draw_texture(p->tex, 0.0f, t->y, 640.0f, (float)p->h, t->color);
    else if (p->words && p->words[0])
        ezDrawText((int)t->x - (t->align == 1 ? (int)strlen(p->words) * 4 : 0),
                   (int)t->y, p->words, t->color);
}

/* Open a spec's clips (the cells filled), sounds and plates - shared by the
 * screen runner and the play overlay. Returns how many clips opened. */
typedef struct {
    ez2_bga_clip *clip[EZ2_SCREEN_CLIPS];
    EzSound      *snd[EZ2_SCREEN_SOUNDS];
    TextPlate     plate[EZ2_SCREEN_TEXTS];
} SpecAssets;

static int assets_open(const ez2_screen_spec *spec, SpecAssets *a,
                       const char *root, const char *mode_name)
{
    const char *fam = family_of(mode_name);
    ez2_mode m = mode_name ? ez2_mode_from_name(mode_name) : EZ2_MODE_UNKNOWN;
    int i, opened = 0;

    memset(a, 0, sizeof *a);
    for (i = 0; i < spec->nclip; i++) {
        const ez2_screen_clip *c = &spec->clip[i];
        const char *ref = ez2_screen_variant_path(c->path, c->npath, fam);
        char path[2048];
        int k;

        if (!ref || !ez2_vfs_resolve(root, ref, path, sizeof path) ||
            (a->clip[i] = ez2_bga_clip_open(path)) == 0)
            continue;
        opened++;
        (void)k; (void)m;
        if (c->has_xy)
            ez2_bga_clip_set_offset(a->clip[i], c->x, c->y);
        clip_set_cells(c, a->clip[i], mode_name);
        if (root && root[0])
            screen_spec_set_root(root);
        reg_add(a->clip[i], 1, 1, c->role, 0, 0, mode_name, ref);
    }
    for (i = 0; i < spec->nsound; i++) {
        const char *ref = ez2_screen_variant_path(spec->sound[i].path, spec->sound[i].npath, fam);
        a->snd[i] = open_sound(root, ref);
        if (a->snd[i])
            reg_add(a->snd[i], 2, 1, spec->sound[i].role, 0, 0, mode_name, ref);
    }
    for (i = 0; i < spec->ntext; i++)
        plate_render(&spec->text[i], &a->plate[i]);
    return opened;
}

static void assets_free(SpecAssets *a)
{
    int i;
    for (i = 0; i < EZ2_SCREEN_SOUNDS; i++)
        if (a->snd[i]) { ezSoundStop(a->snd[i]); ezSoundFree(a->snd[i]); }
    for (i = 0; i < EZ2_SCREEN_CLIPS; i++)
        ez2_bga_clip_free(a->clip[i]);
    for (i = 0; i < EZ2_SCREEN_TEXTS; i++)
        if (a->plate[i].tex) ezTextureFree(a->plate[i].tex);
}

/* The plates of a phase (1-based), and the ones for every phase. */
static void plates_draw(const ez2_screen_spec *spec, const SpecAssets *a, int phase1)
{
    int i;
    for (i = 0; i < spec->ntext; i++)
        if (spec->text[i].phase == 0 || spec->text[i].phase == phase1)
            plate_draw(&spec->text[i], &a->plate[i]);
}

/* The plates' words for a skin, `{text.<role>}`: a plate outside its phase
 * says nothing, as the classic screen shows nothing there. */
static void plates_words(menu_scene *m, const ez2_screen_spec *spec,
                         const SpecAssets *a, int phase1)
{
    char name[EZ2_SCREEN_ROLE + 8];
    int i;

    for (i = 0; i < spec->ntext; i++) {
        const ez2_screen_text *t = &spec->text[i];

        snprintf(name, sizeof name, "text.%s", t->role);
        menu_scene_word(m, name, (t->phase == 0 || t->phase == phase1) &&
                        a->plate[i].words ? a->plate[i].words : "");
    }
}

static int press_matches(const ez2_screen_phase *ph, const EzInputEvent *e)
{
    if (!e->down)
        return 0;
    if (ph->press == EZ2_SCREEN_PRESS_ANY)
        return 1;
    if (ph->press == EZ2_SCREEN_PRESS_PLAYKEY)
        return any_play_key(e);
    if (ph->press == EZ2_SCREEN_PRESS_START)
        return e->channel == EZ_IN_START || e->channel == EZ_IN_P2_START;
    return 0;
}

/* A texture or clip opened by a C screen, given the offset its role sets
 * (ez2_screen_role_offset, by the path's tail) - so a theme's `x = / y =`
 * on any of the four screens' roles moves the thing without a role name at
 * the draw. */
EzTexture *screen_texture_load(const ez2_screen_spec *s, const char *path)
{
    EzTexture *t = ezTextureLoad(path);
    float x, y;

    if (t && s && ez2_screen_role_offset(s, path, &x, &y))
        ezTextureSetOffset(t, x, y);
    if (t && s == g_act.spec)
        reg_add(t, 0, 0, path, 0, 0, 0, path);
    return t;
}

ez2_bga_clip *screen_clip_load(const ez2_screen_spec *s, const char *path)
{
    ez2_bga_clip *c = ez2_bga_clip_open(path);
    float x, y;

    if (c && s && ez2_screen_role_offset(s, path, &x, &y))
        ez2_bga_clip_set_offset(c, x, y);
    if (c && s == g_act.spec)
        reg_add(c, 1, 0, path, 0, 0, 0, path);
    return c;
}

static ez2_screen_spec *g_runner_spec;
static SpecAssets       g_runner_assets;
static const char      *g_runner_root, *g_runner_mode;

/* On a manifest change: the runner's plates re-rendered from the new
 * spec (clips and their positions are handled by the registry). */
static void runner_on_change(void)
{
    int i;
    for (i = 0; i < EZ2_SCREEN_TEXTS; i++)
        if (g_runner_assets.plate[i].tex) {
            ezTextureFree(g_runner_assets.plate[i].tex);
            g_runner_assets.plate[i].tex = 0;
        }
    for (i = 0; i < g_runner_spec->ntext; i++)
        plate_render(&g_runner_spec->text[i], &g_runner_assets.plate[i]);
}

int run_screen_spec(const char *root, const char *mode_name, const char *file,
                    int frame_limit, const char *shot)
{
    ez2_screen_spec *specp = screen_spec_reload(g_runner_spec, file);
    SpecAssets *ap = &g_runner_assets;
    ez2_bga_clip **clip = ap->clip;
    EzSound **snd = ap->snd;
    int i, opened, frames = 0, age = 0, phase = 0, level = 255, fading = 0, held = 0;
    int rc;
    menu_scene *msc = 0;

    g_runner_spec = specp;
    if (!specp || specp->nphase < 1)
        return -1;                                  /* no manifest: the caller's C */
#define spec (*specp)
#define a (*ap)

    g_screen = spec.name[0] ? spec.name : "clip"; trace_screen();
    g_runner_root = root;
    g_runner_mode = mode_name;
    opened = assets_open(&spec, &a, root, mode_name);
    /* A theme's scene behind the screen (SCENE-RENDERER.md step 4): drawn
     * first, the phase's clip over it - the clip is the screen's content,
     * not a backdrop. */
    msc = menu_skin_open(&spec);
    if (msc && mode_name)
        scene_mode_words(menu_scene_raw(msc), (int)ez2_mode_from_name(mode_name));
    g_act.on_change = runner_on_change;
    /* A screen of clips with none of them found is skipped, as the C screens
     * skip theirs; a custom screen of plates alone has nothing to miss. */
    if (opened == 0 && spec.nclip > 0) {
        printf("(%s: clip missing - skipped)\n", spec.name);
        menu_scene_close(msc);
        assets_free(&a);
        return 1;
    }
    (void)i;

    /* the first phase's sound starts with the screen */
    phase_sound(&spec, snd, 0);

    while (ezPlatformPump()) {
        const ez2_screen_phase *ph = &spec.phase[phase];
        const ez2_screen_clip *pc = ez2_screen_clip_get(&spec, ph->clip);
        ez2_bga_clip *cur = pc ? clip[pc - spec.clip] : 0;
        int n = cur ? ez2_bga_clip_frames(cur) : 0;
        EzInputEvent ev[32];
        int nev, k, pressed = 0, ended = 0, leave = 0, done;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;

        if (msc) {
            int end = ph->end_ticks > 0 ? ph->end_ticks : n;

            menu_scene_signal(msc, EZS_SIG_MENU_PAGE, (float)phase);
            menu_scene_signal(msc, EZS_SIG_PHASE_PROGRESS,
                              end > 0 ? (float)(age < end ? age : end) / (float)end : 0.0f);
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, spec.credit ? 1.0f : 0.0f);
            if (mode_name && ez2_mode_from_name(mode_name) != EZ2_MODE_UNKNOWN)
                menu_scene_signal(msc, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
            plates_words(msc, &spec, &a, phase + 1);
            {
                /* THE DECK: what the phase's press= takes, once its minimum
                 * is past - leaving the screen, or going on to its next
                 * phase (press_matches, below) */
                DeckHints dh;
                int act = ph->press_leaves || phase + 1 >= spec.nphase ? EZS_ACT_SKIP
                                                                       : EZS_ACT_NEXT;
                int side, k;

                deck_hints_clear(&dh);
                if (!fading && age > ph->min_ticks && ph->press != EZ2_SCREEN_PRESS_NONE)
                    for (side = 0; side < 2; side++) {
                        if (ph->press != EZ2_SCREEN_PRESS_START) {
                            deck_hints_keys(&dh, side, DECK_KEY1, DECK_KEY1 + 4, act);
                            dh.side[side][DECK_TT] = dh.side[side][DECK_PEDAL] = (unsigned char)act;
                        }
                        if (ph->press != EZ2_SCREEN_PRESS_PLAYKEY)
                            dh.side[side][DECK_START] = (unsigned char)act;
                        for (k = 0; ph->press == EZ2_SCREEN_PRESS_ANY && k < 4; k++)
                            dh.fx[k] = (unsigned char)act;
                    }
                menu_scene_deck(msc, &dh);
            }
        }
        ezBeginFrame();
        fill_screen(0xff000000);
        if (!menu_skin_draw(msc)) {
            menu_scene_draw(msc);
            if (cur && n > 0 && (!fading || level > 0)) {
                int f = age;
                if (f >= n)
                    f = pc->hold ? n - 1 : f;
                ez2_bga_clip_draw_at(cur, f, pc->x, pc->y);
            }
            plates_draw(&spec, &a, phase + 1);
            if (spec.credit)
                credit_plate_draw(root);
        }
        if (fading)
            draw_fade(level > 0 ? level : 0);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        age++;

        nev = menu_events(ev, 32, TT_NONE);
        if (spec.coins)
            credit_pump(ev, nev);
        for (k = 0; k < nev; k++)
            if (press_matches(ph, &ev[k]))
                pressed = 1;

        done = !cur || n <= 0 || age >= n;
        if (!fading) {
            if (ph->end_done && done && age >= ph->min_ticks)
                ended = 1;
            if (ph->end_ticks > 0 && age >= ph->end_ticks)
                ended = 1;
            if (ph->end_coin && g_credit.have != 0)
                ended = 1;
            if (pressed && age > ph->min_ticks) {
                if (ph->press_leaves)
                    leave = 1;
                else
                    ended = 1;
            }
            if (ph->fade_at > 0 && age >= ph->fade_at)
                fading = 1;
            if (ended && !leave) {
                if (ph->fade > 0 && ph->fade_at == 0)
                    fading = 1;                  /* fade in place, picture held */
                else if (phase + 1 < spec.nphase) {
                    phase++;
                    age = 0;
                    phase_sound(&spec, snd, phase);
                } else {
                    leave = 1;
                }
            }
        }
        if (fading) {
            /* the phase's step, or a theme's pace and its gap's hold */
            level -= transition_step(1, ph->fade > 0 ? ph->fade : 255);
            if (transition_gone(level, &held))
                leave = 1;
        }
        if (leave) {
            take_shot(shot);                     /* the screen's last frame */
            break;
        }
        frame_pace();
    }
    rc = ezPlatformPump();
    menu_scene_close(msc);
    assets_free(&a);
    g_act.on_change = 0;
    (void)clip; (void)snd;
    return rc;
#undef spec
#undef a
}

/* ---- an overlay on the play screen (ez2/flowspec.h's [overlay.*]) --------
 *
 * The same manifest, its FIRST phase only, drawn over the play field each
 * frame by the play loop: the phase's clip at its age, the plates, until
 * the phase's press or its ticks. No sound, no fade, no credit plate - it is
 * a hint over a game in progress, and it never touches the game. */
static struct {
    ez2_screen_spec *spec;
    SpecAssets a;
    int age, live;
} g_ov;

int screen_overlay_begin(const char *root, const char *mode_name, const char *file)
{
    screen_overlay_end();
    g_ov.spec = screen_spec_reload(0, file);
    if (!g_ov.spec || g_ov.spec->nphase < 1) {
        free(g_ov.spec);
        g_ov.spec = 0;
        return 0;
    }
    assets_open(g_ov.spec, &g_ov.a, root, mode_name);
    g_ov.age = 0;
    g_ov.live = 1;
    return 1;
}

void screen_overlay_frame(const EzInputEvent *ev, int nev)
{
    const ez2_screen_phase *ph;
    const ez2_screen_clip *pc;
    ez2_bga_clip *cur;
    int k, n;

    if (!g_ov.live)
        return;
    ph = &g_ov.spec->phase[0];
    pc = ez2_screen_clip_get(g_ov.spec, ph->clip);
    cur = pc ? g_ov.a.clip[pc - g_ov.spec->clip] : 0;
    n = cur ? ez2_bga_clip_frames(cur) : 0;
    if (cur && n > 0) {
        int f = g_ov.age;
        if (f >= n)
            f = pc->hold ? n - 1 : f;
        ez2_bga_clip_draw_at(cur, f, pc->x, pc->y);
    }
    plates_draw(g_ov.spec, &g_ov.a, 1);
    g_ov.age++;
    for (k = 0; k < nev; k++)
        if (g_ov.age > ph->min_ticks && press_matches(ph, &ev[k]))
            g_ov.live = 0;
    if (ph->end_ticks > 0 && g_ov.age >= ph->end_ticks)
        g_ov.live = 0;
    if (ph->end_done && n > 0 && g_ov.age >= n && g_ov.age >= ph->min_ticks)
        g_ov.live = 0;
}

int screen_overlay_live(void) { return g_ov.live; }

void screen_overlay_end(void)
{
    if (g_ov.spec) {
        assets_free(&g_ov.a);
        free(g_ov.spec);
        g_ov.spec = 0;
    }
    g_ov.live = 0;
}

/* ---- scenes behind the menus (SCENE-RENDERER.md step 4) -------------------
 *
 * A screen's manifest - a theme's, since the port ships none - may name a
 * scene role, [scene.background]: an EZ2SKIN project drawn full-canvas
 * behind the screen, which then skips its own background art. Only when
 * settings.ini says `Scenes = on` (or EZ2_SCENES=1) and never in faithful
 * mode. The screen's logic is untouched: it tells the scene its menu state
 * each frame (item, count, the wheel's scroll) and its moments (move,
 * decide, back), and the scene only draws. If the scene fails or goes over
 * its budget, menu_scene_draw returns 0 and the screen draws its own
 * background as it always did.
 *
 * With EZ2_SCENE_RECORD every such screen records what its scene is told
 * (SCENE-RENDERER.md step 5), named by g_screen - with no theme scene too,
 * on a recorder that draws nothing, so a skin's menus are authored from a
 * run of the plain port. */

struct menu_scene {
    ez2_scene *scene;
    double     last;            /* the wall clock at the last draw */
    int        skin;            /* [scene.skin]: the whole screen (menu_skin_draw) */
    int        coins;           /* g_credit.have at the last draw, -1 before */
    DeckHints  deck;            /* what the controls do now (menu_scene_deck) */
};

/* THE SKIN (SKIN-EDITOR-ROADMAP.md A1): [scene.skin] is the WHOLE screen -
 * the screen runs its logic, draws none of its art, clips, plates or text,
 * and feeds the scene; [scene.background] is the lighter option, a scene
 * behind the classic screen. A manifest with both uses the skin (P4). */
/* A skin by its role alone (`skin.5RadioMix`: the Radio modes' channel
 * select, from select.ini) - no fallback to the screen's [scene.skin] nor
 * to a background: 0 when the theme has none. */
menu_scene *menu_skin_open_role(const struct ez2_screen_spec *spec, const char *role)
{
    const char *env = getenv("EZ2_SCENES"), *rec = getenv("EZ2_SCENE_RECORD");
    menu_scene *m;

    if (spec && role && ez2_screen_scene_get(spec, role) && !ez2_faithful() &&
        (g_cfg.scenes || (env && env[0] && env[0] != '0'))) {
        m = menu_scene_open(spec, role);
        if (m) {
            m->skin = 1;
            return m;
        }
    }
    /* a recorded run (EZ2_SCENE_RECORD) hears the screen without a skin
     * too: the recorder alone, the classic screen drawn */
    if (rec && rec[0] && role)
        return menu_scene_open(spec, role);
    return 0;
}

/* menu_skin_open_role on a manifest by name (the theme's over the port's),
 * read for this alone: the screen's active spec stays as it is. */
menu_scene *menu_skin_open_file(const char *file, const char *role)
{
    ez2_screen_spec *spec = (ez2_screen_spec *)calloc(1, sizeof *spec);
    menu_scene *m = 0;

    if (spec && screen_spec_for(file, spec))
        m = menu_skin_open_role(spec, role);
    free(spec);
    return m;
}

menu_scene *menu_skin_open(const struct ez2_screen_spec *spec)
{
    const char *env = getenv("EZ2_SCENES");
    menu_scene *m;

    if (spec && ez2_screen_scene_get(spec, "skin") && !ez2_faithful() &&
        (g_cfg.scenes || (env && env[0] && env[0] != '0'))) {
        m = menu_scene_open(spec, "skin");
        if (m) {
            m->skin = 1;
            return m;
        }
    }
    return menu_scene_open(spec, "background");
}

int menu_scene_is_skin(const menu_scene *m)
{
    return m && m->skin;
}

menu_scene *menu_scene_open(const struct ez2_screen_spec *spec, const char *role)
{
    const char *env = getenv("EZ2_SCENES");
    const char *rec = getenv("EZ2_SCENE_RECORD");
    char path[512];
    int cw = 640, ch = 480;
    menu_scene *m;
    ez2_scene *sc = 0;

    if (ez2_faithful() || !role)
        return 0;
    if ((g_cfg.scenes || (env && env[0] && env[0] != '0')) && spec &&
        ez2_screen_scene_file(spec, role, path, sizeof path)) {
        ezGetCanvas(&cw, &ch);
        sc = ez2_scene_open(path, cw * 2, ch * 2);
        /* a menu draws the game's 60 frames a second, whatever the
         * display's refresh (frame_pace): its budget is half of one */
        ez2_scene_set_rate(sc, 60.0);
    }
    if (rec && rec[0]) {
        if (!sc)
            sc = ez2_scene_open_recorder();
        ez2_scene_record(sc, rec, g_screen);
    }
    if (!sc)
        return 0;
    m = (menu_scene *)calloc(1, sizeof *m);
    if (!m) {
        ez2_scene_close(sc);
        return 0;
    }
    m->scene = sc;
    m->last = -1.0;
    m->coins = -1;
    return m;
}

/* A screen the theme skins: its manifest (the theme's over the port's)
 * names a [scene.skin]. */
int screen_has_skin(const char *file)
{
    ez2_screen_spec *spec = (ez2_screen_spec *)calloc(1, sizeof *spec);
    int has;

    if (!spec)
        return 0;
    has = screen_spec_for(file, spec) && ez2_screen_scene_get(spec, "skin") != 0;
    free(spec);
    return has;
}

/* THE THEME'S PACE BETWEEN SCREENS (the owner, 2026-10-02: the way from
 * one screen to the next is the theme's transition and the loading, never
 * a wait the classic screens kept). With a theme's way between screens, a
 * classic in-between screen that only holds its art on a timer - the mode
 * intro between stages, the ranking's interlude, the song's eyecatch - is
 * not run, unless the theme skins it (`file`: its manifest; 0 = none can). */
int screen_paced_out(const char *file)
{
    return transition_paced() && !(file && screen_has_skin(file));
}

/* WARM THE THEME'S SCENES (the owner, 2026-10-02: a way between screens
 * must not stall). The first time the scene library draws a project it
 * builds the GPU pipelines the project uses and bakes its logos - a fifth
 * of a second for a menu, more for a title - and the game stood still for
 * it at the start of every screen's arrival, the gap's picture frozen. At
 * boot, every scene the theme's screens name is opened, drawn once off
 * screen at the size the screen opens it, and closed: the library keeps
 * what it built (one renderer for every scene; logo bakes within a memory
 * budget), so the screens open on a frame's work. The mode select's is
 * drawn once per mode with the plates' names (its logos show the game's
 * words); of the play screen's skins only the first. EZ2_SCENE_WARM=0
 * skips it. */
void scene_warm_theme(void)
{
    static const char *const files[] = {
        "title.ini", "modeselect.ini", "select.ini", "result.ini", "ranking.ini",
        "play.ini", "transition.ini", "warning.ini", "warningshort.ini",
        "modeintro.ini", "interlude.ini", "gameover.ini", "ending.ini"
    };
    const char *env = getenv("EZ2_SCENES"), *warm = getenv("EZ2_SCENE_WARM");
    ez2_screen_spec *spec;
    double t0 = ezTimeMsF();
    int f, i, n = 0, cw = SCREEN_W, ch = SCREEN_H;

    if (ez2_faithful() || !(g_cfg.scenes || (env && env[0] && env[0] != '0')) ||
        (warm && warm[0] == '0'))
        return;
    spec = (ez2_screen_spec *)calloc(1, sizeof *spec);
    if (!spec)
        return;
    ezGetCanvas(&cw, &ch);
    ezBeginFrame();
    for (f = 0; f < (int)(sizeof files / sizeof files[0]); f++) {
        int mode_select = strcmp(files[f], "modeselect.ini") == 0;

        memset(spec, 0, sizeof *spec);
        if (!screen_spec_for(files[f], spec))
            continue;
        for (i = 0; i < spec->nscene; i++) {
            char path[512];
            ez2_scene *sc;
            EzsClock ck;
            int m, last;

            /* the play screen's skins - one a mode and seats, a theme's
             * twenty - are pictures more than pipelines: one builds what
             * they share, and each loads its own with its stage */
            if (i > 0 && strcmp(files[f], "play.ini") == 0)
                break;
            if (!ez2_screen_scene_file(spec, spec->scene[i].role, path, sizeof path))
                continue;
            sc = ez2_scene_open(path, cw * 2, ch * 2);
            if (!sc)
                continue;
            memset(&ck, 0, sizeof ck);
            ck.song_ms = -1.0;
            last = mode_select && strcmp(spec->scene[i].role, "skin") == 0 ? EZ2_MODE_CV2 : 0;
            /* the way between screens draws mixed with a screen */
            if (strcmp(files[f], "transition.ini") == 0)
                ez2_scene_transition(sc, "", 0.5f, 1);
            for (m = 0; m <= last; m++) {
                if (last)
                    mode_scene_warm_words(sc, m);
                ez2_scene_draw(sc, &ck, 0.0f, 0.0f, (float)cw, (float)ch);
            }
            ez2_scene_close(sc);
            n++;
        }
    }
    free(spec);
    fill_screen(0xff000000);
    ezEndFrame();
    ezPresent();
    if (n)
        ezLogf("scene: %d theme scenes warmed in %.0f ms\n", n, ezTimeMsF() - t0);
}

/* What every screen shows the same way: the credit plate (P3 - credits and
 * coins are data like the rest; a skin that leaves them out is a
 * stripped-down variant), and a coin landing. */
void scene_credit_feed(ez2_scene *s, int *coins_seen)
{
    ez2_scene_signal(s, EZS_SIG_CREDITS, (float)ez2_credit_count(&g_credit));
    ez2_scene_signal(s, EZS_SIG_COINS,
                     g_credit.need > 0 ? (float)(g_credit.have % g_credit.need) : 0.0f);
    ez2_scene_signal(s, EZS_SIG_COINS_PER_CREDIT, (float)g_credit.need);
    ez2_scene_signal(s, EZS_SIG_FREE_PLAY, g_credit.need == 0 ? 1.0f : 0.0f);
    ez2_scene_signal(s, EZS_SIG_CREDIT_ENOUGH, ez2_credit_enough(&g_credit) ? 1.0f : 0.0f);
    if (*coins_seen >= 0 && g_credit.have > *coins_seen)
        ez2_scene_hit(s, EZS_HIT_COIN, -1, -1.0);
    *coins_seen = g_credit.have;
}

static void menu_scene_common(menu_scene *m)
{
    scene_credit_feed(m->scene, &m->coins);
    scene_deck_feed(m->scene, &m->deck);
}

void menu_scene_deck(menu_scene *m, const DeckHints *h)
{
    if (m && h)
        m->deck = *h;
}

static int menu_scene_render(menu_scene *m)
{
    EzsClock ck;
    double now = ezTimeMsF();
    int cw = 640, ch = 480, drew;

    menu_scene_common(m);
    memset(&ck, 0, sizeof ck);
    ck.song_ms = -1.0;                  /* no song: the scene's own clock */
    /* A menu is paced to the game's 60 ticks a second, so a tick is its
     * frame - and a skin's clips are the screen's, which advance one frame
     * a tick: the scene's clock is the tick, never the wall (which also
     * puts it somewhere else on every replay under --fast, ez2edit's live
     * screen and the shots). */
    ck.dt_ms = m->last < 0 ? 0.0f : 1000.0f / 60.0f;
    (void)now;
    m->last = now;
    ezGetCanvas(&cw, &ch);
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    drew = ez2_scene_draw(m->scene, &ck, 0.0f, 0.0f, (float)cw, (float)ch);
    ezPopAnchor();
    return drew;
}

int menu_scene_draw(menu_scene *m)
{
    /* a skin draws the whole screen in menu_skin_draw, never as a backdrop */
    if (!m || m->skin)
        return 0;
    return menu_scene_render(m);
}

int menu_skin_draw(menu_scene *m)
{
    if (!m || !m->skin)
        return 0;
    /* A skin that fails, or that the budget turns off, is the classic
     * screen from that frame on - the screen's own drawing is the fallback. */
    return menu_scene_render(m);
}

void menu_scene_menu(menu_scene *m, int item, int count, float scroll)
{
    if (!m)
        return;
    ez2_scene_signal(m->scene, EZS_SIG_MENU_ITEM, (float)item);
    ez2_scene_signal(m->scene, EZS_SIG_MENU_COUNT, (float)count);
    ez2_scene_signal(m->scene, EZS_SIG_MENU_POSITION,
                     count > 1 ? (float)item / (float)(count - 1) : 0.0f);
    ez2_scene_signal(m->scene, EZS_SIG_MENU_SCROLL, scroll);
}

void menu_scene_event(menu_scene *m, unsigned hit)
{
    if (m)
        ez2_scene_hit(m->scene, hit, -1, -1.0);
}

void menu_scene_signal(menu_scene *m, unsigned id, float value)
{
    if (m)
        ez2_scene_signal(m->scene, id, value);
}

void menu_scene_text(menu_scene *m, unsigned id, const char *utf8)
{
    if (m)
        ez2_scene_text(m->scene, id, utf8);
}

void menu_scene_movie(menu_scene *m, const char *slot, ez2_bga_video *v, double seconds)
{
    if (!m || !v || !ez2_scene_wants_image(m->scene, slot))
        return;
    ez2_scene_image_live(m->scene, slot, ez2_bga_video_frame(v, seconds));
}

void menu_scene_word(menu_scene *m, const char *name, const char *utf8)
{
    if (m)
        ez2_scene_word(m->scene, name, utf8);
}

void scene_song_words(ez2_scene *s, const char *key, int level,
                      const char *mode_name, const char *tier)
{
    char rel[160], lv[16], tw[8];
    const char *title = 0;
    size_t i;

    if (!s)
        return;
    /* ONE SPELLING for every screen: the song table's names are lower case
     * ("nm"), the stage's upper ("NM", as the game prints them). */
    for (i = 0; tier && tier[i] && i + 1 < sizeof tw; i++)
        tw[i] = (char)toupper((unsigned char)tier[i]);
    tw[i] = 0;
    if (key && key[0]) {
        snprintf(rel, sizeof rel, "system/songname/%s.abm", key);
        title = ez2_textspec_words(rel);
    }
    ez2_scene_text(s, EZS_TEXT_TITLE, title ? title : key);
    /* the chart's key, `{song}`: what EZ2SKIN asks ez2play --song for when
     * it makes a recorded play's own background video */
    ez2_scene_word(s, "song", key ? key : "");
    snprintf(lv, sizeof lv, "%d", level);
    ez2_scene_text(s, EZS_TEXT_LEVEL, level > 0 && level < 99 ? lv : "");
    ez2_scene_text(s, EZS_TEXT_MODE, mode_name);
    ez2_scene_text(s, EZS_TEXT_TIER, tw);
}

ez2_scene *menu_scene_raw(menu_scene *m)
{
    return m ? m->scene : 0;
}

void menu_scene_close(menu_scene *m)
{
    if (!m)
        return;
    deck_forget(m->scene);
    ez2_scene_close(m->scene);
    free(m);
}
