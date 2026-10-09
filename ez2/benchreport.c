/* The benchmark report. See benchreport.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "benchreport.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ez2_report_init(ez2_report *r)
{
    if (!r)
        return;
    memset(r, 0, sizeof *r);
    r->cur = -1;
}

void ez2_report_free(ez2_report *r)
{
    int i;

    if (!r)
        return;
    for (i = 0; i < r->count; i++)
        free(r->s[i].text);
    ez2_report_init(r);
}

static int find(const ez2_report *r, const char *name)
{
    int i;

    for (i = 0; i < r->count; i++)
        if (strcmp(r->s[i].name, name) == 0)
            return i;
    return -1;
}

int ez2_report_begin(ez2_report *r, const char *name)
{
    int i;

    if (!r || !name)
        return 0;
    i = find(r, name);
    if (i < 0) {
        if (r->count >= EZ2_REPORT_SECTIONS) {
            r->cur = -1;
            return 0;
        }
        i = r->count++;
        snprintf(r->s[i].name, sizeof r->s[i].name, "%s", name);
    }
    r->s[i].len = 0;
    if (r->s[i].text)
        r->s[i].text[0] = 0;
    r->cur = i;
    return 1;
}

static void append(ez2_report *r, const char *text, size_t n)
{
    ez2_report_section *s;

    if (!r || r->cur < 0)
        return;
    s = &r->s[r->cur];
    if (s->len + n + 1 > s->cap) {
        size_t cap = s->cap ? s->cap : 256;
        char *grown;

        while (cap < s->len + n + 1)
            cap *= 2;
        if (!(grown = (char *)realloc(s->text, cap)))
            return;
        s->text = grown;
        s->cap = cap;
    }
    memcpy(s->text + s->len, text, n);
    s->len += n;
    s->text[s->len] = 0;
}

static void vappend(ez2_report *r, const char *prefix, const char *fmt, va_list ap)
{
    char line[1024];
    int k = 0;

    if (prefix)
        k = snprintf(line, sizeof line, "%s", prefix);
    vsnprintf(line + k, sizeof line - (size_t)k, fmt, ap);
    append(r, line, strlen(line));
    append(r, "\n", 1);
}

void ez2_report_kv(ez2_report *r, const char *key, const char *fmt, ...)
{
    char prefix[96];
    va_list ap;

    snprintf(prefix, sizeof prefix, "%-22s = ", key ? key : "");
    va_start(ap, fmt);
    vappend(r, prefix, fmt, ap);
    va_end(ap);
}

void ez2_report_line(ez2_report *r, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vappend(r, 0, fmt, ap);
    va_end(ap);
}

int ez2_report_has(const ez2_report *r, const char *name)
{
    int i = r && name ? find(r, name) : -1;

    return i >= 0 && r->s[i].len > 0;
}

char *ez2_report_render(const ez2_report *r, const char *title)
{
    size_t need = 64, at = 0;
    char *out;
    int i;

    if (!r)
        return 0;
    need += title ? strlen(title) : 0;
    for (i = 0; i < r->count; i++)
        need += strlen(r->s[i].name) + r->s[i].len + 8;
    if (!(out = (char *)malloc(need)))
        return 0;
    out[0] = 0;
    if (title)
        at += (size_t)snprintf(out + at, need - at, "%s\n", title);
    for (i = 0; i < r->count; i++) {
        if (r->s[i].len == 0)
            continue;
        at += (size_t)snprintf(out + at, need - at, "\n[%s]\n%s", r->s[i].name,
                               r->s[i].text);
    }
    return out;
}

void ez2_report_filename(const struct tm *when, char *out, size_t n)
{
    if (!out || n == 0)
        return;
    if (!when) {
        snprintf(out, n, "benchmark.txt");
        return;
    }
    snprintf(out, n, "benchmark-%04d%02d%02d-%02d%02d%02d.txt",
             when->tm_year + 1900, when->tm_mon + 1, when->tm_mday,
             when->tm_hour, when->tm_min, when->tm_sec);
}

int ez2_report_save(const ez2_report *r, const char *title, const char *dir,
                    const struct tm *when, char *path, size_t n)
{
    char name[64], full[2048];
    char *text = ez2_report_render(r, title);
    FILE *f;
    int ok;

    if (!text || !dir) {
        free(text);
        return 0;
    }
    ez2_report_filename(when, name, sizeof name);
    snprintf(full, sizeof full, "%s/%s", dir, name);
    if (!(f = fopen(full, "wb"))) {
        free(text);
        return 0;
    }
    ok = fwrite(text, 1, strlen(text), f) == strlen(text);
    ok = (fclose(f) == 0) && ok;
    free(text);
    if (ok && path && n)
        snprintf(path, n, "%s", full);
    return ok;
}
