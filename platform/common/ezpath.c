/* Asset path resolution, shared by every platform backend.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Backend-independent: it needs a window and a renderer no more than a file
 * does, and both the SDL_Renderer and the OpenGL backends need it identically.
 */
#include "../../ez2/theme.h"
#include "../../ez2/thread.h"
#include "../platform.h"

#include <SDL3/SDL.h>

/* ---- files -------------------------------------------------------------- */

static const char *g_assetRoot = ".";

void ezSetAssetRoot(const char *root)   /* not in the seam; bring-up helper */
{
    ez2_before_change();
    g_assetRoot = root ? root : ".";
}

/* The case-insensitive directory scan, one component at a time.
 *
 * NOT SDL_GlobDirectory: that recurses. Pointed at the game's asset root it
 * returns 292,799 entries, and it would do that once per path component of
 * every texture load. SDL_EnumerateDirectory reads one level. */
typedef struct {
    const char *want;
    char        found[256];
    int         hit;
} FindCase;

static SDL_EnumerationResult SDLCALL find_case(void *userdata, const char *dir,
                                               const char *fname)
{
    FindCase *fc = (FindCase *)userdata;
    (void)dir;

    if (SDL_strcasecmp(fname, fc->want) == 0) {
        SDL_strlcpy(fc->found, fname, sizeof fc->found);
        fc->hit = 1;
        return SDL_ENUM_SUCCESS;   /* stop */
    }
    return SDL_ENUM_CONTINUE;
}

/* Resolve a game path - backslashes, and whatever case the call site felt like
 * - against the asset tree.
 *
 * This is not optional politeness. src/modeselectctor.cpp asks for
 * "System\PatchNote\..." and "system\modeselect\..." three lines apart, and
 * the prior RE records asset folders that differ only in case between songs
 * (EZ2REWRITE reverse-engineering/bga-engine.md). A Windows filesystem hid all
 * of it; ours does not.
 *
 * NOT CACHED, AND MEASURED RATHER THAN ASSUMED. This carried a TODO to cache
 * the per-directory listings. The numbers say no:
 *
 *     exact hit                     0.0015 ms
 *     case miss, 60-entry dir       0.0517 ms
 *     case miss, 493-entry dir      0.1418 ms
 *
 * so a miss is ~95x a hit and scales with the directory - but nothing loops on
 * a miss per frame, and the heaviest real user (resolving all 1,318 Radio
 * stage charts) costs 0.227 s in total. A screen constructor's ~30 loads is
 * about 4 ms, once.
 *
 * Against that, a cache here has a real correctness hazard: the port CREATES
 * files in directories it also resolves - `ez2_ranking_path` looks up a rank
 * file that `ez2_ranking_save` may have just written - so a stale listing
 * would hide it. Paying a known 0.14 ms to avoid an unknown staleness bug is
 * the right trade until a profile says otherwise. */
static int resolve_walk_in(const char *root, const char *gamePath, char *out, int outSize)
{
    char want[256];
    char cur[1024];
    const char *p = gamePath;
    size_t curlen;

    if (gamePath == 0 || out == 0 || outSize <= 0)
        return 0;

    SDL_strlcpy(cur, root, sizeof cur);
    curlen = SDL_strlen(cur);

    while (*p) {
        size_t n = 0;
        SDL_PathInfo info;

        while (*p == '/' || *p == '\\')
            p++;
        while (*p && *p != '/' && *p != '\\' && n + 1 < sizeof want)
            want[n++] = *p++;
        want[n] = 0;
        if (n == 0)
            break;

        if (curlen + 1 + n + 1 > sizeof cur)
            return 0;

        /* Fast path: the name is already spelled the way the disk has it. */
        cur[curlen] = '/';
        SDL_memcpy(cur + curlen + 1, want, n + 1);

        if (!SDL_GetPathInfo(cur, &info)) {
            FindCase fc;
            size_t en;

            fc.want = want;
            fc.hit = 0;
            fc.found[0] = 0;

            cur[curlen] = 0;                      /* back to the parent */
            SDL_EnumerateDirectory(cur, find_case, &fc);
            if (!fc.hit)
                return 0;

            en = SDL_strlen(fc.found);
            if (curlen + 1 + en + 1 > sizeof cur)
                return 0;
            cur[curlen] = '/';
            SDL_memcpy(cur + curlen + 1, fc.found, en + 1);
        }
        curlen = SDL_strlen(cur);
    }

    if ((int)curlen + 1 > outSize)
        return 0;
    SDL_memcpy(out, cur, curlen + 1);
    return 1;
}

