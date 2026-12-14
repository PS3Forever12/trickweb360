#include "video_mp4.h"
#include "video_range.h"
#ifdef XB360_AAC
#include "aac_decode.h"
#include "audio_wav.h"
#endif

#include <stdbool.h>
#include <errno.h>
#ifdef __XSDK__
#include "xsdk/log.h"
#include "xsdk/present.h"
#endif
#include <time.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>

#if defined(__powerpc__)
#include "xsdk/thread.h"
#endif
#include <stdlib.h>
#include <string.h>

#include "h264bsd_decoder.h"
#define MINIMP4_IMPLEMENTATION
#include "minimp4.h"

enum decode_state { DECODE_PENDING, DECODE_READY, DECODE_ENDED };

enum { SAMPLE_LIMIT = 256 * 1024, FRAME_LIMIT = 18000 };

struct browser_video {
#ifdef __XSDK__
    atomic_uint decode_us;
    unsigned displayed, dropped, pending_drops, last_revision, pending_revision;
    unsigned expected_flip, system_frames, render_count, render_cost, width, height;
    uint64_t render_total, displayed_pts, pending_pts, last_report;
    bool awaiting_flip;
#endif
    atomic_uint feed_us, h264_us, yuv_us, alloc_us, pictures;
    MP4D_demux_t mp4;
    storage_t decoder;
    char *data;
    FILE *file;
    struct video_range *range;
    size_t file_offset;
    char cache_path[64];
    size_t size;
    unsigned track, index, nal_length;
    unsigned frame_delay, display_delay;
    unsigned catchup_target;
    uint64_t last_seek;
    bool recovering, resync_pending;
#ifdef XB360_AAC
    uint64_t first_pts_ms, queued_pts_ms;
    uint64_t clock_time, clock_offset;
    bool use_timestamps, valid_timestamps;
#endif
    struct browser_image queued;
    pthread_t worker;
    sem_t request;
    atomic_int state;
    atomic_bool stopping;
    bool request_initialized, worker_started;
    unsigned char *sample, *packet;
    uint64_t next_frame;
    bool indexed, initialized, paused;
#ifdef XB360_AAC
    char *pcm;
    size_t pcm_bytes;
    bool audio_started;
#endif
};

static int read_mp4(int64_t offset, void *out, size_t count, void *opaque)
{
    struct browser_video *video = opaque;
    if (offset < 0 || (uint64_t)offset > video->size ||
        count > video->size - (size_t)offset)
        return 1;
    if (video->range)
        return video_range_read(video->range, (size_t)offset, out, count);
    if (video->file) {
        if (video->file_offset != (size_t)offset && fseek(video->file, (long)offset, SEEK_SET) != 0)
            return 1;
        size_t read = fread(out, 1, count, video->file);
        video->file_offset = (size_t)offset + read;
        return read == count ? 0 : 1;
    }
    memcpy(out, video->data + (size_t)offset, count);
    return 0;
}

static uint64_t timestamp_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

#ifdef XB360_VIDEO_GPU_YUV
/* The video image owns this backing allocation through the usual image swap. */
struct yuv_storage {
    bool full_range, bt709;
    uint8_t planes[];
};

struct browser_yuv_frame browser_video_yuv_frame(const struct browser_image *image)
{
    const struct yuv_storage *storage = (const void *)image->pixels;
    unsigned w = image->width, h = image->height;
    unsigned cw = (w + 1) / 2, ch = (h + 1) / 2;
    const uint8_t *y = storage->planes;
    const uint8_t *u = y + w * h;
    return (struct browser_yuv_frame){y, u, u + cw * ch, w, cw, cw, w, h,
                                     storage->full_range, storage->bt709};
}
#else
static unsigned color_component(int value)
{
    value >>= 8;
    if (value < 0)
        return 0;
    return value > 255 ? 255u : (unsigned)value;
}

#endif

