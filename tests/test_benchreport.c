/* The benchmark report. See ../ez2/benchreport.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/benchreport.h"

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

int main(void)
{
    ez2_report r;
    char *text, path[2200], name[64];
    struct tm when;
    const char *tmp = getenv("TMPDIR");
    FILE *f;

    ez2_report_init(&r);
    check(!ez2_report_has(&r, "system"), "an empty report has no sections");
    ez2_report_kv(&r, "lost", "%d", 1);           /* no section yet: dropped */
    ez2_report_begin(&r, "system");
    ez2_report_kv(&r, "build", "%d", 2650);
    ez2_report_line(&r, "a free line");
    ez2_report_begin(&r, "pacing");
    ez2_report_kv(&r, "fps", "%.1f", 59.9);
    check(ez2_report_has(&r, "system") && ez2_report_has(&r, "pacing"),
          "two sections recorded");

    /* a tool recording again replaces its own section, in place */
    ez2_report_begin(&r, "system");
    ez2_report_kv(&r, "build", "%d", 2651);
    text = ez2_report_render(&r, "EZ2PORT benchmark report");
    check(text && strstr(text, "EZ2PORT benchmark report\n") == text,
          "the title heads it");
    check(text && strstr(text, "2651") && !strstr(text, "2650") &&
          !strstr(text, "a free line") && !strstr(text, "lost"),
          "a section begun again holds only its new lines; a line with no "
          "section is dropped");
    check(text && strstr(text, "[system]") && strstr(text, "[pacing]") &&
          strstr(text, "[system]") < strstr(text, "[pacing]"),
          "sections keep the order they were first made in");
    check(text && strstr(text, "build                  = 2651\n"),
          "key = value, the keys aligned");
    free(text);

    memset(&when, 0, sizeof when);
    when.tm_year = 126; when.tm_mon = 9; when.tm_mday = 9;
    when.tm_hour = 7; when.tm_min = 5; when.tm_sec = 3;
    ez2_report_filename(&when, name, sizeof name);
    check(strcmp(name, "benchmark-20261009-070503.txt") == 0, name);

    check(ez2_report_save(&r, "EZ2PORT benchmark report", tmp ? tmp : "/tmp",
                          &when, path, sizeof path) == 1,
          "the report is written");
    f = fopen(path, "rb");
    if (f) {
        char buf[512];
        size_t n = fread(buf, 1, sizeof buf - 1, f);

        buf[n] = 0;
        fclose(f);
        check(strstr(buf, "[pacing]") && strstr(buf, "59.9"), "  ...and reads back");
        remove(path);
    } else {
        check(0, "  ...and reads back");
    }
    check(ez2_report_save(&r, "x", "/nonexistent/dir", &when, path, sizeof path) == 0,
          "a folder that is not there is a failure, not a crash");

    ez2_report_free(&r);
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
