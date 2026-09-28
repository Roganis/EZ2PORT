/* EZ2AC `.ssf` keysound samples.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "ssf.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *ez2_ssf_strerror(int err)
{
    switch (err) {
    case EZ2_SSF_OK:         return "ok";
    case EZ2_SSF_ERR_SHORT:  return "shorter than the 18-byte header";
    case EZ2_SSF_ERR_FORMAT: return "header is not self-consistent";
    case EZ2_SSF_ERR_TRUNC:  return "declares more PCM than the file holds";
    case EZ2_SSF_ERR_IO:     return "I/O error";
    default:                 return "unknown error";
    }
}

int ez2_ssf_parse(const unsigned char *bytes, size_t n, ez2_ssf *out)
{
    memset(out, 0, sizeof *out);

    if (n < EZ2_SSF_HEADER)
        return EZ2_SSF_ERR_SHORT;

    out->channels    = (int)ez2_rd16(bytes + 0x00);
    out->sample_rate = (int)ez2_rd32(bytes + 0x02);
    out->byte_rate   = (int)ez2_rd32(bytes + 0x06);
    out->block_align = (int)ez2_rd16(bytes + 0x0a);
    out->bits        = (int)ez2_rd16(bytes + 0x0c);
    out->data_bytes  = (size_t)ez2_rd32(bytes + 0x0e);

    /* THERE IS NO MAGIC NUMBER, so the header has to validate itself. The two
     * redundant fields are what make that possible: a WAVEFORMATEX's block
     * align and byte rate are derivable from the other three, so requiring
     * them to agree is a real check rather than a range test. Nothing else in
     * the tree accidentally satisfies all of it.
     *
     * FOUR SHIPPED FILES FAIL IT - sound/7dolls/sl04.ssf, sl06.ssf and the
     * same two under 7dolls2: 3 channels, 24 bits, block align 6, a byte
     * rate that matches neither, and a payload that is plainly 16-bit PCM
     * (0xffff dither, 365 KB of signal, then 5 MB of zeros). No reading of
     * the header reconciles the fields, so there is no rate to play them at.
     * The original copies the header verbatim into a WAVEFORMATEX
     * (readSsfHeader @0x40cdf0) and lets DirectSound decide. The owner played
     * 7dolls on the cabinet (2026-09-03) and heard nothing wrong, which is
     * what a silently dropped keysound sounds like too; the port keeps
     * rejecting them rather than guess a pitch. */
    if (out->channels < 1 || out->channels > 8)
        return EZ2_SSF_ERR_FORMAT;
    if (out->bits != 8 && out->bits != 16 && out->bits != 24 && out->bits != 32)
        return EZ2_SSF_ERR_FORMAT;
    if (out->sample_rate < 1000 || out->sample_rate > 192000)
        return EZ2_SSF_ERR_FORMAT;
    if (out->block_align != out->channels * (out->bits / 8))
        return EZ2_SSF_ERR_FORMAT;
    if (out->byte_rate != out->sample_rate * out->block_align)
        return EZ2_SSF_ERR_FORMAT;

    if (out->data_bytes > n - EZ2_SSF_HEADER)
        return EZ2_SSF_ERR_TRUNC;

    out->data = bytes + EZ2_SSF_HEADER;
    return EZ2_SSF_OK;
}

size_t ez2_ssf_frames(const ez2_ssf *s)
{
    if (s->block_align <= 0)
        return 0;
    return s->data_bytes / (size_t)s->block_align;
}

