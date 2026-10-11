/* Frame, clock and audio-call statistics. See framestats.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "framestats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* Sorted copy into `tmp` (n values), for the quantiles. */
static void sorted(const double *v, int n, double *tmp)
{
    memcpy(tmp, v, (size_t)n * sizeof *tmp);
    qsort(tmp, (size_t)n, sizeof *tmp, cmp_double);
}

double ez2_quantile(const double *v, int n, double q)
{
    double *tmp, r;
    int k;

    if (!v || n <= 0)
        return 0.0;
    if (!(tmp = (double *)malloc((size_t)n * sizeof *tmp)))
        return 0.0;
    sorted(v, n, tmp);
    if (q < 0.0) q = 0.0;
    if (q > 1.0) q = 1.0;
    k = (int)ceil(q * n) - 1;          /* nearest rank */
    if (k < 0) k = 0;
    if (k >= n) k = n - 1;
    r = tmp[k];
    free(tmp);
    return r;
}

int ez2_histogram(const double *v, int n, double lo, double width, int *bins,
                  int nbins)
{
    int i, top = 0;

    if (!bins || nbins <= 0)
        return 0;
    memset(bins, 0, (size_t)nbins * sizeof *bins);
    if (!v || width <= 0.0)
        return 0;
    for (i = 0; i < n; i++) {
        int b = v[i] < lo ? 0 : (int)((v[i] - lo) / width);

        if (b >= nbins)
            b = nbins - 1;
        bins[b]++;
    }
    for (i = 0; i < nbins; i++)
        if (bins[i] > top)
            top = bins[i];
    return top;
}

void ez2_frame_summarize(const double *interval, const double *swap,
                         const double *work, int n, double refresh_hz,
                         ez2_frame_summary *out)
{
    double *iv, *blk, sum = 0.0, sq = 0.0, ssum = 0.0, wsum = 0.0, per = 0.0;
    int i, m = 0, nb = 0;

    if (!out)
        return;
    memset(out, 0, sizeof *out);
    if (!interval || n <= 0)
        return;
    iv  = (double *)malloc((size_t)n * sizeof *iv);
    blk = (double *)malloc((size_t)n * sizeof *blk);
    if (!iv || !blk) {
        free(iv);
        free(blk);
        return;
    }
    if (refresh_hz > 0.0)
        per = 1000.0 / refresh_hz;
    for (i = 0; i < n; i++) {
        double d = interval[i];

        if (!(d > 0.0))
            continue;
        iv[m++] = d;
        sum += d;
        sq += d * d;
        if (swap) {
            ssum += swap[i];
            if (swap[i] >= EZ2_SWAP_BLOCKED_MS)
                blk[nb++] = d;
        }
        if (work)
            wsum += work[i];
    }
    if (m > 0) {
        double mean = sum / m, var = sq / m - mean * mean;
        double *tmp = (double *)malloc((size_t)m * sizeof *tmp);

        out->n = m;
        out->mean_ms = mean;
        out->fps = mean > 0.0 ? 1000.0 / mean : 0.0;
        out->spread_ms = var > 0.0 ? sqrt(var) : 0.0;
        if (tmp) {
            sorted(iv, m, tmp);
            out->best_ms  = tmp[0];
            out->worst_ms = tmp[m - 1];
            out->p50_ms   = tmp[(int)ceil(0.50 * m) - 1];
            out->p99_ms   = tmp[(int)ceil(0.99 * m) - 1];
            free(tmp);
        }
        {
            double expect = per > 0.0 ? per : out->p50_ms;

            for (i = 0; i < m; i++)
                if (expect > 0.0 && iv[i] > expect * 1.5)
                    out->late++;
        }
        if (swap)
            out->swap_ms = ssum / m;
        if (work)
            out->work_ms = wsum / m;
        if (swap) {
            out->blocking = (double)nb / m;
            /* the refresh, from the swaps that waited for it: the median
             * interval between them, so a missed vblank (two refreshes) or
             * a stall does not drag it */
            if (nb * 2 >= m) {
                double med = ez2_quantile(blk, nb, 0.5);

                out->measured_hz = med > 0.0 ? 1000.0 / med : 0.0;
            }
        }
    }
    free(iv);
    free(blk);
}

/* ---- a whole song ------------------------------------------------------- */

void ez2_frame_acc_init(ez2_frame_acc *a, double expect_ms)
{
    if (!a)
        return;
    memset(a, 0, sizeof *a);
    a->expect_ms = expect_ms;
}

void ez2_frame_acc_add(ez2_frame_acc *a, double d, double at_ms)
{
    int k, j;

    if (!a || !(d > 0.0))
        return;
    if (a->n == 0 || d < a->best_ms)  a->best_ms = d;
    if (a->n == 0 || d > a->worst_ms) a->worst_ms = d;
    a->n++;
    a->sum += d;
    a->sq += d * d;
    if (a->expect_ms > 0.0 && d > a->expect_ms * 1.5)
        a->hitches++;
    /* the worst few, worst first, each with when it happened */
    for (k = 0; k < a->ntop && a->top_ms[k] >= d; k++)
        ;
    if (k >= EZ2_ACC_WORST)
        return;
    for (j = (a->ntop < EZ2_ACC_WORST ? a->ntop : EZ2_ACC_WORST - 1); j > k; j--) {
        a->top_ms[j] = a->top_ms[j - 1];
        a->top_at[j] = a->top_at[j - 1];
    }
    a->top_ms[k] = d;
    a->top_at[k] = at_ms;
    if (a->ntop < EZ2_ACC_WORST)
        a->ntop++;
}

double ez2_frame_acc_mean(const ez2_frame_acc *a)
{
    return a && a->n ? a->sum / a->n : 0.0;
}

double ez2_frame_acc_spread(const ez2_frame_acc *a)
{
    double m, v;

    if (!a || !a->n)
        return 0.0;
    m = a->sum / a->n;
    v = a->sq / a->n - m * m;
    return v > 0.0 ? sqrt(v) : 0.0;
}
