/* ez2lights - find a cabinet's lamp outputs and bind them.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * 2EZConfig has a light page: it lists the HID devices that can be written to,
 * lists each one's outputs, lets you flash one to see which lamp it is, and
 * saves the pairing. This is that, as a command line - the same bindings, the
 * same output numbering (ez2/hidout.h explains why that has to be true), in
 * the port's own `lights.ini` (ez2/lampcfg.h).
 *
 *   ez2lights --list                   what is plugged in, and its outputs
 *   ez2lights --walk [ms]              flash every output in turn, so you can
 *                                      watch the cabinet and write down which
 *                                      is which. THE FAST WAY TO MAP A BOARD.
 *   ez2lights --test DEV N [ms]        flash one output
 *   ez2lights --bind "P1 1" DEV N      write one binding
 *   ez2lights --unbind "P1 1"          take one out
 *   ez2lights --show                   the bindings as they stand
 *   ez2lights --check                  which bindings resolve to real hardware
 *   ez2lights --lamps                  the lamp names, and the game channel
 *                                      each one is
 *
 * `--file PATH` uses another bindings file; the default is
 * $XDG_CONFIG_HOME/ez2port/lights.ini, else ~/.config/ez2port/lights.ini.
 *
 * WRITING TO A HID DEVICE NEEDS PERMISSION. On a stock Linux desktop
 * /dev/hidraw* is root-only; --list says so per device when it cannot open
 * one, which is the diagnostic that turns "no lamps" into "write a udev rule".
 */
#include "../platform/platform.h"
#include "../ez2/lamps.h"
#include "../ez2/lampcfg.h"
#include "../ez2/vfs.h"
#include "../ez2/cfgdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* nanosleep rather than the seam's ezSleepMs: that one lives in the renderer's
 * translation unit, and a command-line tool that flashes a lamp has no reason
 * to drag a window backend in behind it. */
static void sleep_ms(int ms)
{
    struct timespec ts;

    if (ms <= 0)
        return;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, 0);
}

#define MAX_DEVICES 8

static const char *g_file;          /* null = the default path */
static char        g_path[512];

static const char *bindings_path(void)
{
    if (g_file)
        return g_file;
    if (!ez2_lampcfg_path(g_path, sizeof(g_path))) {
        fprintf(stderr, "nowhere to keep settings - no HOME, no "
                        "XDG_CONFIG_HOME, no APPDATA. Name a file with "
                        "--file.\n");
        exit(2);
    }
    return g_path;
}

static int load(ez2_lampcfg *c)
{
    int bad = 0, r;

    ez2_lampcfg_defaults(c);
    r = ez2_lampcfg_load(bindings_path(), c, &bad);
    if (r == EZ2_LAMPCFG_ABSENT)
        return 0;
    if (r < 0) {
        fprintf(stderr, "%s could not be read\n", bindings_path());
        exit(2);
    }
    if (bad)
        fprintf(stderr, "%s line %d names no lamp I know - ignored\n",
                bindings_path(), bad);
    return r;
}

static void save(const ez2_lampcfg *c)
{
    ez2_vfs_makedirs(bindings_path());
    if (!ez2_lampcfg_save(bindings_path(), c)) {
        fprintf(stderr, "could not write %s\n", bindings_path());
        exit(2);
    }
    printf("wrote %s\n", bindings_path());
}

/* ---- the device side ---------------------------------------------------- */

static int open_devices(EzLightDevice *d, int max)
{
    int n = ezLightsOpen();

    if (n <= 0) {
        printf("no lamp output found.\n");
        printf("  A board with no writable HID output looks the same as no "
               "board at all;\n");
        printf("  if you know one is plugged in, it is almost always "
               "/dev/hidraw permissions.\n");
        return 0;
    }
    return ezLightDevices(d, max);
}

static int cmd_list(void)
{
    EzLightDevice dev[MAX_DEVICES];
    int n, i, j;

    n = open_devices(dev, MAX_DEVICES);
    for (i = 0; i < n; i++) {
        printf("%s  %s  (%d output%s)\n", dev[i].key, dev[i].name,
               dev[i].outputs, dev[i].outputs == 1 ? "" : "s");
        for (j = 0; j < dev[i].outputs; j++) {
            char label[64];

            if (ezLightOutputName(dev[i].key, j, label, sizeof(label)))
                printf("    %3d  %s\n", j, label);
        }
    }
    if (n)
        printf("\nBind one with:  ez2lights --bind \"P1 1\" %s 0\n", dev[0].key);
    ezLightsClose();
    return n ? 0 : 1;
}

