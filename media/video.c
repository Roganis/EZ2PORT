/* Video decoding, for the BGA's `.spv` movies. See video.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "video.h"
#include "../ez2/thread.h"

#include <libavcodec/avcodec.h>
#include "mpath.h"
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A FILE ON ITS WAY INTO MEMORY. The thread appends; the demuxer reads what
 * is in and waits for what is not - which only happens when the picture has
 * caught up with the disk. */
typedef struct {
    ez2_thread th;
    ez2_mutex  mu;
    FILE      *f;
    unsigned char *data;
    int64_t    size;
    int64_t    have;            /* under mu */
    int        done, stop;      /* under mu */
    int64_t    pos;             /* the demuxer's, its thread only */
} Ahead;

#define AHEAD_CHUNK (256 * 1024)
#define AHEAD_MAX   ((int64_t)512 * 1024 * 1024)

static int ahead_run(void *arg)
{
    Ahead *a = (Ahead *)arg;
    int64_t at = 0;
    int go = 1;

    while (go) {
        size_t want = a->size - at < AHEAD_CHUNK ? (size_t)(a->size - at)
                                                 : (size_t)AHEAD_CHUNK;
        size_t got = want ? fread(a->data + at, 1, want, a->f) : 0;

        at += (int64_t)got;
        ez2_mutex_lock(&a->mu);
        a->have = at;
        if (got < want || at >= a->size)
            a->done = 1;
        go = !a->done && !a->stop;
        ez2_mutex_unlock(&a->mu);
    }
    return 0;
}

static int ahead_read(void *opaque, uint8_t *buf, int n)
{
    Ahead *a = (Ahead *)opaque;

    for (;;) {
        int64_t have;
        int done;

        ez2_mutex_lock(&a->mu);
        have = a->have;
        done = a->done;
        ez2_mutex_unlock(&a->mu);
        if (have > a->pos) {
            if (n > have - a->pos)
                n = (int)(have - a->pos);
            memcpy(buf, a->data + a->pos, (size_t)n);
            a->pos += n;
            return n;
        }
        if (done)
            return AVERROR_EOF;
        av_usleep(500);
    }
}

static int64_t ahead_seek(void *opaque, int64_t off, int whence)
{
    Ahead *a = (Ahead *)opaque;

    whence &= ~AVSEEK_FORCE;
    if (whence == AVSEEK_SIZE)
        return a->size;
    if (whence == SEEK_CUR)
        off += a->pos;
    else if (whence == SEEK_END)
        off += a->size;
    else if (whence != SEEK_SET)
        return AVERROR(EINVAL);
    if (off < 0)
        return AVERROR(EINVAL);
    a->pos = off;
    return off;
}

static void ahead_close(Ahead *a)
{
    if (a == 0)
        return;
    ez2_mutex_lock(&a->mu);
    a->stop = 1;
    ez2_mutex_unlock(&a->mu);
    ez2_thread_join(&a->th);
    ez2_mutex_free(&a->mu);
    fclose(a->f);
    free(a->data);
    free(a);
}

static Ahead *ahead_open(const char *path)
{
    Ahead *a = (Ahead *)calloc(1, sizeof *a);
    long size = -1;

    if (a == 0)
        return 0;
    a->f = fopen(path, "rb");
    if (a->f && fseek(a->f, 0, SEEK_END) == 0)
        size = ftell(a->f);
    if (size > 0 && size <= AHEAD_MAX && fseek(a->f, 0, SEEK_SET) == 0) {
        a->size = size;
        a->data = (unsigned char *)malloc((size_t)size);
        if (a->data && ez2_mutex_init(&a->mu) == 0) {
            if (ez2_thread_start(&a->th, ahead_run, a) == 0)
                return a;
            ez2_mutex_free(&a->mu);
        }
    }
    if (a->f)
        fclose(a->f);
    free(a->data);
    free(a);
    return 0;
}

struct ez2_video {
    Ahead       *ahead;         /* 0: ffmpeg reads the file itself */
    AVIOContext *io;            /* over `ahead` */
    AVFormatContext *fmt;
    AVCodecContext  *dec;
    struct SwsContext *sws, *swa;   /* swa: ez2_video_next's alpha half */
    AVPacket *pkt;
    AVFrame  *frame;
    int       stream;
    int       width, height;
    double    time_base;        /* seconds per pts unit */
    double    cur_time;         /* the current frame's pts, -1 before any */
    unsigned char *rgba;
    int       eof;
};

