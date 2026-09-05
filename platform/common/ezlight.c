/* Lamp output over HID, shared by every backend.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ---- what this is -------------------------------------------------------
 *
 * The device half of the light path. The model (ez2/lamps.c) decides which of
 * the original's 32 output channels are lit; the bindings (ez2/lampcfg.c) say
 * which physical output each one drives; this opens the devices and writes the
 * reports.
 *
 * It is the Linux counterpart of 2EZConfig's `InputManager::setLight` plus its
 * output thread, and it is deliberately the same shape:
 *
 *     setLight(path, outputIdx, value)  ->  ezLightSet(key, output, value)
 *     the output thread's WriteFile     ->  ezLightsFlush
 *
 * with one difference of substance. 2EZConfig flushes from a thread that wakes
 * on a dirty flag every millisecond; this flushes from the caller, once a
 * frame, after the model has been applied. A lamp is a 60 Hz thing on a
 * cabinet - the original writes its four ports once per engine tick - and a
 * frame-synchronous write needs no thread, no lock and no wakeup, which is
 * three fewer things to get wrong for output that cannot be observed faster
 * than the game draws it. The state is still coalesced: several lamps moving
 * in one frame become one report per device, which is the part that matters.
 *
 * ---- SDL_hid, and why -----------------------------------------------------
 *
 * SDL3 carries hidapi (SDL_hidapi.h), so there is no new dependency: the port
 * already links SDL3 for its window, audio and input. SDL_hid_open_path opens
 * the board, SDL_hid_get_report_descriptor hands over the descriptor that
 * ez2/hidout.c parses, and SDL_hid_write pushes an output report.
 *
 * WRITING TO A HID DEVICE NEEDS PERMISSION. On a stock Linux desktop /dev/hidraw*
 * is root-only, so an unprivileged run finds the board, cannot open it, and says
 * so once rather than failing silently - the diagnostic names the vid:pid so a
 * udev rule can be written for it. That is a deployment fact, not a bug, and a
 * message is the only useful thing to do about it.
 *
 * THIS IS BACKEND-INDEPENDENT, like ezinput.c and for the same reason: nothing
 * in it is about a renderer, and a lamp bound on the GL backend must be the
 * same lamp on the SDL_Renderer one.
 */
#include "../platform.h"
#include "../../ez2/hidout.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

#define MAX_DEVICES 8

typedef struct light_device {
    char             key[32];
    char             name[128];
    SDL_hid_device  *h;              /* null when it could not be opened */
    ez2_hid_outputs  outs;
    int              dirty;
    int              complained;     /* the permission message is said once */
} light_device;

static light_device g_dev[MAX_DEVICES];
static int          g_dev_count;
static int          g_open;

/* ---- enumeration -------------------------------------------------------- */

/* `vid:pid`, plus `#n` for the n-th board of that make - which is the whole
 * reason the suffix exists, a two-board cabinet being the normal case for
 * anyone driving both sides' lamps from separate hardware. */
static void device_key(char *out, size_t n, unsigned short vid,
                       unsigned short pid, int seen)
{
    if (seen == 0)
        snprintf(out, n, "%04x:%04x", vid, pid);
    else
        snprintf(out, n, "%04x:%04x#%d", vid, pid, seen);
}

static int count_same(unsigned short vid, unsigned short pid)
{
    int i, n = 0;
    char base[32];

    snprintf(base, sizeof(base), "%04x:%04x", vid, pid);
    for (i = 0; i < g_dev_count; i++) {
        if (strncmp(g_dev[i].key, base, strlen(base)) == 0 &&
            (g_dev[i].key[strlen(base)] == 0 || g_dev[i].key[strlen(base)] == '#'))
            n++;
    }
    return n;
}

void ezLightsClose(void)
{
    int i;

    for (i = 0; i < g_dev_count; i++) {
        if (g_dev[i].h) {
            /* Dark on the way out - the original's resetFlags @0x40c8f0 pushes
             * zeros at the board when the engine shuts down, and a cabinet
             * left lit after the game exits is the visible version of a
             * leak. */
            unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
            int slot;

            ez2_hid_out_clear(&g_dev[i].outs);
            for (slot = 0; slot < g_dev[i].outs.report_count; slot++) {
                int len = ez2_hid_out_report(&g_dev[i].outs, slot, buf, sizeof(buf));

                if (len > 0)
                    SDL_hid_write(g_dev[i].h, buf, (size_t)len);
            }
            SDL_hid_close(g_dev[i].h);
        }
    }
    memset(g_dev, 0, sizeof(g_dev));
    g_dev_count = 0;
    if (g_open) {
        SDL_hid_exit();
        g_open = 0;
    }
}

