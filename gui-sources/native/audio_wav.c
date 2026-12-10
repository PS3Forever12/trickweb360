#include "audio_wav.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "xsdk/audio.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

struct pcm_wave {
    const unsigned char *samples;
    size_t frames;
    unsigned rate;
    unsigned channels;
};

static struct {
    pthread_t thread;
    bool started;
    atomic_bool stop, paused, finished;
    atomic_uint blocks_consumed;
    const void *owner;
    char *buffer;
    struct pcm_wave pcm;
    const char *format;
} player;

static unsigned read_le16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static uint32_t read_le32(const unsigned char *p)
{
    return (uint32_t)read_le16(p) | (uint32_t)read_le16(p + 2) << 16;
}

static bool parse_pcm(const unsigned char *data, size_t size, struct pcm_wave *pcm)
{
    uint32_t riff_bytes = read_le32(data + 4);
    if (riff_bytes < 4 || riff_bytes > size - 8)
        return false;
    size = (size_t)riff_bytes + 8;
    const unsigned char *format = NULL, *samples = NULL;
    size_t sample_bytes = 0;
    for (size_t pos = 12; size - pos >= 8;) {
        const unsigned char *chunk = data + pos;
        size_t length = read_le32(chunk + 4);
        pos += 8;
        if (length > size - pos || (length & 1u) > size - pos - length)
            return false;
        if (!format && !memcmp(chunk, "fmt ", 4) && length >= 16)
            format = data + pos;
        else if (!samples && !memcmp(chunk, "data", 4)) {
            samples = data + pos;
            sample_bytes = length;
        }
        pos += length + (length & 1u);
    }

    if (!format || !samples || read_le16(format) != 1 || read_le16(format + 14) != 16)
        return false;
    unsigned channels = read_le16(format + 2);
    unsigned rate = read_le32(format + 4);
    if ((channels != 1 && channels != 2) || rate < 8000 || rate > 96000)
        return false;
    unsigned stride = channels * 2;
    if (read_le16(format + 12) != stride || sample_bytes < stride || sample_bytes % stride)
        return false;
    *pcm = (struct pcm_wave){samples, sample_bytes / stride, rate, channels};
    return true;
}

static float sample_at(const unsigned char *sample)
{
    int value = (int)read_le16(sample);
    if (value >= 32768)
        value -= 65536;
    return (float)value * (1.0f / 32768.0f);
}

static void *play_pcm(void *unused)
{
    (void)unused;
    struct pcm_wave pcm = player.pcm;
    size_t index = 0;
    unsigned phase = 0;
    uint32_t queued = 0;
    NTSTATUS status = STATUS_SUCCESS;
    XsdkAudioStats stats = {0};

    while (index < pcm.frames && !atomic_load(&player.stop)) {
        if (atomic_load(&player.paused)) {
            xsdk_audio_stats(&stats);
            atomic_store(&player.blocks_consumed, stats.played);
            xsdk_thread_sleep(4);
            continue;
        }
        float *frame;
        status = xsdk_audio_next_frame(250, &frame);
        if (status != STATUS_SUCCESS)
            break;

        memset(frame, 0, XSDK_AUDIO_FRAME_FLOATS * sizeof(*frame));
        for (size_t slot = 0; slot < XSDK_AUDIO_FRAME_SAMPLES && index < pcm.frames; ++slot) {
            const unsigned char *sample = pcm.samples + index * pcm.channels * 2;
            float left = sample_at(sample);
            frame[XSDK_AUDIO_FRONT_LEFT * XSDK_AUDIO_FRAME_SAMPLES + slot] = left;
            frame[XSDK_AUDIO_FRONT_RIGHT * XSDK_AUDIO_FRAME_SAMPLES + slot] =
                pcm.channels == 2 ? sample_at(sample + 2) : left;
            phase += pcm.rate;
            index += phase / XSDK_AUDIO_RATE_HZ;
            phase %= XSDK_AUDIO_RATE_HZ;
        }
        xsdk_audio_queue_frame();
        ++queued;
        xsdk_audio_stats(&stats);
        atomic_store(&player.blocks_consumed, stats.played);
    }

    xsdk_audio_stats(&stats);
    for (unsigned wait = 0; status == STATUS_SUCCESS && stats.played < queued &&
                            wait < 250 && !atomic_load(&player.stop); wait += 5) {
        xsdk_thread_sleep(5);
        xsdk_audio_stats(&stats);
        atomic_store(&player.blocks_consumed, stats.played);
    }
    if (queued && !atomic_load(&player.stop))
        xsdk_thread_sleep(6);
    atomic_store(&player.blocks_consumed, stats.played);
    atomic_store(&player.finished, true);
    xsdk_audio_close();
    xsdk_log_write("%s: queued %u, played %u, status 0x%08X",
                   player.format, (unsigned)queued, (unsigned)stats.played, (unsigned)status);
    free(player.buffer);
    return NULL;
}

void browser_wav_stop(void)
{
    if (player.started) {
        atomic_store(&player.stop, true);
        pthread_join(player.thread, NULL);
        player.started = false;
    }
}

