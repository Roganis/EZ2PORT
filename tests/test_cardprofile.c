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
    a.covers.cover.on = 1;
    a.covers.cover.design = EZ2_COVER_AZURE;
    a.covers.cover.at = 45;
    a.covers.lift.on = 1;
    a.covers.lift.design = EZ2_COVER_STEEL;
    a.covers.lift.at = 25;
    a.covers.combo = 45;
    a.covers.judge = 80;
    ez2_search_set(&a.search, EZ2_SEARCH_BPM, 9, 12);
    a.search.plays = 1;
    a.search_on = 1;
    snprintf(a.last[EZ2_MODE_STREET], sizeof a.last[0], "a song = 2");
    a.last_cat[EZ2_MODE_STREET] = 13;
    {
        char key[EZ2_SONGDB_KEY + 1];
        int i;

        for (i = 0; i < EZ2_CARD_RECENT + 5; i++) {
            snprintf(key, sizeof key, "song %d", i);
            ez2_card_played(&a, EZ2_MODE_STREET, key);
        }
        check(strcmp(a.recent[EZ2_MODE_STREET][0], "song 34") == 0 &&
              strcmp(a.recent[EZ2_MODE_STREET][EZ2_CARD_RECENT - 1], "song 5") == 0, "the songs played last, the oldest forgotten");
        ez2_card_played(&a, EZ2_MODE_STREET, "song 30");
        check(strcmp(a.recent[EZ2_MODE_STREET][0], "song 30") == 0 && strcmp(a.recent[EZ2_MODE_STREET][1], "song 34") == 0 &&
              strcmp(a.recent[EZ2_MODE_STREET][4], "song 31") == 0 && strcmp(a.recent[EZ2_MODE_STREET][5], "song 29") == 0,
              "...one played again is the first, and once in it");
        ez2_card_played(&a, EZ2_MODE_RUBY, "a=b c");
        ez2_card_played(&a, EZ2_MODE_RUBY, "longer than any key");
        check(!a.recent[EZ2_MODE_RUBY][1][0] && !a.recent[EZ2_MODE_CATCH][0][0], "...each mode has its own");
    }
    check(ez2_card_save(path, &a), "saved");
    check(ez2_card_load(path, &b) && memcmp(&a, &b, sizeof a) == 0, "and read back the same");

    f = fopen(path, "wb");
    fputs("Name = way too long a name\r\nSpeed = 12\nNoteSkin=44\nFader = x\n"
          "LaneCover = 1\nLaneCoverSkin = 77\nLaneCoverAt = 0\nPanelSkin.StreetMix = 99\nPanelSkin.Nothing = 2\nBassBoost = 2\nLastSong.StreetMix = delight\nLastSong.RubyMix = 3\nPanelEffect = 2\n= 4\nno sign\n", f);
    fclose(f);
    ez2_card_load(path, &b);
    check(strcmp(b.name, "WAY TOO") == 0, "a name is cut to the name entry's eight");
    check(b.speed == 0 && b.note_skin == 0 && b.fader == 0 && b.style[EZ2_MODE_STREET] == 0,
          "values out of range are left out");
    check(!b.bass && !b.last[EZ2_MODE_STREET][0] && !b.last[EZ2_MODE_RUBY][0], "...and a last song with no category, or no name");
    check(b.covers.cover.on && b.covers.cover.design == 0 && b.covers.cover.at == EZ2_COVER_FIRST &&
          !b.covers.lift.on && b.covers.lift.at == EZ2_LIFT_FIRST, "...a lane cover that is none is the first");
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
    check(ez2_card_event_parse("{\"ev\":\"cover\",\"on\":1,\"skin\":2,\"at\":44,\"lon\":1,\"lskin\":4,\"lat\":30}", &e) &&
          e.what == EZ2_CARD_COVER && e.covers.cover.on == 1 && e.covers.cover.design == 2 && e.covers.cover.at == 44 &&
          e.covers.lift.on == 1 && e.covers.lift.design == 4 && e.covers.lift.at == 30, "a lane cover and a lift are read, with no card");
    check(ez2_card_event_parse("{\"ev\":\"update\",\"pct\":40}", &e) && e.what == EZ2_CARD_UPDATE && e.pct == 40 &&
          ez2_card_event_parse("{\"ev\":\"update\",\"pct\":-1}", &e) && e.pct == -1, "the reader's update is followed");
    check(ez2_card_event_parse("{\"ev\":\"cover\",\"on\":1,\"at\":80,\"lon\":1,\"lat\":60}", &e) &&
          e.covers.cover.at == 30 && e.covers.lift.at == 60, "...which cannot meet: the cover gives way");
    check(ez2_card_event_parse("{\"ev\":\"cover\",\"on\":1,\"skin\":99,\"at\":400}", &e) &&
          e.covers.cover.design == 0 && e.covers.cover.at == EZ2_COVER_MAX, "...and only one there is");
    check(!e.combo && ez2_card_event_parse("{\"ev\":\"cover\",\"combo\":35}", &e) && e.combo && e.covers.combo == 35 &&
          ez2_card_event_parse("{\"ev\":\"cover\",\"combo\":400}", &e) && !e.combo && !e.covers.combo,
          "...the combo's percent, known from one that is not said");
    check(!e.judge && ez2_card_event_parse("{\"ev\":\"cover\",\"judge\":70}", &e) && e.judge && e.covers.judge == 70 &&
          !e.combo && !e.covers.combo, "...and the judgement's, apart from it");
    check(ez2_card_event_parse("{\"ev\":\"cover\"}", &e) && !e.covers.cover.on && !e.covers.lift.on && e.covers.cover.at == EZ2_COVER_FIRST,
          "...a bare one is none");
    c.covers.cover.on = 1;
    c.covers.cover.design = 3;
    c.covers.cover.at = 25;
    c.covers.lift.on = 0;
    c.covers.lift.design = 1;
    c.covers.lift.at = 35;
    c.covers.combo = 60;
    c.covers.judge = 25;
    check(ez2_card_msg_cover(line, sizeof line, &c.covers) &&
          strcmp(line, "{\"cmd\":\"cover\",\"on\":1,\"skin\":3,\"at\":25,\"lon\":0,\"lskin\":1,\"lat\":35,\"combo\":60,\"judge\":25}\n") == 0, "a reader is told the cover");
    check(ez2_card_msg_green(line, sizeof line, 533) &&
          strcmp(line, "{\"cmd\":\"green\",\"n\":533}\n") == 0, "...and the green number");
    check(ez2_cover_number(&c.covers, 400) == 533, "a quarter covered is a third faster to the eye");
    c.covers.lift.on = 1;
    check(ez2_cover_number(&c.covers, 400) == 1000, "...and with a lift under it, both count");
    c.covers.lift.on = 0;
    c.covers.cover.on = 0;
    check(ez2_cover_number(&c.covers, 400) == 400, "...and hidden, nothing");
    check(ez2_card_event_parse("{\"ev\":\"search\"}", &e) && e.what == EZ2_CARD_SEARCH && e.at == -1 && !e.show && !e.clear, "the search page asks for its rows");
    check(ez2_card_event_parse("{\"ev\":\"search\",\"at\":0,\"lo\":11,\"hi\":14}", &e) && e.at == 0 && e.lo == 11 && e.hi == 14 && !e.turn, "...sets a range");
    check(ez2_card_event_parse("{\"ev\":\"search\",\"at\":2,\"step\":-1}", &e) && e.at == 2 && e.turn == -1, "...steps a row");
    check(ez2_card_event_parse("{\"ev\":\"search\",\"show\":1}", &e) && e.show && e.at == -1, "...and has it shown");
    check(ez2_card_event_parse("{\"ev\":\"search\",\"at\":9}", &e) && e.at == -1, "a row there is not is none");
    ez2_search_set(&c.search, 0, 11, 14);
    check(ez2_card_msg_search_row(line, sizeof line, &c.search, 0) &&
          strcmp(line, "{\"cmd\":\"searchrow\",\"at\":0,\"label\":\"LEVEL\",\"text\":\"LV 12 - 15\",\"lo\":11,\"hi\":14,\"max\":20}\n") == 0, "a row for the reader");
    check(ez2_card_msg_search_row(line, sizeof line, &c.search, 3) && strstr(line, "\"text\":\"ANY\",\"lo\":0,\"hi\":0,\"max\":0"), "...one that is stepped");
    check(ez2_card_msg_search(line, sizeof line, 42, 1) && strcmp(line, "{\"cmd\":\"search\",\"n\":42,\"any\":1}\n") == 0, "...and how many songs");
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

