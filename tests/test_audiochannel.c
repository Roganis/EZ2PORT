/* A VOICE IS A LANE, NOT A SAMPLE - the channel model.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The engine plays through CHANNELS, one per lane, with a sample BOUND into
 * one: KEZPlayer::m40fbf0 @0x40fbf0 is "rebind a channel to the sample for
 * id `w`: a no-op when it is already bound to it", and setVolume @0x40f4a0 /
 * setPan @0x40f550 write that channel's level and pan.
 *
 * The case that forced it, from the shipped data. 11stargazer's StreetMix
 * chart puts two long notes on the SAME TICK, on lanes 4 and 6, both
 * referencing sample 152 - one at pan 10 and one at pan 117:
 *
 *     tick  trk  key  pan  holdlen
 *     5160    4  152   10      126
 *     5160    6  152  117      126
 *
 * The composer splits one sample across the stereo field so that holding
 * both restores the whole image. One voice per SAMPLE cannot express that:
 * the two lanes fight over it and whichever was pressed last owns the pan,
 * so the note is heard hard on one side. That was the reported symptom.
 *
 * Needs a sample to bind. EZ2_SSF names one outright; failing that it takes
 * the first `.ssf` sitting beside EZ2_CHART, which check.sh already points at
 * a real song. Without either it skips.
 */
#include "../platform/platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The first .ssf beside the chart check.sh points at. */
static int sample_beside_chart(char *out, size_t n)
{
    const char *chart = getenv("EZ2_CHART");
    char dir[1024];
    const char *slash;
    DIR *d;
    struct dirent *e;
    int found = 0;

    if (!chart || !chart[0])
        return 0;
    slash = strrchr(chart, '/');
    if (!slash)
        return 0;
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - chart), chart);
    d = opendir(dir);
    if (!d)
        return 0;
    while ((e = readdir(d)) != 0) {
        size_t l = strlen(e->d_name);
        if (l > 4 && strcmp(e->d_name + l - 4, ".ssf") == 0) {
            snprintf(out, n, "%s/%s", dir, e->d_name);
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}
int main(void)
{
    EzSound *src, *a, *b;
    const char *path = getenv("EZ2_SSF");
    char found[1200];
    int ok = 1;

    if ((!path || !path[0]) && sample_beside_chart(found, sizeof found))
        path = found;
    if (!path || !path[0]) {
        puts("SKIP: no sample to bind (set EZ2_SSF or EZ2_CHART)");
        return 77;
    }
    src = ezSoundLoad(path);
    if (!src) { puts("SKIP: sample did not load"); return 77; }

    a = ezSoundChannel();
    b = ezSoundChannel();
    if (!a || !b) { puts("FAIL: no channels"); return 1; }
    if (!ezSoundChannelBind(a, src) || !ezSoundChannelBind(b, src)) {
        puts("FAIL: bind"); return 1; }

    ezSoundPan(a, -8425);          /* lane 4, pan 10  */
    ezSoundPan(b,  8425);          /* lane 6, pan 117 */
    ezSoundPlay(a, 0);
    ezSoundPlay(b, 0);
    printf("two channels on ONE sample, both playing: a=%d b=%d\n",
           ezSoundPlaying(a), ezSoundPlaying(b));
    if (!ezSoundPlaying(a) || !ezSoundPlaying(b)) ok = 0;

    /* And the old model, for contrast: one object cannot be two voices. */
    ezSoundPlay(src, 0);
    ezSoundStop(src);
    printf("the shared sample object is still ONE voice: %d\n",
           ezSoundPlaying(src));

    /* Rebinding the same sample must not restart it (m40fbf0's no-op). */
    ezSoundChannelBind(a, src);
    printf("rebinding the same sample leaves it running: %d\n",
           ezSoundPlaying(a));
    if (!ezSoundPlaying(a)) ok = 0;
    puts(ok ? "PASSED" : "FAILED");
    return ok ? 0 : 1;
}
