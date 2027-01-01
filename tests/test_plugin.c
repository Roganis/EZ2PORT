/* Running a plugin: the spawn, the pipe, and the three ways it goes wrong.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * SELF-SPAWNING, so the suite needs no interpreter and no helper binary: run
 * with `--child FILE` this program IS the plugin - it reads its stdin to EOF
 * and writes down what it saw. The test then re-runs itself that way. That
 * makes it work identically as a Linux binary and as a Windows one under
 * wine, which a `python3 ...` or `/bin/cat` child would not.
 *
 * What is worth testing here is not the happy path. It is that a cabinet
 * survives a plugin that was never there, one that dies at once, and one that
 * dies halfway - because those are what actually happens, and because the
 * whole argument for out-of-process is that they cost nothing.
 */
#include "../platform/platform.h"
#include "../ez2/pluginmsg.h"

#include <SDL3/SDL.h>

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

/* ---- the child half ----------------------------------------------------- */

static int run_as_child(const char *out_path, int die_after)
{
    char line[4096];
    int lines = 0, hello = 0, results = 0;
    FILE *f;

    while (fgets(line, sizeof line, stdin)) {
        lines++;
        if (strstr(line, "\"ev\":\"hello\""))
            hello = 1;
        if (strstr(line, "\"ev\":\"stage_result\""))
            results++;
        if (die_after && lines >= die_after)
            return 3;                  /* a plugin that gives up mid-session */
    }
    /* Reached only on EOF - which is the port closing our stdin, i.e. its
     * goodbye. A plugin that writes its work out here is the normal shape. */
    f = fopen(out_path, "wb");
    if (!f)
        return 2;
    fprintf(f, "lines=%d hello=%d results=%d\n", lines, hello, results);
    fclose(f);
    return 0;
}

/* A plugin that answers: words, a message, a line longer than any of ours, and
 * two messages at once - after the first line it hears. With `flood`, far more
 * than a pipe holds, to nobody, as it is being told to end. */
static int run_as_talker(int flood)
{
    char line[4096];
    int i;

    if (!fgets(line, sizeof line, stdin))
        return 1;
    printf("just words\n{\"ev\":\"a\"}\r\n{");
    for (i = 0; i < 9000; i++)
        putchar('x');
    printf("\n{\"ev\":\"b\"}\n{\"ev\":\"c\"}\n{\"ev\":\"half");
    fflush(stdout);
    while (fgets(line, sizeof line, stdin))
        ;
    for (i = 0; flood && i < 20000; i++)
        printf("{\"ev\":\"flood\",\"n\":%d}\n", i);
    return 0;
}

/* One that is busy elsewhere for a while after each line, as the card reader's
 * is with its serial line. */
static int run_as_busy(void)
{
    char line[4096];

    while (fgets(line, sizeof line, stdin))
        SDL_Delay(300);
    return 0;
}

/* ---- the test half ------------------------------------------------------ */

static void send_result(int stage)
{
    ez2_score sc;
    ez2_plugin_result r;
    char line[2048];

    memset(&sc, 0, sizeof sc);
    memset(&r, 0, sizeof r);
    sc.counts[EZ2_J_KOOL] = 900;
    sc.counts[EZ2_J_COOL] = 100;
    sc.score = 100000L * stage;
    sc.max_combo = 900;
    r.score = &sc;
    r.notes = 1000;
    r.mode = "StreetMix";
    r.song = "babydance";
    r.tier = "hd";
    r.player = "TEST";
    r.stage = stage;
    r.rounds = 3;
    r.cleared = 1;
    r.place = -1;
    if (ez2_plugin_msg_result(line, sizeof line, &r))
        ezPluginSend(line);
}