static bool copy_picture(struct browser_video *video, struct browser_image *image, const unsigned char *data)
{
    unsigned stride = h264bsdPicWidth(&video->decoder) * 16;
    unsigned rows = h264bsdPicHeight(&video->decoder) * 16;
    unsigned cropped, x, y, width, height;
    h264bsdCroppingParams(&video->decoder, &cropped, &x, &width, &y, &height);
    if (!cropped) {
        x = y = 0;
        width = stride;
        height = rows;
    }
    if (!stride || !rows || stride > 1280 || rows > 720 ||
        !width || !height || x > stride || y > rows || width > stride - x || height > rows - y)
        return false;

    if (!image->pixels || width != image->width || height != image->height) {
        uint64_t start = timestamp_us();
#ifdef XB360_VIDEO_GPU_YUV
        uint32_t *pixels = malloc(sizeof(struct yuv_storage) + (size_t)width * height +
                                  2u * ((width + 1) / 2) * ((height + 1) / 2));
#else
        uint32_t *pixels = malloc((size_t)width * height * sizeof(*pixels));
#endif
        if (!pixels)
            return false;
        browser_image_release(image);
        image->pixels = pixels;
        image->width = image->source_width = width;
        image->height = image->source_height = height;
        browser_image_new_generation(image);
        atomic_fetch_add(&video->alloc_us, (unsigned)(timestamp_us() - start));
    }
    size_t y_size = (size_t)stride * rows;
    const unsigned char *u = data + y_size;
    const unsigned char *v = u + y_size / 4;
    bool full_range = h264bsdVideoRange(&video->decoder) != 0;
    unsigned matrix = h264bsdMatrixCoefficients(&video->decoder);
    bool bt709 = matrix == 1 || (matrix == 2 && height > 576);
#ifdef XB360_VIDEO_GPU_YUV
    struct yuv_storage *storage = (void *)image->pixels;
    storage->full_range = full_range;
    storage->bt709 = bt709;
    unsigned cw = (width + 1) / 2, ch = (height + 1) / 2;
    uint8_t *dst_y = storage->planes;
    uint8_t *dst_u = dst_y + width * height;
    uint8_t *dst_v = dst_u + cw * ch;
    for (unsigned row = 0; row < height; ++row)
        memcpy(dst_y + row * width, data + (y + row) * stride + x, width);
    for (unsigned row = 0; row < ch; ++row) {
        size_t offset = (y / 2 + row) * (stride / 2) + x / 2;
        memcpy(dst_u + row * cw, u + offset, cw);
        memcpy(dst_v + row * cw, v + offset, cw);
    }
#else
    uint64_t start = timestamp_us();
    int y_scale = full_range ? 256 : 298, y_black = full_range ? 0 : 16;
    int red_cr = bt709 ? (full_range ? 403 : 459) : (full_range ? 359 : 409);
    int green_cb = bt709 ? (full_range ? 48 : 55) : (full_range ? 88 : 100);
    int green_cr = bt709 ? (full_range ? 120 : 136) : (full_range ? 183 : 208);
    int blue_cb = bt709 ? (full_range ? 475 : 541) : (full_range ? 454 : 516);
    for (unsigned row = 0; row < height; ++row) {
        size_t y_offset = (size_t)(y + row) * stride + x;
        size_t uv_offset = (size_t)((y + row) / 2) * (stride / 2);
        for (unsigned col = 0; col < width; ++col) {
            unsigned uv = uv_offset + (x + col) / 2;
            int luma = y_scale * ((int)data[y_offset + col] - y_black) + 128;
            int cb = (int)u[uv] - 128, cr = (int)v[uv] - 128;
            unsigned r = color_component(luma + red_cr * cr);
            unsigned g = color_component(luma - green_cb * cb - green_cr * cr);
            unsigned b = color_component(luma + blue_cb * cb);
            image->pixels[(size_t)row * width + col] = 0xff000000u | r << 16 | g << 8 | b;
        }
    }
    atomic_fetch_add(&video->yuv_us, (unsigned)(timestamp_us() - start));
#endif
    ++image->revision;
    return true;
}