/* Flash one output. The device layer coalesces writes, so each step is a set,
 * a flush, a wait and a clear - which is exactly what a person watching the
 * cabinet needs to see. */
static void flash(const char *key, int output, int ms)
{
    ezLightSet(key, output, 1.0f);
    ezLightsFlush();
    sleep_ms(ms);
    ezLightSet(key, output, 0.0f);
    ezLightsFlush();
}

static int cmd_test(const char *key, int output, int ms)
{
    EzLightDevice dev[MAX_DEVICES];
    int n = open_devices(dev, MAX_DEVICES), i, found = 0;

    for (i = 0; i < n; i++) {
        if (strcmp(dev[i].key, key) == 0)
            found = 1;
    }
    if (!found) {
        fprintf(stderr, "no device %s - try --list\n", key);
        ezLightsClose();
        return 1;
    }
    printf("%s output %d, %d ms\n", key, output, ms);
    flash(key, output, ms);
    ezLightsClose();
    return 0;
}

static int cmd_walk(int ms)
{
    EzLightDevice dev[MAX_DEVICES];
    int n = open_devices(dev, MAX_DEVICES), i, j;

    if (!n)
        return 1;
    printf("Watching the cabinet: each output lights for %d ms in turn.\n\n", ms);
    for (i = 0; i < n; i++) {
        for (j = 0; j < dev[i].outputs; j++) {
            char label[64];

            label[0] = 0;
            ezLightOutputName(dev[i].key, j, label, sizeof(label));
            /* Printed BEFORE the flash and flushed, so what you read and what
             * you see happen together. */
            printf("%s  %3d  %s\n", dev[i].key, j, label);
            fflush(stdout);
            flash(dev[i].key, j, ms);
            sleep_ms(ms / 2);
        }
    }
    ezLightsClose();
    return 0;
}

/* ---- the bindings side -------------------------------------------------- */

static int cmd_show(void)
{
    ez2_lampcfg c;
    char *text;
    int need;

    load(&c);
    need = ez2_lampcfg_format(&c, 0, 0);
    text = (char *)malloc((size_t)need);
    if (!text)
        return 2;
    ez2_lampcfg_format(&c, text, (size_t)need);
    fputs(text, stdout);
    free(text);
    return 0;
}

static int cmd_bind(const char *lamp, const char *device, int output)
{
    ez2_lampcfg c;
    int channel = ez2_lamp_from_name(lamp);

    if (channel < 0) {
        fprintf(stderr, "no lamp called \"%s\" - try --lamps\n", lamp);
        return 2;
    }
    load(&c);
    if (!ez2_lampcfg_bind(&c, channel, device, output)) {
        fprintf(stderr, "\"%s\" is not a device key - it looks like "
                        "0810:e501, or 0810:e501#1 for the second board\n",
                device);
        return 2;
    }
    printf("%s -> %s output %d\n", ez2_lamp_name(channel), device, output);
    save(&c);
    return 0;
}

static int cmd_unbind(const char *lamp)
{
    ez2_lampcfg c;
    int channel = ez2_lamp_from_name(lamp);

    if (channel < 0) {
        fprintf(stderr, "no lamp called \"%s\" - try --lamps\n", lamp);
        return 2;
    }
    load(&c);
    ez2_lampcfg_bind(&c, channel, 0, -1);
    printf("%s unbound\n", ez2_lamp_name(channel));
    save(&c);
    return 0;
}

/* Every binding against what is actually plugged in. The two ways a binding
 * goes stale are a board that is not there and an index past the end of one
 * that is, and both are silent at run time - the lamp simply never lights. */
static int cmd_check(void)
{
    ez2_lampcfg c;
    EzLightDevice dev[MAX_DEVICES];
    int n, i, ch, ok = 0, bad = 0;

    if (load(&c) == 0 && ez2_lampcfg_count(&c) == 0) {
        printf("%s binds no lamps.\n", bindings_path());
        return 1;
    }
    n = ezLightDevices(dev, MAX_DEVICES);
    if (n == 0)
        n = open_devices(dev, MAX_DEVICES);

    for (ch = 0; ch < EZ2_LAMP_CHANNELS; ch++) {
        const ez2_lampbind *b = &c.light[ch];
        int outputs = -1;

        if (!b->device[0] || b->output < 0)
            continue;
        for (i = 0; i < n; i++) {
            if (strcmp(dev[i].key, b->device) == 0)
                outputs = dev[i].outputs;
        }
        if (outputs < 0) {
            printf("  MISSING  %-13s %s output %d - no such device\n",
                   ez2_lamp_name(ch), b->device, b->output);
            bad++;
        } else if (b->output >= outputs) {
            printf("  RANGE    %-13s %s output %d - it has %d\n",
                   ez2_lamp_name(ch), b->device, b->output, outputs);
            bad++;
        } else {
            char label[64];

            label[0] = 0;
            ezLightOutputName(b->device, b->output, label, sizeof(label));
            printf("  ok       %-13s %s output %d (%s)\n",
                   ez2_lamp_name(ch), b->device, b->output, label);
            ok++;
        }
    }
    printf("\n%d binding%s resolve, %d do not.\n",
           ok, ok == 1 ? "" : "s", bad);
    ezLightsClose();
    return bad ? 1 : 0;
}

