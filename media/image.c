/* Still-image decoding - see image.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "image.h"

#include "mpath.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>

#include <stdlib.h>

int ez2_image_decode_file(const char *path, unsigned char **rgba, int *w, int *h)
{
    char upath[2048];
    AVFormatContext *fmt = 0;
    AVCodecContext *dec = 0;
    const AVCodec *codec = 0;
    AVPacket *pkt = 0;
    AVFrame *frame = 0;
    struct SwsContext *sws = 0;
    unsigned char *out = 0;
    int stream, ok = 0;

    if (!path || !rgba || !w || !h)
        return 0;
    *rgba = 0;
    av_log_set_level(AV_LOG_ERROR);
    if (avformat_open_input(&fmt, ez2_media_path(path, upath, sizeof upath), 0, 0) < 0)
        return 0;
    if (avformat_find_stream_info(fmt, 0) < 0)
        goto done;
    stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (stream < 0 || !codec)
        goto done;
    dec = avcodec_alloc_context3(codec);
    if (!dec || avcodec_parameters_to_context(dec, fmt->streams[stream]->codecpar) < 0)
        goto done;
    if (avcodec_open2(dec, codec, 0) < 0)
        goto done;
    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!pkt || !frame)
        goto done;
    while (av_read_frame(fmt, pkt) >= 0) {
        int sent;
        if (pkt->stream_index != stream) { av_packet_unref(pkt); continue; }
        sent = avcodec_send_packet(dec, pkt);
        av_packet_unref(pkt);
        if (sent < 0)
            continue;
        if (avcodec_receive_frame(dec, frame) == 0)
            break;
    }
    if (frame->width <= 0 || frame->height <= 0) {
        /* maybe the decoder needs a flush */
        avcodec_send_packet(dec, 0);
        if (avcodec_receive_frame(dec, frame) < 0)
            goto done;
    }
    sws = sws_getContext(frame->width, frame->height, (enum AVPixelFormat)frame->format,
                         frame->width, frame->height, AV_PIX_FMT_RGBA,
                         SWS_BILINEAR, 0, 0, 0);
    if (!sws)
        goto done;
    out = (unsigned char *)malloc((size_t)frame->width * (size_t)frame->height * 4);
    if (!out)
        goto done;
    {
        uint8_t *dst[1] = { out };
        int stride[1] = { frame->width * 4 };
        sws_scale(sws, (const uint8_t *const *)frame->data, frame->linesize, 0,
                  frame->height, dst, stride);
    }
    *w = frame->width;
    *h = frame->height;
    ok = 1;
done:
    if (sws) sws_freeContext(sws);
    if (frame) av_frame_free(&frame);
    if (pkt) av_packet_free(&pkt);
    if (dec) avcodec_free_context(&dec);
    if (fmt) avformat_close_input(&fmt);
    if (!ok) { free(out); return 0; }
    *rgba = out;
    return 1;
}
