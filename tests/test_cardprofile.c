/* A card's settings: the file, the reader's options and the two sides' lines.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/cardprofile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_file(const char *path)
{
    ez2_card a, b;
    FILE *f;

    remove(path);
    check(!ez2_card_load(path, &a), "a card never seen has no file");
    check(a.speed == 0 && a.speed_cv2 == -1 && !a.name[0], "...and the game's own settings");

    ez2_card_defaults(&a);
    snprintf(a.name, sizeof a.name, "ROGA_1");
    a.speed = 425;
    a.note_speed = 637;
    a.note_speed_catch = 250;
    a.speed_cv2 = 0;
    a.note_skin = 7;
    a.fader = 2;
    a.judge = 1;
    a.catcher = 6;
    a.style[EZ2_MODE_STREET] = 1;
    a.stages = 12;
    a.treble = 1;
    snprintf(a.last[EZ2_MODE_STREET], sizeof a.last[0], "a song = 2");
    a.last_cat[EZ2_MODE_STREET] = 13;
    check(ez2_card_save(path, &a), "saved");
    check(ez2_card_load(path, &b) && memcmp(&a, &b, sizeof a) == 0, "and read back the same");

    f = fopen(path, "wb");
    fputs("Name = way too long a name\r\nSpeed = 12\nNoteSkin=44\nFader = x\n"
          "PanelSkin.StreetMix = 99\nPanelSkin.Nothing = 2\nBassBoost = 2\nLastSong.StreetMix = delight\nLastSong.RubyMix = 3\nPanelEffect = 2\n= 4\nno sign\n", f);
    fclose(f);
    ez2_card_load(path, &b);
    check(strcmp(b.name, "WAY TOO") == 0, "a name is cut to the name entry's eight");
    check(b.speed == 0 && b.note_skin == 0 && b.fader == 0 && b.style[EZ2_MODE_STREET] == 0,
          "values out of range are left out");
    check(!b.bass && !b.last[EZ2_MODE_STREET][0] && !b.last[EZ2_MODE_RUBY][0], "...and a last song with no category, or no name");
    check(b.panel == 2, "...and the good one among them is taken");
    remove(path);
}

static void test_leaf(void)
{
    char a[64], b[64];

    check(ez2_card_leaf("04:a2:3b:91", a, sizeof a) && ez2_card_leaf("04A23B91", b, sizeof b) &&
          strcmp(a, b) == 0, "a card's file is the same however its number is written");
    check(strlen(a) == 20 && !strstr(a, "04A2"), "...and does not show the number");
    check(!ez2_card_leaf("../", a, sizeof a) && !ez2_card_leaf("", a, sizeof a), "no number, no file");
}

static void test_lines(void)
{
    ez2_card_event e;
    ez2_card c;
    ez2_card_opts o;
    char line[EZ2_CARD_LINE + 1], big[300];
    int i;

    check(ez2_card_event_parse("{\"ev\":\"signin\",\"uid\":\"04A2\",\"name\":\"Rog!\",\"plays\":3,"
                               "\"opts\":{\"NoteSkin\":4,\"Fader\":9,\"NoteArrange\":2,"
                               "\"FixTargetBar\":1,\"Dimension\":2}}", &e) &&
          e.what == EZ2_CARD_SIGNIN && strcmp(e.uid, "04A2") == 0, "a sign-in is read");
    ez2_card_defaults(&c);
    c.panel = 3;
    ez2_card_take(&c, &e.opts);
    check(c.note_skin == 4 && c.judge == 1 && c.panel == 0, "the reader's options win");
    check(c.fader == 0, "...one the game does not have is off");
    c.note_skin = 5;
    ez2_card_give(&c, &e.opts);
    check(ez2_card_msg_options(line, sizeof line, &e.opts) &&
          strcmp(line, "{\"cmd\":\"options\",\"opts\":{\"NoteArrange\":2,\"NoteSkin\":5,"
                       "\"Dimension\":2,\"FixTargetBar\":1}}\n") == 0,
          "they go back with only what is set, the unused ones as they came");
    c.panel = 3;
    memset(&o, 0, sizeof o);
    ez2_card_take(&c, &o);
    check(c.panel == 3, "a sign-in with no options changes none");

    check(ez2_card_event_parse("{\"ev\":\"options\",\"uid\":\"04A2\",\"opts\":{},"
                               "\"skins\":{\"StreetMix\":7,\"5KeyMix\":99,\"EZ2CATCH\":2}}", &e), "panel skins are read");
    c.style[EZ2_MODE_5KEY] = 3;
    c.style[EZ2_MODE_CLUB] = 4;
    ez2_card_take_skins(&c, &e.skins);
    check(c.style[EZ2_MODE_STREET] == 6 && c.style[EZ2_MODE_5KEY] == 3 && c.style[EZ2_MODE_CLUB] == 4 &&
          c.style[EZ2_MODE_CATCH] == 0, "...the good ones taken, the rest as they were");
    check(ez2_card_msg_skins(line, sizeof line, &c) && strstr(line, "\"StreetMix\":7") &&
          strstr(line, "\"5KeyMix\":4") && !strstr(line, "RubyMix"), "...and sent, the first ones left out");
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        c.style[i] = ez2_mode_style_count((ez2_mode)i) - 1;
    check(ez2_card_msg_skins(line, sizeof line, &c) > 0, "...every mode's fit in one line");
    ez2_card_event_parse("{\"ev\":\"signin\",\"uid\":\"04A2\"}", &e);
    check(!e.skins.have, "a reader that knows none says so");

    check(ez2_card_event_parse("{\"ev\":\"signout\",\"uid\":\"04A2\"}", &e) &&
          e.what == EZ2_CARD_SIGNOUT, "a sign-out is read");
    check(!ez2_card_event_parse("{\"ev\":\"signin\"}", &e), "a sign-in of nobody is not one");
    check(ez2_card_event_parse("{\"ev\":\"hello\",\"side\":2}", &e) && e.what == EZ2_CARD_HELLO &&
          e.side == 2, "a reader says its side, with no card");
    check(ez2_card_event_parse("{\"ev\":\"card\",\"uid\":\"04A2\",\"known\":false}", &e) &&
          e.what == EZ2_CARD_TAP, "any card's tap is read");
    check(ez2_card_msg_side(line, sizeof line, 2) &&
          strcmp(line, "{\"cmd\":\"side\",\"side\":2}\n") == 0, "a reader is told its side");
    check(ez2_card_event_parse("{\"ev\":\"speed\",\"step\":-25}", &e) && e.what == EZ2_CARD_SPEED &&
          e.step == -25, "a speed key is read");
    check(ez2_card_event_parse("{\"ev\":\"speed\",\"step\":900}", &e) && e.step == 0,
          "...and only the game's own steps");
    check(ez2_card_msg_speed(line, sizeof line, "baby\"dance", 425, 0) &&
          strcmp(line, "{\"cmd\":\"speed\",\"pct\":425,\"song\":\"baby\\\"dance\"}\n") == 0,
          "the dial goes out with the song");
    check(ez2_card_msg_speed(line, sizeof line, 0, 0, 0) &&
          strcmp(line, "{\"cmd\":\"speed\",\"pct\":0}\n") == 0, "...and its end without");
    check(!ez2_card_event_parse("{\"ev\":\"denied\",\"uid\":\"04A2\"}", &e), "nor is a refusal");
    check(!ez2_card_event_parse("{\"ev\":\"signin\",\"uid\"", &e) &&
          !ez2_card_event_parse("", &e) && !ez2_card_event_parse("[1]", &e), "nor half a line");

    for (i = 0; i < EZ2_CARDOPT_COUNT; i++)
        o.v[i] = 255;
    check(!ez2_card_msg_options(line, sizeof line, &o) && !line[0],
          "a line too long for the reader is not sent cut");
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    check(ez2_card_msg_text(line, sizeof line, "accepted", "A \"B\"") &&
          strcmp(line, "{\"cmd\":\"accepted\",\"text\":\"A \\\"B\\\"\"}\n") == 0, "words are escaped");
    check(ez2_card_msg_result(line, sizeof line, big, 5, 1, 0) < sizeof line, "a long song name does no harm");
}

int main(void)
{
    char path[600];
    const char *t = getenv("TMPDIR");

    snprintf(path, sizeof path, "%s/ez2port-card-test.ini", t && t[0] ? t : "/tmp");
    test_file(path);
    test_leaf();
    test_lines();
    printf("%s\n", failures ? "FAILED" : "all good");
    return failures != 0;
}
