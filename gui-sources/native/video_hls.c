/* SPDX-License-Identifier: GPL-2.0-only */
#include "video_hls.h"
#include "renderer.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libavformat/avformat.h>

enum { HLS_FILES = 128, HLS_CACHE = 32 * 1024 * 1024, IO_BYTES = 32768, HLS_PACKETS = 30000 };

struct hls_source {
    char urls[HLS_FILES][BROWSER_URL_BYTES];
    unsigned count, next;
    size_t transferred, read_offset;
    struct page resource;
    const char *ca_file;
    atomic_size_t *progress;
    time_t started;
    bool failed;
};

bool browser_hls_playlist(const struct page *page)
{
    return page->size >= 7 && page->body && !memcmp(page->body, "#EXTM3U", 7);
}

static bool parse_playlist(const struct page *playlist, struct hls_source *source, char *variant)
{
    if (!browser_hls_playlist(playlist) || playlist->size > 128 * 1024 ||
        memchr(playlist->body, 0, playlist->size))
        return false;
    bool endlist = false, media_uri = false, fmp4 = false;
    enum { PREFERRED_RATE_LIMIT = 1800000 };
    unsigned long best_rate = 0, rate = 0;
    for (const char *line = playlist->body; *line;) {
        size_t length = strcspn(line, "\r\n");
        const char *next = line + length;
        next += strspn(next, "\r\n");
        if (!length) {
            line = next;
            continue;
        }
        char value[BROWSER_URL_BYTES];
        if (!strncmp(line, "#EXT-X-STREAM-INF:", 18)) {
            const char *bandwidth = strstr(line + 18, "BANDWIDTH=");
            rate = bandwidth && bandwidth < line + length ? strtoul(bandwidth + 10, NULL, 10) : 1;
            const char *resolution = strstr(line + 18, "RESOLUTION=");
            if (resolution && resolution < line + length) {
                unsigned width, height;
                if (sscanf(resolution + 11, "%ux%u", &width, &height) != 2 ||
                    width > 1280 || height > 720)
                    rate = 0;
            }
            const char *codecs = strstr(line + 18, "CODECS=\"");
            if (codecs && codecs < line + length) {
                const char *codec_end = memchr(codecs + 8, '"', (size_t)(line + length - codecs - 8));
                /* Test71: декодер — FFmpeg, поэтому Baseline/Main/High все годятся.
                 * Профиль — два hex-символа после "avc1.": 42, 4d/4f, 64/6f. */
                const char *h264 = strstr(codecs + 8, "avc1.");
                bool allowed_profile = false;
                if (h264 && h264 < codec_end && h264 + 7 <= codec_end) {
                    const char *p = h264 + 5;               /* два symbolа профиля */
                    char low = (char)(p[1] | 0x20);
                    allowed_profile = (p[0] == '4' && (low == '2' || low == 'd' || low == 'f')) ||
                                      (p[0] == '6' && (low == '4' || low == '6' || low == '8' || low == '9'));
                }
                if (!codec_end || !h264 || h264 >= codec_end || !allowed_profile)
                    rate = 0;
            }
        } else if (!strncmp(line, "#EXT-X-MAP:URI=\"", 16)) {
            const char *close = memchr(line + 16, '"', length - 16);
            if (fmp4 || source->count || !close || (size_t)(close - line - 16) >= sizeof(value) ||
                close + 1 != line + length)
                return false;
            size_t bytes = (size_t)(close - line - 16);
            memcpy(value, line + 16, bytes);
            value[bytes] = 0;
            if (resolve_page_link(playlist->effective_url, value, source->urls[source->count], sizeof(value)))
                return false;
            ++source->count;
            fmp4 = true;
        } else if (!strncmp(line, "#EXTINF:", 8)) {
            media_uri = true;
        } else if (!strncmp(line, "#EXT-X-ENDLIST", 14)) {
            endlist = true;
        } else if (!strncmp(line, "#EXT-X-BYTERANGE", 16) ||
                   !strncmp(line, "#EXT-X-DISCONTINUITY", 20) ||
                   (!strncmp(line, "#EXT-X-KEY:", 11) && strncmp(line + 11, "METHOD=NONE", 11))) {
            return false;
        } else if (line[0] != '#') {
            if (length >= sizeof(value))
                return false;
            memcpy(value, line, length);
            value[length] = 0;
            if (rate && (!best_rate || (best_rate > PREFERRED_RATE_LIMIT && rate < best_rate) ||
                         (rate <= PREFERRED_RATE_LIMIT && rate > best_rate))) {
                if (resolve_page_link(playlist->effective_url, value, variant, sizeof(value)))
                    return false;
                best_rate = rate;
            } else if (media_uri) {
                if (source->count == HLS_FILES ||
                    resolve_page_link(playlist->effective_url, value, source->urls[source->count], sizeof(value)))
                    return false;
                ++source->count;
            }
            media_uri = false;
            rate = 0;
        }
        line = next;
    }
    return (*variant && !source->count) || (endlist && source->count > (fmp4 ? 1u : 0u));
}