static bool feed(struct browser_video *video, size_t bytes, struct browser_image *image)
{
    size_t at = 0;
    unsigned stalled = 0;
    while (at < bytes) {
        u32 consumed = 0;
        uint64_t start = timestamp_us();
        u32 status = h264bsdDecode(&video->decoder, video->sample + at, (u32)(bytes - at),
                                   video->index, &consumed);
        atomic_fetch_add(&video->h264_us, (unsigned)(timestamp_us() - start));
        if (consumed > bytes - at || status >= H264BSD_ERROR)
            return false;
        if (status == H264BSD_PIC_RDY) {
            u32 id, key, errors;
            const unsigned char *picture = h264bsdNextOutputPicture(&video->decoder, &id, &key, &errors);
            if (picture)
                atomic_fetch_add(&video->pictures, 1);
            if (picture && image && !copy_picture(video, image, picture))
                return false;
        }
        if (!consumed && ++stalled > 4)
            return false;
        if (consumed)
            stalled = 0;
        at += consumed;
    }
    return true;
}

static bool load_parameters(struct browser_video *video, struct browser_image *image, bool sps)
{
    for (int i = 0; i < 16; ++i) {
        int bytes = 0;
        const void *packet = sps ? MP4D_read_sps(&video->mp4, video->track, i, &bytes) :
                                  MP4D_read_pps(&video->mp4, video->track, i, &bytes);
        if (!packet)
            return i != 0;
        if (bytes <= 0 || bytes > 8192)
            return false;
        memcpy(video->sample, "\0\0\0\1", 4);
        memcpy(video->sample + 4, packet, (size_t)bytes);
        if (!feed(video, (size_t)bytes + 4, image))
            return false;
    }
    return false;
}

static bool decode_sample_data(struct browser_video *video, struct browser_image *image)
{
    const MP4D_track_t *track = &video->mp4.track[video->track];
    if (video->index >= track->sample_count)
        return false;
    unsigned bytes = 0, dts = 0, pts = 0, duration = 0;
    MP4D_file_offset_t offset = MP4D_frame_offset(&video->mp4, video->track, video->index,
                                                 &bytes, &dts, &pts, &duration, NULL);
    if (!bytes || bytes > SAMPLE_LIMIT || offset > video->size || bytes > video->size - offset)
        return false;
    const unsigned char *packet;
    if (video->file || video->range) {
        if (read_mp4(offset, video->packet, bytes, video))
            return false;
        packet = video->packet;
    } else {
        packet = (const unsigned char *)video->data + offset;
    }
    uint64_t feed_start = timestamp_us();
    size_t in = 0, out = 0;
    unsigned nals = 0;
    while (in < bytes) {
        unsigned length = 0;
        if (bytes - in < video->nal_length || ++nals > 128)
            return false;
        for (unsigned i = 0; i < video->nal_length; ++i)
            length = length * 256u + packet[in++];
        if (!length || length > bytes - in || out > SAMPLE_LIMIT - 4 || length > SAMPLE_LIMIT - out - 4)
            return false;
        memcpy(video->sample + out, "\0\0\0\1", 4);
        memcpy(video->sample + out + 4, packet + in, length);
        in += length;
        out += 4 + length;
    }
    atomic_fetch_add(&video->feed_us, (unsigned)(timestamp_us() - feed_start));
#ifdef XB360_AAC
    uint64_t timestamp = (uint64_t)pts * 1000 / track->timescale;
    if (!video->index) {
        video->first_pts_ms = timestamp;
        video->valid_timestamps = track->timestamp_count >= track->sample_count;
    } else if (timestamp <= video->queued_pts_ms + video->first_pts_ms) {
        video->valid_timestamps = false;
    }
    video->queued_pts_ms = timestamp >= video->first_pts_ms ? timestamp - video->first_pts_ms : 0;
#endif
    uint64_t milliseconds = duration ? (uint64_t)duration * 1000 / track->timescale : 40;
    video->frame_delay = milliseconds < 33 ? 33 : milliseconds > 1000 ? 1000 : (unsigned)milliseconds;
    bool okay = feed(video, out, image);
    ++video->index;
    return okay;
}

