/* The benchmark report - one text file holding what the test menu's
 * BENCHMARK & TROUBLESHOOT tools found (BENCHMARK-ROADMAP.md P6).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A report is a list of named SECTIONS in the order they were first made.
 * A tool begins its section each time it records, which replaces what it
 * recorded before - the file holds every tool's LAST result, not a history -
 * and SAVE REPORT writes the lot to
 *
 *     <dir>/benchmark-YYYYMMDD-HHMMSS.txt
 *
 * as plain text a person reads: `[section]`, then `key = value` lines and
 * free lines. Nothing here knows about the tools or the platform.
 */
#ifndef EZ2_BENCHREPORT_H
#define EZ2_BENCHREPORT_H

#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_REPORT_SECTIONS 16

typedef struct ez2_report_section {
    char   name[48];
    char  *text;
    size_t len, cap;
} ez2_report_section;

typedef struct ez2_report {
    ez2_report_section s[EZ2_REPORT_SECTIONS];
    int count;
    int cur;                /* the section being written, -1 = none */
} ez2_report;

void ez2_report_init(ez2_report *r);
void ez2_report_free(ez2_report *r);

/* Start (or restart, emptied) the section `name`; later lines go to it.
 * 0 when the report is full. */
int  ez2_report_begin(ez2_report *r, const char *name);
/* `key = <printf>` and a free line, into the current section. */
void ez2_report_kv(ez2_report *r, const char *key, const char *fmt, ...);
void ez2_report_line(ez2_report *r, const char *fmt, ...);
/* Whether a section has been recorded (and has text). */
int  ez2_report_has(const ez2_report *r, const char *name);

/* The whole report as text, malloc'd (the caller frees); `title` heads it.
 * NULL on no memory. */
char *ez2_report_render(const ez2_report *r, const char *title);

/* The file's name for a moment, "benchmark-YYYYMMDD-HHMMSS.txt". */
void ez2_report_filename(const struct tm *when, char *out, size_t n);

/* Render and write into `dir` (created if missing is the caller's job);
 * the full path goes to `path`. 1 on success. */
int  ez2_report_save(const ez2_report *r, const char *title, const char *dir,
                     const struct tm *when, char *path, size_t n);

#ifdef __cplusplus
}
#endif

#endif