int ezLightsOpen(void)
{
    SDL_hid_device_info *list, *it;

    ezLightsClose();

    if (SDL_hid_init() != 0) {
        SDL_Log("lights: SDL_hid_init failed - no lamp output");
        return -1;
    }
    g_open = 1;

    list = SDL_hid_enumerate(0, 0);
    for (it = list; it && g_dev_count < MAX_DEVICES; it = it->next) {
        unsigned char   desc[4096];
        light_device   *d;
        SDL_hid_device *h;
        int             len;

        if (!it->path)
            continue;

        h = SDL_hid_open_path(it->path);
        if (!h) {
            /* Almost always /dev/hidraw permissions. Worth one line, because
             * from the outside it is indistinguishable from "no board". */
            SDL_Log("lights: %04x:%04x found but cannot be opened "
                    "(a udev rule for /dev/hidraw is usually what is missing)",
                    it->vendor_id, it->product_id);
            continue;
        }

        len = SDL_hid_get_report_descriptor(h, desc, sizeof(desc));
        if (len <= 0) {
            SDL_hid_close(h);
            continue;
        }

        d = &g_dev[g_dev_count];
        memset(d, 0, sizeof(*d));
        if (ez2_hid_parse(desc, (size_t)len, &d->outs) <= 0 ||
            d->outs.report_count == 0) {
            /* No outputs: a joystick, a keyboard, a mouse. Not a lamp board,
             * and a binding UI should not offer it. */
            SDL_hid_close(h);
            continue;
        }

        device_key(d->key, sizeof(d->key), it->vendor_id, it->product_id,
                   count_same(it->vendor_id, it->product_id));
        if (it->product_string) {
            /* The product string is wide; SDL gives it as wchar_t. Keep it
             * simple and ASCII - it is a label in a list, not data. */
            size_t k;

            for (k = 0; k + 1 < sizeof(d->name) && it->product_string[k]; k++) {
                wchar_t c = it->product_string[k];

                d->name[k] = (c >= 32 && c < 127) ? (char)c : '?';
            }
            d->name[k] = 0;
        }
        if (!d->name[0])
            snprintf(d->name, sizeof(d->name), "%04x:%04x",
                     it->vendor_id, it->product_id);

        d->h     = h;
        d->dirty = 1;             /* push a known-dark report on the first flush */
        g_dev_count++;
    }
    if (list)
        SDL_hid_free_enumeration(list);

    return g_dev_count;
}

/* ---- the binding UI's view ---------------------------------------------- */

int ezLightDevices(EzLightDevice *out, int max)
{
    int i, n = 0;

    if (!out || max <= 0)
        return 0;
    for (i = 0; i < g_dev_count && n < max; i++) {
        /* Both fields are the same size on both sides of the copy, so this is
         * a bounded copy and not a format - snprintf here only makes the
         * compiler reason about a truncation that cannot happen. */
        memcpy(out[n].key, g_dev[i].key, sizeof(out[n].key));
        memcpy(out[n].name, g_dev[i].name, sizeof(out[n].name));
        out[n].key[sizeof(out[n].key) - 1]   = 0;
        out[n].name[sizeof(out[n].name) - 1] = 0;
        out[n].outputs = g_dev[i].outs.count;
        n++;
    }
    return n;
}

static light_device *find(const char *key)
{
    int i;

    if (!key || !key[0])
        return 0;
    for (i = 0; i < g_dev_count; i++) {
        if (strcmp(g_dev[i].key, key) == 0)
            return &g_dev[i];
    }
    return 0;
}

int ezLightOutputName(const char *key, int output, char *buf, int n)
{
    light_device *d = find(key);

    if (!d || !buf || n <= 0)
        return 0;
    if (output < 0 || output >= d->outs.count)
        return 0;
    ez2_hid_out_label(&d->outs, output, buf, (size_t)n);
    return 1;
}

int ezLightOutputUsage(const char *key, int output, int *page, int *usage)
{
    light_device *d = find(key);

    if (!d || output < 0 || output >= d->outs.count)
        return 0;
    if (page)  *page  = d->outs.out[output].usage_page;
    if (usage) *usage = d->outs.out[output].usage;
    return 1;
}

/* ---- writing ------------------------------------------------------------ */

void ezLightSet(const char *key, int output, float value)
{
    light_device *d = find(key);

    if (!d || output < 0 || output >= d->outs.count)
        return;
    if (d->outs.value[output] == value)
        return;                     /* nothing moved; do not dirty the device */
    ez2_hid_out_set(&d->outs, output, value);
    d->dirty = 1;
}

void ezLightsFlush(void)
{
    int i;

    for (i = 0; i < g_dev_count; i++) {
        light_device *d = &g_dev[i];
        unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
        int slot;

        if (!d->h || !d->dirty)
            continue;
        d->dirty = 0;

        for (slot = 0; slot < d->outs.report_count; slot++) {
            int len = ez2_hid_out_report(&d->outs, slot, buf, sizeof(buf));

            if (len <= 0)
                continue;
            if (SDL_hid_write(d->h, buf, (size_t)len) < 0 && !d->complained) {
                d->complained = 1;
                SDL_Log("lights: write to %s failed (%s) - lamps on it are dark",
                        d->key, SDL_GetError());
            }
        }
    }
}
