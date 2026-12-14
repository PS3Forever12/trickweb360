/* SPDX-License-Identifier: GPL-2.0-only */
#include "aac_decode.h"

#include <libavcodec/avcodec.h>
#include <libavutil/mem.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct aac_decoder {
    AVCodecContext *context;
    AVPacket *packet;
    AVFrame *frame;
};

void aac_close(struct aac_decoder *decoder)
{
    if (!decoder)
        return;
    av_frame_free(&decoder->frame);
    av_packet_free(&decoder->packet);
    avcodec_free_context(&decoder->context);
    free(decoder);
}

struct aac_decoder *aac_open(const unsigned char *config, size_t size)
{
    if (!config || size < 2 || size > 64 || (config[0] >> 3) != 2 ||
        (((config[0] & 7u) << 1) | (config[1] >> 7)) != 3)
        return NULL;
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (!codec)
        return NULL;
    struct aac_decoder *decoder = calloc(1, sizeof(*decoder));
    if (!decoder)
        return NULL;
    decoder->context = avcodec_alloc_context3(codec);
    decoder->packet = av_packet_alloc();
    decoder->frame = av_frame_alloc();
    if (!decoder->context || !decoder->packet || !decoder->frame)
        goto fail;
    decoder->context->extradata = av_mallocz(size + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!decoder->context->extradata)
        goto fail;
    memcpy(decoder->context->extradata, config, size);
    decoder->context->extradata_size = (int)size;
    decoder->context->thread_count = 1;
    if (avcodec_open2(decoder->context, codec, NULL) < 0 ||
        decoder->context->ch_layout.nb_channels < 1 ||
        decoder->context->ch_layout.nb_channels > 2)
        goto fail;
    return decoder;
fail:
    aac_close(decoder);
    return NULL;
}

static void write_sample(unsigned char *dst, float sample)
{
    int16_t normalized = !isfinite(sample) ? 0 : sample <= -1.0f ? INT16_MIN :
                         sample >= 1.0f ? INT16_MAX : (int16_t)(sample * 32767.0f);
    uint16_t bits = (uint16_t)normalized;
    dst[0] = (unsigned char)bits;
    dst[1] = (unsigned char)(bits >> 8);
}

int aac_decode(struct aac_decoder *decoder, const unsigned char *data, size_t bytes,
               unsigned char *out, size_t capacity)
{
    if (!bytes || bytes > 8192 || av_new_packet(decoder->packet, (int)bytes) < 0)
        return -1;
    memcpy(decoder->packet->data, data, bytes);
    int status = avcodec_send_packet(decoder->context, decoder->packet);
    av_packet_unref(decoder->packet);
    if (status < 0)
        return -1;
    size_t written = 0;
    for (;;) {
        status = avcodec_receive_frame(decoder->context, decoder->frame);
        if (status == AVERROR(EAGAIN) || status == AVERROR_EOF)
            return (int)written;
        AVFrame *frame = decoder->frame;
        if (status < 0 || frame->format != AV_SAMPLE_FMT_FLTP || frame->sample_rate != 48000 ||
            frame->ch_layout.nb_channels < 1 || frame->ch_layout.nb_channels > 2 ||
            (size_t)frame->nb_samples > (capacity - written) / 4) {
            av_frame_unref(frame);
            return -1;
        }
        const float *left = (const float *)frame->extended_data[0];
        const float *right = frame->ch_layout.nb_channels == 2 ? (const float *)frame->extended_data[1] : left;
        for (int i = 0; i < frame->nb_samples; ++i) {
            write_sample(out + written, left[i]);
            write_sample(out + written + 2, right[i]);
            written += 4;
        }
        av_frame_unref(frame);
    }
}

#ifdef __XSDK__
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

/* newlib clock() is used by libavutil's fallback seed generator. */
clock_t times(struct tms *accounting)
{
    struct timespec time;
    long hz = sysconf(_SC_CLK_TCK);
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return (clock_t)-1;
    if (hz <= 0)
        hz = 100;
    clock_t ticks = (clock_t)((uint64_t)time.tv_sec * (unsigned long)hz +
                             (uint64_t)time.tv_nsec * (unsigned long)hz / 1000000000u);
    if (accounting)
        *accounting = (struct tms){.tms_utime = ticks};
    return ticks;
}
#endif
