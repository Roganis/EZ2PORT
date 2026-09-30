/* A picture dropped into the editor, made a game texture. See picture.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "picture.h"
#include "io.h"

#include "../../../ez2/dds.h"
#include "../../../ez2/file.h"
#include "../../../ez2/vfs.h"
#ifdef EZ2_HAVE_VIDEO
#include "../../../media/image.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int ends_ci(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcasecmp(s + a - b, tail) == 0;
}

int ez2_picture_alpha_varies(const ez2_image *img)
{
    size_t i, n = (size_t)img->width * (size_t)img->height;

    for (i = 1; i < n; i++)
        if (img->rgba[i * 4 + 3] != img->rgba[3])
            return 1;
    return 0;
}

int ez2_picture_load(const char *path, ez2_image *out, char *err, size_t errn)
{
    memset(out, 0, sizeof *out);
    if (ends_ci(path, ".abm")) {
        size_t n = 0;
        unsigned char *b = ez2_file_read(path, &n);
        int rc = b ? ez2_abm_decode(b, n, out) : EZ2_ABM_ERR_SHORT;
        free(b);
        if (rc != EZ2_ABM_OK) {
            snprintf(err, errn, "%s is not an .abm the game reads", path);
            return 0;
        }
        /* 16- and 24-bit art keys on black (the game's colour key): made
         * alpha here, so a 32-bit copy keeps what the game shows */
        if (!out->has_alpha)
            ez2_image_punch_key(out, 0);
    } else if (ends_ci(path, ".dds")) {
        if (!ez2_dds_read_rgba(path, &out->rgba, &out->width, &out->height)) {
            snprintf(err, errn, "%s is not a DDS the port reads (BC3 / RGBA)", path);
            return 0;
        }
    } else {
#ifdef EZ2_HAVE_VIDEO
        if (!ez2_image_decode_file(path, &out->rgba, &out->width, &out->height)) {
            snprintf(err, errn, "%s: not a picture or video ffmpeg can read", path);
            return 0;
        }
#else
        snprintf(err, errn, "%s: this build has no ffmpeg - only .abm and .dds can be read", path);
        return 0;
#endif
    }
    out->bpp = 32;
    out->has_alpha = ez2_picture_alpha_varies(out);
    return 1;
}

/* bilinear sample of `in` at (x, y) in its pixels; outside is transparent */
static void sample(const ez2_image *in, float x, float y, unsigned char *px)
{
    int x0 = (int)floorf(x - 0.5f), y0 = (int)floorf(y - 0.5f), c;
    float fx = x - 0.5f - (float)x0, fy = y - 0.5f - (float)y0;
    float acc[4] = { 0, 0, 0, 0 }, wsum = 0;
    int dx, dy;

    for (dy = 0; dy < 2; dy++)
        for (dx = 0; dx < 2; dx++) {
            int sx = x0 + dx, sy = y0 + dy;
            float w = (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
            const unsigned char *p;
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            if (sx >= in->width) sx = in->width - 1;
            if (sy >= in->height) sy = in->height - 1;
            p = in->rgba + ((size_t)sy * in->width + sx) * 4;
            /* weighted by alpha, so a transparent neighbour's colour does
             * not bleed into an edge */
            for (c = 0; c < 3; c++)
                acc[c] += p[c] * w * (p[3] / 255.0f);
            acc[3] += p[3] * w;
            wsum += w * (p[3] / 255.0f);
        }
    for (c = 0; c < 3; c++)
        px[c] = (unsigned char)(wsum > 0 ? fminf(255.0f, acc[c] / wsum + 0.5f) : 0);
    px[3] = (unsigned char)fminf(255.0f, acc[3] + 0.5f);
}

int ez2_picture_fit(const ez2_image *in, int w, int h, ez2_fit mode, ez2_image *out)
{
    float sx = (float)in->width / (float)w, sy = (float)in->height / (float)h;
    float s, ox = 0, oy = 0;
    int x, y;

    memset(out, 0, sizeof *out);
    if (w <= 0 || h <= 0 || !in->rgba)
        return 0;
    out->rgba = (unsigned char *)calloc((size_t)w * h, 4);
    if (!out->rgba)
        return 0;
    out->width = w;
    out->height = h;
    out->bpp = 32;
    if (mode == EZ2_FIT_CONTAIN) {
        s = sx > sy ? sx : sy;          /* the larger ratio fits all of it */
        ox = (in->width - w * s) * 0.5f;
        oy = (in->height - h * s) * 0.5f;
        sx = sy = s;
    } else if (mode == EZ2_FIT_COVER) {
        s = sx < sy ? sx : sy;          /* the smaller fills the size */
        ox = (in->width - w * s) * 0.5f;
        oy = (in->height - h * s) * 0.5f;
        sx = sy = s;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float fx = ox + (x + 0.5f) * sx, fy = oy + (y + 0.5f) * sy;
            unsigned char *px = out->rgba + ((size_t)y * w + x) * 4;
            if (fx < 0 || fy < 0 || fx > in->width || fy > in->height)
                continue;               /* contain's border: transparent */
            sample(in, fx, fy, px);
        }
    out->has_alpha = ez2_picture_alpha_varies(out);
    return 1;
}

int ez2_picture_write_abm(const ez2_image *img, const char *path)
{
    ez2_vfs_makedirs(path);
    ez2_io_rotate_backups(path);
    if (ez2_picture_alpha_varies(img))
        return ez2_abm_write32(path, img->rgba, img->width, img->height) ? 32 : 0;
    {
        size_t i, n = (size_t)img->width * img->height;
        unsigned char *rgb = (unsigned char *)malloc(n * 3);
        int ok;
        if (!rgb)
            return 0;
        for (i = 0; i < n; i++)
            memcpy(rgb + i * 3, img->rgba + i * 4, 3);
        ok = ez2_abm_write(path, rgb, img->width, img->height);
        free(rgb);
        return ok ? 24 : 0;
    }
}
