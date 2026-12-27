/* The keysound voices. See kezvoice.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "kezvoice.h"

#include "mixparam.h"
#include "score.h"

#include <string.h>

static ez2_kez_entry *entry_at(ez2_kez *k, int entry)
{
    if (k == 0 || entry < 0 || entry >= EZ2_KEZ_ENTRIES)
        return 0;
    return &k->entries[entry];
}

void ez2_kez_reset(ez2_kez *k)
{
    int i;

    if (k == 0)
        return;
    memset(k->cursor, 0, sizeof k->cursor);
    for (i = 0; i < EZ2_KEZ_ENTRIES; i++) {
        k->entries[i].sample    = EZ2_KEZ_NONE;
        k->entries[i].voice     = EZ2_KEZ_NONE;
        k->entries[i].track_vol = EZ2_MIX_UNITY;
        k->entries[i].pan_pos   = EZ2_PAN_CENTRE;
    }
}

void ez2_kez_set_pan_pos(ez2_kez *k, int entry, int pan_pos)
{
    ez2_kez_entry *e = entry_at(k, entry);

    if (e)
        e->pan_pos = pan_pos;
}

void ez2_kez_track_volume(ez2_kez *k, int entry, int value)
{
    ez2_kez_entry *e = entry_at(k, entry);

    /* applyEvent case 4 stores the byte and forgets the entry's last note
     * volume (+0x10 = -1); it does not touch the buffer. */
    if (e)
        e->track_vol = value & 0xff;
}

int ez2_kez_pick(ez2_kez *k, int id)
{
    int cur;

    if (k == 0 || id < 0 || id >= EZ2_KEZ_IDS)
        return EZ2_KEZ_NONE;
    /* m40f650: step the cursor mod 2 until a slot is filled. Both are, for a
     * static sample, so one step: the first trigger takes the clone (1),
     * the next the loader's own (0), and so on. */
    cur = k->cursor[id] + 1;
    if (cur >= 2)
        cur = 0;
    k->cursor[id] = (unsigned char)cur;
    return EZ2_KEZ_VOICE(id, cur);
}

ez2_kez_play ez2_kez_trigger(ez2_kez *k, int entry, int id, int loaded,
                             int vol, int pan, int flag)
{
    ez2_kez_play out;
    ez2_kez_entry *e = entry_at(k, entry);

    out.stop  = EZ2_KEZ_NONE;
    out.voice = EZ2_KEZ_NONE;
    out.level = 0;
    out.pan   = 0;
    if (e == 0)
        return out;

    /* m40fbf0: the same id again keeps the buffer (0x40fbfa); a different
     * one that the loader has is installed, the old let go - stopped only
     * under the 0x14 byte (0x40fc23). A missing one changes nothing. */
    if (id != e->sample && loaded && id >= 0 && id < EZ2_KEZ_IDS) {
        int v = ez2_kez_pick(k, id);

        if (e->voice != EZ2_KEZ_NONE && flag == EZ2_KEZ_CUT_FLAG)
            out.stop = e->voice;
        e->voice  = v;
        e->sample = id;
    }
    /* setVolume, setPan, m40f520 - on whatever the entry now holds; they are
     * all no-ops on an entry with no buffer (the `+0x24 != 0` guards). */
    out.voice = e->voice;
    if (out.voice != EZ2_KEZ_NONE) {
        out.level = ez2_ds_level(EZ2_MIX_UNITY, e->track_vol, EZ2_MIX_UNITY,
                                 vol);
        out.pan   = ez2_ds_pan(e->pan_pos, pan);
    }
    /* A stop of the voice about to be replayed is the replay's own stop. */
    if (out.stop == out.voice)
        out.stop = EZ2_KEZ_NONE;
    return out;
}

int ez2_kez_release(const ez2_kez *k, int entry)
{
    if (k == 0 || entry < 0 || entry >= EZ2_KEZ_ENTRIES)
        return EZ2_KEZ_NONE;
    return k->entries[entry].voice;
}

int ez2_kez_release_cuts(int tail_grade)
{
    return !(tail_grade == EZ2_J_KOOL || tail_grade == EZ2_J_COOL ||
             tail_grade == EZ2_J_GOOD);
}

int ez2_kez_walk_end(const ez2_kez *k, int *out, int max)
{
    int i, j, n = 0;

    if (k == 0 || out == 0)
        return 0;
    for (i = 0; i < EZ2_KEZ_ENTRIES; i++) {
        int v = k->entries[i].voice;

        if (v == EZ2_KEZ_NONE)
            continue;
        for (j = 0; j < n && out[j] != v; j++)
            ;
        if (j == n && n < max)
            out[n++] = v;
    }
    return n;
}

void ez2_kez_moment_reset(ez2_kez_moment *m)
{
    m->lane = EZ2_KEZ_NONE;
    m->ms   = 0.0;
}

int ez2_kez_moment_sounds(ez2_kez_moment *m, int lane, double now_ms)
{
    double since = now_ms - m->ms;

    if (m->lane != EZ2_KEZ_NONE && m->lane != lane &&
        since < EZ2_KEZ_MOMENT_MS && since > -EZ2_KEZ_MOMENT_MS)
        return 0;
    m->lane = lane;
    m->ms   = now_ms;
    return 1;
}