#ifdef __XSDK__
static void report_video(struct browser_video *v)
{
    unsigned decoded = atomic_load(&v->pictures);
    unsigned n = decoded;
    if (n)
        xsdk_log_write("decode_breakdown: feed_us=%u h264_us=%u yuv_us=%u alloc_us=%u h264_flags=-O2,-DNDEBUG",
                       atomic_load(&v->feed_us)/n, atomic_load(&v->h264_us)/n,
                       atomic_load(&v->yuv_us)/n, atomic_load(&v->alloc_us)/n);
    xsdk_log_write("video: decoded=%u displayed=%u dropped=%u avg_decode_us=%llu avg_render_us=%llu resolution=%ux%u",
        decoded, v->displayed, v->dropped,
        (unsigned long long)(decoded ? atomic_load(&v->decode_us) / decoded : 0),
        (unsigned long long)(v->render_count ? v->render_total / v->render_count : 0),
        v->width, v->height);
}

void browser_video_check_flip(struct browser_video *v)
{
    if (!v || !v->awaiting_flip)
        return;
    XsdkPresentStats stats;
    xsdk_present_stats(&stats);
    if ((int32_t)(stats.flips - v->expected_flip) < 0)
        return;
    v->awaiting_flip = false;
    v->dropped += v->pending_drops;
    v->pending_drops = 0;
    if (stats.system_frames != v->system_frames)
        return;
    if (v->last_revision == v->pending_revision)
        return;
    v->last_revision = v->pending_revision;
    ++v->displayed;
    ++v->render_count;
    v->render_total += v->render_cost;
    uint64_t now = timestamp_us();
    if (now - v->last_report >= 1000000) {
        report_video(v);
#ifdef XB360_AAC
        struct browser_pcm_position audio;
        if (browser_pcm_clock(v, &audio) && !audio.finished)
            xsdk_log_write("audio: blocks=%u audible_samples=%llu assumed_latency=1024 (fixed, Xbox 360) av: delta_ms=%d",
                           audio.blocks, (unsigned long long)audio.audible_samples,
                           (int)v->pending_pts - (int)audio.milliseconds);
#endif
        v->last_report = now;
    }
}

void browser_video_queue_flip(struct browser_video *v, const struct browser_image *image, unsigned render_us)
{
    XsdkPresentStats stats;
    xsdk_present_stats(&stats);
    v->expected_flip = stats.flips + 1; /* Two front buffers: begin waited for the previous flip. */
    v->system_frames = stats.system_frames;
    v->pending_revision = image->revision;
    v->pending_pts = v->displayed_pts;
    v->render_cost = render_us;
    v->width = image->width;
    v->height = image->height;
    v->awaiting_flip = true;
}
#endif

static bool decode_sample(struct browser_video *v, struct browser_image *image)
{
#ifdef __XSDK__
    uint64_t start = timestamp_us();
#endif
    bool ok = decode_sample_data(v, image);
#ifdef __XSDK__
    atomic_fetch_add(&v->decode_us, (unsigned)(timestamp_us() - start));
#endif
    return ok;
}

#ifdef XB360_AAC
static void decode_audio(struct browser_video *video)
{
    enum { PCM_LIMIT = 12 * 1024 * 1024, AAC_PACKET_LIMIT = 8192 };
    if (video->range)
        return;
    for (unsigned i = 0; i < video->mp4.track_count; ++i) {
        const MP4D_track_t *track = &video->mp4.track[i];
        if (track->sample_entry != 0x6d703461u || !track->sample_count ||
            track->sample_count > PCM_LIMIT / 4096)
            continue;
        struct aac_decoder *decoder = aac_open(track->dsi, track->dsi_bytes);
        if (!decoder)
            continue;

        size_t capacity = (size_t)track->sample_count * 4096;
        char *pcm = malloc(capacity);
        size_t written = 0;
        bool okay = pcm != NULL;
        for (unsigned j = 0; okay && j < track->sample_count; ++j) {
            unsigned bytes = 0, dts, pts, duration;
            MP4D_file_offset_t offset = MP4D_frame_offset(&video->mp4, i, j, &bytes, &dts, &pts, &duration, NULL);
            if (!bytes || bytes > AAC_PACKET_LIMIT || read_mp4(offset, video->sample, bytes, video)) {
                okay = false;
                break;
            }
            int decoded = aac_decode(decoder, video->sample, bytes,
                                     (unsigned char *)pcm + written, capacity - written);
            if (decoded < 0)
                okay = false;
            else
                written += (unsigned)decoded;
        }
        aac_close(decoder);
        if (okay && written) {
            video->pcm = pcm;
            video->pcm_bytes = written;
            return;
        }
        free(pcm);
    }
}
#endif

