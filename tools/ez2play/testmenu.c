/* ez2play/testmenu.c - the test menu, its keymap page and the port settings rows.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

/* THE ART BY ROLE (screens/testmenu.ini, ez2/screenspec.h): every themeable path
 * this file opens goes through SR(), which answers the manifest's path for
 * the role keyed by that literal, or the literal itself. The roles are
 * GENERATED from these literals (tools/screenroles.py), so the manifest is
 * the complete table of what the screen draws; the rules stay here. */
static ez2_screen_spec *g_spec;
#define SR(lit) screen_role_ref(g_spec, (lit))


/* ---- THE OPERATOR TEST MENU ----------------------------------------------
 *
 * The cabinet has one behind its TEST button, and it is the right home for a
 * setting the game itself never had - the key map first among them. Putting
 * those on a play key would be exactly the kind of invention this port keeps
 * removing; putting them where an operator already looks costs the game's own
 * screens nothing.
 *
 * The page WIDGET is ez2/testmenu.[ch], transcribed from SystemMenu
 * @0x4747a0: rows of a label plus the values it cycles through, a cursor that
 * skips caption rows, and one button that steps a value DOWN and round.
 *
 * THE TOP LEVEL FOLLOWS THE ORIGINAL'S, row for row. TestModeSink::onMenu
 * @0x4763e0 dispatches its eight:
 *
 *     0  LANGUAGE      a value row, not a page - it sets g_language
 *     1  VIDEO TEST    createTestVideo
 *     2  INPUT TEST    createTestInput
 *     3  LIGHTING TEST createTestLighting
 *     4  SOUND TEST    createTestSound
 *     5  BOOKKEEPING   createTestBookkeeping
 *     6  GAME OPTION   createTestGameOption
 *     7  EXIT          writes Language to the .ini, reloads it, re-inits the
 *                      sound bank, and leaves
 *
 * The port serves the ones it can and says so for the rest, rather than
 * hiding rows the cabinet has. Its OWN settings go on a page of their own at
 * the end, clearly marked - nothing above it is a port invention.
 *
 * The buttons are the cabinet's: TEST leaves a page (`getState(1) != 2`
 * guards every page's body) and SERVICE steps, as TestVideo @0x4771a0 does
 * on `getState(2)`. Both are real cabinet inputs; see platform.h.
 *
 * NO CAPTION IS TRANSCRIBED. The original's labels are .rdata and the decomp
 * carries only their addresses; these are the port's own English. */
#define TESTMENU_PAGES 2        /* the top level, and the port's own page */

void testmenu_draw(const ez2_menu *m, const char *hint,
                          const char *hint2)
{
    int i, y, pitch;

    ezSetCombiner(0);
    ezSetBlend(2, 1);
    fill_screen(0xff000000);
    ezSetTextScale(g_font_ok ? 1 : 2);

    /* SystemMenu::update @0x474340: the title at (20,20) in white; row i's
     * label at x = 100, y = 0x50 + 0x20 * i; its value at x = 100 +
     * m_choiceX (0x118) = 380; white for a row, 0x808080 for a disabled
     * one, 0xffff for the selected one; no cursor glyph, no rule.
     * TestModeDirector::update @0x476640 adds the hint at (20,440) and
     * "Version %d.%02d" at (525,22) in 0xffc8c8 (SCREEN-AUDIT.md 8.6). */
    ezDrawText(20, 20, m->title, 0xffffffff);
    {
        char ver[32];

        snprintf(ver, sizeof ver, "Version %d.%02d", g_game_version / 100,
                 g_game_version % 100);
        ezDrawText(525, 22, ver, 0xffffc8c8);
    }

    y = 0x50;
    /* THE PITCH IS THE CLASS'S 0x20 UNTIL THE PAGE OUTGROWS THE SCREEN. The
     * cabinet's pages are nine rows and fit; the port's own page has grown
     * past what 480 will hold at that spacing, and tightening the rows is a
     * better answer than scrolling one out of sight or hiding it. Only the
     * page that needs it is affected. */
    pitch = EZ2_MENU_PITCH;
    if (m->row_count > 0 && y + m->row_count * pitch > SCREEN_H - 70)
        pitch = (SCREEN_H - 70 - y) / m->row_count;
    for (i = 0; i < m->row_count; i++) {
        const ez2_menu_row *r = &m->rows[i];
        unsigned col;

        /* update @0x474340 draws every row below the count at pitch * i -
         * a row never labelled has an empty label and keeps its space. */
        /* m_altHighlight picks between two colours for the selected row; the
         * port needs one. A disabled row is grey (0x808080), as update
         * draws it. */
        col = (i == m->index) ? 0xff00ffff
            : r->enabled      ? 0xffffffff
                              : 0xff808080;
        ezDrawText(100, y, r->label, col);
        if (r->choice_count > 0)
            ezDrawText(100 + EZ2_MENU_CHOICE_X, y, ez2_menu_value(m, i), col);
        y += pitch;
    }

    ezDrawText(20, 440, hint, 0xffffffff);
    (void)hint2;
}

/* ---- THE INPUT TEST PAGE - TestInput @0x4754b0 / @0x475a90 / @0x475bc0 ---
 *
 * The port used to draw a two-column table of channel names and their key
 * bindings here. That is not what the page is: the original draws the CABINET,
 * twenty markers laid out where the buttons physically are, each lit while its
 * switch is down. Measured against the original on testmenu, the two screens
 * had 99.9% of their pixels different from the moment the page opened.
 *
 * The constructor IS the layout and it is reconstructed byte-for-byte in
 * ../../src/testinput.cpp: twenty `add(kind, x, y, lit, dim)` calls. `kind` is
 * the cabinet slot (ez2/lamps.h has the map), and the two colours are the same
 * hue at full and half alpha - which under the page's own blend (2,1) means
 * the RGB is what changes, white/grey for the keys, red for the effector row,
 * blue for the two raised keys of each side.
 *
 * drawItem @0x475a90 has three shapes, and they are why the count is twenty
 * and only eighteen rectangles ever appear: slots 0x0f and 0x17 PRINT the raw
 * encoder byte of their turntable as three digits rather than drawing a box,
 * the two pedals draw 54x21, and everything else draws 22x33.
 *
 * The binding list is not lost - INPUT MAP, on the port's own settings page,
 * lists every channel with the key bound to it and lets you rebind it, which
 * is the job the table was doing. */
static const struct {
    int          slot;          /* the cabinet's own input index */
    float        x, y;
    unsigned int lit, dim;
} kInputItems[20] = {
    { 0x04, 165.0f,  53.0f, 0xffffffffu, 0x80808080u },   /* 1P START */
    { 0x06, 245.0f,  53.0f, 0xffff0000u, 0x80800000u },   /* the effector row */
    { 0x07, 286.0f,  53.0f, 0xffff0000u, 0x80800000u },
    { 0x08, 332.0f,  53.0f, 0xffff0000u, 0x80800000u },
    { 0x09, 378.0f,  53.0f, 0xffff0000u, 0x80800000u },
    { 0x05, 462.0f,  53.0f, 0xffffffffu, 0x80808080u },   /* 2P START */
    { 0x0b, 195.0f, 180.0f, 0xff0000ffu, 0x80000080u },   /* 1P keys 2 and 4 */
    { 0x0d, 252.0f, 180.0f, 0xff0000ffu, 0x80000080u },
    { 0x13, 380.0f, 180.0f, 0xff0000ffu, 0x80000080u },   /* 2P keys 2 and 4 */
    { 0x15, 436.0f, 180.0f, 0xff0000ffu, 0x80000080u },
    { 0x0a, 180.0f, 233.0f, 0xffffffffu, 0x80808080u },   /* 1P keys 1, 3, 5 */
    { 0x0c, 225.0f, 233.0f, 0xffffffffu, 0x80808080u },
    { 0x0e, 272.0f, 233.0f, 0xffffffffu, 0x80808080u },
    { 0x12, 365.0f, 233.0f, 0xffffffffu, 0x80808080u },   /* 2P keys 1, 3, 5 */
    { 0x14, 411.0f, 233.0f, 0xffffffffu, 0x80808080u },
    { 0x16, 458.0f, 233.0f, 0xffffffffu, 0x80808080u },
    { 0x0f,  55.0f, 223.0f, 0xffffffffu, 0x80808080u },   /* the two encoders */
    { 0x17, 545.0f, 223.0f, 0xffffffffu, 0x80808080u },
    { 0x11, 209.0f, 292.0f, 0xffffffffu, 0x80808080u },   /* the two pedals */
    { 0x19, 394.0f, 292.0f, 0xffffffffu, 0x80808080u }
};