const char *ez2_video_strerror(int err)
{
    switch (err) {
    case EZ2_VIDEO_OK:         return "ok";
    case EZ2_VIDEO_ERR_ARG:    return "bad argument";
    case EZ2_VIDEO_ERR_OPEN:   return "cannot open as media";
    case EZ2_VIDEO_ERR_NOVID:  return "no video stream";
    case EZ2_VIDEO_ERR_CODEC:  return "no decoder for this codec";
    case EZ2_VIDEO_ERR_MEM:    return "out of memory";
    case EZ2_VIDEO_ERR_DECODE: return "decode failed";
    default:                   return "unknown error";
    }
}

void ez2_video_close(ez2_video *v)
{
    if (v == 0)
        return;
    if (v->sws)   sws_freeContext(v->sws);
    if (v->swa)   sws_freeContext(v->swa);
    if (v->frame) av_frame_free(&v->frame);
    if (v->pkt)   av_packet_free(&v->pkt);
    if (v->dec)   avcodec_free_context(&v->dec);
    if (v->fmt)   avformat_close_input(&v->fmt);
    if (v->io) {
        av_freep(&v->io->buffer);
        avio_context_free(&v->io);
    }
    ahead_close(v->ahead);
    free(v->rgba);
    free(v);
}

static int video_open(const char *path, Ahead *ahead, ez2_video **out)
{
    char upath[2048];
    ez2_video *v;
    const AVCodec *codec;
    int rc;

    *out = 0;

    /* The WMV decoders chat at INFO level ("Extra data: 8 bits left") on files
     * that decode perfectly well. A tool's output should be its own. */
    av_log_set_level(AV_LOG_ERROR);

    v = (ez2_video *)calloc(1, sizeof *v);
    if (v == 0) {
        ahead_close(ahead);
        return EZ2_VIDEO_ERR_MEM;
    }
    v->ahead    = ahead;
    v->stream   = -1;
    v->cur_time = -1.0;
    if (ahead) {
        unsigned char *buf = (unsigned char *)av_malloc(32768);

        if (buf)
            v->io = avio_alloc_context(buf, 32768, 0, ahead, ahead_read, 0,
                                       ahead_seek);
        if (v->io == 0)
            av_free(buf);
        else
            v->fmt = avformat_alloc_context();
        if (v->fmt == 0) {
            ez2_video_close(v);
            return EZ2_VIDEO_ERR_MEM;
        }
        v->fmt->pb = v->io;
    }

    if (avformat_open_input(&v->fmt, ez2_media_path(path, upath, sizeof upath), 0, 0) < 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_OPEN;
    }
    if (avformat_find_stream_info(v->fmt, 0) < 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_OPEN;
    }

    v->stream = av_find_best_stream(v->fmt, AVMEDIA_TYPE_VIDEO, -1, -1,
                                    &codec, 0);
    if (v->stream < 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_NOVID;
    }
    if (codec == 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_CODEC;
    }

    v->dec = avcodec_alloc_context3(codec);
    if (v->dec == 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_MEM;
    }
    /* The WMV decoders need the extradata - the sequence header ASF carries
     * beside the stream - or every frame comes back as an error. */
    if (avcodec_parameters_to_context(v->dec,
                                      v->fmt->streams[v->stream]->codecpar) < 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_CODEC;
    }
    /* Every core the machine has: libavcodec's own default is ONE thread,
     * and a cabinet's small CPU decodes on the main loop, so a frame that
     * takes longer than the refresh is the whole game running late. Frame
     * threading where the codec allows it, slices otherwise. */
    v->dec->thread_count = 0;
    v->dec->thread_type  = FF_THREAD_FRAME | FF_THREAD_SLICE;
    rc = avcodec_open2(v->dec, codec, 0);
    if (rc < 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_CODEC;
    }

    v->width  = v->dec->width;
    v->height = v->dec->height;
    if (v->width <= 0 || v->height <= 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_NOVID;
    }

    {
        AVRational tb = v->fmt->streams[v->stream]->time_base;
        v->time_base = (tb.den > 0) ? (double)tb.num / (double)tb.den : 0.0;
    }

    v->pkt   = av_packet_alloc();
    v->frame = av_frame_alloc();
    v->rgba  = (unsigned char *)malloc((size_t)v->width * (size_t)v->height * 4);
    if (v->pkt == 0 || v->frame == 0 || v->rgba == 0) {
        ez2_video_close(v);
        return EZ2_VIDEO_ERR_MEM;
    }

    *out = v;
    return EZ2_VIDEO_OK;
}

int ez2_video_open(const char *path, ez2_video **out)
{
    if (path == 0 || out == 0)
        return EZ2_VIDEO_ERR_ARG;
    return video_open(path, 0, out);
}

int ez2_video_open_ahead(const char *path, ez2_video **out)
{
    Ahead *a;

    if (path == 0 || out == 0)
        return EZ2_VIDEO_ERR_ARG;
    a = ahead_open(path);
    if (a && video_open(path, a, out) == EZ2_VIDEO_OK)
        return EZ2_VIDEO_OK;
    return video_open(path, 0, out);
}