bool browser_video_range_progress(const struct browser_video *video, size_t *received, size_t *total)
{
    if (!video || !video->range)
        return false;
    *received = video_range_received(video->range);
    *total = video_range_size(video->range);
    return true;
}

bool browser_video_has_audio(const struct browser_video *video)
{
#ifdef XB360_AAC
    return video && video->pcm_bytes != 0;
#else
    (void)video;
    return false;
#endif
}

#ifdef XB360_AAC
static bool is_idr_sample(struct browser_video *v, unsigned index)
{
    unsigned bytes;
    MP4D_file_offset_t offset = MP4D_frame_offset(&v->mp4, v->track, index, &bytes, NULL, NULL, NULL, NULL);
    if (!bytes || bytes > SAMPLE_LIMIT || read_mp4(offset, v->sample, bytes, v))
        return false;
    for (unsigned pos = 0; bytes - pos >= v->nal_length;) {
        unsigned length = 0;
        for (unsigned i = 0; i < v->nal_length; ++i)
            length = (length << 8) | v->sample[pos++];
        if (!length || length > bytes - pos)
            break;
        if ((v->sample[pos] & 31) == 5)
            return true;
        pos += length;
    }
    return false;
}

/* Seek only while the decoder worker is waiting for its next request. */
static bool request_catchup(struct browser_video *v, uint64_t target_ms, uint64_t now)
{
    const MP4D_track_t *t = &v->mp4.track[v->track];
    unsigned target = v->index;
    if (target >= t->sample_count)
        return false;
    while (target + 1 < t->sample_count) {
        unsigned pts = target < t->comp_timestamp_count ? t->comp_timestamp[target] : t->timestamp[target];
        if ((uint64_t)pts * 1000 / t->timescale >= v->first_pts_ms + target_ms)
            break;
        ++target;
    }
    unsigned first = v->index;
    unsigned key = MP4D_nearest_sync_frame(&v->mp4, v->track, target);
    if (key > first && is_idr_sample(v, key))
        v->index = key;
    v->catchup_target = target;
    v->last_seek = now;
    v->recovering = true;
#ifdef __XSDK__
    v->pending_drops += target - first + 1;
    xsdk_log_write("video: seek_ahead index=%u count=%u", v->index, target - first + 1);
#endif
    atomic_store_explicit(&v->state, DECODE_PENDING, memory_order_release);
    sem_post(&v->request);
    return true;
}
#endif

static void *decode_worker(void *context)
{
    struct browser_video *video = context;
#if defined(__powerpc__)
    xsdk_thread_move(2);
#endif
    for (;;) {
        int status;
        do {
            status = sem_wait(&video->request);
        } while (status && errno == EINTR);
        if (status || atomic_load_explicit(&video->stopping, memory_order_acquire))
            break;
        if (atomic_load_explicit(&video->state, memory_order_acquire) != DECODE_PENDING)
            break;
        while (video->index < video->catchup_target) {
            if (atomic_load(&video->stopping) || !decode_sample(video, NULL))
                goto ended;
        }
        if (!decode_sample(video, &video->queued))
            break;
        atomic_store_explicit(&video->state, DECODE_READY, memory_order_release);
    }
ended:
    atomic_store_explicit(&video->state, DECODE_ENDED, memory_order_release);
    return NULL;
}

static bool start_decoder(struct browser_video *video)
{
    video->display_delay = video->frame_delay;
    atomic_init(&video->state, DECODE_PENDING);
    atomic_init(&video->stopping, false);
    if (sem_init(&video->request, 0, 1) != 0)
        return false;
    video->request_initialized = true;
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0)
        return false;
    video->worker_started = pthread_attr_setstacksize(&attributes, 128 * 1024) == 0 &&
                            pthread_create(&video->worker, &attributes, decode_worker, video) == 0;
    pthread_attr_destroy(&attributes);
    return video->worker_started;
}