/* The cabinet slot a marker watches, as one of the port's channels. The map is
 * ez2/lamps.h's, which three independent readings agree on; -1 for a slot the
 * port has no channel for. `alt` is the same physical button under the port's
 * other name - the effector row doubles as keys six and seven, and a player
 * who bound those rather than the effectors should still light the marker. */
static int input_slot_channel(int slot, int *alt)
{
    *alt = -1;
    switch (slot) {
    case 0x04: return EZ_IN_START;
    case 0x05: return EZ_IN_P2_START;
    case 0x06: *alt = EZ_IN_KEY6;    return EZ_IN_EFFECT1;
    case 0x07: *alt = EZ_IN_KEY7;    return EZ_IN_EFFECT2;
    case 0x08: *alt = EZ_IN_P2_KEY6; return EZ_IN_EFFECT3;
    case 0x09: *alt = EZ_IN_P2_KEY7; return EZ_IN_EFFECT4;
    case 0x0a: return EZ_IN_KEY1;
    case 0x0b: return EZ_IN_KEY2;
    case 0x0c: return EZ_IN_KEY3;
    case 0x0d: return EZ_IN_KEY4;
    case 0x0e: return EZ_IN_KEY5;
    case 0x11: return EZ_IN_PEDAL;
    case 0x12: return EZ_IN_P2_KEY1;
    case 0x13: return EZ_IN_P2_KEY2;
    case 0x14: return EZ_IN_P2_KEY3;
    case 0x15: return EZ_IN_P2_KEY4;
    case 0x16: return EZ_IN_P2_KEY5;
    case 0x19: return EZ_IN_P2_PEDAL;
    default:   return -1;
    }
}

void testmenu_input_page(const ez2_keyconf *kc)
{
    int i;

    (void)kc;
    ezSetCombiner(0);
    ezSetBlend(2, 1);
    fill_screen(0xff000000);
    ezSetTextScale(g_font_ok ? 1 : 2);

    /* update @0x475bc0's own three captions: the title at (20,20), the way
     * out at (20,440), and the build number at (460,440) in 0xffc8c8 - the
     * page prints it here, not at the menu's (525,22). */
    ezDrawText(20, 20, "Input Test", 0xffffffff);
    ezDrawText(20, 440, "Effect 1 + 3  to Exit", 0xffffffff);
    {
        char ver[32];

        snprintf(ver, sizeof ver, "Version %d.%02d", g_game_version / 100,
                 g_game_version % 100);
        ezDrawText(460, 440, ver, 0xffffc8c8);
    }

    for (i = 0; i < 20; i++) {
        int slot = kInputItems[i].slot;
        float x = kInputItems[i].x, y = kInputItems[i].y;
        int alt, ch;

        /* The two encoder readouts: `drawTextf("%03d", port103/port104)`,
         * which is the 0..255 byte ezAnalogPos reports. */
        if (slot == 0x0f || slot == 0x17) {
            char num[8];

            snprintf(num, sizeof num, "%03d",
                     ezAnalogPos(slot == 0x0f ? EZ_TT_P1 : EZ_TT_P2) & 0xff);
            ezDrawText((int)x, (int)y, num, 0xffffffff);
            continue;
        }
        ch = input_slot_channel(slot, &alt);
        {
            int down = ch >= 0 && (ezInputDown(ch) ||
                                   (alt >= 0 && ezInputDown(alt)));
            unsigned int c = down ? kInputItems[i].lit : kInputItems[i].dim;
            float w = (slot == 0x11 || slot == 0x19) ? 54.0f : 22.0f;
            float h = (slot == 0x11 || slot == 0x19) ? 21.0f : 33.0f;

            ezDrawRect(x, y, x + w, y + h, c);
        }
    }
}

/* Returns 1 when the operator asked to leave the machine's test mode. */
ez2_keyconf *g_keyconf;         /* what ezBindControls was given */
/* Where the rebind page writes. --keys names it; otherwise the port's own
 * config directory, which is also where a plain launch now looks - a remap
 * that does not survive the next run is not a remap. */
char g_keys_path[1024];

/* keys.ini, wherever ez2/cfgdir.h decides that is. */
int keys_default_path(char *out, size_t n)
{
    return ez2_cfgfile("keys.ini", out, n);
}


/* Push one channel's names at the backend, so a rebind takes effect at once
 * rather than at the next launch. */
static void keys_apply(int ch)
{
    const char *ptrs[EZ2_KEY_ALTS];
    int a;

    if (!g_keyconf || ch < 0 || ch >= EZ2_KEY_CHANNELS)
        return;
    for (a = 0; a < g_keyconf->count[ch]; a++)
        ptrs[a] = g_keyconf->names[ch][a];
    ezBindControls(ch, ptrs, g_keyconf->count[ch]);
}

/* And the turntable's, for the same reason. */
static void analog_apply(int which)
{
    if (!g_keyconf || which < 0 || which >= EZ2_KEY_ANALOGS)
        return;
    ezBindAnalog(which, g_keyconf->analog[which]);
}

/* THE INPUT MAP PAGE - what 2EZConfig's binding page does, on the machine's
 * own screen.
 *
 * One row per channel plus the two TURNTABLES, which are not channels: they
 * are analog, and a turntable's row cycles the KINDS of source (a real axis,
 * the mouse, the virtual one, nothing) rather than taking a press.
 *
 * SERVICE / P2 START steps down, P1 START up, TEST arms the selected row and
 * the very next control - key, pad button or hat direction, bound or not -
 * takes it (ezInputCapture; ezInputEvents cannot answer this, because a
 * control bound to nothing produces no event). A second TEST while armed
 * cancels. FX1 saves, FX2 leaves.
 *
 * AN ARMED TURNTABLE ROW ALSO HEARS AXES, and an armed button row must not -
 * that is what ezInputCaptureArm's flag is for. A stick resting off-centre
 * emits axis motion constantly, and a button row that listened would bind
 * itself to the stick before the player had touched anything.
 *
 * Nothing here is the cabinet's: the machine had a fixed harness and no reason
 * for a binding page. It is on the PORT page for that reason. */
#define MAP_ROWS (EZ2_KEY_CHANNELS + EZ2_KEY_ANALOGS)

/* What a turntable row offers when it is stepped rather than armed. The empty
 * one is "not bound", which a keyboard player wants and which must therefore
 * be reachable without editing the file. */
static const char *const kTtKinds[] = { "", "vtt", "mouse/x", "mouse/y" };
#define TT_KIND_COUNT ((int)(sizeof(kTtKinds) / sizeof(kTtKinds[0])))