static int read_segment(void *opaque, uint8_t *buffer, int count)
{
    struct hls_source *source = opaque;
    if (source->failed)
        return AVERROR(EIO);
    if (source->read_offset == source->resource.size) {
        free_page(&source->resource);
        source->read_offset = 0;
        if (source->next == source->count)
            return AVERROR_EOF;
        char error[256];
        if (time(NULL) - source->started > 120 ||
            fetch_page(source->urls[source->next++], source->ca_file, &source->resource, error, sizeof(error)) ||
            source->resource.status != 200 || !source->resource.size ||
            source->resource.size > HLS_CACHE - source->transferred) {
            source->failed = true;
            return AVERROR(EIO);
        }
        source->transferred += source->resource.size;
        if (source->progress)
            atomic_store_explicit(source->progress, source->transferred, memory_order_relaxed);
    }
    size_t remaining = source->resource.size - source->read_offset;
    size_t bytes = remaining < (size_t)count ? remaining : (size_t)count;
    memcpy(buffer, source->resource.body + source->read_offset, bytes);
    source->read_offset += bytes;
    return (int)bytes;
}

static int write_mp4(void *opaque, const uint8_t *buffer, int count)
{
    FILE *file = opaque;
    long position = ftell(file);
    if (position < 0 || count > HLS_CACHE - position)
        return AVERROR(EFBIG);
    return fwrite(buffer, 1, (size_t)count, file) == (size_t)count ? count : AVERROR(EIO);
}

static int64_t seek_mp4(void *opaque, int64_t offset, int whence)
{
    FILE *file = opaque;
    if ((whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) ||
        offset < -HLS_CACHE || offset > HLS_CACHE || fseek(file, (long)offset, whence))
        return AVERROR(EIO);
    return ftell(file);
}

static void close_io(AVIOContext **io)
{
    if (*io)
        av_freep(&(*io)->buffer);
    avio_context_free(io);
}

