/* `rank_<mode>_<chart>.bin` — a chart's local top five. See ranking.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "ranking.h"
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

int ez2_ranking_load(const char *root, const char *mode_name,
                     const char *song, int tier, ez2_ranking *out)
{
    static const char *const suffix[4] = { ".bin", "-hd.bin", "-shd.bin",
                                           "-ex.bin" };
    unsigned char raw[EZ2_RANK_BYTES];
    char sound[2048], name[512], path[2048];
    FILE *f;
    size_t got;

    if (out == 0)
        return EZ2_RANKING_ERR_ARG;
    ez2_ranking_defaults(out);
    if (root == 0 || mode_name == 0 || song == 0)
        return EZ2_RANKING_ERR_ARG;
    if (tier < 0 || tier > 3)
        tier = 0;

    if (!ez2_vfs_child(root, "sound", sound, sizeof sound))
        return EZ2_RANKING_ABSENT;

    snprintf(name, sizeof name, "rank_%s_%s%s", mode_name, song, suffix[tier]);
    if (!ez2_vfs_child(sound, name, path, sizeof path))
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

    memset(r->slots[place].name, 0, sizeof r->slots[place].name);
    strncpy(r->slots[place].name, name, EZ2_RANK_NAME);
    r->slots[place].name[EZ2_RANK_NAME] = 0;
    r->slots[place].score = score;
}