static enum wav_result start_pcm(char *buffer, struct pcm_wave pcm, const char *format)
{
    browser_wav_stop();
    if (xsdk_audio_open(0) != STATUS_SUCCESS)
        return WAV_START_FAILED;
    player.buffer = buffer;
    player.pcm = pcm;
    player.format = format;
    player.owner = NULL;
    atomic_store(&player.paused, false);
    atomic_store(&player.stop, false);
    atomic_store(&player.blocks_consumed, 0);
    atomic_store(&player.finished, false);
    if (pthread_create(&player.thread, NULL, play_pcm, NULL) != 0) {
        xsdk_audio_close();
        return WAV_START_FAILED;
    }

    player.started = true;
    return WAV_STARTED;
}

enum wav_result browser_pcm_play(char *buffer, size_t bytes, const void *owner)
{
    if (!buffer || bytes < 4 || bytes % 4)
        return WAV_UNSUPPORTED;
    struct pcm_wave pcm = {(const unsigned char *)buffer, bytes / 4, XSDK_AUDIO_RATE_HZ, 2};
    enum wav_result started = start_pcm(buffer, pcm, "MP4 AAC");
    if (started == WAV_STARTED)
        player.owner = owner;
    return started;
}

bool browser_pcm_clock(const void *owner, struct browser_pcm_position *position)
{
    if (!player.started || player.owner != owner)
        return false;
    enum { ASSUMED_LATENCY_SAMPLES = 1024 };
    position->finished = atomic_load(&player.finished);
    position->blocks = atomic_load(&player.blocks_consumed);
    uint64_t consumed = (uint64_t)position->blocks * XSDK_AUDIO_FRAME_SAMPLES;
    position->audible_samples = consumed > ASSUMED_LATENCY_SAMPLES ? consumed - ASSUMED_LATENCY_SAMPLES : 0;
    position->milliseconds = position->audible_samples * 1000 / XSDK_AUDIO_RATE_HZ;
    return true;
}

void browser_pcm_pause(const void *owner, bool paused)
{
    if (player.started && player.owner == owner)
        atomic_store(&player.paused, paused);
}

void browser_pcm_stop(const void *owner)
{
    if (player.started && player.owner == owner)
        browser_wav_stop();
}

enum wav_result browser_wav_play(char *buffer, size_t length)
{
    if (length < 12 || memcmp(buffer, "RIFF", 4) || memcmp(buffer + 8, "WAVE", 4))
        return WAV_UNRECOGNIZED;
    struct pcm_wave pcm;
    if (!parse_pcm((const unsigned char *)buffer, length, &pcm))
        return WAV_UNSUPPORTED;

    return start_pcm(buffer, pcm, "WAV");
}

enum wav_result browser_mp3_play(char *buffer, size_t length)
{
    enum { MAX_PCM_BYTES = 16 * 1024 * 1024 };
    mp3dec_t decoder;
    mp3dec_init(&decoder);
    unsigned char *decoded = NULL;
    size_t written = 0, capacity = 0, offset = 0;
    unsigned rate = 0, channels = 0;
    enum wav_result result = WAV_UNSUPPORTED;

    if (length > INT32_MAX)
        return WAV_UNSUPPORTED;

    while (offset < length) {
        mp3d_sample_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
        mp3dec_frame_info_t info = {0};
        int count = mp3dec_decode_frame(&decoder, (const uint8_t *)buffer + offset,
                                       (int)(length - offset), samples, &info);
        if (info.frame_bytes <= 0 || (size_t)info.frame_bytes > length - offset)
            break;
        offset += (size_t)info.frame_bytes;
        if (!count)
            continue;
        if ((info.channels != 1 && info.channels != 2) ||
            info.hz < 8000 || info.hz > 48000 ||
            (channels && (channels != (unsigned)info.channels || rate != (unsigned)info.hz)))
            goto done;
        channels = (unsigned)info.channels;
        rate = (unsigned)info.hz;
        size_t values = (size_t)count * channels;
        if (values > MINIMP3_MAX_SAMPLES_PER_FRAME || values * 2 > MAX_PCM_BYTES - written)
            goto done;
        size_t needed = written + values * 2;
        if (needed > capacity) {
            if (!capacity)
                capacity = 16384;
            while (capacity < needed)
                capacity *= 2;
            unsigned char *grown = realloc(decoded, capacity);
            if (!grown) {
                result = WAV_START_FAILED;
                goto done;
            }
            decoded = grown;
        }
        for (size_t i = 0; i < values; ++i) {
            uint16_t sample = (uint16_t)samples[i];
            decoded[written++] = (unsigned char)sample;
            decoded[written++] = (unsigned char)(sample >> 8);
        }
    }

    if (written) {
        struct pcm_wave pcm = {decoded, written / (channels * 2), rate, channels};
        result = start_pcm((char *)decoded, pcm, "MP3");
        if (result == WAV_STARTED) {
            free(buffer);
            return result;
        }
    }
done:
    free(decoded);
    return result;
}
