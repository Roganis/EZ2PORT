/* `rank_<mode>_<chart>.bin` — a chart's local top five. See ranking.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "ranking.h"
#include "savefile.h"
#include "usersongs.h"
#include "vfs.h"

#include <stdio.h>
#include <string.h>

void ez2_ranking_defaults(ez2_ranking *out)
{
    int i;

    if (out == 0)
        return;
    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        memcpy(out->slots[i].name, EZ2_RANK_DEFAULT_NAME, EZ2_RANK_NAME);
        out->slots[i].name[EZ2_RANK_NAME] = 0;
        out->slots[i].score = 0;
    }
}

int ez2_ranking_parse(const unsigned char *data, size_t n, ez2_ranking *out)
{
    const unsigned char *sc;
    int i;

    if (data == 0 || out == 0)
        return EZ2_RANKING_ERR_ARG;
    if (n != EZ2_RANK_BYTES)
        return EZ2_RANKING_ERR_SIZE;

    /* Names first, all five, THEN the scores - two arrays, not five records.
     * That is how the missing-file branch fills them (two buffers, strides 8
     * and 4) and how every shipped file is laid out. */
    sc = data + EZ2_RANK_SLOTS * EZ2_RANK_NAME;
    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        memcpy(out->slots[i].name, data + i * EZ2_RANK_NAME, EZ2_RANK_NAME);
        out->slots[i].name[EZ2_RANK_NAME] = 0;
        out->slots[i].score = (int)((unsigned)sc[i * 4] |
                                    ((unsigned)sc[i * 4 + 1] << 8) |
                                    ((unsigned)sc[i * 4 + 2] << 16) |
                                    ((unsigned)sc[i * 4 + 3] << 24));
    }
    return EZ2_RANKING_OK;
}

void ez2_ranking_write(const ez2_ranking *r, unsigned char *buf)
{
    unsigned char *sc;
    int i;

    if (r == 0 || buf == 0)
        return;
    sc = buf + EZ2_RANK_SLOTS * EZ2_RANK_NAME;
    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        size_t len = strlen(r->slots[i].name);
        unsigned v = (unsigned)r->slots[i].score;

        if (len > EZ2_RANK_NAME)
            len = EZ2_RANK_NAME;
        /* SPACE padded, not zero padded - the binary's own spare default is
         * eight spaces (@0x49196c). */
        memset(buf + i * EZ2_RANK_NAME, ' ', EZ2_RANK_NAME);
        memcpy(buf + i * EZ2_RANK_NAME, r->slots[i].name, len);

        sc[i * 4]     = (unsigned char)(v & 0xff);
        sc[i * 4 + 1] = (unsigned char)((v >> 8) & 0xff);
        sc[i * 4 + 2] = (unsigned char)((v >> 16) & 0xff);
        sc[i * 4 + 3] = (unsigned char)((v >> 24) & 0xff);
    }
}

/* The secret-table flag - g_1b2eb70's stand-in (header comment). */
static int g_alt_tables;

void ez2_ranking_set_alt(int on) { g_alt_tables = on ? 1 : 0; }
int  ez2_ranking_get_alt(void)   { return g_alt_tables; }

int ez2_ranking_path(const char *root, const char *mode_name,
                     const char *song, int tier, char *out, size_t n)
{
    static const char *const suffix[4] = { ".bin", "-hd.bin", "-shd.bin",
                                           "-ex.bin" };
    char sound[2048], name[512];

    if (root == 0 || mode_name == 0 || song == 0 || out == 0)
        return 0;
    if (tier < 0 || tier > 3)
        tier = 0;

    snprintf(name, sizeof name, "%srank_%s_%s%s",
             g_alt_tables ? "e_" : "", mode_name, song, suffix[tier]);
    /* A user-song package (usersongs.h) keeps its tables beside its charts,
     * so nothing is written into the game tree for it. */
    if (ez2_usersongs_dir(song, sound, sizeof sound)) {
        if (ez2_vfs_child(sound, name, out, n))
            return 1;
        return (size_t)snprintf(out, n, "%s/%s", sound, name) < n;
    }

    if (!ez2_vfs_child(root, "sound", sound, sizeof sound))
        return 0;

    if (ez2_vfs_child(sound, name, out, n))
        return 1;

    /* No such file yet - which is the normal case for a chart nobody has
     * finished. The literal spelling is what the game would create. */
    return (size_t)snprintf(out, n, "%s/%s", sound, name) < n;
}