int ez2_video_width(const ez2_video *v)  { return v ? v->width  : 0; }
int ez2_video_height(const ez2_video *v) { return v ? v->height : 0; }
int ez2_video_timed(const ez2_video *v) { return v && v->time_base > 0.0; }
double ez2_video_time(const ez2_video *v) { return v ? v->cur_time : -1.0; }

double ez2_video_duration(const ez2_video *v)
{
    if (v == 0 || v->fmt == 0 || v->fmt->duration == AV_NOPTS_VALUE)
        return 0.0;
    return (double)v->fmt->duration / (double)AV_TIME_BASE;
}

double ez2_video_fps(const ez2_video *v)
{
    AVRational r;

    if (v == 0 || v->fmt == 0 || v->stream < 0)
        return 0.0;
    r = v->fmt->streams[v->stream]->avg_frame_rate;
    if (r.den == 0 || r.num == 0)
        r = v->fmt->streams[v->stream]->r_frame_rate;
    return (r.den > 0) ? (double)r.num / (double)r.den : 0.0;
}

const char *ez2_video_codec(const ez2_video *v)
{
    if (v == 0 || v->dec == 0)
        return "";
    return avcodec_get_name(v->dec->codec_id);
}

const char *ez2_video_pixfmt(const ez2_video *v)
{
    const char *n;
    if (v == 0 || v->dec == 0)
        return "";
    n = av_get_pix_fmt_name(v->dec->pix_fmt);
    return n ? n : "";
}

const unsigned char *ez2_video_pixels(const ez2_video *v)
{
    return (v && v->cur_time >= 0.0) ? v->rgba : 0;
}

/* The decoded frame, whatever its pixel format, into our RGBA8 buffer. */
static int to_rgba(ez2_video *v)
{
    unsigned char *dst[4];
    int stride[4];

    v->sws = sws_getCachedContext(v->sws, v->width, v->height, v->dec->pix_fmt,
                                  v->width, v->height, AV_PIX_FMT_RGBA,
                                  SWS_BILINEAR, 0, 0, 0);
    if (v->sws == 0)
        return EZ2_VIDEO_ERR_DECODE;

    dst[0] = v->rgba; dst[1] = dst[2] = dst[3] = 0;
    stride[0] = v->width * 4; stride[1] = stride[2] = stride[3] = 0;

    sws_scale(v->sws, (const unsigned char *const *)v->frame->data,
              v->frame->linesize, 0, v->height, dst, stride);
    return EZ2_VIDEO_OK;
}

/* One frame forward. 1 = got one, 0 = end of stream, negative = error. */
static int next_frame(ez2_video *v)
{
    for (;;) {
        int rc = avcodec_receive_frame(v->dec, v->frame);

        if (rc == 0) {
            long long pts = v->frame->best_effort_timestamp;

            if (pts == AV_NOPTS_VALUE)
                pts = v->frame->pts;
            v->cur_time = (pts == AV_NOPTS_VALUE || v->time_base == 0.0)
                        ? (v->cur_time < 0.0 ? 0.0 : v->cur_time)
                        : (double)pts * v->time_base;
            return 1;                  /* converted by the caller, the last only */
        }
        if (rc == AVERROR_EOF)
            return 0;
        if (rc != AVERROR(EAGAIN))
            return EZ2_VIDEO_ERR_DECODE;

        /* Needs more input. The flush packet is sent ONCE - `eof` is a state,
         * not a flag, or a decoder that answers EAGAIN after the flush would
         * have it sent again forever. */
        if (v->eof == 2)
            return 0;
        if (v->eof == 1) {
            avcodec_send_packet(v->dec, 0);        /* flush */
            v->eof = 2;
            continue;
        }
        if (av_read_frame(v->fmt, v->pkt) < 0) {
            v->eof = 1;
            continue;
        }
        if (v->pkt->stream_index == v->stream)
            avcodec_send_packet(v->dec, v->pkt);
        av_packet_unref(v->pkt);
    }
}

/* The matrix and range the file is tagged with, or BT.709 limited - what the
 * pack's movies are encoded in - where it says nothing. */
static void tag_colours(ez2_video *v, struct SwsContext *sws)
{
    int m = v->frame->colorspace == AVCOL_SPC_BT470BG ||
            v->frame->colorspace == AVCOL_SPC_SMPTE170M ? SWS_CS_ITU601 : SWS_CS_ITU709;

    sws_setColorspaceDetails(sws, sws_getCoefficients(m),
                             v->frame->color_range == AVCOL_RANGE_JPEG,
                             sws_getCoefficients(SWS_CS_DEFAULT), 1,
                             0, 1 << 16, 1 << 16);
}

