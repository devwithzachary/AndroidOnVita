/* SPDX-License-Identifier: MIT */
/*
 * TinyALSA primary audio HAL for PlayStation Vita (WM1803E + Kermit I2S / HDMI)
 */

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <log/log.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>

#define VITA_ALSA_CARD          0U
#define VITA_ALSA_DEV           0U
#define VITA_DEFAULT_RATE       48000U
#define VITA_PERIOD_SIZE        512U
#define VITA_INPUT_PERIOD_SIZE  1024U
#define VITA_PERIOD_COUNT       4U
#define VITA_CHANNELS           2U

struct vita_audio_device {
    struct audio_hw_device hw;
    pthread_mutex_t lock;
    struct mixer *mixer;
    float master_vol;
    bool master_mute;
    bool mic_mute;
};

struct vita_stream_out {
    struct audio_stream_out stream;
    struct vita_audio_device *dev;
    pthread_mutex_t lock;
    struct pcm *pcm;
    struct pcm_config cfg;
    uint32_t sample_rate;
    uint64_t written_frames;
    bool standby;
};

struct vita_stream_in {
    struct audio_stream_in stream;
    struct vita_audio_device *dev;
    pthread_mutex_t lock;
    struct pcm *pcm;
    struct pcm_config cfg;
    uint32_t sample_rate;
    audio_channel_mask_t ch_mask;
    int16_t *stereo_scratch;
    size_t stereo_scratch_frames;
    bool standby;
};

static void set_mixer_ctl_all(struct mixer *m, const char *name, int val) {
    struct mixer_ctl *ctl;
    unsigned int i, n;

    if (!m)
        return;
    ctl = mixer_get_ctl_by_name(m, name);
    if (!ctl)
        return;
    n = mixer_ctl_get_num_values(ctl);
    for (i = 0; i < n; i++)
        mixer_ctl_set_value(ctl, i, val);
}

static void set_mixer_ctl_pct(struct mixer *m, const char *name, float pct) {
    struct mixer_ctl *ctl;
    int min_v, max_v, val;
    unsigned int i, n;

    if (!m)
        return;
    ctl = mixer_get_ctl_by_name(m, name);
    if (!ctl)
        return;
    min_v = mixer_ctl_get_range_min(ctl);
    max_v = mixer_ctl_get_range_max(ctl);
    if (pct < 0.0f)
        pct = 0.0f;
    if (pct > 1.0f)
        pct = 1.0f;
    val = min_v + (int)lroundf((float)(max_v - min_v) * pct);
    n = mixer_ctl_get_num_values(ctl);
    for (i = 0; i < n; i++)
        mixer_ctl_set_value(ctl, i, val);
}

static void init_vita_mixer(struct mixer *m) {
    if (!m)
        return;
    set_mixer_ctl_all(m, "Auto Jack Route", 1);
    set_mixer_ctl_all(m, "Master Playback Switch", 1);
    set_mixer_ctl_all(m, "Speaker Playback Switch", 1);
    set_mixer_ctl_all(m, "Headphone Playback Switch", 1);
    set_mixer_ctl_pct(m, "Master Playback Volume", 1.0f);
    set_mixer_ctl_all(m, "Capture Switch", 1);
    set_mixer_ctl_pct(m, "Capture Volume", 0.8f);
}

/* Output stream methods */
static uint32_t vita_out_get_sample_rate(const struct audio_stream *s) {
    const struct vita_stream_out *out = (const struct vita_stream_out *)s;
    return out->sample_rate;
}

static int vita_out_set_sample_rate(struct audio_stream *s, uint32_t rate) {
    (void)s;
    (void)rate;
    return -ENOSYS;
}

static size_t vita_out_get_buffer_size(const struct audio_stream *s) {
    (void)s;
    return VITA_PERIOD_SIZE * VITA_CHANNELS * sizeof(int16_t);
}

static audio_channel_mask_t vita_out_get_channels(const struct audio_stream *s) {
    (void)s;
    return AUDIO_CHANNEL_OUT_STEREO;
}

static audio_format_t vita_out_get_format(const struct audio_stream *s) {
    (void)s;
    return AUDIO_FORMAT_PCM_16_BIT;
}

static int vita_out_set_format(struct audio_stream *s, audio_format_t fmt) {
    (void)s;
    (void)fmt;
    return -ENOSYS;
}

static int vita_out_standby_locked(struct vita_stream_out *out) {
    if (out->pcm) {
        pcm_close(out->pcm);
        out->pcm = NULL;
    }
    out->standby = true;
    return 0;
}

