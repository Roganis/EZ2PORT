/* A loudness meter. See loudness.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The K-weighting for an arbitrary rate is the bilinear transform of the
 * filters BS.1770 tabulates at 48 kHz, with the prototype constants
 * libebur128 derived from that table (its ebur128_init_filter); at 48 kHz
 * they give the table back to ~1e-9 (tests/test_loudness.c checks it).
 */
#include "loudness.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* BS.1770's offset: the K-weighting lifts 1 kHz by 0.691 dB, and the scale
 * is set so that 1 kHz reads its own level. */
#define LUFS_OFFSET   (-0.691)
#define GATE_ABSOLUTE (-70.0)
#define GATE_RELATIVE (-10.0)
#define SUBS_PER_BLOCK 4        /* 400 ms of 100 ms steps */

void ez2_loud_kweight(double rate, double shelf[5], double highpass[5])
{
    /* stage 1: the head's acoustic effect, a high shelf */
    double f0 = 1681.974450955533, g = 3.999843853973347;
    double q = 0.7071752369554196;
    double k = tan(M_PI * f0 / rate);
    double vh = pow(10.0, g / 20.0);
    double vb = pow(vh, 0.4996667741545416);
    double a0 = 1.0 + k / q + k * k;

    shelf[0] = (vh + vb * k / q + k * k) / a0;
    shelf[1] = 2.0 * (k * k - vh) / a0;
    shelf[2] = (vh - vb * k / q + k * k) / a0;
    shelf[3] = 2.0 * (k * k - 1.0) / a0;
    shelf[4] = (1.0 - k / q + k * k) / a0;

    /* stage 2: the RLB high-pass. Its numerator is 1 -2 1 unnormalised, as
     * the recommendation's table prints it. */
    f0 = 38.13547087602444;
    q = 0.5003270373238773;
    k = tan(M_PI * f0 / rate);
    a0 = 1.0 + k / q + k * k;
    highpass[0] = 1.0;
    highpass[1] = -2.0;
    highpass[2] = 1.0;
    highpass[3] = 2.0 * (k * k - 1.0) / a0;
    highpass[4] = (1.0 - k / q + k * k) / a0;
}

int ez2_loud_init(ez2_loud *m, double rate)
{
    if (!m)
        return -1;
    memset(m, 0, sizeof *m);
    /* the high shelf's corner must sit under Nyquist */
    if (!(rate >= 8000.0))
        return -1;
    m->rate = rate;
    ez2_loud_kweight(rate, m->s1, m->s2);
    m->sub_frames = (size_t)(rate * 0.1 + 0.5);
    return 0;
}

void ez2_loud_free(ez2_loud *m)
{
    if (!m)
        return;
    free(m->subs);
    m->subs = 0;
    m->nsub = m->capsub = 0;
}

/* Transposed Direct Form II. The two channels go side by side where the
 * machine has the registers for it: the same arithmetic, half the time. */
#if defined(__SSE2__)
static double run(ez2_loud *m, const float *lr, size_t n, double scale)
{
    const __m128d k = _mm_set1_pd(scale), mag = _mm_castsi128_pd(
                      _mm_set_epi32(0x7fffffff, -1, 0x7fffffff, -1));
    const __m128d a0 = _mm_set1_pd(m->s1[0]), a1 = _mm_set1_pd(m->s1[1]),
                  a2 = _mm_set1_pd(m->s1[2]), a3 = _mm_set1_pd(m->s1[3]),
                  a4 = _mm_set1_pd(m->s1[4]), b1 = _mm_set1_pd(m->s2[1]),
                  b3 = _mm_set1_pd(m->s2[3]), b4 = _mm_set1_pd(m->s2[4]);
    __m128d p0 = _mm_setr_pd(m->z[0][0][0], m->z[0][1][0]);
    __m128d p1 = _mm_setr_pd(m->z[0][0][1], m->z[0][1][1]);
    __m128d q0 = _mm_setr_pd(m->z[1][0][0], m->z[1][1][0]);
    __m128d q1 = _mm_setr_pd(m->z[1][0][1], m->z[1][1][1]);
    __m128d peak = _mm_set1_pd(m->peak), sum = _mm_setzero_pd();
    double two[2];
    size_t f;

    for (f = 0; f < n; f++) {
        __m128d x = _mm_mul_pd(_mm_cvtps_pd(_mm_loadl_pi(_mm_setzero_ps(),
                               (const __m64 *)(const void *)(lr + f * 2))), k), y;

        peak = _mm_max_pd(peak, _mm_and_pd(x, mag));
        y = _mm_add_pd(_mm_mul_pd(a0, x), p0);
        p0 = _mm_add_pd(_mm_sub_pd(_mm_mul_pd(a1, x), _mm_mul_pd(a3, y)), p1);
        p1 = _mm_sub_pd(_mm_mul_pd(a2, x), _mm_mul_pd(a4, y));
        /* the high-pass: 1 -2 1 */
        x = y;
        y = _mm_add_pd(x, q0);
        q0 = _mm_add_pd(_mm_sub_pd(_mm_mul_pd(b1, x), _mm_mul_pd(b3, y)), q1);
        q1 = _mm_sub_pd(x, _mm_mul_pd(b4, y));
        sum = _mm_add_pd(sum, _mm_mul_pd(y, y));
    }
    _mm_storeu_pd(two, p0); m->z[0][0][0] = two[0]; m->z[0][1][0] = two[1];
    _mm_storeu_pd(two, p1); m->z[0][0][1] = two[0]; m->z[0][1][1] = two[1];
    _mm_storeu_pd(two, q0); m->z[1][0][0] = two[0]; m->z[1][1][0] = two[1];
    _mm_storeu_pd(two, q1); m->z[1][0][1] = two[0]; m->z[1][1][1] = two[1];
    _mm_storeu_pd(two, peak); m->peak = two[0] > two[1] ? two[0] : two[1];
    _mm_storeu_pd(two, sum);
    return two[0] + two[1];
}
#else
static double stage(const double c[5], double z[2], double x)
{
    double y = c[0] * x + z[0];

    z[0] = c[1] * x - c[3] * y + z[1];
    z[1] = c[2] * x - c[4] * y;
    return y;
}

