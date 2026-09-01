/* ez2input - find a controller's buttons and axes, and bind them.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The input half of what `ez2lights` does for lamps, and the command-line half
 * of what the test menu's INPUT MAP page does on the machine's own screen.
 * Both exist because a cabinet is often reached over ssh, and because a person
 * hand-editing `keys.ini` has no way to know that the button they just pressed
 * is number 3.
 *
 *   ez2input --list                    controllers, and how many controls each
 *   ez2input --watch                   press things; it prints what to write
 *   ez2input --show                    the key map as it stands
 *   ez2input --check                   which bindings the backend understands
 *   ez2input --bind Key1 0810:e501/b3  bind a channel
 *   ez2input --bind Key1 S             ...to a key, same as before
 *   ez2input --analog Turntable 0810:e501/a0
 *   ez2input --channels                every channel name, and the turntables
 *
 * `--file PATH` uses another key map; the default is
 * $XDG_CONFIG_HOME/ez2port/keys.ini, else ~/.config/ez2port/keys.ini.
 *
 * A CONTROLLER NEEDS NO PERMISSION SETUP the way a lamp board does: SDL reads
 * joysticks through evdev, which is world-readable on a normal desktop. If
 * --list finds nothing and something is plugged in, it is usually a device
 * that presents as something other than a joystick.
 */
#include "../platform/platform.h"
#include "../ez2/bindspec.h"
#include "../ez2/keyconf.h"
#include "../ez2/vfs.h"
#include "../ez2/cfgdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEVICES 8

static const char *g_file;
static char        g_path[512];

static const char *keys_path(void)
{
    if (g_file)
        return g_file;
    if (!ez2_cfgfile("keys.ini", g_path, sizeof g_path)) {
        fprintf(stderr, "nowhere to keep settings - no HOME, no "
                        "XDG_CONFIG_HOME, no APPDATA. Name a file with "
                        "--file.\n");
        exit(2);
    }
    return g_path;
}


/* The defaults first, then the file over them - the same order ez2play uses,
 * so what this prints is what the game will actually be holding. */
static void load(ez2_keyconf *kc)
{
    int bad = 0, rc;

    ez2_keyconf_defaults(kc);
    rc = ez2_keyconf_load(keys_path(), kc, &bad);
    if (rc == EZ2_KEYCONF_ABSENT)
        return;
    if (rc < 0) {
        fprintf(stderr, "%s could not be read\n", keys_path());
        exit(2);
    }
    if (bad)
        fprintf(stderr, "%s line %d names no channel - ignored\n",
                keys_path(), bad);
}

static void save(const ez2_keyconf *kc)
{
    ez2_vfs_makedirs(keys_path());
    if (ez2_keyconf_save(keys_path(), kc) != 0) {
        fprintf(stderr, "could not write %s\n", keys_path());
        exit(2);
    }
    printf("wrote %s\n", keys_path());
}

/* ---- devices ------------------------------------------------------------ */

static int cmd_list(void)
{
    EzPadDevice dev[MAX_DEVICES];
    int n, i;

    ezPadRescan();
    n = ezPadDevices(dev, MAX_DEVICES);
    if (n == 0) {
        printf("no controllers found.\n");
        printf("  A panel that presents as a keyboard is bound by KEY NAME "
               "and will not\n");
        printf("  appear here - that is normal, and --watch will not see it "
               "either.\n");
        return 1;
    }
    for (i = 0; i < n; i++)
        printf("%s  %s  (%d buttons, %d axes, %d hats)\n",
               dev[i].key, dev[i].name, dev[i].buttons, dev[i].axes,
               dev[i].hats);
    printf("\nWrite a binding as %s/b0 (button), %s/h0.up (hat) "
           "or %s/a0 (axis).\n", dev[0].key, dev[0].key, dev[0].key);
    printf("Press things with `ez2input --watch` to find the numbers.\n");
    return 0;
}

/* THE ONE THAT MAKES THE REST USABLE. Everything else asks you to already
 * know that the button under your left hand is number 3. */