static int vita_out_standby(struct audio_stream *s) {
    struct vita_stream_out *out = (struct vita_stream_out *)s;
    int rc;

    pthread_mutex_lock(&out->lock);
    rc = vita_out_standby_locked(out);
    pthread_mutex_unlock(&out->lock);
    return rc;
}

static int vita_out_dump(const struct audio_stream *s, int fd) {
    (void)s;
    (void)fd;
    return 0;
}

static int vita_out_set_parameters(struct audio_stream *s, const char *kv) {
    (void)s;
    (void)kv;
    return 0;
}

static char *vita_out_get_parameters(const struct audio_stream *s, const char *keys) {
    (void)s;
    (void)keys;
    return strdup("");
}

static uint32_t vita_out_get_latency(const struct audio_stream_out *s) {
    const struct vita_stream_out *out = (const struct vita_stream_out *)s;
    return (VITA_PERIOD_SIZE * VITA_PERIOD_COUNT * 1000U) / out->sample_rate;
}

static int vita_out_set_volume(struct audio_stream_out *s, float l, float r) {
    (void)s;
    (void)l;
    (void)r;
    return -ENOSYS;
}

static ssize_t vita_out_write(struct audio_stream_out *s, const void *buf, size_t bytes) {
    struct vita_stream_out *out = (struct vita_stream_out *)s;
    size_t frames = bytes / (VITA_CHANNELS * sizeof(int16_t));
    int rc;

    pthread_mutex_lock(&out->lock);
    if (out->standby || !out->pcm) {
        out->pcm = pcm_open(VITA_ALSA_CARD, VITA_ALSA_DEV,
                            PCM_OUT | PCM_MONOTONIC, &out->cfg);
        if (!out->pcm || !pcm_is_ready(out->pcm)) {
            ALOGW("pcm_open(OUT, %uHz) failed: %s", out->sample_rate,
                  out->pcm ? pcm_get_error(out->pcm) : "null");
            if (out->pcm) {
                pcm_close(out->pcm);
                out->pcm = NULL;
            }
            pthread_mutex_unlock(&out->lock);
            usleep((useconds_t)((frames * 1000000ULL) / out->sample_rate));
            return (ssize_t)bytes;
        }
        out->standby = false;
    }

    rc = pcm_write(out->pcm, buf, bytes);
    if (rc == 0) {
        out->written_frames += frames;
        pthread_mutex_unlock(&out->lock);
        return (ssize_t)bytes;
    }

    ALOGW("pcm_write failed (%d): %s", rc, pcm_get_error(out->pcm));
    vita_out_standby_locked(out);
    pthread_mutex_unlock(&out->lock);
    return (ssize_t)bytes;
}

static int vita_out_get_render_position(const struct audio_stream_out *s,
                                        uint32_t *dsp_frames) {
    const struct vita_stream_out *out = (const struct vita_stream_out *)s;

    if (!dsp_frames)
        return -EINVAL;
    *dsp_frames = (uint32_t)out->written_frames;
    return 0;
}

static int vita_out_add_audio_effect(const struct audio_stream *s, effect_handle_t fx) {
    (void)s;
    (void)fx;
    return 0;
}

static int vita_out_remove_audio_effect(const struct audio_stream *s, effect_handle_t fx) {
    (void)s;
    (void)fx;
    return 0;
}

static int vita_out_get_next_write_timestamp(const struct audio_stream_out *s,
                                             int64_t *ts) {
    (void)s;
    (void)ts;
    return -ENOSYS;
}

static int vita_out_get_presentation_position(const struct audio_stream_out *s,
                                              uint64_t *frames,
                                              struct timespec *ts) {
    struct vita_stream_out *out = (struct vita_stream_out *)s;
    unsigned int avail = 0;

    if (!frames || !ts)
        return -EINVAL;

    pthread_mutex_lock(&out->lock);
    if (out->pcm && pcm_get_htimestamp(out->pcm, &avail, ts) == 0) {
        uint64_t buf_frames = (uint64_t)VITA_PERIOD_SIZE * VITA_PERIOD_COUNT;
        uint64_t queued = (avail < buf_frames) ? (buf_frames - avail) : 0U;
        *frames = (out->written_frames > queued) ? (out->written_frames - queued) : 0U;
        pthread_mutex_unlock(&out->lock);
        return 0;
    }
    pthread_mutex_unlock(&out->lock);

    clock_gettime(CLOCK_MONOTONIC, ts);
    *frames = out->written_frames;
    return 0;
}