static double run(ez2_loud *m, const float *lr, size_t n, double scale)
{
    double sum = 0.0;
    size_t f;
    int ch;

    for (f = 0; f < n; f++)
        for (ch = 0; ch < 2; ch++) {
            double x = lr[f * 2 + ch] * scale, a = fabs(x), y;

            if (a > m->peak)
                m->peak = a;
            y = stage(m->s1, m->z[0][ch], x);
            y = stage(m->s2, m->z[1][ch], y);
            sum += y * y;
        }
    return sum;
}
#endif

int ez2_loud_add(ez2_loud *m, const float *lr, size_t frames)
{
    return ez2_loud_add_scaled(m, lr, frames, 1.0);
}

int ez2_loud_add_scaled(ez2_loud *m, const float *lr, size_t frames, double scale)
{
    if (!m || !lr || m->sub_frames == 0)
        return -1;
    while (frames > 0) {
        size_t n = m->sub_frames - m->sub_fill;

        if (n > frames)
            n = frames;
        m->sub_sum += run(m, lr, n, scale);
        m->frames += n;
        lr += n * 2;
        frames -= n;
        if ((m->sub_fill += n) < m->sub_frames)
            break;
        if (m->nsub == m->capsub) {
            size_t cap = m->capsub ? m->capsub * 2 : 4096;
            double *grown = (double *)realloc(m->subs, cap * sizeof *grown);

            if (!grown) {
                m->sub_fill = 0;
                m->sub_sum = 0.0;
                return -1;
            }
            m->subs = grown;
            m->capsub = cap;
        }
        m->subs[m->nsub++] = m->sub_sum / (double)m->sub_frames;
        m->sub_sum = 0.0;
        m->sub_fill = 0;
    }
    return 0;
}

static double to_lufs(double mean_square)
{
    return mean_square > 0.0 ? LUFS_OFFSET + 10.0 * log10(mean_square)
                             : EZ2_LOUD_SILENT;
}

/* Block j's mean square: the four sub-blocks from j. */
static double block(const ez2_loud *m, size_t j)
{
    return (m->subs[j] + m->subs[j + 1] + m->subs[j + 2] + m->subs[j + 3]) /
           SUBS_PER_BLOCK;
}