float ez2_ssf_sample(const ez2_ssf *s, size_t frame, int channel)
{
    const unsigned char *p;
    int w = s->bits / 8;

    if (channel < 0 || channel >= s->channels)
        channel = 0;
    p = s->data + frame * (size_t)s->block_align + (size_t)channel * (size_t)w;
    switch (s->bits) {
    case 8:
        return (float)((int)p[0] - 128) / 128.0f;
    case 16:
        return (float)(short)(unsigned short)(p[0] | (p[1] << 8)) / 32768.0f;
    case 24: {
        long v = (long)p[0] | ((long)p[1] << 8) | ((long)p[2] << 16);

        if (v & 0x800000L)
            v -= 0x1000000L;
        return (float)v / 8388608.0f;
    }
    case 32: {
        unsigned long u = (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
                          ((unsigned long)p[2] << 16) |
                          ((unsigned long)p[3] << 24);
        double v = u >= 0x80000000UL ? (double)u - 4294967296.0 : (double)u;

        return (float)(v / 2147483648.0);
    }
    default:
        return 0.0f;
    }
}

double ez2_ssf_seconds(const ez2_ssf *s)
{
    if (s->sample_rate <= 0)
        return 0.0;
    return (double)ez2_ssf_frames(s) / (double)s->sample_rate;
}

/* ---- WAV output --------------------------------------------------------- */

static void put32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;         p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void put16(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

int ez2_ssf_write_wav(const ez2_ssf *s, const char *path)
{
    unsigned char hdr[44];
    FILE *f;
    int ok;

    if (s->data == 0)
        return 0;

    memcpy(hdr, "RIFF", 4);
    put32(hdr + 4, (unsigned int)(36 + s->data_bytes));
    memcpy(hdr + 8, "WAVEfmt ", 8);
    put32(hdr + 16, 16);                       /* fmt chunk size */
    put16(hdr + 20, 1);                        /* PCM */
    put16(hdr + 22, (unsigned int)s->channels);
    put32(hdr + 24, (unsigned int)s->sample_rate);
    put32(hdr + 28, (unsigned int)s->byte_rate);
    put16(hdr + 32, (unsigned int)s->block_align);
    put16(hdr + 34, (unsigned int)s->bits);
    memcpy(hdr + 36, "data", 4);
    put32(hdr + 40, (unsigned int)s->data_bytes);

    f = fopen(path, "wb");
    if (f == 0)
        return 0;
    ok = fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr &&
         fwrite(s->data, 1, s->data_bytes, f) == s->data_bytes;
    if (fclose(f) != 0)
        ok = 0;
    return ok;
}

/* See the header for why the end test is on the SOURCE position. */
size_t ez2_ssf_src_frame(size_t out_frame, int sample_rate, int out_rate)
{
    if (sample_rate <= 0 || out_rate <= 0 || sample_rate == out_rate)
        return out_frame;
    return (size_t)((double)out_frame * (double)sample_rate / (double)out_rate);
}

int ez2_ssf_at_end(size_t out_frame, size_t frames,
                   int sample_rate, int out_rate)
{
    return ez2_ssf_src_frame(out_frame, sample_rate, out_rate) >= frames;
}

/* ---- WAV input ---------------------------------------------------------- */

static void why_set(char *why, size_t n, const char *msg)
{
    if (why && n)
        snprintf(why, n, "%s", msg);
}

static int sample16(const unsigned char *p, int fmt, int bits)
{
    if (fmt == 3) {
        double v;
        if (bits == 32) {
            float f;
            memcpy(&f, p, 4);           /* little-endian hosts only, like the rest */
            v = f;
        } else {
            memcpy(&v, p, 8);
        }
        if (v > 1.0) v = 1.0;
        if (v < -1.0) v = -1.0;
        return (int)(v * 32767.0);
    }
    switch (bits) {
    case 8:  return ((int)p[0] - 128) << 8;
    case 16: return (short)(p[0] | (p[1] << 8));
    case 24: return (short)(p[1] | (p[2] << 8));
    default: return (short)(p[2] | (p[3] << 8));
    }
}

int ez2_ssf_from_wav(const unsigned char *wav, size_t n, unsigned char **out,
                     size_t *out_n, char *why, size_t why_n)
{
    size_t pos = 12, data_n = 0, frames, i;
    const unsigned char *data = 0;
    int fmt = 0, ch = 0, rate = 0, bits = 0, align = 0, have_fmt = 0, och, c;
    unsigned char *img;

    *out = 0;
    *out_n = 0;
    if (n < 12 || memcmp(wav, "RIFF", 4) != 0 || memcmp(wav + 8, "WAVE", 4) != 0) {
        why_set(why, why_n, "not a RIFF/WAVE file");
        return EZ2_SSF_ERR_FORMAT;
    }
    while (pos + 8 <= n) {
        size_t len = ez2_rd32(wav + pos + 4);
        const unsigned char *body = wav + pos + 8;

        if (len > n - pos - 8)
            len = n - pos - 8;          /* a truncated last chunk: take what is there */
        if (memcmp(wav + pos, "fmt ", 4) == 0 && len >= 16) {
            fmt   = (int)ez2_rd16(body);
            ch    = (int)ez2_rd16(body + 2);
            rate  = (int)ez2_rd32(body + 4);
            align = (int)ez2_rd16(body + 12);
            bits  = (int)ez2_rd16(body + 14);
            if (fmt == 0xfffe && len >= 26)
                fmt = (int)ez2_rd16(body + 24);     /* the sub-format GUID's tag */
            have_fmt = 1;
        } else if (memcmp(wav + pos, "data", 4) == 0) {
            data = body;
            data_n = len;
        }
        pos += 8 + len + (len & 1);
    }
    if (!have_fmt || !data) {
        why_set(why, why_n, "no fmt or data chunk");
        return EZ2_SSF_ERR_FORMAT;
    }
    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) ||
          (fmt == 3 && (bits == 32 || bits == 64)))) {
        why_set(why, why_n, "a compressed or unusual WAV (only PCM 8/16/24/32-bit and float)");
        return EZ2_SSF_ERR_FORMAT;
    }
    if (ch < 1 || ch > 32 || rate < 1000 || rate > 192000 || align != ch * (bits / 8)) {
        why_set(why, why_n, "an inconsistent fmt chunk");
        return EZ2_SSF_ERR_FORMAT;
    }
    och = ch > 2 ? 2 : ch;
    frames = data_n / (size_t)align;
    img = (unsigned char *)malloc(EZ2_SSF_HEADER + frames * (size_t)och * 2);
    if (!img) {
        why_set(why, why_n, "out of memory");
        return EZ2_SSF_ERR_IO;
    }
    for (i = 0; i < frames; i++)
        for (c = 0; c < och; c++) {
            int v = sample16(data + i * (size_t)align + (size_t)c * (size_t)(bits / 8), fmt, bits);
            unsigned char *d = img + EZ2_SSF_HEADER + (i * (size_t)och + (size_t)c) * 2;
            d[0] = (unsigned char)v;
            d[1] = (unsigned char)(v >> 8);
        }
    put16(img + 0x00, (unsigned int)och);
    put32(img + 0x02, (unsigned int)rate);
    put32(img + 0x06, (unsigned int)(rate * och * 2));
    put16(img + 0x0a, (unsigned int)(och * 2));
    put16(img + 0x0c, 16);
    put32(img + 0x0e, (unsigned int)(frames * (size_t)och * 2));
    *out = img;
    *out_n = EZ2_SSF_HEADER + frames * (size_t)och * 2;
    return EZ2_SSF_OK;
}

int ez2_ssf_write(const char *path, int channels, int sample_rate, int bits,
                  const unsigned char *pcm, size_t bytes)
{
    unsigned char hdr[EZ2_SSF_HEADER];
    int align = channels * (bits / 8), ok;
    FILE *f;

    put16(hdr + 0x00, (unsigned int)channels);
    put32(hdr + 0x02, (unsigned int)sample_rate);
    put32(hdr + 0x06, (unsigned int)(sample_rate * align));
    put16(hdr + 0x0a, (unsigned int)align);
    put16(hdr + 0x0c, (unsigned int)bits);
    put32(hdr + 0x0e, (unsigned int)bytes);
    f = fopen(path, "wb");
    if (f == 0)
        return 0;
    ok = fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr &&
         (bytes == 0 || fwrite(pcm, 1, bytes, f) == bytes);
    if (fclose(f) != 0)
        ok = 0;
    return ok;
}