/* Input stream methods */
static uint32_t vita_in_get_sample_rate(const struct audio_stream *s) {
    const struct vita_stream_in *in = (const struct vita_stream_in *)s;
    return in->sample_rate;
}

static int vita_in_set_sample_rate(struct audio_stream *s, uint32_t rate) {
    (void)s;
    (void)rate;
    return -ENOSYS;
}

static size_t vita_in_get_buffer_size(const struct audio_stream *s) {
    const struct vita_stream_in *in = (const struct vita_stream_in *)s;
    uint32_t ch = (in->ch_mask == AUDIO_CHANNEL_IN_MONO) ? 1U : 2U;
    return VITA_INPUT_PERIOD_SIZE * ch * sizeof(int16_t);
}

static audio_channel_mask_t vita_in_get_channels(const struct audio_stream *s) {
    const struct vita_stream_in *in = (const struct vita_stream_in *)s;
    return in->ch_mask;
}

static audio_format_t vita_in_get_format(const struct audio_stream *s) {
    (void)s;
    return AUDIO_FORMAT_PCM_16_BIT;
}

static int vita_in_set_format(struct audio_stream *s, audio_format_t fmt) {
    (void)s;
    (void)fmt;
    return -ENOSYS;
}

static int vita_in_standby_locked(struct vita_stream_in *in) {
    if (in->pcm) {
        pcm_close(in->pcm);
        in->pcm = NULL;
    }
    in->standby = true;
    return 0;
}

static int vita_in_standby(struct audio_stream *s) {
    struct vita_stream_in *in = (struct vita_stream_in *)s;
    int rc;

    pthread_mutex_lock(&in->lock);
    rc = vita_in_standby_locked(in);
    pthread_mutex_unlock(&in->lock);
    return rc;
}

static int vita_in_dump(const struct audio_stream *s, int fd) {
    (void)s;
    (void)fd;
    return 0;
}

static int vita_in_set_parameters(struct audio_stream *s, const char *kv) {
    (void)s;
    (void)kv;
    return 0;
}

static char *vita_in_get_parameters(const struct audio_stream *s, const char *keys) {
    (void)s;
    (void)keys;
    return strdup("");
}

static int vita_in_set_gain(struct audio_stream_in *s, float gain) {
    (void)s;
    (void)gain;
    return 0;
}

static ssize_t vita_in_read(struct audio_stream_in *s, void *buf, size_t bytes) {
    struct vita_stream_in *in = (struct vita_stream_in *)s;
    bool is_mono = (in->ch_mask == AUDIO_CHANNEL_IN_MONO);
    size_t out_ch = is_mono ? 1U : 2U;
    size_t frames = bytes / (out_ch * sizeof(int16_t));
    int rc;

    pthread_mutex_lock(&in->lock);
    if (in->standby || !in->pcm) {
        in->pcm = pcm_open(VITA_ALSA_CARD, VITA_ALSA_DEV, PCM_IN, &in->cfg);
        if (!in->pcm || !pcm_is_ready(in->pcm)) {
            ALOGW("pcm_open(IN, %uHz) failed: %s", in->sample_rate,
                  in->pcm ? pcm_get_error(in->pcm) : "null");
            if (in->pcm) {
                pcm_close(in->pcm);
                in->pcm = NULL;
            }
            pthread_mutex_unlock(&in->lock);
            memset(buf, 0, bytes);
            usleep((useconds_t)((frames * 1000000ULL) / in->sample_rate));
            return (ssize_t)bytes;
        }
        in->standby = false;
    }

    if (!is_mono) {
        rc = pcm_read(in->pcm, buf, bytes);
    } else {
        size_t need_bytes = frames * VITA_CHANNELS * sizeof(int16_t);
        if (in->stereo_scratch_frames < frames) {
            int16_t *nb = realloc(in->stereo_scratch, need_bytes);
            if (!nb) {
                pthread_mutex_unlock(&in->lock);
                memset(buf, 0, bytes);
                return (ssize_t)bytes;
            }
            in->stereo_scratch = nb;
            in->stereo_scratch_frames = frames;
        }
        rc = pcm_read(in->pcm, in->stereo_scratch, need_bytes);
        if (rc == 0) {
            int16_t *dst = (int16_t *)buf;
            size_t i;
            for (i = 0; i < frames; i++) {
                int32_t sum = (int32_t)in->stereo_scratch[i * 2U] +
                              (int32_t)in->stereo_scratch[i * 2U + 1U];
                dst[i] = (int16_t)(sum / 2);
            }
        }
    }

    if (rc != 0) {
        ALOGW("pcm_read failed (%d): %s", rc, pcm_get_error(in->pcm));
        vita_in_standby_locked(in);
        memset(buf, 0, bytes);
    } else if (in->dev->mic_mute) {
        memset(buf, 0, bytes);
    }

    pthread_mutex_unlock(&in->lock);
    return (ssize_t)bytes;
}