double ez2_loud_integrated(const ez2_loud *m)
{
    size_t j, nblock, n = 0;
    double sum = 0.0, gate;

    if (!m || m->nsub < SUBS_PER_BLOCK)
        return EZ2_LOUD_SILENT;
    nblock = m->nsub - SUBS_PER_BLOCK + 1;

    /* the absolute gate, and the mean of what passes it */
    for (j = 0; j < nblock; j++) {
        double b = block(m, j);

        if (to_lufs(b) > GATE_ABSOLUTE) {
            sum += b;
            n++;
        }
    }
    if (n == 0)
        return EZ2_LOUD_SILENT;

    /* the relative gate, 10 LU under that mean */
    gate = to_lufs(sum / (double)n) + GATE_RELATIVE;
    sum = 0.0;
    n = 0;
    for (j = 0; j < nblock; j++) {
        double b = block(m, j), l = to_lufs(b);

        if (l > GATE_ABSOLUTE && l > gate) {
            sum += b;
            n++;
        }
    }
    return n ? to_lufs(sum / (double)n) : EZ2_LOUD_SILENT;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

#define SUBS_PER_SHORT 30       /* 3 s of 100 ms steps */
#define GATE_RANGE   (-20.0)

double ez2_loud_range(const ez2_loud *m)
{
    size_t j, nshort, n = 0, k;
    double *st, sum = 0.0, win = 0.0, gate, lo, hi;

    if (!m || m->nsub < SUBS_PER_SHORT)
        return 0.0;
    nshort = m->nsub - SUBS_PER_SHORT + 1;
    if (!(st = (double *)malloc(nshort * sizeof *st)))
        return 0.0;
    /* the 3 s windows, a 100 ms step apart, as a running sum */
    for (j = 0; j < SUBS_PER_SHORT; j++)
        win += m->subs[j];
    for (j = 0; j < nshort; j++) {
        double ms = win / SUBS_PER_SHORT;

        if (to_lufs(ms) > GATE_ABSOLUTE) {
            st[n++] = ms;
            sum += ms;
        }
        if (j + SUBS_PER_SHORT < m->nsub)
            win += m->subs[j + SUBS_PER_SHORT] - m->subs[j];
    }
    if (n == 0) {
        free(st);
        return 0.0;
    }
    gate = to_lufs(sum / (double)n) + GATE_RANGE;
    for (j = 0, k = 0; j < n; j++) {
        double l = to_lufs(st[j]);

        if (l > gate)
            st[k++] = l;
    }
    if (k == 0) {
        free(st);
        return 0.0;
    }
    qsort(st, k, sizeof *st, cmp_double);
    lo = st[(size_t)(0.10 * (double)(k - 1) + 0.5)];
    hi = st[(size_t)(0.95 * (double)(k - 1) + 0.5)];
    free(st);
    return hi - lo;
}

double ez2_loud_peak_db(const ez2_loud *m)
{
    if (!m || m->peak <= 0.0)
        return EZ2_LOUD_SILENT;
    return 20.0 * log10(m->peak);
}

/* ---- the measured library ------------------------------------------------ */

typedef struct lib_entry {
    char  key[EZ2_LOUD_KEY];
    float lufs, peak;
} lib_entry;

typedef struct lib_table {
    lib_entry *e;
    size_t     n, cap;
} lib_table;

static lib_table g_lib[2];              /* [0] play, [1] preview */
static double    g_ref[2] = { EZ2_LOUD_SILENT, EZ2_LOUD_SILENT };
static struct { int read; long long size, mtime; char path[1024]; } g_seen;

static void lower_copy(char *out, size_t n, const char *in, size_t len)
{
    size_t i;

    if (n == 0)
        return;
    if (len >= n)
        len = n - 1;
    for (i = 0; i < len; i++)                 /* A-Z only (util.h) */
        out[i] = (char)(in[i] >= 'A' && in[i] <= 'Z' ? in[i] + 32 : in[i]);
    out[len] = 0;
}

static int cmp_entry(const void *a, const void *b)
{
    return strcmp(((const lib_entry *)a)->key, ((const lib_entry *)b)->key);
}

void ez2_loud_lib_free(void)
{
    int i;

    for (i = 0; i < 2; i++) {
        free(g_lib[i].e);
        memset(&g_lib[i], 0, sizeof g_lib[i]);
        g_ref[i] = EZ2_LOUD_SILENT;
    }
}

int ez2_loud_lib_load(const char *path)
{
    FILE *f;
    char line[512];
    int sec = -1;      /* 0 play, 1 preview, 2 reference */

    ez2_loud_lib_free();
    if (!path || !(f = fopen(path, "rb")))
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *s, *eq, *semi = strchr(line, ';'), *k;
        lib_table *t;
        double lufs, peak = 0.0;

        if (semi)
            *semi = 0;
        s = ez2_trim(line);
        if (*s == '[') {
            sec = ez2_ci_equal(s, "[play]")      ? 0
                : ez2_ci_equal(s, "[preview]")   ? 1
                : ez2_ci_equal(s, "[reference]") ? 2 : -1;
            continue;
        }
        if (sec < 0 || !(eq = strchr(s, '=')))
            continue;
        *eq = 0;
        k = ez2_trim(s);
        if (!*k || sscanf(eq + 1, "%lf %lf", &lufs, &peak) < 1)
            continue;
        if (sec == 2) {
            if (ez2_ci_equal(k, "play"))
                g_ref[0] = lufs;
            else if (ez2_ci_equal(k, "preview"))
                g_ref[1] = lufs;
            continue;
        }
        t = &g_lib[sec];
        if (t->n == t->cap) {
            size_t cap = t->cap ? t->cap * 2 : 1024;
            lib_entry *grown = (lib_entry *)realloc(t->e, cap * sizeof *grown);

            if (!grown)
                break;
            t->e = grown;
            t->cap = cap;
        }
        lower_copy(t->e[t->n].key, sizeof t->e[t->n].key, k, strlen(k));
        t->e[t->n].lufs = (float)lufs;
        t->e[t->n].peak = (float)peak;
        t->n++;
    }
    fclose(f);
    qsort(g_lib[0].e, g_lib[0].n, sizeof(lib_entry), cmp_entry);
    qsort(g_lib[1].e, g_lib[1].n, sizeof(lib_entry), cmp_entry);
    return (int)(g_lib[0].n + g_lib[1].n);
}