static int cmd_watch(int seconds)
{
    char last[64];
    unsigned int end;

    ezPadRescan();
    if (ezPadDevices(0, 0) == 0) {
        /* ezPadDevices with a null buffer answers nothing; rescan's own count
         * is the honest test. */
    }
    printf("Press buttons, work the hat, turn the wheel. "
           "Ctrl-C or %d seconds to stop.\n\n", seconds);
    last[0] = 0;
    end = ezTimeMs() + (unsigned)seconds * 1000u;

    /* Axes count here: the whole point is to name a turntable's axis, and a
     * stick drifting is a small price for that in a tool you ran on purpose. */
    ezInputCaptureArm(1);
    while (ezTimeMs() < end) {
        char got[64];

        ezPlatformPump();
        if (ezInputCapture(got, sizeof got)) {
            if (strcmp(got, last) != 0) {
                printf("  %s\n", got);
                snprintf(last, sizeof last, "%s", got);
            }
            ezInputCaptureArm(1);
        }
        ezSleepMs(4);
    }
    printf("\nBind one with:  ez2input --bind Key1 <what it printed>\n");
    return 0;
}

/* ---- the map ------------------------------------------------------------ */

static int cmd_show(void)
{
    ez2_keyconf kc;
    char *text;
    int need;

    load(&kc);
    need = ez2_keyconf_format(&kc, 0, 0);
    if (need <= 0)
        return 2;
    text = (char *)malloc((size_t)need);
    if (!text)
        return 2;
    ez2_keyconf_format(&kc, text, (size_t)need);
    fputs(text, stdout);
    free(text);
    return 0;
}

static int cmd_channels(void)
{
    int i;

    printf("Channels a keys.ini can name:\n\n");
    for (i = 0; i < EZ2_KEY_CHANNELS; i++)
        printf("  %s%s", ez2_keyconf_channel_name(i),
               (i % 5 == 4 || i == EZ2_KEY_CHANNELS - 1) ? "\n" : "");
    printf("\nAnd in [Analog], the two turntables:\n\n");
    for (i = 0; i < EZ2_KEY_ANALOGS; i++)
        printf("  %s\n", ez2_keyconf_analog_name(i));
    printf("\nA binding is a key name (S, Space, Left Ctrl), a pad button\n"
           "(0810:e501/b3) or a hat direction (0810:e501/h0.up). A turntable\n"
           "is an axis (0810:e501/a0, :rev to flip), the mouse (mouse/x:8),\n"
           "or `vtt` - the two scratch keys driving a virtual one.\n");
    return 0;
}

/* Every binding against what the backend can actually resolve. A name SDL does
 * not know is silently no binding at all at run time, which is the failure a
 * person cannot see from the outside. */
static int cmd_check(void)
{
    ez2_keyconf kc;
    int ch, bad = 0, ok = 0;

    load(&kc);
    ezPadRescan();

    for (ch = 0; ch < EZ2_KEY_CHANNELS; ch++) {
        int a;

        for (a = 0; a < kc.count[ch]; a++) {
            const char *v = kc.names[ch][a];

            if (ezControlNameValid(v)) {
                ok++;
            } else {
                printf("  BAD  %-12s \"%s\" is not a control I know\n",
                       ez2_keyconf_channel_name(ch), v);
                bad++;
            }
        }
        if (kc.count[ch] == 0)
            printf("  --   %-12s unbound\n", ez2_keyconf_channel_name(ch));
    }
    for (ch = 0; ch < EZ2_KEY_ANALOGS; ch++) {
        ez2_bindspec b;

        if (!kc.analog[ch][0])
            continue;
        if (ez2_bindspec_parse(kc.analog[ch], &b) &&
            ez2_bindspec_is_analog(&b)) {
            ok++;
        } else {
            printf("  BAD  %-12s \"%s\" is not a turntable binding\n",
                   ez2_keyconf_analog_name(ch), kc.analog[ch]);
            bad++;
        }
    }
    printf("\n%d binding%s understood, %d not.\n", ok, ok == 1 ? "" : "s", bad);
    return bad ? 1 : 0;
}