void run_keymap_page(int frame_limit, const char *shot)
{
    int running = 1, index = 0, arming = -1, saved = 0, dirty = 0, frames = 0;

    if (!g_keyconf)
        return;
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        /* Sized like the field it lands in, so a long scancode name is cut
         * once rather than twice. */
        char captured[EZ2_KEY_NAME];
        int nev, i, y, ch;

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff101018);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(24, 12, "INPUT MAP   (not in the original)", 0xffffc040);

        y = 12 + (g_font_ok ? 30 : 24);
        for (ch = 0; ch < MAP_ROWS; ch++) {
            int half = (MAP_ROWS + 1) / 2;
            int col = (ch < half) ? 24 : SCREEN_W / 2;
            int ry = y + (ch % half) * (g_font_ok ? 20 : 16);
            unsigned c = (ch == index) ? 0xff40ff80 : 0xffb0b0c0;
            char line[128];
            const char *nm, *val;

            if (ch < EZ2_KEY_CHANNELS) {
                nm  = ez2_keyconf_channel_name(ch);
                val = arming == ch ? "<press one>"
                    : g_keyconf->count[ch] > 0 ? g_keyconf->names[ch][0]
                                               : "-";
            } else {
                int a = ch - EZ2_KEY_CHANNELS;

                nm  = ez2_keyconf_analog_name(a);
                val = arming == ch ? "<turn it>"
                    : g_keyconf->analog[a][0] ? g_keyconf->analog[a]
                                              : "-";
            }
            snprintf(line, sizeof line, "%c%-11s %-19s",
                     ch == index ? '>' : ' ', nm, val);
            ezDrawText(col, ry, line, arming == ch ? 0xffffc040 : c);
        }

        ezDrawText(24, SCREEN_H - 72,
                   saved ? "saved" : dirty ? "unsaved changes" : "",
                   saved ? 0xff40ff80 : 0xffffc040);
        ezDrawText(24, SCREEN_H - 52,
                   "P1/SERVICE down  P2 up  TEST bind  FX1 save  FX2 back",
                   0xff707070);
        ezDrawText(24, SCREEN_H - 32,
                   "on a Turntable row: TEST hears an axis, FX3 steps "
                   "vtt / mouse / off",
                   0xff707070);
        ezEndFrame();
        /* Capturable like every other screen - the page is driven by cabinet
         * inputs and a screenshot has no hands. */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        /* An armed row takes the next control, whatever it is. */
        if (arming >= 0 && ezInputCapture(captured, sizeof captured)) {
            if (arming < EZ2_KEY_CHANNELS) {
                snprintf(g_keyconf->names[arming][0], EZ2_KEY_NAME, "%s",
                         captured);
                g_keyconf->count[arming] = 1;  /* one control replaces the lot */
                keys_apply(arming);
            } else {
                int a = arming - EZ2_KEY_CHANNELS;

                /* Only an AXIS can be a turntable. A button captured here is
                 * the player pressing something by accident, and binding it
                 * would leave a wheel that cannot turn - so it is refused
                 * rather than stored. */
                ez2_bindspec b;

                if (ez2_bindspec_parse(captured, &b) &&
                    ez2_bindspec_is_analog(&b)) {
                    snprintf(g_keyconf->analog[a], EZ2_KEY_NAME, "%s",
                             captured);
                    analog_apply(a);
                } else {
                    arming = -1;
                    continue;
                }
            }
            arming = -1;
            dirty = 1;
            saved = 0;
            continue;                          /* do not also read it below */
        }

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (arming >= 0) {                 /* TEST again cancels */
                if (ev[i].channel == EZ_IN_TEST)
                    arming = -1;
                continue;
            }
            switch (ev[i].channel) {
            /* The same cursor as the menu page: down on SERVICE or P2 START,
             * up on P1 START (update2 @0x474660). */
            case EZ_IN_SERVICE:
            case EZ_IN_P2_START:
                index = (index + 1) % MAP_ROWS;
                break;
            case EZ_IN_START:
                index = (index + MAP_ROWS - 1) % MAP_ROWS;
                break;
            case EZ_IN_TEST:
                arming = index;
                /* A turntable row hears axes; a button row must not. */
                ezInputCaptureArm(index >= EZ2_KEY_CHANNELS);
                break;
            case EZ_IN_EFFECT3:
                /* The sources a turntable can have that are not an axis, so
                 * they are reachable without a keyboard and a text editor. */
                if (index >= EZ2_KEY_CHANNELS) {
                    int a = index - EZ2_KEY_CHANNELS, k;

                    for (k = 0; k < TT_KIND_COUNT; k++)
                        if (strcmp(g_keyconf->analog[a], kTtKinds[k]) == 0)
                            break;
                    k = (k + 1) % TT_KIND_COUNT;
                    snprintf(g_keyconf->analog[a], EZ2_KEY_NAME, "%s",
                             kTtKinds[k]);
                    analog_apply(a);
                    dirty = 1;
                    saved = 0;
                }
                break;
            case EZ_IN_EFFECT1:
                if (g_keys_path[0]) {
                    ez2_vfs_makedirs(g_keys_path);
                    saved = ez2_keyconf_save(g_keys_path, g_keyconf) == 0;
                    dirty = !saved;
                }
                break;
            case EZ_IN_EFFECT2:
                running = 0;
                break;
            default:
                break;
            }
        }
    }
}
EzAudioDevice g_audiodev[EZ2_MAX_AUDIODEV];
int           g_audiodev_count;
static char          g_audiodev_label[EZ2_MAX_AUDIODEV + 1][96];
char          g_text_dir[1024];

/* The native-text manifest, then every theme's `text/manifest.ini` over it,
 * the LAST theme first so the first one named wins (decision 8: a theme
 * restyles plates, never their words). Returns the plate count. */
int text_manifest_load(const char *lang)
{
    int n = ez2_textspec_load(g_text_dir, lang), i;

    for (i = n ? ez2_theme_count() - 1 : -1; i >= 0; i--) {
        char path[2048];
        int refused = 0, applied;

        if (!ez2_theme_find_in(i, "text/manifest.ini", path, sizeof path))
            continue;
        applied = ez2_textspec_overlay(path, &refused);
        printf("theme: %s - %d text style%s applied%s\n", path, applied,
               applied == 1 ? "" : "s",
               refused ? " (lines that are not a restyle of an existing plate ignored)" : "");
    }
    return n;
}
char          g_lang_code[EZ2_MAX_LANGS][16];
static char          g_lang_label[EZ2_MAX_LANGS + 1][40];
int           g_lang_count;

/* ONE PLACE THAT STEPS A VALUE. Both TEST and FX1 do it, and a port setting
 * has to be applied and written when either one does - two copies of that
 * would be two chances to write only one of them. `saved` is the page's own
 * flag, so the footer can say the file went out. */
/* THE DEVICE LIST FOLLOWS THE BACKEND ROW. An ASIO driver and a WASAPI
 * endpoint are different things that number from zero independently, so a list
 * built for one is nonsense under the other. Built here rather than inline
 * because it is needed twice: once when the page opens, and again whenever the
 * AUDIO row is stepped. Returns the number of choices, AUTO included. */
int lang_build(const char **labels)
{
    static const struct { const char *code, *name; } known[] = {
        { "en", "ENGLISH" }, { "fr", "FRANCAIS" }, { "es", "ESPANOL" },
        { "pt", "PORTUGUES" }, { "de", "DEUTSCH" }, { "ja", "JAPANESE" },
        { "ko", "KOREAN" }, { "it", "ITALIANO" }, { "zh", "CHINESE" },
        { "zh-cn", "CHINESE (SIMPLIFIED)" }, { "zh-tw", "CHINESE (TRADITIONAL)" },
    };
    int q, k;

    g_lang_count = ez2_textspec_languages(g_text_dir, g_lang_code[0],
                                          sizeof g_lang_code[0], EZ2_MAX_LANGS);
    snprintf(g_lang_label[0], sizeof g_lang_label[0], "ORIGINAL");
    labels[0] = g_lang_label[0];
    for (q = 0; q < g_lang_count; q++) {
        const char *name = 0;
        for (k = 0; k < (int)(sizeof known / sizeof known[0]); k++)
            if (strcmp(known[k].code, g_lang_code[q]) == 0)
                name = known[k].name;
        if (name)
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", name);
        else {
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", g_lang_code[q]);
            for (k = 0; g_lang_label[q + 1][k]; k++)
                g_lang_label[q + 1][k] = (char)toupper((unsigned char)g_lang_label[q + 1][k]);
        }
        labels[q + 1] = g_lang_label[q + 1];
    }
    return g_lang_count + 1;
}