void browser_video_close(struct browser_video *video)
{
    if (!video)
        return;
    if (video->worker_started) {
        atomic_store_explicit(&video->stopping, true, memory_order_release);
        sem_post(&video->request);
        pthread_join(video->worker, NULL);
    }
#ifdef __XSDK__
    browser_video_check_flip(video);
    if (video->displayed || video->awaiting_flip)
        report_video(video);
#endif
    if (video->request_initialized)
        sem_destroy(&video->request);
    browser_image_release(&video->queued);
    if (video->initialized)
        h264bsdShutdown(&video->decoder);
    if (video->indexed)
        MP4D_close(&video->mp4);
    if (video->file) {
        fclose(video->file);
        if (video->cache_path[0])
            remove(video->cache_path);
    }
    video_range_close(video->range);
#ifdef XB360_AAC
    browser_pcm_stop(video);
    free(video->pcm);
#endif
    free(video->packet);
    free(video->sample);
    free(video->data);
    free(video);
}

static struct browser_video *open_video(char *data, FILE *file, const char *path,
                                        struct video_range *range, size_t size,
                                        struct browser_image *image)
{
    if (size < 16 || (!data && !file && !range) || (path && strlen(path) >= 64))
        return NULL;
    struct browser_video *video = calloc(1, sizeof(*video));
    if (!video)
        return NULL;
    video->data = data;
    video->file = file;
    video->range = range;
    video->size = size;
    if (path)
        strcpy(video->cache_path, path);
    if (file && fseek(file, 0, SEEK_SET) != 0)
        goto fail;
    unsigned char header[8];
    if (read_mp4(0, header, sizeof(header), video) || memcmp(header + 4, "ftyp", 4))
        goto fail;
    video->indexed = MP4D_open(&video->mp4, read_mp4, video, size) != 0;
    if (!video->indexed)
        goto fail;
    video->track = video->mp4.track_count;
    uint64_t smallest_area = UINT64_MAX;
    bool best_fits = false;
    unsigned video_tracks = 0;
    for (unsigned i = 0; i < video->mp4.track_count; ++i) {
        const MP4D_track_t *track = &video->mp4.track[i];
        if (track->handler_type == 0x76696465u) /* vide */
            ++video_tracks;
        if (track->object_type_indication != MP4_OBJECT_TYPE_AVC ||
            track->CodecDescription.avc1.AVCProfileIndication != 66 ||
            track->CodecDescription.avc1.lengthSizeMinusOne == 2 ||
            !track->timescale || !track->sample_count || track->sample_count > FRAME_LIMIT)
            continue;
        unsigned width = track->SampleDescription.video.width;
        unsigned height = track->SampleDescription.video.height;
        bool fits = width && height && width <= 640 && height <= 360;
        uint64_t area = width && height ? (uint64_t)width * height : UINT64_MAX;
        if (video->track == video->mp4.track_count || (fits && !best_fits) ||
            (fits == best_fits && area < smallest_area)) {
            video->track = i;
            best_fits = fits;
            smallest_area = area;
        }
    }
    if (video->track == video->mp4.track_count)
        goto fail;
    video->nal_length = video->mp4.track[video->track].CodecDescription.avc1.lengthSizeMinusOne + 1;
    if (video->nal_length == 3)
        goto fail;
    video->sample = malloc(SAMPLE_LIMIT);
    if (file || range)
        video->packet = malloc(SAMPLE_LIMIT);
    if (!video->sample || ((file || range) && !video->packet) || h264bsdInit(&video->decoder, 1) != 0)
        goto fail;
    video->initialized = true;
    if (!load_parameters(video, image, true) || !load_parameters(video, image, false))
        goto fail;
    for (unsigned i = 0; i < 8 && !image->pixels; ++i)
        if (!decode_sample(video, image))
            goto fail;
#ifdef __XSDK__
    if (image->pixels) {
        xsdk_log_write("video: selected=%ux%u", image->width, image->height);
#ifdef XB360_VIDEO_GPU_YUV
        xsdk_log_write("video: yuv_path=gpu h264_output=planar planes=3 shader=yes");
#else
        xsdk_log_write("video: yuv_path=gpu_failed_cpu_fallback h264_output=planar planes=3 shader=no");
#endif
        if (video_tracks == 1)
            xsdk_log_write("video: single_track=%ux%u", image->width, image->height);
    }
#endif
#ifdef XB360_AAC
    if (image->pixels)
        decode_audio(video);
#endif
    if (!image->pixels || !start_decoder(video))
        goto fail;
    return video;

fail:
    video->data = NULL;
    video->file = NULL;
    video->range = NULL;
    browser_video_close(video);
    browser_image_release(image);
    return NULL;
}