int ez2_ranking_load(const char *root, const char *mode_name,
                     const char *song, int tier, ez2_ranking *out)
{
    unsigned char raw[EZ2_RANK_BYTES];
    char path[2048];
    FILE *f;
    size_t got;

    if (out == 0)
        return EZ2_RANKING_ERR_ARG;
    ez2_ranking_defaults(out);
    if (root == 0 || mode_name == 0 || song == 0)
        return EZ2_RANKING_ERR_ARG;

    if (!ez2_ranking_path(root, mode_name, song, tier, path, sizeof path))
        return EZ2_RANKING_ABSENT;

    f = fopen(path, "rb");
    if (f == 0)
        return EZ2_RANKING_ABSENT;
    got = fread(raw, 1, sizeof raw, f);
    fclose(f);
    if (got != sizeof raw)
        return EZ2_RANKING_ERR_SIZE;

    return ez2_ranking_parse(raw, sizeof raw, out);
}

int ez2_ranking_place(const ez2_ranking *r, int score)
{
    int i;

    if (r == 0)
        return -1;
    for (i = 0; i < EZ2_RANK_SLOTS; i++)
        if (score > r->slots[i].score)
            return i;
    return -1;
}

void ez2_ranking_insert(ez2_ranking *r, int place, const char *name, int score)
{
    int i;

    if (r == 0 || name == 0 || place < 0 || place >= EZ2_RANK_SLOTS)
        return;
    for (i = EZ2_RANK_SLOTS - 1; i > place; i--)
        r->slots[i] = r->slots[i - 1];

    {
        size_t n = strlen(name);
        if (n > EZ2_RANK_NAME)
            n = EZ2_RANK_NAME;
        memset(r->slots[place].name, 0, sizeof r->slots[place].name);
        memcpy(r->slots[place].name, name, n);
    }
    r->slots[place].score = score;
}

/* Eight bytes, space padded - how the file holds a name and so how m456b20's
 * memcmp sees it. */
static void rank_pad(char out[EZ2_RANK_NAME], const char *name)
{
    size_t n = strlen(name);

    if (n > EZ2_RANK_NAME)
        n = EZ2_RANK_NAME;
    memset(out, ' ', EZ2_RANK_NAME);
    memcpy(out, name, n);
}

int ez2_ranking_merge(ez2_ranking *r, const char *name, int score)
{
    char cur[EZ2_RANK_NAME], row[EZ2_RANK_NAME];
    int i, j, at = EZ2_RANK_SLOTS - 1, already = 0;

    if (r == 0 || name == 0)
        return -1;
    rank_pad(cur, name);
    /* The original's walk, bottom up, so the HIGHEST matching row wins the
     * floor when a name somehow sits twice. */
    for (i = EZ2_RANK_SLOTS - 1; i >= 0; i--) {
        rank_pad(row, r->slots[i].name);
        if (memcmp(row, cur, EZ2_RANK_NAME) == 0) {
            if (r->slots[i].score < score)
                at = i;
            else
                already = 1;
        }
    }
    if (already)
        return -1;
    i = ez2_ranking_place(r, score);
    if (i < 0)
        return -1;
    for (j = at; j > i; j--)
        r->slots[j] = r->slots[j - 1];
    memset(r->slots[i].name, 0, sizeof r->slots[i].name);
    memcpy(r->slots[i].name, name,
           strlen(name) > EZ2_RANK_NAME ? EZ2_RANK_NAME : strlen(name));
    r->slots[i].score = score;
    return i;
}

void ez2_ranking_sort(ez2_ranking *r)
{
    int i, j;

    if (r == 0)
        return;
    /* The original's own shape: a selection sort that swaps only on a strict
     * `<`, so equal scores never trade places. @0x4507a8 / @0x466fe8. */
    for (i = 0; i < EZ2_RANK_SLOTS - 1; i++)
        for (j = i + 1; j < EZ2_RANK_SLOTS; j++)
            if (r->slots[i].score < r->slots[j].score) {
                ez2_rank_entry t = r->slots[i];
                r->slots[i] = r->slots[j];
                r->slots[j] = t;
            }
}

int ez2_ranking_save(const char *root, const char *mode_name,
                     const char *song, int tier, const ez2_ranking *r)
{
    unsigned char raw[EZ2_RANK_BYTES];
    char path[2048];

    if (r == 0 || root == 0 || mode_name == 0 || song == 0)
        return EZ2_RANKING_ERR_ARG;
    if (!ez2_ranking_path(root, mode_name, song, tier, path, sizeof path))
        return EZ2_RANKING_ERR_ARG;

    ez2_ranking_write(r, raw);
    return ez2_savefile_write(path, raw, sizeof raw) ? EZ2_RANKING_OK
                                                     : EZ2_RANKING_ERR_WRITE;
}