/* THE THEME ROW: NONE (the game's own art), then the chain settings.ini
 * names when it holds several themes (`Themes = a,b` - kept as one choice so
 * the page never breaks a list it did not make), then every folder under the
 * config directory's themes/ by its card's name, in folder order. A Themes
 * value naming a folder that is not there shows as itself, MISSING, rather
 * than as NONE - the page shows what the file says. `g_theme_value` is what
 * Themes becomes when that choice is stepped to. */
static char g_theme_value[EZ2_MENU_CHOICES][256];
static char g_theme_label[EZ2_MENU_CHOICES][EZ2_MENU_TEXT];
static int  g_theme_count;

static int theme_name_cmp(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

/* A label the bitmap font can draw: ASCII only (an accented letter's bytes
 * are dropped, not drawn as noise), upper case as the page's other values,
 * cut to what fits beside the row's name. */
static void theme_label(char *out, const char *name, const char *suffix)
{
    int i, k = 0;

    for (i = 0; name[i] && k < 30; i++) {
        unsigned char c = (unsigned char)name[i];

        if (c >= 0x20 && c < 0x7f)
            out[k++] = (char)toupper(c);
    }
    out[k] = 0;
    if (suffix)
        snprintf(out + k, EZ2_MENU_TEXT - (size_t)k, "%s", suffix);
}

static int theme_build(const char **labels)
{
    char dirs[EZ2_MENU_CHOICES][64], themes_dir[2048];
    int n = 0, nd = 0, q, at = -1;

    snprintf(g_theme_label[n], sizeof g_theme_label[n], "NONE  (the game's own)");
    g_theme_value[n++][0] = 0;
    if (strchr(g_cfg.themes, ',') || strchr(g_cfg.themes, ';')) {
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", g_cfg.themes);
        theme_label(g_theme_label[n], g_cfg.themes, 0);
        n++;
    }
    if (ez2_cfgdir()) {
        snprintf(themes_dir, sizeof themes_dir, "%s/themes", ez2_cfgdir());
        nd = ez2_vfs_subdirs(themes_dir, dirs[0], sizeof dirs[0], EZ2_MENU_CHOICES);
        qsort(dirs, (size_t)nd, sizeof dirs[0], theme_name_cmp);
    }
    for (q = 0; q < nd && n < EZ2_MENU_CHOICES; q++) {
        ez2_theme_info info;
        char dir[2200];

        /* a name the play list cannot carry (its separators) is not offered */
        if (strpbrk(dirs[q], ",;") || strstr(dirs[q], ".."))
            continue;
        snprintf(dir, sizeof dir, "%s/%s", themes_dir, dirs[q]);
        ez2_theme_read_info(dir, &info);
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", dirs[q]);
        theme_label(g_theme_label[n], info.name[0] ? info.name : dirs[q], 0);
        n++;
    }
    for (q = 0; q < n; q++)
        if (strcmp(g_theme_value[q], g_cfg.themes) == 0)
            at = q;
    if (at < 0 && n < EZ2_MENU_CHOICES) {
        snprintf(g_theme_value[n], sizeof g_theme_value[n], "%s", g_cfg.themes);
        theme_label(g_theme_label[n], g_cfg.themes, " (MISSING)");
        n++;
    }
    for (q = 0; q < n; q++)
        labels[q] = g_theme_label[q];
    g_theme_count = n;
    return n;
}

/* Which of the THEME row's choices is in force. */
static int theme_index(void)
{
    int q;

    for (q = 0; q < g_theme_count; q++)
        if (strcmp(g_theme_value[q], g_cfg.themes) == 0)
            return q;
    return 0;
}

int audiodev_build(const char **labels)
{
    int q;

    g_audiodev_count = ezAudioDevicesFor(g_cfg.audio, g_audiodev,
                                         EZ2_MAX_AUDIODEV);
    snprintf(g_audiodev_label[0], sizeof g_audiodev_label[0],
             "AUTO (%s)",
             g_cfg.audio == EZ2_AUDIO_ASIO ? "first driver" : EZ_EXCL_DEFAULT);
    labels[0] = g_audiodev_label[0];
    for (q = 0; q < g_audiodev_count; q++) {
        /* The id is what the row must always show - it is the thing a person
         * types into the file - so the NAME is the half that gets cut when
         * the pair is too long for the label. */
        snprintf(g_audiodev_label[q + 1], sizeof g_audiodev_label[q + 1],
                 "%.15s  %.70s", g_audiodev[q].id, g_audiodev[q].name);
        labels[q + 1] = g_audiodev_label[q + 1];
    }
    return g_audiodev_count + 1;
}

static void audiodev_rebuild(ez2_menu *port)
{
    const char *labels[EZ2_MAX_AUDIODEV + 1];
    int n = audiodev_build(labels);

    /* Through ez2_menu_entry rather than by writing into the row: the row owns
     * COPIES of its choice strings (ez2/testmenu.h), so handing it pointers
     * would leave it holding whatever `labels` pointed at. */
    ez2_menu_entry(port, PORT_ROW_AUDIODEV, "AUDIO DEVICE", labels, n);
    port->rows[PORT_ROW_AUDIODEV].value = 0;   /* AUTO; the old index is
                                                * meaningless under a
                                                * different backend */
}

void menu_step_value(ez2_menu *cur, ez2_menu *port, int *saved, int dir)
{
    /* update2 @0x474660: TEST / EFFECT 1 step a value UP, EFFECT 4 DOWN. */
    if (dir >= 0)
        ez2_menu_next_choice(cur);
    else
        ez2_menu_prev_choice(cur);
    if (cur != port || cur->index > PORT_ROW_SCENES)
        return;
    /* A port setting changes the moment it is stepped: the presentation ones
     * take effect on this frame. Only the STEPPED row is persisted - the
     * page shows what is in force, and what is in force may include one-run
     * flag overrides that must not end up in the file (see g_cfg_saved). */
    g_cfg.wide       = port->rows[PORT_ROW_WIDE].value;
    g_cfg.fullscreen = port->rows[PORT_ROW_FULL].value;
    g_cfg.bga_mode   = port->rows[PORT_ROW_BGA].value;
    g_cfg.ui_mode    = port->rows[PORT_ROW_UI].value;
    g_cfg.audio      = port->rows[PORT_ROW_AUDIO].value;
    {
        /* Index 0 is AUTO, which is an EMPTY AudioDevice - the exclusive
         * path then uses EZ_EXCL_DEFAULT, which is `hw:0,0` on Linux and the
         * system's own default endpoint on Windows. */
        int sel = port->rows[PORT_ROW_AUDIODEV].value;

        if (sel > 0 && sel - 1 < g_audiodev_count)
            snprintf(g_cfg.audio_device, sizeof g_cfg.audio_device, "%s",
                     g_audiodev[sel - 1].id);
        else
            g_cfg.audio_device[0] = 0;
    }
    switch (cur->index) {
    case PORT_ROW_WIDE:  g_cfg_saved.wide       = g_cfg.wide;       break;
    case PORT_ROW_FULL:  g_cfg_saved.fullscreen = g_cfg.fullscreen; break;
    case PORT_ROW_BGA:   g_cfg_saved.bga_mode   = g_cfg.bga_mode;   break;
    case PORT_ROW_UI:    g_cfg_saved.ui_mode    = g_cfg.ui_mode;    break;
    case PORT_ROW_AUDIO:
        g_cfg_saved.audio = g_cfg.audio;
        /* AND THE ROW BELOW NOW MEANS SOMETHING ELSE. Endpoint 1 and ASIO
         * driver 1 are different devices with the same id, so stepping this
         * row has to rebuild the list under it and drop the selection back to
         * AUTO - keeping the old number would point at whatever happened to
         * be first in the other backend's list, which is the kind of setting
         * that looks applied and is not. */
        audiodev_rebuild(port);
        g_cfg.audio_device[0] = 0;
        g_cfg_saved.audio_device[0] = 0;
        break;
    case PORT_ROW_AUDIODEV:
        snprintf(g_cfg_saved.audio_device, sizeof g_cfg_saved.audio_device,
                 "%s", g_cfg.audio_device);
        break;
    case PORT_ROW_LANG: {
        /* Index 0 is ORIGINAL, an empty Language. The manifest reloads at
         * once; a plate a running screen already holds keeps its words until
         * that screen is built again, which the row's note says. */
        int sel = port->rows[PORT_ROW_LANG].value;

        if (sel > 0 && sel - 1 < g_lang_count)
            snprintf(g_cfg.language, sizeof g_cfg.language, "%s", g_lang_code[sel - 1]);
        else
            g_cfg.language[0] = 0;
        snprintf(g_cfg_saved.language, sizeof g_cfg_saved.language, "%s", g_cfg.language);
        text_manifest_load(g_cfg.language);
        break;
    }
    case PORT_ROW_VOLUME:
        /* Five percent a step, 0..100; the mixer takes it on its next
         * buffer, so the page's own tones show the change at once. */
        g_cfg.volume = port->rows[PORT_ROW_VOLUME].value * 5;
        g_cfg_saved.volume = g_cfg.volume;
        ezAudioMasterVolume(g_cfg.volume);
        break;
    case PORT_ROW_THEME: {
        /* THE PLAY LIST, switched: the theme list is built again exactly as
         * a start would build it (--theme folders first, the HD pack last),
         * the native text's theme styles and the flow inserts are read
         * again, and the next screen opens with the new art and scenes. */
        int sel = port->rows[PORT_ROW_THEME].value;

        if (sel >= 0 && sel < g_theme_count) {
            snprintf(g_cfg.themes, sizeof g_cfg.themes, "%s", g_theme_value[sel]);
            snprintf(g_cfg_saved.themes, sizeof g_cfg_saved.themes, "%s", g_cfg.themes);
            themes_register();
            text_manifest_load(g_cfg.language);
            flow_reload();
        }
        break;
    }
    case PORT_ROW_SCENES:
        /* the next screen opens its scene, or does not */
        g_cfg.scenes = g_cfg_saved.scenes = port->rows[PORT_ROW_SCENES].value;
        break;
    }
    layout_apply();
    if (g_cfg_path[0]) {
        ez2_vfs_makedirs(g_cfg_path);
        *saved = ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
    }
}

/* VIDEO TEST - TestVideo @0x477390 / update @0x477260 / update2 @0x4771a0:
 * system\TestMode\Grid.bmp full screen, then ColorBar.bmp; SERVICE or
 * either START steps between the two, TEST or EFFECT 1 leaves. The
 * caption bars and "Video Test" / "Service Button to Select, Test Button
 * to Exit" are the director's own. */
void run_video_page(void)
{
    EzTexture *tex[2];
    int index = 0, running = 1;

    tex[0] = screen_texture_load(g_spec, SR("system\\TestMode\\Grid.bmp"));
    tex[1] = screen_texture_load(g_spec, SR("system\\TestMode\\ColorBar.bmp"));
    while (running && ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev, i;

        ezBeginFrame();
        fill_screen(0xff000000);
        ezSetCombiner(0);
        ezSetBlend(5, 6);
        if (tex[index])
            draw_texture(tex[index], 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(20, 20, "Video Test", 0xffffffff);
        ezDrawText(20, 440, "Service Button to Select,  Test Button to Exit",
                   0xffffffff);
        ezEndFrame();
        ezPresent();
        nev = menu_events(ev, 16, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (ev[i].channel == EZ_IN_TEST || ev[i].channel == EZ_IN_EFFECT1)
                running = 0;
            else if (ev[i].channel == EZ_IN_SERVICE ||
                     ev[i].channel == EZ_IN_START ||
                     ev[i].channel == EZ_IN_P2_START)
                index = (index + 1) % 2;
        }
        frame_pace();
    }
    if (tex[0]) ezTextureFree(tex[0]);
    if (tex[1]) ezTextureFree(tex[1]);
}

static int test_menu(const char *root, const char *exe,
                     const ez2_keyconf *kc, int frame_limit,
                     const char *shot);

/* THE OPERATOR SEES THE CABINET AS WIRED. TEST can open this from the song
 * select mid-credit, with a lone 2P's banks swapped (ezInputSeat) and the
 * empty seat silenced (ezInputSolo) - and the INPUT TEST page would then
 * light 1P's row for 2P's buttons and show the other side as dead. Both are
 * lifted for the menu and put back on the way out. */
int run_test_menu(const char *root, const char *exe,
                  const ez2_keyconf *kc, int frame_limit,
                  const char *shot)
{
    int seat = ezInputSeat(0), solo = ezInputSolo(EZ_SOLO_OFF);
    int rc = test_menu(root, exe, kc, frame_limit, shot);

    ezInputSolo(solo);
    ezInputSeat(seat);
    return rc;
}

static int test_menu(const char *root, const char *exe,
                     const ez2_keyconf *kc, int frame_limit,
                     const char *shot)
{
    g_spec = screen_spec_reload(g_spec, "testmenu.ini");
    g_screen = "test"; trace_screen();
    ez2_menu top, port, light;
    ez2_menu *cur;
    int page = 0, running = 1, input_page = 0, frames = 0, saved = 0;
    static const char *const kOnOff[]  = { "OFF", "ON" };
    static const char *const kLang[]   = { "KOREAN", "ENGLISH" };
    /* setLamps' table {-1, 0, 1, 2, 3}: "none" first, then the four. */
    static const char *const kLamp[]   = { "OFF", "RED L", "RED R",
                                           "BLUE L", "BLUE R" };
    /* AUTO plus one per device. Not const: the list is this machine's. */
    static const char *kAudioDev[EZ2_MAX_AUDIODEV + 1];
    static const char *kLangRow[EZ2_MAX_LANGS + 1];
    static const char *kThemeRow[EZ2_MENU_CHOICES];
    int audiodev_count, lang_count, theme_count;

    (void)root; (void)exe;
    if (!kc)
        kc = g_keyconf;

    /* THE TOP LEVEL, in @0x4763e0's own order. */
    ez2_menu_init(&top, "TEST MODE");
    ez2_menu_entry(&top, 0, "LANGUAGE", kLang, 2);
    ez2_menu_entry(&top, 1, "VIDEO TEST", 0, 0);
    ez2_menu_entry(&top, 2, "INPUT TEST", 0, 0);
    ez2_menu_entry(&top, 3, "LIGHTING TEST", 0, 0);
    ez2_menu_entry(&top, 4, "SOUND TEST", 0, 0);
    ez2_menu_entry(&top, 5, "BOOKKEEPING", 0, 0);
    ez2_menu_entry(&top, 6, "GAME OPTION", 0, 0);
    /* buildMenu @0x476260: eight rows, EXIT the seventh. The port's own
     * page hangs off a ninth row, marked (SCREEN-AUDIT.md 8.4). */
    ez2_menu_entry(&top, 7, "EXIT", 0, 0);
    /* AND IT IS OFF IN FAITHFUL MODE, like every other deliberate departure:
     * with EZ2_FAITHFUL set the menu is the cabinet's eight rows and nothing
     * else. The rebind page is what it costs, which is why the switch exists
     * rather than the row being dropped. */
    if (!ez2_faithful())
        ez2_menu_entry(&top, 8, "PORT SETTINGS   (not in the original)", 0, 0);
    /* EVERY PAGE ROW IS A STOP FOR THE CURSOR. buildMenu @0x476260 adds
     * rows 1..7 with addEntry alike, and setLabel @0x474500 opens every row
     * ENABLED - the rows with no values are the doors. The model used to
     * disable a row with no values and this block patched them back by
     * hand (S4); now the model is the class's. A row the port does not
     * serve is still a stop; entering it does nothing - which is what the
     * cabinet has, and hiding it would misdescribe the machine. */

    /* GAME OPTION - TestGameOption @0x475220 / onMenu @0x474ee0: row 0
     * coins-per-credit as a four-way list over the raw 0/1/4/5, row 1
     * AdvSound, row 2 resets to index 2 (four coins) and AdvSound 0, row 3
     * commits "CreditCoins" / "AdvSound" and leaves. The original writes
     * EZ2AC.ini and re-encrypts it; the port never writes the game's own
     * file (ez2/portcfg.h), so the commit lands in the running counters
     * only - said here rather than hidden. Opens on its EXIT row. */
    static const char *const kCoins[] = { "FREE PLAY", "1 COIN", "4 COINS",
                                          "5 COINS" };
    static const int kCoinRaw[4] = { 0, 1, 4, 5 };
    ez2_menu game, sound, book;
    /* SOUND TEST - TestSound @0x477000 / onMenu @0x476950: rows 0..4 play
     * SoundTest_Bass + SoundTest_Treble looped at volume -10000 / +10000 /
     * 0 and pans 0 / treble left / bass left, 5 stops them, 6 is disabled,
     * 7 toggles the machine volume through the Windows mixer (no
     * counterpart here - the row only shows its value), 8 resets, 9 stops
     * and leaves (the original also commits "GameVolume"). Opens on 9. */
    static const char *const kVol[] = { "LOW", "HIGH" };
    EzSound *tone_bass = 0, *tone_treble = 0;
    /* BOOKKEEPING - TestBookkeeping @0x474d80 / buildMenu @0x474bf0 /
     * onMenu @0x474b10: rows 0..3 are read-outs (coins = total + service,
     * total coin, service coin, total play), 4 deletes every ranking file
     * (NOT served - a port must not erase a player's files from a menu
     * that a stray TEST reaches), 5 zeroes the counters, 6 leaves. The
     * counters live in ez2/credit.h for the run and are not persisted -
     * the original writes them to EZ2AC.ini. Opens on 6. */
    char bk[4][40];

    ez2_menu_init(&game, "GAME OPTION");
    ez2_menu_entry(&game, 0, "COIN(S) PER CREDIT", kCoins, 4);
    ez2_menu_entry(&game, 1, "ATTRACT SOUND", kOnOff, 2);
    ez2_menu_entry(&game, 2, "RESET", 0, 0);
    ez2_menu_entry(&game, 3, "EXIT", 0, 0);
    game.rows[0].value = g_credit.need == 1 ? 1 : g_credit.need == 4 ? 2
                       : g_credit.need == 5 ? 3 : 0;
    game.rows[1].value = g_adv_sound ? 1 : 0;
    ez2_menu_init(&sound, "SOUND TEST");
    ez2_menu_entry(&sound, 0, "TONE  LOW",          0, 0);
    ez2_menu_entry(&sound, 1, "TONE  HIGH",         0, 0);
    ez2_menu_entry(&sound, 2, "TONE  CENTER",       0, 0);
    ez2_menu_entry(&sound, 3, "TONE  TREBLE LEFT",  0, 0);
    ez2_menu_entry(&sound, 4, "TONE  BASS LEFT",    0, 0);
    ez2_menu_entry(&sound, 5, "STOP",               0, 0);
    ez2_menu_entry(&sound, 6, "",                   0, 0);
    ez2_menu_entry(&sound, 7, "MACHINE VOLUME",     kVol, 2);
    ez2_menu_entry(&sound, 8, "RESET",              0, 0);
    ez2_menu_entry(&sound, 9, "EXIT",               0, 0);
    ez2_menu_set_enabled(&sound, 6, 0);   /* buildMenu disables row 6 */
    sound.rows[7].value = 1;
    {
        char sp[2048];

        if (ez2_vfs_resolve(root, SR("system\\TestMode\\SoundTest_Bass.ssf"), sp, sizeof sp))
            tone_bass = ezSoundLoad(sp);
        if (ez2_vfs_resolve(root, SR("system\\TestMode\\SoundTest_Treble.ssf"), sp, sizeof sp))
            tone_treble = ezSoundLoad(sp);
    }
    ez2_menu_init(&book, "BOOKKEEPING");
    ez2_menu_entry(&book, 0, "COIN",         kOnOff, 1);
    ez2_menu_entry(&book, 1, "TOTAL COIN",   kOnOff, 1);
    ez2_menu_entry(&book, 2, "SERVICE COIN", kOnOff, 1);
    ez2_menu_entry(&book, 3, "TOTAL PLAY",   kOnOff, 1);
    /* A STOP, as on the cabinet (setLabel opens it enabled) - entering it
     * does nothing here. */
    ez2_menu_entry(&book, 4, "DELETE RANKING   (not served)", 0, 0);
    ez2_menu_entry(&book, 5, "RESET",        0, 0);
    ez2_menu_entry(&book, 6, "EXIT",         0, 0);
    {
        int q;

        /* the read-outs - systemmenu.cpp:802-805. They stay off: the page
         * re-sets their values every frame, and setChoice never touches
         * `enabled` (the old model re-enabled them each time). */
        for (q = 0; q < 4; q++)
            ez2_menu_set_enabled(&book, q, 0);
    }
    /* The ctor @0x4766e0 lights outputs 8, 9, 10 and 13 - the four buttons
     * that drive the menu (8.8). */
    {
        ez2_lamps *lp = ez2_lights_model();

        ez2_lamps_set(lp, EZ2_LAMP_P1_START, 1);
        ez2_lamps_set(lp, EZ2_LAMP_P2_START, 1);
        ez2_lamps_set(lp, EZ2_LAMP_EFFECT1, 1);
        ez2_lamps_set(lp, EZ2_LAMP_EFFECT4, 1);
    }

    /* THE PORT'S OWN PAGE. Everything here is a port setting; nothing on it
     * claims to be the game's. The four value rows are the settings file
     * (../ez2/portcfg.h) - each writes it as soon as it changes, so there is
     * no SAVE row to forget. The choice ORDER is the enum order, which is
     * what lets a row's value be assigned straight across. */
    static const char *const kWide[]  = { "OFF  640x480",
                                          "ON   854x480 16:9",
                                          "4:3  1440x1080 window" };
    static const char *const kBga[]   = { "COVER", "NATIVE", "BACKDROP" };
    static const char *const kUi[]    = { "BACKDROP ONLY", "PILLARBOX",
                                          "FULL COVER" };
    static const char *const kAudio[] = { "SHARED", "EXCLUSIVE", "ASIO" };

    /* The machine's playback devices, as a choice list, for whichever backend
     * the AUDIO row currently holds. */
    static const char *const kVolume[21] = {
        "0%", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%",
        "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%",
        "100%"
    };

    audiodev_count = audiodev_build(kAudioDev);
    lang_count = lang_build(kLangRow);
    theme_count = theme_build(kThemeRow);

    ez2_menu_init(&port, "PORT SETTINGS   (not in the original)");
    ez2_menu_entry(&port, PORT_ROW_WIDE,  "WIDESCREEN", kWide, 3);
    {
        static const char *const kFull[] = { "OFF", "ON", "EXCLUSIVE" };

        ez2_menu_entry(&port, PORT_ROW_FULL, "FULLSCREEN", kFull, 3);
    }
    ez2_menu_entry(&port, PORT_ROW_BGA,   "PLAY BACKGROUND FILL", kBga, 3);
    ez2_menu_entry(&port, PORT_ROW_UI,    "MENU SCREENS", kUi, 3);
    /* THREE ON WINDOWS, TWO ELSEWHERE. Offering ASIO on a Linux cabinet would
     * be a row that can be moved and does nothing - ezAudioBackend refuses it
     * and says so - and a setting that silently declines is worse than one
     * that is not there. */
    ez2_menu_entry(&port, PORT_ROW_AUDIO, "AUDIO", kAudio, EZ_AUDIO_ROWS);
    /* WHICH CARD, when AUDIO is EXCLUSIVE. The choices are this machine's
     * playback devices - out of /proc/asound on Linux, out of WASAPI's
     * endpoint list on Windows - so the row offers what is actually here
     * rather than asking a person to know that their headphone jack is
     * `hw:2,0`. AUTO is first and is what an unset AudioDevice means. */
    ez2_menu_entry(&port, PORT_ROW_AUDIODEV, "AUDIO DEVICE", kAudioDev,
                   audiodev_count);
    /* THE NATIVE TEXT'S WORDS (TEXT.md): ORIGINAL, then every language the
     * text folder has a strings file for. */
    ez2_menu_entry(&port, PORT_ROW_LANG, "TEXT LANGUAGE", kLangRow, lang_count);
    /* THE MASTER GAIN (portcfg.h's Volume): the mixer sums every voice and
     * a dense chart's sum runs past full scale; this is the knob to back it
     * off. 5% a step; the mixer's knee rounds what still goes over. */
    ez2_menu_entry(&port, PORT_ROW_VOLUME, "MASTER VOLUME", kVolume, 21);
    /* THE THEMES' SCENES: off draws every screen the classic way whatever a
     * theme carries - the operator's switch for a cabinet whose GPU is not
     * up to a skin (the governor steps a slow one down by itself). */
    /* THE PLAY LIST: which theme draws the screens - the game's own art,
     * one of the themes in themes/, or the chain the file already names
     * (portcfg.h's Themes). The switch an operator makes without a file. */
    ez2_menu_entry(&port, PORT_ROW_THEME, "THEME", kThemeRow, theme_count);
    ez2_menu_entry(&port, PORT_ROW_SCENES, "THEME SCENES", kOnOff, 2);
    ez2_menu_entry(&port, 10, "  audio: next launch. language, theme, scenes: next screen", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_KEYMAP, "INPUT MAP", 0, 0);
    ez2_menu_entry(&port, 12, "  keys, pad buttons, hats and the turntables", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_BG, "BACKGROUND (UseBackground)", kOnOff, 2);
    ez2_menu_entry(&port, 14, "NOTE SKIN", 0, 0);
    ez2_menu_entry(&port, 15, "  FX3 on the song select's option page", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_BACK, "BACK", 0, 0);
    /* The port page's notes are captions the cursor skips - this page's
     * own choice, said the way the cabinet's pages say theirs. */
    ez2_menu_set_enabled(&port, 10, 0);
    ez2_menu_set_enabled(&port, 12, 0);
    ez2_menu_set_enabled(&port, 14, 0);
    ez2_menu_set_enabled(&port, 15, 0);
    /* faithful mode plays no theme (decision 2): the row shows NONE and stays
     * where it is */
    if (ez2_faithful())
        ez2_menu_set_enabled(&port, PORT_ROW_THEME, 0);
    port.rows[PORT_ROW_BG].value = 1;
    port.rows[PORT_ROW_VOLUME].value = g_cfg.volume / 5;
    port.rows[PORT_ROW_SCENES].value = g_cfg.scenes ? 1 : 0;
    port.rows[PORT_ROW_THEME].value = ez2_faithful() ? 0 : theme_index();
    /* The page opens showing what is actually in force. */
    port.rows[PORT_ROW_WIDE].value  = g_cfg.wide;
    port.rows[PORT_ROW_FULL].value  = g_cfg.fullscreen;
    port.rows[PORT_ROW_BGA].value   = g_cfg.bga_mode;
    port.rows[PORT_ROW_UI].value    = g_cfg.ui_mode;
    port.rows[PORT_ROW_AUDIO].value = g_cfg.audio;
    {
        /* AUTO is index 0, so a device the file names sits at its own index
         * plus one; a name that is no longer here - the card was unplugged -
         * falls back to AUTO rather than to whatever happens to be at that
         * index now. */
        int at = -1, q;

        for (q = 0; q < g_audiodev_count; q++)
            if (strcmp(g_audiodev[q].id, g_cfg.audio_device) == 0)
                at = q;
        port.rows[PORT_ROW_AUDIODEV].value =
            (g_cfg.audio_device[0] && at >= 0) ? at + 1 : 0;
    }
    {
        int at = -1, q;

        for (q = 0; q < g_lang_count; q++)
            if (strcmp(g_lang_code[q], g_cfg.language) == 0)
                at = q;
        port.rows[PORT_ROW_LANG].value = (g_cfg.language[0] && at >= 0) ? at + 1 : 0;
    }

    /* THE LIGHTING TEST PAGE - TestLighting @0x476020, whose sink's onMenu
     * @0x475e60 has exactly these rows:
     *
     *     what == 0   setOutput(4, value)        the neon, straight off the row
     *     what == 1   setLamps(value, 5, {-1, 0, 1, 2, 3})
     *     what == 2   setFlags(0) and leave
     *
     * setLamps @0x475dd0 turns every channel in its table off and then the one
     * the row selects on, so the four cabinet lamps are a five-way pick with
     * "none" first - which is what the table's leading -1 is.
     *
     * The KEY lamps are not rows: the page's ctor arms the three routing
     * groups, so every key lamp follows its own button while the page is up.
     * That is the whole test - an operator presses each key and watches. */
    ez2_menu_init(&light, "LIGHTING TEST");
    ez2_menu_entry(&light, LIGHT_ROW_NEON, "NEON", kOnOff, 2);
    ez2_menu_entry(&light, LIGHT_ROW_LAMP, "CABINET LAMP", kLamp, 5);
    ez2_menu_entry(&light, 2, "  press each key - its lamp follows it", 0, 0);
    ez2_menu_entry(&light, LIGHT_ROW_BACK, "BACK", 0, 0);
    ez2_menu_set_enabled(&light, 2, 0);   /* the note line */

    cur = &top;
    /* So the page can be captured. The menu is driven by cabinet inputs and
     * a screenshot has no hands; this is the same shape as EZ2_LUMA_TRACE and
     * --title-probe, and it only chooses which page opens. */
    {
        const char *want = getenv("EZ2_TEST_PAGE");

        if (want && strcmp(want, "port") == 0) {
            cur = &port;
            cur->index = cur->row_count - 1;
            page = 1;
        } else if (want && strcmp(want, "light") == 0) {
            cur = &light;
            cur->index = cur->row_count - 1;
            page = 2;
        } else if (want && strcmp(want, "input") == 0) {
            /* The input map is a page of its own, not a menu - so it opens
             * directly rather than by selecting a row. */
            run_keymap_page(frame_limit, shot);
            return 1;
        }
    }
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i;

        ezBeginFrame();
        /* The lighting page drives the lamps from its own two rows, every
         * frame, which is what makes the page a test: onMenu @0x475e60 reacts
         * to a row CHANGING, and re-asserting the same values costs nothing
         * and needs no change hook. The routing (EZ2_LIGHTS_TEST) then puts
         * the key lamps under their buttons on top of it. */
        if (cur == &light) {
            ez2_lamps *lp = ez2_lights_model();
            static const int kLampCh[5] = { -1, 0, 1, 2, 3 };
            int sel = light.rows[LIGHT_ROW_LAMP].value, q;

            ez2_lamps_set(lp, EZ2_LAMP_NEON, light.rows[LIGHT_ROW_NEON].value);
            /* setLamps @0x475dd0: every channel in the table off, then the
             * selected one on. */
            for (q = 1; q < 5; q++)
                ez2_lamps_set(lp, kLampCh[q], 0);
            if (sel > 0 && sel < 5)
                ez2_lamps_set(lp, kLampCh[sel], 1);
            lights_frame(EZ2_LIGHTS_TEST, 0);
        }
        if (cur == &book) {
            snprintf(bk[0], sizeof bk[0], "%d", g_credit.total_coin + g_credit.service_coin);
            snprintf(bk[1], sizeof bk[1], "%d", g_credit.total_coin);
            snprintf(bk[2], sizeof bk[2], "%d", g_credit.service_coin);
            snprintf(bk[3], sizeof bk[3], "%d", g_credit.total_play);
            ez2_menu_choice(&book, 0, 0, bk[0]);
            ez2_menu_choice(&book, 1, 0, bk[1]);
            ez2_menu_choice(&book, 2, 0, bk[2]);
            ez2_menu_choice(&book, 3, 0, bk[3]);
        }
        if (input_page) {
            testmenu_input_page(kc);
        } else {
            /* The director's own hint @0x49f990. */
            testmenu_draw(cur,
                          "1P Start Button to Up, 2P Start Button to Down, "
                          "Effect 1 Button to Enter", 0);
            /* Where the port's settings go, said on the page that writes
             * them - a setting whose file nobody can find is a setting
             * nobody trusts. Shortened at the home directory and, if it is
             * still too long for the row, at the front: the tail of a path
             * is the part that identifies it. */
            if (cur == &port && g_cfg_path[0]) {
                const char *home = getenv("HOME");
                char shown[96], note[128];
                size_t hn = home ? strlen(home) : 0;

                if (hn && strncmp(g_cfg_path, home, hn) == 0)
                    snprintf(shown, sizeof shown, "~%s", g_cfg_path + hn);
                else
                    snprintf(shown, sizeof shown, "%s", g_cfg_path);
                if (strlen(shown) > 52) {
                    char cut[96];
                    snprintf(cut, sizeof cut, "...%s",
                             shown + strlen(shown) - 49);
                    snprintf(shown, sizeof shown, "%s", cut);
                }
                snprintf(note, sizeof note, "%s %s",
                         saved ? "saved to" : "settings:", shown);
                ezDrawText(32, SCREEN_H - 64, note,
                           saved ? 0xff40ff80 : 0xff707070);
            }
        }
        ezEndFrame();
        /* --frames bounds it the way it bounds every other screen, which is
         * what makes the menu capturable at all. */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (input_page) {
                /* TestInput @0x4753e0 leaves on TEST, or on FX1 and FX3 held
                 * together. */
                if (ev[i].channel == EZ_IN_TEST ||
                    (ezInputDown(EZ_IN_EFFECT1) && ezInputDown(EZ_IN_EFFECT3)))
                    input_page = 0;
                continue;
            }
            switch (ev[i].channel) {
            /* WHICH ROW - SystemMenu::update2 @0x474660: SERVICE (2) and 2P
             * START (5) call nextRow, 1P START (4) walks the index back to
             * the previous enabled row. The director's hint @0x49f990 says
             * it: "1P Start Button to Up, 2P Start Button to Down, Effect 1
             * Button to Enter". The port had the two starts the other way
             * round (SCREEN-AUDIT.md 8.1). */
            case EZ_IN_SERVICE:
            case EZ_IN_P2_START:
                ez2_menu_next_row(cur);
                break;
            case EZ_IN_START:
                ez2_menu_prev_row(cur);
                break;
            /* WHICH VALUE - the same update2: TEST (1) or EFFECT 1 (6) on a
             * value row is `value++` wrapping to 0; EFFECT 4 (9) is
             * prevChoice @0x474490. The port stepped down on both and had
             * no EFFECT 4 (8.2). */
            case EZ_IN_EFFECT4:
                menu_step_value(cur, &port, &saved, -1);
                break;
            /* FX1 IS THE ENTER KEY, LIKE TEST: the same update2 handles
             * states 1 and 6 in one arm - a page row opens (onMenu(0, row)),
             * a value row steps up. The port had FX1 stepping only, so it
             * opened nothing (the audit's INPUT TEST case: SERVICE twice
             * then FX1 entered it on the original). */
            case EZ_IN_EFFECT1:
            case EZ_IN_TEST:
                /* A row with values CYCLES; a row without them is a door and
                 * TEST opens it. That is the whole rule, and it is why TEST
                 * can be the value button without stranding KEY MAP, BACK or
                 * EXIT. */
                if (cur->rows[cur->index].choice_count > 0) {
                    menu_step_value(cur, &port, &saved, +1);
                    break;
                }
                if (cur == &top) {
                    /* Every page constructor parks the cursor on its EXIT
                     * row (TestLighting @0x476020 m_index = 2, TestGameOption
                     * @0x475220 = 3, TestBookkeeping @0x474d80 = 6, TestSound
                     * @0x477000 = 9); the port's two pages end in BACK. */
                    switch (cur->index) {
                    case 1: run_video_page(); break;
                    case 2: input_page = 1; break;
                    case 4: cur = &sound; page = 4;
                            cur->index = cur->row_count - 1; break;
                    case 5: cur = &book; page = 5;
                            cur->index = cur->row_count - 1; break;
                    case 3: cur = &light; page = 2;
                            cur->index = cur->row_count - 1; break;
                    case 6: cur = &game; page = 3;
                            cur->index = cur->row_count - 1; break;
                    case 7: running = 0;  break;
                    case 8: cur = &port; page = 1;
                            cur->index = cur->row_count - 1; break;
                    default: break;       /* a page the port does not serve */
                    }
                } else if (cur == &sound) {
                    int row = cur->index;

                    if (row <= 4) {
                        /* -10000 / +10000 / 0 of DirectSound volume, and
                         * the pans, straight from onMenu's five arms. */
                        static const int vol[5] = { -10000, 10000, 0, 0, 0 };
                        static const int panb[5] = { 0, 0, 0, 0, -10000 };
                        static const int pant[5] = { 0, 0, 0, -10000, 0 };

                        if (tone_bass) {
                            ezSoundVolume(tone_bass, vol[row]);
                            ezSoundPan(tone_bass, panb[row]);
                            if (!ezSoundPlaying(tone_bass))
                                ezSoundPlay(tone_bass, 1);
                        }
                        if (tone_treble) {
                            ezSoundVolume(tone_treble, vol[row]);
                            ezSoundPan(tone_treble, pant[row]);
                            if (!ezSoundPlaying(tone_treble))
                                ezSoundPlay(tone_treble, 1);
                        }
                    } else if (row == 5 || row == 8 || row == 9) {
                        if (tone_bass) ezSoundStop(tone_bass);
                        if (tone_treble) ezSoundStop(tone_treble);
                        if (row == 8)
                            sound.rows[7].value = 1;
                        if (row == 9) {
                            cur = &top;
                            page = 0;
                        }
                    }
                } else if (cur == &book) {
                    if (cur->index == 5) {
                        g_credit.total_coin = 0;
                        g_credit.service_coin = 0;
                        g_credit.total_play = 0;
                    } else if (cur->index == 6) {
                        cur = &top;
                        page = 0;
                    }
                } else if (cur == &game) {
                    if (cur->index == 2) {
                        game.rows[0].value = 2;
                        game.rows[1].value = 0;
                    } else if (cur->index == 3) {
                        g_credit.need = kCoinRaw[game.rows[0].value & 3];
                        g_adv_sound = game.rows[1].value ? 1 : 0;
                        /* AND IT IS KEPT. The original re-encrypts its
                         * EZ2AC.ini here; the port writes its own
                         * settings.ini (ez2/portcfg.h) and reads it back
                         * over the operator ini at boot (main.c). The
                         * page used to land in the running counters only,
                         * so the attract sound came back on the next boot
                         * (the owner, cabinet 2026-09-12). */
                        g_cfg.adv_sound = g_cfg_saved.adv_sound = g_adv_sound;
                        g_cfg.coins = g_cfg_saved.coins = g_credit.need;
                        if (g_cfg_path[0])
                            ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
                        cur = &top;
                        page = 0;
                    }
                } else if (cur == &light) {
                    if (cur->index == LIGHT_ROW_BACK) {
                        /* onMenu's `what == 2`: setFlags(0), then leave. */
                        lights_off();
                        cur = &top;
                        page = 0;
                    }
                } else {
                    if (cur->index == PORT_ROW_KEYMAP)
                        run_keymap_page(0, 0);
                    else if (cur->index == PORT_ROW_BACK) {
                        cur = &top;
                        page = 0;
                    }
                }
                break;
            default:
                break;
            }
        }
    }
    if (tone_bass) { ezSoundStop(tone_bass); ezSoundFree(tone_bass); }
    if (tone_treble) { ezSoundStop(tone_treble); ezSoundFree(tone_treble); }
    (void)page;
    return 1;
}
