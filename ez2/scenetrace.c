/* The scene tracer's sink. See scenetrace.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "scenetrace.h"
#include "theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static FILE *g_out;
static int   g_on;
static char  g_screen[64] = "";
static long  g_frame;
static long  g_screen_ms;

static long now_ms(void)
{
    return (long)(clock() * 1000L / CLOCKS_PER_SEC);
}

int ez2_scenetrace_open(const char *path)
{
    ez2_scenetrace_close();
    if (path == 0 || path[0] == 0)
        return 0;
    if (strcmp(path, "-") == 0 || strcmp(path, "1") == 0)
        g_out = stderr;
    else
        g_out = fopen(path, "w");
    g_on = g_out != 0;
    g_frame = 0;
    g_screen[0] = 0;
    return g_on;
}

int ez2_scenetrace_on(void)
{
    return g_on;
}

void ez2_scenetrace_close(void)
{
    if (g_out && g_out != stderr)
        fclose(g_out);
    g_out = 0;
    g_on = 0;
}

void ez2_scenetrace_frame(void)
{
    if (g_on)
        g_frame++;
}

const char *ez2_scenetrace_current(void)
{
    return g_screen;
}

void ez2_scenetrace_screen(const char *name)
{
    char q[128];

    snprintf(g_screen, sizeof g_screen, "%s", name ? name : "");
    if (!g_on)
        return;
    g_frame = 0;
    g_screen_ms = now_ms();
    ez2_scenetrace_quote(g_screen, q, (int)sizeof q);
    fprintf(g_out, "{\"ev\":\"screen\",\"name\":%s,\"t\":%ld}\n", q, g_screen_ms);
    fflush(g_out);
}

void ez2_scenetrace_event(const char *ev, const char *fields)
{
    char q[128];

    if (!g_on || ev == 0)
        return;
    ez2_scenetrace_quote(g_screen, q, (int)sizeof q);
    fprintf(g_out, "{\"ev\":\"%s\",\"screen\":%s,\"frame\":%ld%s%s}\n",
            ev, q, g_frame, fields && fields[0] ? "," : "", fields ? fields : "");
    fflush(g_out);              /* a run cut short still shows its last screen */
}

int ez2_scenetrace_quote(const char *s, char *out, int n)
{
    int o = 0;

    if (out == 0 || n < 3)
        return 0;
    out[o++] = '"';
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        const char *esc = 0;
        char buf[8];

        if (c == '"')       esc = "\\\"";
        else if (c == '\\') esc = "/";        /* a game path's separator */
        else if (c == '\n') esc = "\\n";
        else if (c < 0x20) { snprintf(buf, sizeof buf, "\\u%04x", c); esc = buf; }
        if (esc) {
            int k = (int)strlen(esc);
            if (o + k + 2 > n) break;
            memcpy(out + o, esc, (size_t)k);
            o += k;
        } else {
            if (o + 3 > n) break;
            out[o++] = (char)c;
        }
    }
    out[o++] = '"';
    out[o] = 0;
    return o;
}

/* `path` relative to `dir`, ignoring case and separators; 0 if not under it. */
static int rel_under(const char *path, const char *dir, char *out, int n)
{
    size_t i, len = strlen(dir);

    while (len > 0 && (dir[len - 1] == '/' || dir[len - 1] == '\\'))
        len--;
    for (i = 0; i < len; i++) {
        int a = (unsigned char)path[i], b = (unsigned char)dir[i];
        if (a == 0) return 0;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    if (path[len] != '/' && path[len] != '\\')
        return 0;
    return snprintf(out, (size_t)n, "%s", path + len + 1) < n;
}

int ez2_scenetrace_path(const char *path, char *out, int n)
{
    char rel[2048];
    int i;

    if (path == 0 || out == 0 || n <= 0)
        return 0;
    if (ez2_theme_rel(path, rel, sizeof rel) && rel[0])
        return snprintf(out, (size_t)n, "%s", rel) < n;
    /* a theme's file reports the game path it stands in for, so a trace
     * and the inspector read the same whichever layer answered */
    for (i = 0; i < ez2_theme_count(); i++)
        if (rel_under(path, ez2_theme_dir(i), out, n))
            return 1;
    return snprintf(out, (size_t)n, "%s", path) < n;
}