static uint32_t vita_in_get_input_frames_lost(struct audio_stream_in *s) {
    (void)s;
    return 0;
}

static int vita_in_add_audio_effect(const struct audio_stream *s, effect_handle_t fx) {
    (void)s;
    (void)fx;
    return 0;
}

static int vita_in_remove_audio_effect(const struct audio_stream *s, effect_handle_t fx) {
    (void)s;
    (void)fx;
    return 0;
}

/* Audio device methods */
static int vita_adev_set_parameters(struct audio_hw_device *dev, const char *kv) {
    (void)dev;
    (void)kv;
    return 0;
}

static char *vita_adev_get_parameters(const struct audio_hw_device *dev, const char *keys) {
    (void)dev;
    (void)keys;
    return strdup("");
}

static int vita_adev_init_check(const struct audio_hw_device *dev) {
    (void)dev;
    return 0;
}

static int vita_adev_set_voice_volume(struct audio_hw_device *dev, float vol) {
    (void)dev;
    (void)vol;
    return -ENOSYS;
}

static int vita_adev_set_master_volume(struct audio_hw_device *dev, float vol) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    pthread_mutex_lock(&vdev->lock);
    vdev->master_vol = vol;
    set_mixer_ctl_pct(vdev->mixer, "Master Playback Volume", vol);
    pthread_mutex_unlock(&vdev->lock);
    return 0;
}

static int vita_adev_get_master_volume(struct audio_hw_device *dev, float *vol) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    if (!vol)
        return -EINVAL;
    pthread_mutex_lock(&vdev->lock);
    *vol = vdev->master_vol;
    pthread_mutex_unlock(&vdev->lock);
    return 0;
}

static int vita_adev_set_master_mute(struct audio_hw_device *dev, bool muted) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    pthread_mutex_lock(&vdev->lock);
    vdev->master_mute = muted;
    set_mixer_ctl_all(vdev->mixer, "Master Playback Switch", muted ? 0 : 1);
    pthread_mutex_unlock(&vdev->lock);
    return 0;
}

static int vita_adev_get_master_mute(struct audio_hw_device *dev, bool *muted) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    if (!muted)
        return -EINVAL;
    pthread_mutex_lock(&vdev->lock);
    *muted = vdev->master_mute;
    pthread_mutex_unlock(&vdev->lock);
    return 0;
}

static int vita_adev_set_mode(struct audio_hw_device *dev, audio_mode_t mode) {
    (void)dev;
    (void)mode;
    return 0;
}

static int vita_adev_set_mic_mute(struct audio_hw_device *dev, bool state) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    pthread_mutex_lock(&vdev->lock);
    vdev->mic_mute = state;
    pthread_mutex_unlock(&vdev->lock);
    return 0;
}

static int vita_adev_get_mic_mute(const struct audio_hw_device *dev, bool *state) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;

    if (!state)
        return -EINVAL;
    *state = vdev->mic_mute;
    return 0;
}

static size_t vita_adev_get_input_buffer_size(const struct audio_hw_device *dev,
                                              const struct audio_config *cfg) {
    uint32_t ch = 2U;

    (void)dev;
    if (cfg && cfg->channel_mask == AUDIO_CHANNEL_IN_MONO)
        ch = 1U;
    return VITA_INPUT_PERIOD_SIZE * ch * sizeof(int16_t);
}