struct browser_video *browser_video_open(char *data, size_t size, struct browser_image *image)
{
    return open_video(data, NULL, NULL, NULL, size, image);
}

struct browser_video *browser_video_open_file(FILE *file, const char *path, size_t size,
                                               struct browser_image *image)
{
    return open_video(NULL, file, path, NULL, size, image);
}

struct browser_video *browser_video_open_stream(struct video_range *range, struct browser_image *image)
{
    return range ? open_video(NULL, NULL, NULL, range, video_range_size(range), image) : NULL;
}

void browser_video_tick(struct browser_video *video, struct browser_image *image, uint64_t now)
{
    if (!video || video->paused || !now)
        return;
    if (!video->next_frame) {
#ifdef XB360_AAC
        if (video->pcm && !video->audio_started) {
            video->audio_started = browser_pcm_play(video->pcm, video->pcm_bytes, video) == WAV_STARTED;
            if (video->audio_started) {
                video->pcm = NULL;
                video->use_timestamps = true;
            }
            else {
                free(video->pcm);
                video->pcm = NULL;
                video->pcm_bytes = 0;
            }
        }
        browser_pcm_pause(video, false);
        video->clock_time = now;
#endif
        video->next_frame = now + video->display_delay;
        return;
    }
    if (atomic_load_explicit(&video->state, memory_order_acquire) != DECODE_READY)
        return;
#ifdef XB360_AAC
    if (video->use_timestamps && video->valid_timestamps) {
        struct browser_pcm_position audio;
        if (browser_pcm_clock(video, &audio) && !audio.finished) {
            video->clock_offset = audio.milliseconds;
            video->clock_time = now;
        }
        uint64_t playback = video->clock_offset + now - video->clock_time;
        if (playback < video->queued_pts_ms)
            return;
        uint64_t lag = playback - video->queued_pts_ms;
        if (video->recovering) {
            video->recovering = false;
            if (lag > 500) {
                /* Re-anchor the scheduler; preserve media PTS for A/V diagnostics. */
                video->clock_offset = playback;
                video->clock_time = now;
                video->next_frame = now;
                video->resync_pending = true;
#ifdef __XSDK__
                xsdk_log_write("video: resync");
#endif
            }
        } else if (lag > 300 && now - video->last_seek >= 500) {
            uint64_t target = video->resync_pending ? playback : playback - 100;
            video->resync_pending = false;
            if (request_catchup(video, target, now))
                return;
        } else if (lag <= 100) {
            video->resync_pending = false;
        }
    } else
#endif
    if (now < video->next_frame)
        return;

#if defined(__XSDK__) && defined(XB360_AAC)
    video->displayed_pts = video->queued_pts_ms;
#endif
    struct browser_image next = video->queued;
    video->queued = *image;
    if (next.width == image->width && next.height == image->height)
        next.generation = image->generation;
    next.revision = image->revision + 1;
    *image = next;

    video->display_delay = video->frame_delay;
    video->next_frame += video->display_delay;
    if (now >= video->next_frame)
        video->next_frame = now + video->display_delay;
    atomic_store_explicit(&video->state, DECODE_PENDING, memory_order_release);
    sem_post(&video->request);
}

void browser_video_pause(struct browser_video *video)
{
    if (video) {
        video->paused = !video->paused;
#ifdef XB360_AAC
        browser_pcm_pause(video, video->paused);
#endif
        video->next_frame = 0;
    }
}

void browser_video_suspend(struct browser_video *video)
{
    if (video) {
        video->next_frame = 0;
#ifdef XB360_AAC
        browser_pcm_pause(video, true);
#endif
    }
}