int main(int argc, char **argv)
{
    /* cmd holds argv[0] plus a flag plus the report path, so it has to be
     * bigger than either - the compiler is right to point out that two 1024s
     * do not fit in one. */
    char report[512];
    char cmd[sizeof report + 1024];
    const char *tmp = getenv("TMPDIR");
    FILE *f;

    if (argc >= 3 && strcmp(argv[1], "--child") == 0)
        return run_as_child(argv[2], 0);
    if (argc >= 3 && strcmp(argv[1], "--child-die") == 0)
        return run_as_child(argv[2], 2);

    if (argc >= 2 && strcmp(argv[1], "--talk") == 0)
        return run_as_talker(0);
    if (argc >= 2 && strcmp(argv[1], "--flood") == 0)
        return run_as_talker(1);

    if (argc >= 2 && strcmp(argv[1], "--busy") == 0)
        return run_as_busy();

    /* 0. THE GAME NEVER WAITS FOR ONE, whether it is slow or has stopped
     *    reading altogether: a speed change in a song is told to the card
     *    reader's, and on Windows each one froze the song. */
    snprintf(cmd, sizeof cmd, "%s --busy", argv[0]);
    if (ezPluginStart(cmd)) {
        static char big[2000];
        Uint64 t0, dt, worst = 0;
        int i;

        memset(big, 'x', sizeof big - 2);
        big[sizeof big - 2] = '\n';
        for (i = 0; i < 400; i++) {     /* far more than a pipe holds */
            t0 = SDL_GetTicksNS();
            ezPluginSend(big);
            dt = SDL_GetTicksNS() - t0;
            if (dt > worst)
                worst = dt;
            if (i < 20)
                SDL_Delay(20);
        }
        printf("  the longest of 400 sends: %.2f ms\n", (double)worst / 1e6);
        check(worst < 50000000, "a program that is busy never holds the game up");
        t0 = SDL_GetTicksNS();
        ezPluginStop();
        check(SDL_GetTicksNS() - t0 < 2000000000ull, "nor its end");
    } else
        check(0, "a busy program starts");

    if (!tmp || !tmp[0])
        tmp = ".";
    snprintf(report, sizeof report, "%s/ez2_plugin_report.txt", tmp);
    remove(report);

    /* 1. A PLUGIN THAT IS NOT THERE. The commonest failure by far - a typo in
     *    settings.ini, or a path that was right on the machine the folder was
     *    copied from - and it must be a logged line, not a dead game. */
    check(ezPluginStart("/nonexistent/definitely-not-here --x") == 0 &&
          ezPluginRunning() == 0,
          "a plugin that does not exist fails to start, and says so, rather "
          "than stopping the game");
    check((ezPluginSend("{}\n"), ezPluginStop(), 1),
          "and sending to it, then stopping it, does nothing at all");

    /* 2. THE NORMAL SHAPE. Spawn, greet, three stages, close - and the child
     *    sees EOF and gets to write its work out, which is what closing the
     *    input rather than killing the child is for. */
    snprintf(cmd, sizeof cmd, "%s --child %s", argv[0], report);
    check(ezPluginStart(cmd) == 1 && ezPluginRunning() == 1,
          "a real plugin starts");
    {
        char hello[512];

        if (ez2_plugin_msg_hello(hello, sizeof hello, "test"))
            ezPluginSend(hello);
    }
    send_result(1);
    send_result(2);
    send_result(3);
    ezPluginStop();
    check(ezPluginRunning() == 0, "and stops");

    f = fopen(report, "rb");
    check(f != 0,
          "the plugin saw EOF and wrote its file - closing its input is the "
          "goodbye, so a plugin doing the obvious thing gets a clean end");
    if (f) {
        char got[256] = { 0 };

        if (!fgets(got, sizeof got, f))
            got[0] = 0;
        fclose(f);
        check(strstr(got, "hello=1") != 0,
              "it got the greeting, so it could have refused an unknown "
              "protocol version");
        check(strstr(got, "results=3") != 0,
              "and all three stage results, in order and unmangled");
        remove(report);
    }

    /* 3. A PLUGIN THAT DIES MID-SESSION. The game must notice - a small write
     *    into a pipe nobody reads keeps succeeding, so noticing takes an
     *    explicit liveness check rather than a failed write. */
    snprintf(cmd, sizeof cmd, "%s --child-die %s", argv[0], report);
    if (ezPluginStart(cmd)) {
        int i;

        for (i = 1; i <= 4 && ezPluginRunning(); i++) {
            send_result(i);
            SDL_Delay(120);       /* real stages are minutes apart */
        }
        check(ezPluginRunning() == 0,
              "a plugin that exits part-way through is NOTICED, and nothing "
              "more is sent to it - a dead pipe still accepts small writes, "
              "so this needs asking rather than waiting for one to fail");
        ezPluginStop();
    } else {
        check(0, "the dying-plugin child could not be started");
    }

    /* 4. ONE THAT ANSWERS, beside one that does not: every message whole and in
     *    order, nothing else, and never a wait. */
    {
        const char *args[3];
        char line[256], got[256] = "";
        Uint64 t = SDL_GetTicks();
        int n = 0, who = -1;

        snprintf(cmd, sizeof cmd, "%s --child %s", argv[0], report);
        args[0] = argv[0];
        args[1] = "--talk";
        args[2] = 0;
        check(ezPluginStart(cmd) == 1 && ezPluginStartArgs(args) == 2 &&
              ezPluginStart(cmd) == 1 && ezPluginStart(cmd) == 1, "four run at once, and it is known which");
        check(ezPluginStart(cmd) == 0, "and not five");
        check(ezPluginRead(line, sizeof line) == 0 && SDL_GetTicks() - t < 1000,
              "nothing said yet is nothing, at once");
        ezPluginSendTo(0, "{}\n");
        SDL_Delay(100);
        check(ezPluginRead(line, sizeof line) == 0, "a line for another one is not heard");
        ezPluginSendTo(1, "{}\n");
        while (n < 3 && SDL_GetTicks() - t < 5000)
            if (ezPluginReadFrom(&who, line, sizeof line)) {
                strcat(got, line);
                n++;
            } else {
                SDL_Delay(5);
            }
        check(strcmp(got, "{\"ev\":\"a\"}{\"ev\":\"b\"}{\"ev\":\"c\"}") == 0,
              "its messages arrive whole, the words and the endless line do not");
        check(who == 1, "and it is known whose they are");
        check(ezPluginRead(line, sizeof line) == 0, "half a line is not a message");
        ezPluginStop();
        f = fopen(report, "rb");
        check(f != 0, "the other one ended well too");
        if (f)
            fclose(f);
        remove(report);

        args[1] = "--flood";
        t = SDL_GetTicks();
        check(ezPluginStartArgs(args) == 1, "the places are free again");
        ezPluginSend("{}\n");
        ezPluginStop();
        check(SDL_GetTicks() - t < 3000, "one that will not stop talking does not hold the end");
        check(ezPluginRead(line, sizeof line) == 0, "and is not heard after it");
    }

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