int ez2_video_next(ez2_video *v, unsigned char *out, int w, int h, int stacked)
{
    unsigned char *dst[4] = { out, 0, 0, 0 };
    const unsigned char *src[4];
    int stride[4] = { w * 4, 0, 0, 0 };
    int sh, half, rc, i;
    int how;

    if (v == 0)
        return EZ2_VIDEO_ERR_ARG;
    rc = next_frame(v);
    if (rc <= 0 || out == 0)
        return rc;
    half = v->height / 2;
    sh = stacked ? half : v->height;
    how = (w == v->width && h == sh) ? SWS_BILINEAR : SWS_AREA;
    v->sws = sws_getCachedContext(v->sws, v->width, sh, v->dec->pix_fmt,
                                  w, h, AV_PIX_FMT_RGBA, how, 0, 0, 0);
    if (v->sws == 0)
        return EZ2_VIDEO_ERR_DECODE;
    tag_colours(v, v->sws);
    sws_scale(v->sws, (const unsigned char *const *)v->frame->data,
              v->frame->linesize, 0, sh, dst, stride);
    if (stacked) {
        /* the luma of the lower half, through grey: 16..235 out to 0..255 */
        unsigned char *a = (unsigned char *)malloc((size_t)w * h);

        if (a == 0)
            return EZ2_VIDEO_ERR_MEM;
        src[0] = v->frame->data[0] + (ptrdiff_t)v->frame->linesize[0] * half;
        src[1] = src[2] = src[3] = 0;
        dst[0] = a;
        stride[0] = w;
        v->swa = sws_getCachedContext(v->swa, v->width, sh, AV_PIX_FMT_GRAY8,
                                      w, h, AV_PIX_FMT_GRAY8, SWS_AREA, 0, 0, 0);
        if (v->swa == 0) {
            free(a);
            return EZ2_VIDEO_ERR_DECODE;
        }
        sws_scale(v->swa, src, v->frame->linesize, 0, sh, dst, stride);
        for (i = 0; i < w * h; i++) {
            int l = v->frame->color_range == AVCOL_RANGE_JPEG
                  ? a[i] : ((a[i] - 16) * 255 + 109) / 219;
            out[i * 4 + 3] = (unsigned char)(l < 0 ? 0 : l > 255 ? 255 : l);
        }
        free(a);
    }
    return 1;
}

int ez2_video_advance(ez2_video *v, double t)
{
    int got = 0;

    if (v == 0)
        return EZ2_VIDEO_ERR_ARG;

    /* Always decode at least one frame, so a fresh handle has pixels.
     * And never more than a few: a machine that fell behind would
     * otherwise spend the next frame decoding everything it missed and
     * fall further behind, a stall that feeds itself. Four is a whole
     * refresh of a 30 fps stream and then some; past that the picture
     * skips ahead on the next call instead. */
    {
        int budget = 4;
        while (v->cur_time < 0.0 || v->cur_time < t) {
            int rc;

            /* BEHIND BY MORE THAN A FEW FRAMES, the frames nothing refers to
             * are not even decoded until it catches up (PERF-REVIEW.md P9) */
            v->dec->skip_frame = (v->cur_time >= 0.0 && t - v->cur_time > 0.1)
                               ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            rc = next_frame(v);
            if (rc < 0) {
                v->dec->skip_frame = AVDISCARD_DEFAULT;
                return rc;
            }
            if (rc == 0)
                break;                 /* end of stream: hold the last frame */
            got = 1;
            /* A stream with no usable timestamps advances one frame per call
             * rather than spinning to the end of the file. */
            if (v->time_base == 0.0)
                break;
            if (--budget == 0)
                break;
        }
        v->dec->skip_frame = AVDISCARD_DEFAULT;
    }
    /* ONLY THE FRAME THAT WILL BE SHOWN IS CONVERTED: a catch-up decoded up
     * to four, and every one of them went through the scaler - the cost of
     * the hitch, paid again (PERF-REVIEW.md P9). */
    if (got && to_rgba(v) != EZ2_VIDEO_OK)
        return EZ2_VIDEO_ERR_DECODE;
    return got;
}

int ez2_video_rewind(ez2_video *v)
{
    if (v == 0)
        return EZ2_VIDEO_ERR_ARG;
    if (av_seek_frame(v->fmt, v->stream, 0, AVSEEK_FLAG_BACKWARD) < 0)
        return EZ2_VIDEO_ERR_DECODE;
    avcodec_flush_buffers(v->dec);
    v->cur_time = -1.0;
    v->eof = 0;
    return EZ2_VIDEO_OK;
}