int ez2_loud_lib_sync(const char *path)
{
    struct stat st;

    if (!path || stat(path, &st) != 0) {
        if (g_seen.read)
            ez2_loud_lib_free();
        g_seen.read = 0;
        return 0;
    }
    if (g_seen.read && g_seen.size == (long long)st.st_size &&
        g_seen.mtime == (long long)st.st_mtime && !strcmp(g_seen.path, path))
        return (int)(g_lib[0].n + g_lib[1].n);
    g_seen.read = 1;
    g_seen.size = (long long)st.st_size;
    g_seen.mtime = (long long)st.st_mtime;
    snprintf(g_seen.path, sizeof g_seen.path, "%s", path);
    return ez2_loud_lib_load(path);
}

int ez2_loud_lib_find(int preview, const char *key, double *lufs, double *peak)
{
    lib_entry probe, *hit;
    const lib_table *t = &g_lib[preview ? 1 : 0];

    if (!key || !t->n)
        return 0;
    lower_copy(probe.key, sizeof probe.key, key, strlen(key));
    hit = (lib_entry *)bsearch(&probe, t->e, t->n, sizeof *t->e, cmp_entry);
    if (!hit)
        return 0;
    if (lufs) *lufs = hit->lufs;
    if (peak) *peak = hit->peak;
    return 1;
}

double ez2_loud_lib_reference(int preview)
{
    return g_ref[preview ? 1 : 0];
}

int ez2_loud_chart_key(const char *chart_path, char *out, size_t n,
                       char *song, size_t song_n)
{
    const char *end, *base, *dir;
    size_t len;

    if (!chart_path || !out || n == 0)
        return 0;
    end = chart_path + strlen(chart_path);
    for (base = end; base > chart_path && base[-1] != '/' && base[-1] != '\\'; base--)
        ;
    if (base == chart_path)
        return 0;
    for (dir = base - 1; dir > chart_path && dir[-1] != '/' && dir[-1] != '\\'; dir--)
        ;
    if (dir == base - 1)
        return 0;                       /* "/x.ez": no folder name */
    len = (size_t)(end - dir);
    if (len >= n)
        return 0;
    lower_copy(out, n, dir, len);
    out[base - 1 - dir] = '/';          /* a backslash becomes "/" */
    if (song && song_n)
        lower_copy(song, song_n, dir, (size_t)(base - 1 - dir));
    return 1;
}

#define MAX_CUT_DB 24.0

double ez2_loud_trim_db(const ez2_loud_policy *p, int preview, const char *key,
                        int imported)
{
    double lufs, target, g;

    if (!p || p->mode == EZ2_LOUD_OFF ||
        (p->mode == EZ2_LOUD_IMPORTED && !imported))
        return 0.0;
    if (!ez2_loud_lib_find(preview, key, &lufs, 0) || lufs <= EZ2_LOUD_SILENT)
        return 0.0;
    if (p->target_game) {
        target = ez2_loud_lib_reference(preview);
        if (target <= EZ2_LOUD_SILENT)
            return 0.0;
    } else {
        target = p->target;
        if (preview && g_ref[0] > EZ2_LOUD_SILENT && g_ref[1] > EZ2_LOUD_SILENT)
            target += g_ref[1] - g_ref[0];
    }
    g = target - lufs;
    if (g > p->max_boost)
        g = p->max_boost > 0.0 ? p->max_boost : 0.0;
    if (g < -MAX_CUT_DB)
        g = -MAX_CUT_DB;
    return g;
}