/* ---- the drop-in case ---------------------------------------------------
 *
 * THE WHOLE POINT OF THE WINDOWS BUILD is a folder you copy onto a cabinet and
 * run, so the common case is the executable sitting IN the data folder with
 * nobody around to pass `--root`. This answers "am I in one?".
 *
 * It is a PROBE, not an assumption, and that is what makes it safe to apply on
 * every platform rather than only on Windows: the port's own build tree has no
 * `sound/` and no `system/` in it, so a developer running `build/ez2play` still
 * gets the old behaviour (the cwd, or whatever `--root` says) and only a real
 * data folder answers yes. Both names are checked case-insensitively for the
 * reason ../../ez2/vfs.h gives at length - the shipped tree's spelling is not
 * the game's own spelling, and `System` and `system` both occur.
 *
 * A flag or EZ2_ROOT still wins: this is the default, not an override. */
static int has_child_ci(const char *dir, const char *name)
{
    FindCase fc;

    fc.want = name;
    fc.hit = 0;
    fc.found[0] = 0;
    SDL_EnumerateDirectory(dir, find_case, &fc);
    return fc.hit;
}

int ezExeDir(char *out, int outSize)
{
    const char *base = SDL_GetBasePath();
    size_t n;

    if (out == 0 || outSize <= 0)
        return 0;
    out[0] = 0;
    if (base == 0)
        return 0;

    n = SDL_strlen(base);
    /* SDL hands back a trailing separator; the resolver appends its own. */
    while (n > 1 && (base[n - 1] == '/' || base[n - 1] == '\\'))
        n--;
    if ((int)n + 1 > outSize)
        return 0;
    SDL_memcpy(out, base, n);
    out[n] = 0;

    /* SDL hands back a Windows path with backslashes, and everything that
     * appends to a root here appends a forward slash - so an unnormalised root
     * produces `C:\Final EX/sound/...`. Both open, but only one of them is
     * readable in a log or a settings file, and the port prints this one. */
    {
        char *q;
        for (q = out; *q; q++)
            if (*q == '\\')
                *q = '/';
    }
    return 1;
}