static int vita_adev_open_output_stream(struct audio_hw_device *dev,
                                        audio_io_handle_t handle,
                                        audio_devices_t devices,
                                        audio_output_flags_t flags,
                                        struct audio_config *cfg,
                                        struct audio_stream_out **stream_out,
                                        const char *address) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;
    struct vita_stream_out *out;
    uint32_t rate = VITA_DEFAULT_RATE;

    (void)handle;
    (void)devices;
    (void)flags;
    (void)address;

    out = calloc(1, sizeof(*out));
    if (!out)
        return -ENOMEM;

    if (cfg && (cfg->sample_rate == 44100U || cfg->sample_rate == 48000U))
        rate = cfg->sample_rate;

    out->dev = vdev;
    out->sample_rate = rate;
    out->standby = true;
    pthread_mutex_init(&out->lock, NULL);

    out->cfg.channels = VITA_CHANNELS;
    out->cfg.rate = rate;
    out->cfg.period_size = VITA_PERIOD_SIZE;
    out->cfg.period_count = VITA_PERIOD_COUNT;
    out->cfg.format = PCM_FORMAT_S16_LE;
    out->cfg.start_threshold = VITA_PERIOD_SIZE;
    out->cfg.stop_threshold = VITA_PERIOD_SIZE * VITA_PERIOD_COUNT;
    out->cfg.silence_threshold = 0;

    out->stream.common.get_sample_rate = vita_out_get_sample_rate;
    out->stream.common.set_sample_rate = vita_out_set_sample_rate;
    out->stream.common.get_buffer_size = vita_out_get_buffer_size;
    out->stream.common.get_channels = vita_out_get_channels;
    out->stream.common.get_format = vita_out_get_format;
    out->stream.common.set_format = vita_out_set_format;
    out->stream.common.standby = vita_out_standby;
    out->stream.common.dump = vita_out_dump;
    out->stream.common.set_parameters = vita_out_set_parameters;
    out->stream.common.get_parameters = vita_out_get_parameters;
    out->stream.common.add_audio_effect = vita_out_add_audio_effect;
    out->stream.common.remove_audio_effect = vita_out_remove_audio_effect;
    out->stream.get_latency = vita_out_get_latency;
    out->stream.set_volume = vita_out_set_volume;
    out->stream.write = vita_out_write;
    out->stream.get_render_position = vita_out_get_render_position;
    out->stream.get_next_write_timestamp = vita_out_get_next_write_timestamp;
    out->stream.get_presentation_position = vita_out_get_presentation_position;

    if (cfg) {
        cfg->sample_rate = rate;
        cfg->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        cfg->format = AUDIO_FORMAT_PCM_16_BIT;
    }

    *stream_out = &out->stream;
    return 0;
}

static void vita_adev_close_output_stream(struct audio_hw_device *dev,
                                          struct audio_stream_out *stream) {
    struct vita_stream_out *out = (struct vita_stream_out *)stream;

    (void)dev;
    if (!out)
        return;
    vita_out_standby(&out->stream.common);
    pthread_mutex_destroy(&out->lock);
    free(out);
}

static int vita_adev_open_input_stream(struct audio_hw_device *dev,
                                       audio_io_handle_t handle,
                                       audio_devices_t devices,
                                       struct audio_config *cfg,
                                       struct audio_stream_in **stream_in,
                                       audio_input_flags_t flags,
                                       const char *address,
                                       audio_source_t source) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)dev;
    struct vita_stream_in *in;
    uint32_t rate = VITA_DEFAULT_RATE;
    audio_channel_mask_t ch = AUDIO_CHANNEL_IN_STEREO;

    (void)handle;
    (void)devices;
    (void)flags;
    (void)address;
    (void)source;

    in = calloc(1, sizeof(*in));
    if (!in)
        return -ENOMEM;

    if (cfg) {
        if (cfg->sample_rate == 44100U || cfg->sample_rate == 48000U)
            rate = cfg->sample_rate;
        if (cfg->channel_mask == AUDIO_CHANNEL_IN_MONO)
            ch = AUDIO_CHANNEL_IN_MONO;
    }

    in->dev = vdev;
    in->sample_rate = rate;
    in->ch_mask = ch;
    in->standby = true;
    pthread_mutex_init(&in->lock, NULL);

    in->cfg.channels = VITA_CHANNELS;
    in->cfg.rate = rate;
    in->cfg.period_size = VITA_INPUT_PERIOD_SIZE;
    in->cfg.period_count = VITA_PERIOD_COUNT;
    in->cfg.format = PCM_FORMAT_S16_LE;
    in->cfg.start_threshold = 1;
    in->cfg.stop_threshold = VITA_INPUT_PERIOD_SIZE * VITA_PERIOD_COUNT;

    in->stream.common.get_sample_rate = vita_in_get_sample_rate;
    in->stream.common.set_sample_rate = vita_in_set_sample_rate;
    in->stream.common.get_buffer_size = vita_in_get_buffer_size;
    in->stream.common.get_channels = vita_in_get_channels;
    in->stream.common.get_format = vita_in_get_format;
    in->stream.common.set_format = vita_in_set_format;
    in->stream.common.standby = vita_in_standby;
    in->stream.common.dump = vita_in_dump;
    in->stream.common.set_parameters = vita_in_set_parameters;
    in->stream.common.get_parameters = vita_in_get_parameters;
    in->stream.common.add_audio_effect = vita_in_add_audio_effect;
    in->stream.common.remove_audio_effect = vita_in_remove_audio_effect;
    in->stream.set_gain = vita_in_set_gain;
    in->stream.read = vita_in_read;
    in->stream.get_input_frames_lost = vita_in_get_input_frames_lost;

    if (cfg) {
        cfg->sample_rate = rate;
        cfg->channel_mask = ch;
        cfg->format = AUDIO_FORMAT_PCM_16_BIT;
    }

    *stream_in = &in->stream;
    return 0;
}