static int cmd_bind(const char *channel, const char *spec)
{
    ez2_keyconf kc;
    int ch = ez2_keyconf_channel_from_name(channel);

    if (ch < 0) {
        fprintf(stderr, "no channel called \"%s\" - try --channels\n", channel);
        return 2;
    }
    if (!ezControlNameValid(spec)) {
        fprintf(stderr, "\"%s\" is not a control I know - try --watch\n", spec);
        return 2;
    }
    load(&kc);
    snprintf(kc.names[ch][0], EZ2_KEY_NAME, "%s", spec);
    kc.count[ch] = 1;
    printf("%s -> %s\n", ez2_keyconf_channel_name(ch), spec);
    save(&kc);
    return 0;
}

static int cmd_analog(const char *which, const char *spec)
{
    ez2_keyconf kc;
    ez2_bindspec b;
    int a = ez2_keyconf_analog_from_name(which);

    if (a < 0) {
        fprintf(stderr, "no turntable called \"%s\" - try --channels\n", which);
        return 2;
    }
    load(&kc);
    if (!spec || !spec[0]) {
        kc.analog[a][0] = 0;
        printf("%s unbound\n", ez2_keyconf_analog_name(a));
        save(&kc);
        return 0;
    }
    if (!ez2_bindspec_parse(spec, &b) || !ez2_bindspec_is_analog(&b)) {
        fprintf(stderr, "\"%s\" is not a turntable binding - it wants an axis "
                        "(0810:e501/a0), mouse/x, or vtt\n", spec);
        return 2;
    }
    snprintf(kc.analog[a], EZ2_KEY_NAME, "%s", spec);
    printf("%s -> %s\n", ez2_keyconf_analog_name(a), spec);
    save(&kc);
    return 0;
}

static int usage(void)
{
    printf(
"ez2input - find a controller's buttons and axes, and bind them\n"
"\n"
"  ez2input --list                    controllers, and how many controls each\n"
"  ez2input --watch [seconds]         press things; it prints what to write\n"
"  ez2input --show                    the key map as it stands\n"
"  ez2input --check                   which bindings the backend understands\n"
"  ez2input --channels                every channel name, and the grammar\n"
"  ez2input --bind CHANNEL SPEC       bind a channel\n"
"  ez2input --analog WHICH SPEC       bind a turntable ('' unbinds)\n"
"\n"
"  --file PATH                        another key map\n"
"\n"
"SPEC is a key name (S, Space, Left Ctrl), a pad button (0810:e501/b3) or a\n"
"hat direction (0810:e501/h0.up). A turntable takes an axis (0810:e501/a0,\n"
"or :rev to flip it), the mouse (mouse/x:8), or vtt - the two scratch keys\n"
"driving a virtual one. The device key is the same one lights.ini uses.\n");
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
    const char *cmd = 0, *a1 = 0, *a2 = 0;
    int i;

    adopt_dropin_config();

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--file") == 0 && i + 1 < argc)
            g_file = argv[++i];
        else if (strncmp(argv[i], "--", 2) == 0 && !cmd)
            cmd = argv[i] + 2;
        else if (!a1)
            a1 = argv[i];
        else if (!a2)
            a2 = argv[i];
    }
    if (!cmd)
        return usage();

    if (strcmp(cmd, "list") == 0)
        return cmd_list();
    if (strcmp(cmd, "channels") == 0)
        return cmd_channels();
    if (strcmp(cmd, "show") == 0)
        return cmd_show();
    if (strcmp(cmd, "check") == 0)
        return cmd_check();
    if (strcmp(cmd, "watch") == 0)
        return cmd_watch(a1 ? atoi(a1) : 30);
    if (strcmp(cmd, "bind") == 0) {
        if (!a1 || !a2)
            return usage();
        return cmd_bind(a1, a2);
    }
    if (strcmp(cmd, "analog") == 0) {
        if (!a1)
            return usage();
        return cmd_analog(a1, a2 ? a2 : "");
    }
    return usage();
}
