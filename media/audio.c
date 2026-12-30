/* Sample decoding - see audio.h. The same libavformat/libavcodec the video
 * layer uses, plus libswresample for the resample to 44.1 kHz stereo s16.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "audio.h"

#include "mpath.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>

#include <stdlib.h>
#include <string.h>

#define OUT_RATE 44100
#define FRAME    4               /* bytes: stereo s16 */

/* The first sound of `fmt`, which it closes, `lead` bytes into `*out`. `known`:
 * the header said all there is to know, so no packet is read twice for it. */
static int decode(AVFormatContext *fmt, int known, size_t lead, unsigned char **out,
                  size_t *frames)
{
    AVCodecContext *dec = 0;
    const AVCodec *codec = 0;
    SwrContext *swr = 0;
    AVPacket *pkt = 0;
    AVFrame *frame = 0;
    AVChannelLayout out_layout = AV_CHANNEL_LAYOUT_STEREO;
    unsigned char *buf = 0;
    size_t cap = 0, got = 0;
    int stream, ok = 0;

    if (!(known && fmt->nb_streams == 1 && fmt->streams[0]->codecpar->sample_rate > 0) &&
        avformat_find_stream_info(fmt, 0) < 0)
        goto out;
    stream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (stream < 0 || !codec)
        goto out;
    dec = avcodec_alloc_context3(codec);
    if (!dec || avcodec_parameters_to_context(dec, fmt->streams[stream]->codecpar) < 0)
        goto out;
    dec->thread_count = 1;
    if (avcodec_open2(dec, codec, 0) < 0)
        goto out;
    if (dec->ch_layout.nb_channels <= 0)
        goto out;
    if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, OUT_RATE,
                            &dec->ch_layout, dec->sample_fmt, dec->sample_rate, 0, 0) < 0 ||
        swr_init(swr) < 0)
        goto out;
    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!pkt || !frame)
        goto out;

    for (;;) {
        int rc = av_read_frame(fmt, pkt);
        int flushing = rc < 0;

        if (!flushing && pkt->stream_index != stream) {
            av_packet_unref(pkt);
            continue;
        }
        if (avcodec_send_packet(dec, flushing ? 0 : pkt) < 0 && !flushing) {
            av_packet_unref(pkt);
            continue;
        }
        av_packet_unref(pkt);
        for (;;) {
            int r = avcodec_receive_frame(dec, frame);
            int out_n;
            uint8_t *dst;

            if (r < 0)
                break;
            out_n = swr_get_out_samples(swr, frame->nb_samples);
            if (out_n < 0)
                out_n = frame->nb_samples * 2 + 256;
            if (got + (size_t)out_n > cap) {
                size_t ncap = cap ? cap * 2 : 1 << 16;
                unsigned char *nb;
                while (ncap < got + (size_t)out_n)
                    ncap *= 2;
                nb = (unsigned char *)realloc(buf, lead + ncap * FRAME);
                if (!nb) { av_frame_unref(frame); goto out; }
                buf = nb;
                cap = ncap;
            }
            dst = buf + lead + got * FRAME;
            r = swr_convert(swr, &dst, out_n, (const uint8_t **)frame->extended_data,
                            frame->nb_samples);
            av_frame_unref(frame);
            if (r > 0)
                got += (size_t)r;
        }
        if (flushing)
            break;
    }
    /* the resampler's tail */
    {
        int out_n = swr_get_out_samples(swr, 0);
        if (out_n > 0) {
            uint8_t *dst;
            if (got + (size_t)out_n > cap) {
                unsigned char *nb = (unsigned char *)
                    realloc(buf, lead + (got + (size_t)out_n) * FRAME);

                if (nb) { buf = nb; cap = got + (size_t)out_n; }
            }
            if (got + (size_t)out_n <= cap) {
                dst = buf + lead + got * FRAME;
                out_n = swr_convert(swr, &dst, out_n, 0, 0);
                if (out_n > 0)
                    got += (size_t)out_n;
            }
        }
    }
    ok = buf || (buf = (unsigned char *)malloc(lead + FRAME)) != 0;
out:
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (swr) swr_free(&swr);
    if (dec) avcodec_free_context(&dec);
    if (!ok) {
        free(buf);
        return 0;
    }
    *out = buf;
    *frames = got;
    return 1;
}

int ez2_audio_decode(const char *path, short **pcm, size_t *frames)
{
    char upath[2048];
    AVFormatContext *fmt = 0;
    unsigned char *out = 0;
    int ok;

    if (!path || !pcm || !frames)
        return 0;
    *pcm = 0;
    *frames = 0;
    av_log_set_level(AV_LOG_ERROR);
    if (avformat_open_input(&fmt, ez2_media_path(path, upath, sizeof upath), 0, 0) < 0)
        return 0;
    ok = decode(fmt, 0, 0, &out, frames);
    avformat_close_input(&fmt);
    *pcm = (short *)(void *)out;
    return ok;
}

typedef struct { const unsigned char *p; size_t n, at; } Mem;

static int mem_read(void *user, uint8_t *buf, int want)
{
    Mem *m = (Mem *)user;
    size_t k = m->n - m->at;

    if (k == 0)
        return AVERROR_EOF;
    if (k > (size_t)want)
        k = (size_t)want;
    memcpy(buf, m->p + m->at, k);
    m->at += k;
    return (int)k;
}

int ez2_audio_decode_mem(const unsigned char *in, size_t n, size_t lead,
                         unsigned char **out, size_t *frames)
{
    enum { ROOM = 16384 };
    AVFormatContext *fmt = avformat_alloc_context();
    unsigned char *room = (unsigned char *)av_malloc(ROOM);
    AVIOContext *io;
    Mem m;
    int ok = 0;

    m.p = in;
    m.n = n;
    m.at = 0;
    *out = 0;
    *frames = 0;
    io = fmt && room ? avio_alloc_context(room, ROOM, 0, &m, mem_read, 0, 0) : 0;
    if (!io) {
        av_free(room);
        avformat_free_context(fmt);
        return 0;
    }
    av_log_set_level(AV_LOG_ERROR);
    fmt->pb = io;
    /* a failed open frees `fmt` itself, and never what the caller gave it */
    if (avformat_open_input(&fmt, 0, av_find_input_format("ogg"), 0) == 0) {
        ok = decode(fmt, 1, lead, out, frames);
        avformat_close_input(&fmt);
    }
    av_freep(&io->buffer);
    avio_context_free(&io);
    return ok;
}
