/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_AUDIO_WAV_H
#define XB360_AUDIO_WAV_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

enum wav_result { WAV_UNRECOGNIZED, WAV_UNSUPPORTED, WAV_START_FAILED, WAV_STARTED };

/* On WAV_STARTED the player owns and eventually frees buffer. */
enum wav_result browser_wav_play(char *buffer, size_t length);
enum wav_result browser_mp3_play(char *buffer, size_t length);
enum wav_result browser_pcm_play(char *buffer, size_t bytes, const void *owner);
struct browser_pcm_position {
    unsigned blocks;
    uint64_t audible_samples;
    uint64_t milliseconds;
    bool finished;
};
bool browser_pcm_clock(const void *owner, struct browser_pcm_position *position);
void browser_pcm_pause(const void *owner, bool paused);
void browser_pcm_stop(const void *owner);
void browser_wav_stop(void);

#endif