/* Names eight bytes apart fill bytes 8..47 with characters; fifty apart, those
 * are the first name's padding. */
static int moderank_packed(const unsigned char *raw)
{
    int k;

    for (k = EZ2_RANK_NAME; k < 48; k++)
        if (raw[k] < 0x20 || raw[k] > 0x7e)
            return 0;
    return 1;
}

int ez2_mode_ranking_load(const char *root, const char *mode_name,
                          const char *channel, int battle,
                          ez2_mode_ranking *out)
{
    unsigned char raw[EZ2_MODERANK_BYTES];
    char leaf[160], path[2048];
    FILE *f;
    size_t got;
    int k, packed;

    if (out == 0)
        return EZ2_RANKING_ERR_ARG;

    /* The creator's defaults (@0x458143): every slot EZ2AC_FN, every score
     * zero. */
    for (k = 0; k < EZ2_MODERANK_SLOTS; k++)
        snprintf(out->name[k], sizeof out->name[k], "%s",
                 EZ2_RANK_DEFAULT_NAME);
    memset(out->score, 0, sizeof out->score);
    if (root == 0 || mode_name == 0)
        return EZ2_RANKING_ERR_ARG;

    /* The four spellings the ctor builds (src/rankingctor.cpp): the channel
     * slots in before the battle suffix. */
    if (channel != 0)
        snprintf(leaf, sizeof leaf, "system\\ranking\\ranking_%s_%s%s.bin",
                 mode_name, channel, battle ? "_battle" : "");
    else
        snprintf(leaf, sizeof leaf, "system\\ranking\\ranking_%s%s.bin",
                 mode_name, battle ? "_battle" : "");
    if (!ez2_vfs_resolve(root, leaf, path, sizeof path))
        return EZ2_RANKING_ABSENT;
    f = fopen(path, "rb");
    if (f == 0)
        return EZ2_RANKING_ABSENT;
    got = fread(raw, 1, sizeof raw, f);
    fclose(f);
    if (got != sizeof raw)
        return EZ2_RANKING_ERR_SIZE;

    /* The layout the writer's stride bug produces (header comment): names
     * survive at 50-byte strides through the 792-byte region, scores are a
     * packed dword array at +792. */
    packed = channel != 0 && moderank_packed(raw);
    for (k = 0; k < EZ2_MODERANK_SLOTS; k++) {
        if (packed || k < EZ2_MODERANK_NAMED)
            memcpy(out->name[k], raw + (size_t)k * (packed ? EZ2_RANK_NAME : 50),
                   EZ2_RANK_NAME);
        else
            out->name[k][0] = 0;
        out->name[k][EZ2_RANK_NAME] = 0;
    }
    for (k = 0; k < EZ2_MODERANK_SLOTS; k++) {
        const unsigned char *p = raw + 792 + (size_t)k * 4;

        out->score[k] = (int)((unsigned)p[0] | ((unsigned)p[1] << 8) |
                              ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
    }
    return 0;
}

int ez2_mode_ranking_place(const ez2_mode_ranking *r, long score)
{
    int i;

    for (i = 0; r != 0 && i < EZ2_MODERANK_SLOTS; i++)
        if ((long)r->score[i] < score)
            return i;
    return EZ2_MODERANK_SLOTS;
}

int ez2_mode_ranking_submit(const char *root, const char *mode_name,
                            const char *channel, const char *name, long score)
{
    ez2_mode_ranking r;
    unsigned char raw[EZ2_MODERANK_BYTES];
    char dir[2048], path[2048 + 200], leaf[160], cur[EZ2_RANK_NAME], row[EZ2_RANK_NAME];
    int i, j, got, at = EZ2_MODERANK_SLOTS - 1;

    if (root == 0 || mode_name == 0 || channel == 0)
        return EZ2_RANKING_NOT_SAVED;
    if (name == 0 || !name[0])
        name = EZ2_RANK_DEFAULT_NAME;
    if (!ez2_vfs_child(root, "system", path, sizeof path) ||
        !ez2_vfs_child(path, "ranking", dir, sizeof dir))
        return EZ2_RANKING_NOT_SAVED;
    snprintf(leaf, sizeof leaf, "ranking_%s_%s.bin", mode_name, channel);
    if (!ez2_vfs_child(dir, leaf, path, sizeof path))
        snprintf(path, sizeof path, "%s/%s", dir, leaf);   /* its first score */

    got = ez2_mode_ranking_load(root, mode_name, channel, 0, &r);
    if (got == EZ2_RANKING_ERR_SIZE) {
        char bad[sizeof path + 8];

        snprintf(bad, sizeof bad, "%s.bad", path);
        if (!ez2_savefile_replace(path, bad))
            return EZ2_RANKING_NOT_SAVED;
        fprintf(stderr, "ranking: %s is damaged - kept as %s, a new board begins\n",
                path, bad);
    } else if (got < 0) {
        return EZ2_RANKING_NOT_SAVED;
    }

    rank_pad(cur, name);
    for (i = EZ2_MODERANK_SLOTS - 1; i >= 0; i--) {
        rank_pad(row, r.name[i]);
        if (memcmp(row, cur, EZ2_RANK_NAME) == 0) {
            if ((long)r.score[i] >= score)
                return -1;
            at = i;
        }
    }
    i = ez2_mode_ranking_place(&r, score);
    if (i >= EZ2_MODERANK_SLOTS)
        return -1;
    for (j = at; j > i; j--) {
        r.score[j] = r.score[j - 1];
        memcpy(r.name[j], r.name[j - 1], sizeof r.name[j]);
    }
    r.score[i] = (int)score;
    memcpy(r.name[i], cur, EZ2_RANK_NAME);
    r.name[i][EZ2_RANK_NAME] = 0;

    for (j = 0; j < EZ2_MODERANK_SLOTS; j++) {
        unsigned v = (unsigned)r.score[j];
        unsigned char *p = raw + 792 + (size_t)j * 4;

        /* a row the fifty-byte layout had no room to name */
        rank_pad(row, r.name[j][0] ? r.name[j] : EZ2_RANK_DEFAULT_NAME);
        memcpy(raw + (size_t)j * EZ2_RANK_NAME, row, EZ2_RANK_NAME);
        p[0] = (unsigned char)(v & 0xff);
        p[1] = (unsigned char)((v >> 8) & 0xff);
        p[2] = (unsigned char)((v >> 16) & 0xff);
        p[3] = (unsigned char)((v >> 24) & 0xff);
    }
    return ez2_savefile_write(path, raw, sizeof raw) ? i : EZ2_RANKING_NOT_SAVED;
}

int ez2_ranking_submit(const char *root, const char *mode_name,
                       const char *song, int tier,
                       const char *name, int score, ez2_ranking *out)
{
    ez2_ranking r;
    int place, got, alt = ez2_ranking_get_alt();

    if (name == 0)
        name = EZ2_RANK_DEFAULT_NAME;
    /* THE WRITE NEVER GOES TO e_rank_. m456b20 @0x456b20 builds its path
     * from 0x491c68 (`sound\rank_%s_%s.bin`) for both its read and its
     * write and never looks at g_1b2eb70; only the place test m456870
     * @0x456870 has the e_rank_ arm (0x4568dd). So under the hidden code a
     * score is placed against the secret table and merged into the plain
     * one. The port read and wrote e_rank_. */
    ez2_ranking_set_alt(0);
    got = ez2_ranking_load(root, mode_name, song, tier, &r);
    if (got == EZ2_RANKING_ERR_SIZE) {
        /* NOT A TABLE: a file cut short by a power loss. Refusing it lost
         * every later score on the chart, silently and for good. It is kept
         * beside the new one, which starts from the defaults `load` left. */
        char path[2048], bad[2048 + 8];

        if (ez2_ranking_path(root, mode_name, song, tier, path, sizeof path)) {
            snprintf(bad, sizeof bad, "%s.bad", path);
            if (ez2_savefile_replace(path, bad)) {
                fprintf(stderr, "ranking: %s is damaged - kept as %s, a new "
                                "table begins\n", path, bad);
                got = EZ2_RANKING_ABSENT;
            }
        }
    }
    if (got < 0) {
        ez2_ranking_set_alt(alt);
        if (out != 0)
            *out = r;
        return EZ2_RANKING_NOT_SAVED;
    }

    /* Sort BEFORE placing, as @0x450690 does - a table that reached the disk
     * out of order would otherwise decide the placement. */
    ez2_ranking_sort(&r);

    {
        ez2_ranking merged = r;

        place = ez2_ranking_merge(&merged, name, score);
        if (place >= 0 && ez2_ranking_save(root, mode_name, song, tier, &merged) < 0)
            place = EZ2_RANKING_NOT_SAVED;   /* `out` stays as read */
        else
            r = merged;
    }
    ez2_ranking_set_alt(alt);
    if (out != 0)
        *out = r;
    return place;
}
