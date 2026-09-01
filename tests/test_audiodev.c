/* Which sound cards this machine has, out of /proc/asound.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The two files are given here as CANNED TEXT - the real ones come from a
 * machine, and a build box may have no sound card at all. The awkward cases
 * are the point: a card whose PCM name contains a colon, a capture-only
 * device, a card with no continuation line, a machine with none.
 *
 * The sample below is a real one, from the machine this was written on. It is
 * also the argument for the feature: `hw:0,0` - the historical default - is
 * the USB DAC, the HDMI outputs are card 1, and the motherboard analog jack
 * anybody would mean is `hw:2,0`.
 */
#include "../ez2/alsadev.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static const char kCards[] =
" 0 [Device         ]: USB-Audio - DSD TECH USB Audio Device\n"
"                      C-Media Electronics Inc. DSD TECH USB Audio Device at usb-0000:02:00.0-2, full \n"
" 1 [HDMI           ]: HDA-Intel - HDA ATI HDMI\n"
"                      HDA ATI HDMI at 0xfca20000 irq 89\n"
" 2 [Generic        ]: HDA-Intel - HD-Audio Generic\n"
"                      HD-Audio Generic at 0xfc800000 irq 90\n";

static const char kPcm[] =
"00-00: USB Audio : USB Audio : playback 1\n"
"01-03: HDMI 0 : HDMI 0 : playback 1\n"
"01-07: HDMI 1 : HDMI 1 : playback 1\n"
"02-00: ALC1220 Analog : ALC1220 Analog : playback 1 : capture 1\n"
"02-01: ALC1220 Digital : ALC1220 Digital : playback 1\n"
"02-02: ALC1220 Alt Analog : ALC1220 Alt Analog : capture 1\n";

static void test_real(void)
{
    ez2_alsadev d[EZ2_ALSA_MAX];
    int n = ez2_alsadev_parse(kPcm, kCards, d, EZ2_ALSA_MAX);

    check(n == 5, "five PLAYBACK devices out of six PCMs - the capture-only "
                  "one is not somewhere to send a keysound and is left out");
    check(strcmp(d[0].id, "hw:0,0") == 0 && d[0].card == 0 && d[0].device == 0,
          "the id is what the exclusive path wants");
    check(strcmp(d[3].id, "hw:2,0") == 0,
          "and card-device pairs are read straight off the line");

    check(strstr(d[0].name, "DSD TECH") != 0,
          "a device carries its CARD's long name, which is what a person "
          "recognises");
    check(strstr(d[0].name, "USB Audio") != 0,
          "and the PCM's own name after it, which is what tells two outputs "
          "on one card apart");
    check(strstr(d[3].name, "HD-Audio Generic") != 0 &&
          strstr(d[3].name, "ALC1220 Analog") != 0,
          "so hw:2,0 reads as the motherboard's analog jack");

    /* THE WHOLE POINT OF THE FEATURE, stated as a check. */
    check(strcmp(d[0].id, "hw:0,0") == 0 && strstr(d[0].name, "USB") != 0,
          "on this machine hw:0,0 - the historical default - is a USB DAC, "
          "not the jack anybody meant");

    check(ez2_alsadev_find(d, n, "hw:2,0") == 3, "a named device is found");
    check(ez2_alsadev_find(d, n, "hw:9,9") == -1,
          "and one that is gone is NOT - a settings page must fall back to "
          "AUTO rather than to whatever now sits at that index");
    check(ez2_alsadev_find(d, n, "") == -1, "an empty name finds nothing");
}

static void test_awkward(void)
{
    ez2_alsadev d[EZ2_ALSA_MAX];
    int n;

    /* No cards file at all: the ids still have to be right, because they are
     * the half that does the work. */
    n = ez2_alsadev_parse(kPcm, 0, d, EZ2_ALSA_MAX);
    check(n == 5 && strcmp(d[3].id, "hw:2,0") == 0,
          "with no cards file the ids still come out, only the names get "
          "less friendly");
    check(d[3].name[0] != 0, "and a device is never nameless");

    /* A machine with no sound at all. */
    n = ez2_alsadev_parse("", kCards, d, EZ2_ALSA_MAX);
    check(n == 0, "an empty pcm file is no devices, not an error");
    check(ez2_alsadev_parse(0, 0, d, EZ2_ALSA_MAX) == 0,
          "and so is no file - a machine with no ALSA answers honestly");

    /* A name with a colon in it. The fields are colon-separated, so cutting
     * at the LAST colon would swallow the name and cutting at the first after
     * the index is what is right. */
    n = ez2_alsadev_parse("03-00: Foo: Bar : Foo: Bar : playback 1\n",
                          0, d, EZ2_ALSA_MAX);
    check(n == 1 && strcmp(d[0].id, "hw:3,0") == 0,
          "a PCM name containing a colon still yields its id");

    /* Junk lines are skipped, not counted. */
    n = ez2_alsadev_parse("this is not a pcm line\n"
                          "04-00: Real : Real : playback 1\n",
                          0, d, EZ2_ALSA_MAX);
    check(n == 1 && strcmp(d[0].id, "hw:4,0") == 0,
          "a line that is not a PCM is skipped rather than counted");

    /* The caller's cap is honoured. */
    n = ez2_alsadev_parse(kPcm, kCards, d, 2);
    check(n == 2, "and the caller's maximum is respected");
}

/* A card list whose entries are not in index order, and one with a missing
 * continuation line - both of which break a parser that counts lines instead
 * of reading the index. */
static void test_card_matching(void)
{
    ez2_alsadev d[EZ2_ALSA_MAX];
    static const char cards[] =
        " 2 [Late           ]: Driver - Card Two\n"
        " 0 [Early          ]: Driver - Card Zero\n"
        "                      Card Zero at 0x1234\n";
    static const char pcm[] =
        "00-00: Zero PCM : Zero PCM : playback 1\n"
        "02-00: Two PCM : Two PCM : playback 1\n";
    int n = ez2_alsadev_parse(pcm, cards, d, EZ2_ALSA_MAX);

    check(n == 2, "two devices across two cards");
    check(strstr(d[0].name, "Card Zero") != 0,
          "a card is matched by its INDEX, not by its position in the file");
    check(strstr(d[1].name, "Card Two") != 0,
          "so a card with no continuation line does not shift the one after it");
}

int main(void)
{
    test_real();
    test_awkward();
    test_card_matching();

    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
