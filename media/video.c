/* Video decoding, for the BGA's `.spv` movies. See video.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "video.h"

#include <libavcodec/avcodec.h>
#include "mpath.h"
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>

#include <stdlib.h>
#include <string.h>

struct ez2_video {
    AVFormatContext *fmt;
    AVCodecContext  *dec;
    struct SwsContext *sws;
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
    if (v->frame) av_frame_free(&v->frame);
    if (v->pkt)   av_packet_free(&v->pkt);
    if (v->dec)   avcodec_free_context(&v->dec);
    if (v->fmt)   avformat_close_input(&v->fmt);
    free(v->rgba);
    free(v);
}

int ez2_video_open(const char *path, ez2_video **out)
{
    char upath[2048];
    ez2_video *v;
    const AVCodec *codec;
    int rc;

    if (path == 0 || out == 0)
        return EZ2_VIDEO_ERR_ARG;
    *out = 0;

    /* The WMV decoders chat at INFO level ("Extra data: 8 bits left") on files
     * that decode perfectly well. A tool's output should be its own. */
    av_log_set_level(AV_LOG_ERROR);

    v = (ez2_video *)calloc(1, sizeof *v);
    if (v == 0)
        return EZ2_VIDEO_ERR_MEM;
    v->stream   = -1;
    v->cur_time = -1.0;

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

int ez2_video_width(const ez2_video *v)  { return v ? v->width  : 0; }
int ez2_video_height(const ez2_video *v) { return v ? v->height : 0; }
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