static int cmd_lamps(void)
{
    int ch;

    printf("The lamp names a lights.ini uses. They are 2EZConfig's, and the\n"
           "channel is the game's own output number - the bit tick @0x40cc90\n"
           "pushes at port 0x100 + channel/8.\n\n");
    printf("  channel  port  bit  name\n");
    for (ch = 0; ch < EZ2_LAMP_CHANNELS; ch++) {
        const char *name = ez2_lamp_name(ch);

        if (!name)
            continue;
        printf("  %4d     0x%03x  %d    %s\n",
               ch, 0x100 + ch / 8, ch % 8, name);
    }
    return 0;
}

/* ---- ------------------------------------------------------------------- */

static int usage(void)
{
    printf(
"ez2lights - find a cabinet's lamp outputs and bind them\n"
"\n"
"  ez2lights --list                 devices that can be written to, and their\n"
"                                   outputs\n"
"  ez2lights --walk [ms]            flash every output in turn (default 400 ms)\n"
"  ez2lights --test DEV N [ms]      flash one output\n"
"  ez2lights --bind \"P1 1\" DEV N    bind a lamp\n"
"  ez2lights --unbind \"P1 1\"        unbind one\n"
"  ez2lights --show                 the bindings as they stand\n"
"  ez2lights --check                which bindings resolve to real hardware\n"
"  ez2lights --lamps                the lamp names and their game channels\n"
"\n"
"  --file PATH                      another bindings file\n"
"\n"
"DEV is a device key as --list prints it: 0810:e501, or 0810:e501#1 for the\n"
"second board of that make. N is the output index on it, numbered as\n"
"2EZConfig numbers outputs, so a binding worked out there carries over.\n");
    return 1;
}

/* THE DROP-IN RULE, the same one ez2play applies: an executable sitting in a
 * game data folder keeps its settings there, so the folder a cabinet operator
 * copies arrives complete. This tool WRITES the file ez2play reads, so if the
 * two disagreed about where it lives the binding would appear to work and
 * then be ignored - which is a worse failure than not saving at all.
 * ../ez2/cfgdir.h has the reasoning; `--file` still overrides. */
static void adopt_dropin_config(void)
{
    char root[1024];
    char cfgdir[sizeof root + 16];

    if (!ezAssetRootHere(root, (int)sizeof root))
        return;
    snprintf(cfgdir, sizeof cfgdir, "%s/ez2port", root);
    ez2_cfgdir_set(cfgdir);
}

int main(int argc, char **argv)
{
    int i;
    const char *cmd = 0;
    const char *a1 = 0, *a2 = 0, *a3 = 0;

    adopt_dropin_config();

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--file") == 0 && i + 1 < argc) {
            g_file = argv[++i];
        } else if (strncmp(argv[i], "--", 2) == 0 && !cmd) {
            cmd = argv[i] + 2;
        } else if (!a1) {
            a1 = argv[i];
        } else if (!a2) {
            a2 = argv[i];
        } else if (!a3) {
            a3 = argv[i];
        }
    }
    if (!cmd)
        return usage();

    if (strcmp(cmd, "list") == 0)
        return cmd_list();
    if (strcmp(cmd, "lamps") == 0)
        return cmd_lamps();
    if (strcmp(cmd, "show") == 0)
        return cmd_show();
    if (strcmp(cmd, "check") == 0)
        return cmd_check();
    if (strcmp(cmd, "walk") == 0)
        return cmd_walk(a1 ? atoi(a1) : 400);
    if (strcmp(cmd, "test") == 0) {
        if (!a1 || !a2)
            return usage();
        return cmd_test(a1, atoi(a2), a3 ? atoi(a3) : 400);
    }
    if (strcmp(cmd, "bind") == 0) {
        if (!a1 || !a2 || !a3)
            return usage();
        return cmd_bind(a1, a2, atoi(a3));
    }
    if (strcmp(cmd, "unbind") == 0) {
        if (!a1)
            return usage();
        return cmd_unbind(a1);
    }
    return usage();
}