int ezAssetRootHere(char *out, int outSize)
{
    if (!ezExeDir(out, outSize))
        return 0;
    if (!has_child_ci(out, "sound") || !has_child_ci(out, "system")) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

/* THE GAME ASKS FOR `.bmp` AND THE TREE SHIPS `.abm`, and there is not one
 * `.bmp` in it - see docs/PORTING.md section 8. Every texture the port loaded
 * before now was named `.abm` by our own code, so this never came up; the
 * moment a path comes from the ORIGINAL's own format string it does.
 *
 *     system\songname\%s.bmp   @0x48cfb8   the song title picture
 *     system\discsmall\%s.bmp  @0x48cfd0   the disc art beside it
 *
 * The swap is a FALLBACK, not a rewrite: a real `.bmp` would still win if one
 * ever existed, and nothing else about the walk changes. */
int ezPathBmpToAbm(const char *path, char *out, int outSize)
{
    size_t n;

    if (path == 0 || out == 0)
        return 0;
    n = SDL_strlen(path);
    if (n < 4 || (int)n + 1 > outSize)
        return 0;
    if (SDL_strcasecmp(path + n - 4, ".bmp") != 0)
        return 0;

    SDL_memcpy(out, path, n - 4);
    SDL_memcpy(out + n - 4, ".abm", 5);
    return 1;
}

static int resolve_walk(const char *gamePath, char *out, int outSize)
{
    return resolve_walk_in(g_assetRoot, gamePath, out, outSize);
}

/* ---- the HD pack, which is a THEME ----------------------------------------
 *
 * The pack used to be a layer of its own between the mods and the game tree.
 * MODDING.md section 5, decision 5, folds it into the theme list
 * (ez2/theme.h): ezHdPackSet appends it as the LAST theme, so a theme's own
 * art beats the pack's upscale of the original's, and the texture lookup
 * below walks every theme in order with the pack's spellings (`.dds`, the
 * raw `.abm`, the `.bmp` -> `.abm` swap) tried per theme. Nothing about what
 * a pack contains changes; tools/hdpack.py's layout is a theme's layout. */

void ezHdPackSet(const char *dir)
{
    if (dir && dir[0])
        ez2_theme_add(dir);
}

const char *ezHdPack(void)
{
    /* "is there anything that could carry a texture" - the callers only
     * test the pointer */
    return ez2_theme_count() > 0 ? ez2_theme_dir(0) : 0;
}

int ezPathAssetRel(const char *resolved, char *out, int outSize)
{
    size_t rootlen;
    const char *rel;

    if (!resolved || !out || !g_assetRoot[0])
        return 0;
    rootlen = SDL_strlen(g_assetRoot);
    while (rootlen > 0 && (g_assetRoot[rootlen - 1] == '/' || g_assetRoot[rootlen - 1] == '\\'))
        rootlen--;
    if (SDL_strncasecmp(resolved, g_assetRoot, rootlen) != 0)
        return 0;
    rel = resolved + rootlen;
    if (*rel != '/' && *rel != '\\')
        return 0;
    SDL_strlcpy(out, rel + 1, (size_t)outSize);
    return 1;
}

int ezPathHdResolve(const char *resolved, char *out, int outSize)
{
    char rel[1024], dds[1024], swapped[1024];
    size_t len;
    int i, n = ez2_theme_count();

    if (n == 0 || !resolved || !out)
        return 0;
    /* the path relative to the asset root - a literal path elsewhere (a
     * user-song package, a tool's argument) has no theme counterpart */
    if (!ezPathAssetRel(resolved, rel, (int)sizeof rel))
        return 0;
    /* per theme: the pack's compressed form first (ez2/dds.h) - the same
     * name with .dds for .abm or .bmp - then the raw .abm the earlier packs
     * wrote, then the .bmp -> .abm swap the game tree itself needs */
    len = SDL_strlen(rel);
    dds[0] = 0;
    if (len > 4 && len < sizeof dds && rel[len - 4] == '.') {
        SDL_memcpy(dds, rel, len - 4);
        SDL_memcpy(dds + len - 4, ".dds", 5);
    }
    if (!ezPathBmpToAbm(rel, swapped, (int)sizeof swapped))
        swapped[0] = 0;
    for (i = 0; i < n; i++) {
        if (dds[0] && ez2_theme_find_in(i, dds, out, (size_t)outSize))
            return 1;
        if (ez2_theme_find_in(i, rel, out, (size_t)outSize))
            return 1;
        if (swapped[0] && ez2_theme_find_in(i, swapped, out, (size_t)outSize))
            return 1;
    }
    return 0;
}

/* THE PACK CARRIES VIDEO TOO, and it cannot do it under the source's own
 * name: the game's movies are `.spv` (ASF/WMV, media/video.h) and what an
 * upscaler writes is an `.mp4`, so the mirror rule that works for textures -
 * same relative path, same name - needs the extension swapped. A song's
 * `Video/10chiara/10chiara.spv` is the pack's
 * `Video/10chiara/10chiara.mp4`, and a screen's
 * `system/SongSelect/bg/SongSelect_BG.spv` its `.mp4` beside it; nothing
 * else about the walk changes, so a pack with only some of the 162 movies
 * upscaled is fine and the rest play from the game tree.
 *
 * (tools/vsr/upscale_video.py writes exactly these paths.) */
int ezPathHdVideo(const char *resolved, char *out, int outSize)
{
    char rel[1024];
    size_t len;

    if (ez2_theme_count() == 0 || !resolved || !out)
        return 0;
    if (!ezPathAssetRel(resolved, rel, (int)sizeof rel))
        return 0;
    len = SDL_strlen(rel);
    if (len < 5 || len + 1 > sizeof rel || rel[len - 4] != '.')
        return 0;
    SDL_memcpy(rel + len - 4, ".mp4", 5);
    return ez2_theme_find(rel, out, (size_t)outSize);
}

int ezPathResolve(const char *gamePath, char *out, int outSize)
{
    char swapped[1024];

    if (resolve_walk(gamePath, out, outSize))
        return 1;
    if (!ezPathBmpToAbm(gamePath, swapped, (int)sizeof swapped))
        return 0;
    return resolve_walk(swapped, out, outSize);
}