/* A player from one reader to the other, by way of the file. */
static void test_settings(void)
{
    ez2_card c;
    const char *key;
    int i, v, lo, hi, n = 0, bad = 0;

    ez2_card_defaults(&c);
    for (i = 0; (key = ez2_card_setting(&c, i, &v, &lo, &hi)) != 0; i++, n++)
        bad += lo >= hi || ez2_card_set(&c, key, lo - 1) || ez2_card_set(&c, key, hi + 1) || !ez2_card_set(&c, key, hi) ||
               !ez2_card_setting(&c, i, &v, &lo, &hi) || v != hi;
    check(n > 25 && n <= 48 && !bad, "every setting takes what it can be, and no more");
    check(!ez2_card_set(&c, "Stages", 5) && !ez2_card_set(&c, "ReaderPlays", 5) && !ez2_card_set(&c, "Name", 1) && !ez2_card_set(&c, "PanelSkin.x", 1),
          "what is no setting is not set");
    check(c.style[EZ2_MODE_STREET] == 21 && c.covers.lift.at == EZ2_COVER_MAX, "each where it belongs");
}

static void test_shared(const char *path)
{
    int i;
    static const char pin[] = "00112233445566778899aabbccddeeff";
    char said[600], line[EZ2_CARD_LONG + 1];
    ez2_card_event e;
    ez2_card c, d;

    check(ez2_card_msg_players(line, sizeof line) && strcmp(line, "{\"cmd\":\"players\"}\n") == 0, "a reader is asked for its players");
    snprintf(said, sizeof said, "{\"ev\":\"player\",\"uid\":\"04A2\",\"name\":\"ALICE IN CHAINS\",\"pin\":\"%s\",\"plays\":3,"
             "\"opts\":{\"NoteArrange\":2,\"NoteSkin\":5},\"skins\":{\"StreetMix\":4}}", pin);
    check(ez2_card_event_parse(said, &e) && e.what == EZ2_CARD_PLAYER && e.has_pin && strcmp(e.pin, pin) == 0 && e.plays == 3, "a player is read");
    ez2_card_defaults(&c);
    check(ez2_card_msg_player(line, sizeof line, "04A2", 0, &c) && strcmp(line, "{\"cmd\":\"player\",\"uid\":\"04A2\"}\n") == 0,
          "nobody's card is said to be");
    check(ez2_card_learn(&c, &e, 0) && strcmp(c.name, "ALICE IN") == 0 && c.note_skin == 5 && c.style[EZ2_MODE_STREET] == 3, "one that is new is taken whole");
    check(!ez2_card_learn(&c, &e, 1), "...once");
    remove(path);
    check(ez2_card_save(path, &c) && ez2_card_load(path, &d) && d.reader.plays == 3 && strcmp(d.reader.pin, pin) == 0 &&
          strcmp(d.reader.name, "ALICE IN CHAINS") == 0 && d.reader.opts[EZ2_CARDOPT_ORDER] == 2, "the file has it");
    check(ez2_card_msg_player(line, sizeof line, "04A2", 0, &d) &&
          strcmp(line, "{\"cmd\":\"player\",\"uid\":\"04A2\",\"name\":\"ALICE IN CHAINS\",\"pin\":\"00112233445566778899aabbccddeeff\","
                       "\"plays\":3,\"opts\":{\"NoteArrange\":2,\"NoteSkin\":5},\"skins\":{\"StreetMix\":4}}\n") == 0, "...and the other reader hears it");
    e.plays = 7;
    e.opts.v[EZ2_CARDOPT_NOTE_SKIN] = 1;
    check(ez2_card_learn(&d, &e, 1) && d.reader.plays == 7 && d.note_skin == 5, "a file that was there keeps its options");
    e.has_pin = 0;
    e.plays = 9;
    check(!ez2_card_learn(&d, &e, 1) && d.reader.plays == 7, "an older reader's sign-ins are not counted");
    check(ez2_card_event_parse("{\"ev\":\"signin\",\"uid\":\"04A2\",\"plays\":3,\"pin\":\"12\"}", &e) && !e.has_pin, "half a PIN is none that is said");
    check(ez2_card_event_parse("{\"ev\":\"signin\",\"uid\":\"04A2\",\"plays\":3,\"pin\":\"\"}", &e) && e.has_pin && !e.pin[0], "...and a card without one says so");
    for (i = 0; i < EZ2_CARD_OPTWORDS; i++)
        d.reader.opts[i] = 10;
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        d.style[i] = 9;
    d.note_skin = 11;
    snprintf(d.reader.name, sizeof d.reader.name, "ABCDEFGHIJKLMNOPQRST");
    d.reader.plays = 1000000;
    check(ez2_card_msg_player(line, sizeof line, "0102030405060708090A", 0, &d) > 0, "the longest there is fits");
    check(ez2_card_msg_player(line, sizeof line, "0102030405060708090A", "1112131415161718191A", &d) > 0, "...with the card that was added");
    ez2_card_defaults(&c);
    check(ez2_card_uid("e2010203040506ff\n", c.also[0]) && strcmp(c.also[0], "E2010203040506FF") == 0, "a card's number, in capitals");
    check(!ez2_card_uid("E20102030", c.also[1]) && !ez2_card_uid("E2", c.also[1]) && !ez2_card_uid("E2010203../../x", c.also[1]) &&
          !ez2_card_uid("0102030405060708090A0B", c.also[1]) && !c.also[1][0], "and what is none");
    check(ez2_card_save(path, &c) && ez2_card_load(path, &d) && ez2_card_also(&d, "E2010203040506FF") == 0 && ez2_card_also(&d, "04A2") < 0 && !d.also[1][0],
          "the cards a player added are kept");
    check(ez2_card_event_parse("{\"ev\":\"link\",\"uid\":\"04A2\",\"card\":\"E2010203040506ff\"}", &e) && e.what == EZ2_CARD_LINK &&
          strcmp(e.card, "E2010203040506FF") == 0, "one more card");
    check(ez2_card_event_parse("{\"ev\":\"link\",\"uid\":\"04A2\",\"drop\":1}", &e) && e.what == EZ2_CARD_LINK && !e.card[0], "no more of them");
    check(!ez2_card_event_parse("{\"ev\":\"link\",\"uid\":\"04A2\",\"card\":\"x\"}", &e), "neither");
    ez2_card_defaults(&c);
    snprintf(c.code_uid, sizeof c.code_uid, "E301020304050607");
    memset(c.code_secret, 'B', EZ2_TOTP_SECRET);
    c.code_skew = -241;
    check(ez2_card_save(path, &c) && ez2_card_load(path, &d) && strcmp(d.code_uid, c.code_uid) == 0 && strcmp(d.code_secret, c.code_secret) == 0 && d.code_skew == -241,
          "the phone code is kept");
    check(ez2_card_event_parse("{\"ev\":\"code\",\"code\":\"012345\"}", &e) && e.what == EZ2_CARD_CODE && strcmp(e.code, "012345") == 0, "a code, from nobody yet");
    check(!ez2_card_event_parse("{\"ev\":\"code\",\"code\":\"12345\"}", &e) && !ez2_card_event_parse("{\"ev\":\"code\"}", &e), "five digits are none");
    check(ez2_card_event_parse("{\"ev\":\"totp\",\"uid\":\"04A2\",\"new\":1}", &e) && e.what == EZ2_CARD_TOTP && !e.code[0] && strcmp(e.uid, "04A2") == 0, "a secret is wanted");
    check(ez2_card_event_parse("{\"ev\":\"totp\",\"uid\":\"04A2\",\"code\":\"999999\"}", &e) && strcmp(e.code, "999999") == 0, "and its first code");
    check(!ez2_card_event_parse("{\"ev\":\"totp\",\"uid\":\"04A2\"}", &e) && !ez2_card_event_parse("{\"ev\":\"totp\",\"new\":1}", &e), "neither, and nobody");
    memset(d.name, '!', sizeof d.name - 1);
    d.name[sizeof d.name - 1] = 0;
    check(ez2_card_totp_uri(line, sizeof line, d.name, c.code_secret) <= 106 && strstr(line, "EZ2PORT:%21%21") && strstr(line, "?secret=BBBB"), "the longest name fits the reader's picture");
    ez2_card_defaults(&c);
    for (i = 0; i < EZ2_CARD_RIVALS; i++)
        snprintf(c.rival[i], sizeof c.rival[i], "07e0f68124bbd4c%d", i);
    check(ez2_card_save(path, &c) && ez2_card_load(path, &d) && !memcmp(c.rival, d.rival, sizeof c.rival), "the rivals are kept");
    check(ez2_card_event_parse("{\"ev\":\"rivals\",\"uid\":\"04A2\",\"at\":5}", &e) && e.what == EZ2_CARD_RIVALLIST && e.at == 5, "the players are wanted");
    check(ez2_card_event_parse("{\"ev\":\"rival\",\"uid\":\"04A2\",\"who\":\"07e0f68124bbd4c6\",\"on\":1}", &e) && e.what == EZ2_CARD_RIVAL &&
          e.show && strcmp(e.card, "07e0f68124bbd4c6") == 0, "one is a rival");
    check(!ez2_card_event_parse("{\"ev\":\"rival\",\"uid\":\"04A2\",\"who\":\"../../07e0f68124\",\"on\":1}", &e), "a name that is no player's is none");
    check(ez2_card_msg_rival_row(line, sizeof line, 3, "07e0f68124bbd4c6", "A\"B", 1) &&
          strcmp(line, "{\"cmd\":\"rivalrow\",\"at\":3,\"who\":\"07e0f68124bbd4c6\",\"name\":\"A\\\"B\",\"is\":1}\n") == 0, "a reader is told of one");
    remove(path);
}

int main(void)
{
    char path[600];
    const char *t = getenv("TMPDIR");

    snprintf(path, sizeof path, "%s/ez2port-card-test.ini", t && t[0] ? t : "/tmp");
    test_file(path);
    test_leaf();
    test_lines();
    test_shared(path);
    test_settings();
    printf("%s\n", failures ? "FAILED" : "all good");
    return failures != 0;
}