static bool remux(struct hls_source *source, FILE *file, char *error, size_t error_size)
{
    AVFormatContext *input = avformat_alloc_context();
    AVFormatContext *output = NULL;
    AVIOContext *reader = NULL, *writer = NULL;
    AVPacket *packet = NULL;
    bool okay = false;
    int status = AVERROR(ENOMEM);
    uint8_t *buffer = av_malloc(IO_BYTES);
    if (buffer)
        reader = avio_alloc_context(buffer, IO_BYTES, 0, source, read_segment, NULL, NULL);
    if (!reader)
        av_free(buffer);
    if (!input || !reader)
        goto done;
    input->pb = reader;
    input->flags |= AVFMT_FLAG_CUSTOM_IO;
    input->probesize = 512 * 1024;
    input->max_analyze_duration = 2 * AV_TIME_BASE;
    status = avformat_open_input(&input, NULL, NULL, NULL);
    if (status < 0)
        goto done;
    status = avformat_find_stream_info(input, NULL);
    if (status < 0)
        goto done;
    int video = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int audio = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, video, NULL, 0);
    const AVCodecParameters *vp = video >= 0 ? input->streams[video]->codecpar : NULL;
    /* Test71: ffmpeg-декдер принимает High profile, так что Baseline больше не
     * единственно возможный; границы размера оставлены как у h264bsd-пути. */
    bool profile_ok = vp && (vp->profile == AV_PROFILE_UNKNOWN ||
                             vp->profile == AV_PROFILE_H264_BASELINE ||
                             vp->profile == AV_PROFILE_H264_CONSTRAINED_BASELINE ||
                             vp->profile == AV_PROFILE_H264_MAIN ||
                             vp->profile == AV_PROFILE_H264_HIGH ||
                             vp->profile == AV_PROFILE_H264_HIGH_10 ||
                             (vp->extradata_size >= 4 && vp->extradata[1] >= 0x42 &&
                              vp->extradata[1] <= 0x6f));
    if (!vp || vp->codec_id != AV_CODEC_ID_H264 || !profile_ok ||
        vp->width < 1 || vp->height < 1 || vp->width > 1280 || vp->height > 720) {
        snprintf(error, error_size, "HLS needs H.264 Baseline/Main/High up to 1280 x 720.");
        goto done;
    }
    if (audio >= 0) {
        const AVCodecParameters *ap = input->streams[audio]->codecpar;
        if (ap->codec_id != AV_CODEC_ID_AAC || ap->sample_rate != 48000 || ap->ch_layout.nb_channels > 2)
            audio = -1;
    }
    status = avformat_alloc_output_context2(&output, NULL, "mp4", NULL);
    if (status < 0)
        goto done;
    int input_indices[2] = {video, audio};
    for (unsigned i = 0; i < 2 && input_indices[i] >= 0; ++i) {
        AVStream *stream = avformat_new_stream(output, NULL);
        AVStream *original = input->streams[input_indices[i]];
        if (!stream) {
            status = AVERROR(ENOMEM);
            goto done;
        }
        status = avcodec_parameters_copy(stream->codecpar, original->codecpar);
        if (status < 0)
            goto done;
        stream->codecpar->codec_tag = 0;
        stream->time_base = original->time_base;
    }
    status = AVERROR(ENOMEM);
    buffer = av_malloc(IO_BYTES);
    if (buffer)
        writer = avio_alloc_context(buffer, IO_BYTES, 1, file, NULL, write_mp4, seek_mp4);
    if (!writer) {
        av_free(buffer);
        goto done;
    }
    output->pb = writer;
    output->flags |= AVFMT_FLAG_CUSTOM_IO;
    packet = av_packet_alloc();
    if (!packet)
        goto done;
    status = avformat_write_header(output, NULL);
    if (status < 0)
        goto done;
    unsigned packets = 0;
    while ((status = av_read_frame(input, packet)) >= 0) {
        int destination = packet->stream_index == video ? 0 : packet->stream_index == audio ? 1 : -1;
        if (++packets > HLS_PACKETS) {
            status = AVERROR(EFBIG);
        } else if (destination >= 0) {
            av_packet_rescale_ts(packet, input->streams[packet->stream_index]->time_base,
                                 output->streams[destination]->time_base);
            packet->stream_index = destination;
            packet->pos = -1;
            status = av_interleaved_write_frame(output, packet);
        }
        av_packet_unref(packet);
        if (status < 0)
            goto done;
    }
    if (status != AVERROR_EOF || reader->error || source->failed || source->next != source->count) {
        if (reader->error || source->failed)
            status = AVERROR(EIO);
        goto done;
    }
    status = av_write_trailer(output);
    okay = status >= 0 && !writer->error && !fflush(file);
done:
    if (!okay && !error[0]) {
        char detail[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(status, detail, sizeof(detail));
        snprintf(error, error_size, "HLS conversion failed: %s", detail);
    }
    av_packet_free(&packet);
    avformat_close_input(&input);
    close_io(&reader);
    if (output)
        avformat_free_context(output);
    close_io(&writer);
    return okay;
}

bool browser_hls_to_mp4(const struct page *playlist, const char *ca_file,
                        FILE *output, atomic_size_t *progress, char *error, size_t error_size)
{
    error[0] = 0;
    struct hls_source *source = calloc(1, sizeof(*source));
    if (!source) {
        snprintf(error, error_size, "Out of memory opening HLS.");
        return false;
    }
    source->ca_file = ca_file;
    source->progress = progress;
    source->started = time(NULL);
    char variant[BROWSER_URL_BYTES] = {0};
    bool okay = parse_playlist(playlist, source, variant);
    if (okay && variant[0]) {
        struct page child;
        okay = !fetch_page(variant, ca_file, &child, error, error_size);
        if (okay) {
            variant[0] = 0;
            okay = child.status == 200 && parse_playlist(&child, source, variant) && !variant[0];
            free_page(&child);
        }
    }
    if (okay)
        okay = remux(source, output, error, error_size);
    else if (!error[0])
        snprintf(error, error_size, "Unsupported HLS playlist. Use unencrypted video on demand.");
    free_page(&source->resource);
    free(source);
    return okay;
}
