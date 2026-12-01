/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

// Minimal ALSA PCM declarations.
//
// The Cardputer Zero BSP sysroot ships the ALSA *runtime* library
// (usr/lib/aarch64-linux-gnu/libasound.so.2) but no <alsa/asoundlib.h> and
// no libasound.so development symlink. Declaring the handful of symbols we
// use here keeps one source path for the desktop simulator and the device.
//
// The prototypes mirror the ABI of libasound exactly:
//   snd_pcm_state_t / snd_pcm_format_t / snd_pcm_access_t / snd_pcm_stream_t
//   are plain C enums, so they travel as int.
//   snd_pcm_uframes_t is unsigned long, snd_pcm_sframes_t is long.
// snd_pcm_t itself is opaque and only ever handled through a pointer.

extern "C" {

struct az_snd_pcm;

// Playback / capture direction (snd_pcm_stream_t).
enum {
    AZ_SND_PCM_STREAM_PLAYBACK = 0,
    AZ_SND_PCM_STREAM_CAPTURE = 1
};

// Sample formats (snd_pcm_format_t).
enum {
    AZ_SND_PCM_FORMAT_S16_LE = 2
};

// Sample access (snd_pcm_access_t).
enum {
    AZ_SND_PCM_ACCESS_RW_INTERLEAVED = 3
};

// Device states (snd_pcm_state_t).
enum {
    AZ_SND_PCM_STATE_OPEN = 0,
    AZ_SND_PCM_STATE_SETUP = 1,
    AZ_SND_PCM_STATE_PREPARED = 2,
    AZ_SND_PCM_STATE_RUNNING = 3,
    AZ_SND_PCM_STATE_XRUN = 4,
    AZ_SND_PCM_STATE_DRAINING = 5,
    AZ_SND_PCM_STATE_PAUSED = 6,
    AZ_SND_PCM_STATE_SUSPENDED = 7,
    AZ_SND_PCM_STATE_DISCONNECTED = 8
};

int snd_pcm_open(struct az_snd_pcm** pcm, const char* name, int stream, int mode);

int snd_pcm_close(struct az_snd_pcm* pcm);

int snd_pcm_set_params(struct az_snd_pcm* pcm,
                       int format,
                       int access,
                       unsigned int channels,
                       unsigned int rate,
                       int soft_resample,
                       unsigned int latency);

long snd_pcm_writei(struct az_snd_pcm* pcm, const void* buffer, unsigned long size);

int snd_pcm_recover(struct az_snd_pcm* pcm, int err, int silent);

int snd_pcm_prepare(struct az_snd_pcm* pcm);

int snd_pcm_drop(struct az_snd_pcm* pcm);

int snd_pcm_drain(struct az_snd_pcm* pcm);

int snd_pcm_error(struct az_snd_pcm* pcm);

int snd_pcm_state(struct az_snd_pcm* pcm);

} // extern "C"
