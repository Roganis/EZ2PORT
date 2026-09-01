/* The plugin protocol's wire text.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Text only: no process, no game, no window. That is the whole reason the
 * message builder lives in ez2core and the spawning lives in the platform
 * layer - the awkward cases here are string cases, and they are cheap to
 * check exactly.
 *
 * The one that matters is escaping. A song key or a player name is whatever
 * bytes the game's data had in it, and one unescaped quote does not corrupt a
 * FIELD - it ends the line early and every parser downstream rejects the whole
 * record. A plugin author would see "the port sends malformed JSON sometimes",
 * which is about the least actionable bug report there is.
 */
#include "../ez2/pluginmsg.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int has(const char *hay, const char *needle)
{
    return strstr(hay, needle) != 0;
}

static void test_escape(void)
{
    char b[256];

    ez2_plugin_json_escape(b, sizeof b, "plain");
    check(strcmp(b, "plain") == 0, "an ordinary string is passed through");

    ez2_plugin_json_escape(b, sizeof b, "he said \"hi\"");
    check(strcmp(b, "he said \\\"hi\\\"") == 0,
          "a double quote is escaped - the one that would otherwise end the "
          "line early and take the whole record with it");

    ez2_plugin_json_escape(b, sizeof b, "back\\slash");
    check(strcmp(b, "back\\\\slash") == 0, "a backslash is escaped");

    ez2_plugin_json_escape(b, sizeof b, "two\nlines");
    check(strcmp(b, "two\\nlines") == 0,
          "a newline is escaped rather than splitting one record into two - "
          "the protocol is newline-delimited, so this one is fatal twice");

    ez2_plugin_json_escape(b, sizeof b, "bell\x07here");
    check(strcmp(b, "bell\\u0007here") == 0,
          "a control character becomes \\uXXXX");

    /* The game's strings are not UTF-8 and re-encoding would be guessing. */
    ez2_plugin_json_escape(b, sizeof b, "caf\xe9");
    check(strcmp(b, "caf\xe9") == 0,
          "a byte above 0x7f is passed through untouched, because which "
          "encoding the game's data used is not ours to assume");

    check(ez2_plugin_json_escape(b, 4, "far too long for this") == 0 &&
          b[0] == 0,
          "a string that does not fit fails and blanks, rather than emitting "
          "a truncated one");

    check(ez2_plugin_json_escape(b, sizeof b, 0) == 0,
          "a null string is not a crash");
}

static void test_hello(void)
{
    char line[512];
    size_t k = ez2_plugin_msg_hello(line, sizeof line, "test");

    check(k > 0 && line[k - 1] == '\n',
          "the greeting is one line and ends with a newline");
    check(has(line, "\"ev\":\"hello\"") && has(line, "\"proto\":1"),
          "and names the protocol version, so a plugin can refuse one it "
          "does not understand instead of guessing");
}

static ez2_plugin_result g_r;
static const ez2_plugin_result *r_ptr_for_case(void) { return &g_r; }

static void test_result(void)
{
    ez2_score sc;
    ez2_plugin_result r;
    char line[2048];
    size_t k;

    memset(&sc, 0, sizeof sc);
    sc.counts[EZ2_J_KOOL] = 900;
    sc.counts[EZ2_J_COOL] = 80;
    sc.counts[EZ2_J_GOOD] = 15;
    sc.counts[EZ2_J_FAIL] = 3;
    sc.counts[EZ2_J_MISS] = 2;
    sc.score = 1234567;
    sc.max_combo = 950;
    sc.failed = 0;

    memset(&r, 0, sizeof r);
    r.score = &sc;
    r.notes = 1000;
    r.mode = "StreetMix";
    r.song = "babydance";
    r.tier = "hd";
    r.player = "ROGANIS";
    r.level = 12;
    r.stage = 2;
    r.rounds = 3;
    r.cleared = 1;
    r.place = 0;
    r.unix_time = 1756700000L;

    g_r = r;
    k = ez2_plugin_msg_result(line, sizeof line, &r);
    check(k > 0 && line[k - 1] == '\n',
          "a stage result is one line and ends with a newline");
    check(has(line, "\"ev\":\"stage_result\""), "it says what it is");
    check(has(line, "\"mode\":\"StreetMix\"") &&
          has(line, "\"song\":\"babydance\"") &&
          has(line, "\"tier\":\"hd\""),
          "the chart is identified by the game's own names - a plugin looking "
          "a score up has to be able to say WHICH chart");
    check(has(line, "\"score\":1234567") && has(line, "\"max_combo\":950"),
          "the totals are there");

    /* THE ONE A LEADERBOARD MUST KEY ON. The readable fields are spelled the
     * way the data spelled them, and this game's data is not consistent about
     * case - so two plays of one chart can arrive as "Babydance" and
     * "babydance", and a plugin keying on those grows two rows for one chart
     * and loses somebody's best score. */
    check(has(line, "\"key\":\"streetmix/babydance/hd\""),
          "a normalised key is emitted, lowercase and slash-joined, so every "
          "plugin identifies a chart the same way without having to know that "
          "the shipped data varies in case");
    {
        ez2_plugin_result alt = *r_ptr_for_case();

        alt.mode = "STREETmix";
        alt.song = "Babydance";
        alt.tier = "HD";
        ez2_plugin_msg_result(line, sizeof line, &alt);
        check(has(line, "\"key\":\"streetmix/babydance/hd\""),
              "and the SAME chart spelled differently gives the same key - "
              "which is the whole point");
        check(has(line, "\"song\":\"Babydance\""),
              "while the readable field keeps the spelling it arrived with, "
              "so a result screen and a log still show what the data says");
    }
    check(has(line, "\"kool\":900") && has(line, "\"cool\":80") &&
          has(line, "\"good\":15") && has(line, "\"miss\":2") &&
          has(line, "\"fail\":3"),
          "the five judgements are NAMED - fail and miss are different "
          "things and an array would have hidden that");
    check(has(line, "\"cleared\":true") && has(line, "\"failed\":false"),
          "booleans are JSON booleans, not 0 and 1");
    check(has(line, "\"rank\":\""), "and the rank letter the game would show");
    check(has(line, "\"grade\":"),
          "AND the numeric grade beside it - 0..10, the game's own index into "
          "the rank sprite table. A consumer that STORES a score wants the "
          "number, because that is what the game's own ranking files keep; "
          "one that shows it wants the letter. Emitting only the letter made "
          "the card reader parse it back.");

    /* THE ONE THAT WOULD ACTUALLY HAPPEN. A player types a quote into the
     * name-entry screen and every record from then on is unparseable. */
    r.player = "A\"B";
    k = ez2_plugin_msg_result(line, sizeof line, &r);
    check(k > 0 && has(line, "\"player\":\"A\\\"B\""),
          "a quote in the PLAYER NAME survives - the name-entry screen takes "
          "whatever is typed, and this is the field a person controls");

    check(ez2_plugin_msg_result(line, 16, &r) == 0 && line[0] == 0,
          "a line that does not fit is refused, never truncated - half a "
          "JSON object is not a smaller JSON object");
    check(ez2_plugin_msg_result(line, sizeof line, 0) == 0,
          "a null result is not a crash");
    {
        ez2_plugin_result bad = r;

        bad.score = 0;
        check(ez2_plugin_msg_result(line, sizeof line, &bad) == 0,
              "and neither is a result with no score behind it");
    }
}

int main(void)
{
    test_escape();
    test_hello();
    test_result();
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