static void vita_adev_close_input_stream(struct audio_hw_device *dev,
                                         struct audio_stream_in *stream) {
    struct vita_stream_in *in = (struct vita_stream_in *)stream;

    (void)dev;
    if (!in)
        return;
    vita_in_standby(&in->stream.common);
    free(in->stereo_scratch);
    pthread_mutex_destroy(&in->lock);
    free(in);
}

static int vita_adev_dump(const struct audio_hw_device *dev, int fd) {
    (void)dev;
    (void)fd;
    return 0;
}

static int vita_adev_close(hw_device_t *device) {
    struct vita_audio_device *vdev = (struct vita_audio_device *)device;

    if (!vdev)
        return 0;
    if (vdev->mixer) {
        mixer_close(vdev->mixer);
        vdev->mixer = NULL;
    }
    pthread_mutex_destroy(&vdev->lock);
    free(vdev);
    return 0;
}

static int vita_adev_open(const hw_module_t *module, const char *name,
                          hw_device_t **device) {
    struct vita_audio_device *vdev;

    if (strcmp(name, AUDIO_HARDWARE_INTERFACE) != 0)
        return -EINVAL;

    vdev = calloc(1, sizeof(*vdev));
    if (!vdev)
        return -ENOMEM;

    pthread_mutex_init(&vdev->lock, NULL);
    vdev->master_vol = 1.0f;
    vdev->mixer = mixer_open(VITA_ALSA_CARD);
    if (vdev->mixer)
        init_vita_mixer(vdev->mixer);
    else
        ALOGW("mixer_open(%u) failed, continuing without mixer", VITA_ALSA_CARD);

    vdev->hw.common.tag = HARDWARE_DEVICE_TAG;
    vdev->hw.common.version = AUDIO_DEVICE_API_VERSION_2_0;
    vdev->hw.common.module = (struct hw_module_t *)module;
    vdev->hw.common.close = vita_adev_close;

    vdev->hw.init_check = vita_adev_init_check;
    vdev->hw.set_voice_volume = vita_adev_set_voice_volume;
    vdev->hw.set_master_volume = vita_adev_set_master_volume;
    vdev->hw.get_master_volume = vita_adev_get_master_volume;
    vdev->hw.set_master_mute = vita_adev_set_master_mute;
    vdev->hw.get_master_mute = vita_adev_get_master_mute;
    vdev->hw.set_mode = vita_adev_set_mode;
    vdev->hw.set_mic_mute = vita_adev_set_mic_mute;
    vdev->hw.get_mic_mute = vita_adev_get_mic_mute;
    vdev->hw.set_parameters = vita_adev_set_parameters;
    vdev->hw.get_parameters = vita_adev_get_parameters;
    vdev->hw.get_input_buffer_size = vita_adev_get_input_buffer_size;
    vdev->hw.open_output_stream = vita_adev_open_output_stream;
    vdev->hw.close_output_stream = vita_adev_close_output_stream;
    vdev->hw.open_input_stream = vita_adev_open_input_stream;
    vdev->hw.close_input_stream = vita_adev_close_input_stream;
    vdev->hw.dump = vita_adev_dump;

    *device = &vdev->hw.common;
    ALOGI("Initialized audio.primary.vita (card %u dev %u)",
          VITA_ALSA_CARD, VITA_ALSA_DEV);
    return 0;
}

static struct hw_module_methods_t vita_audio_module_methods = {
    .open = vita_adev_open,
};

struct audio_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = AUDIO_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = AUDIO_HARDWARE_MODULE_ID,
        .name = "PlayStation Vita Audio HAL",
        .author = "AndroidOnVita",
        .methods = &vita_audio_module_methods,
    },
};
