/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 *
 * io-snd API usage modelled on QNX sndrv-mixer-wm8960 (Apache-2.0).
 */

/*
 * The io-snd mixer DLL. The I2S driver sndrv-ctrl-bcm2711_pcm loads this
 * DLL when its [ctrl] section names our [mixer] section with mixer_id,
 * calls mixer_dll_init() while it sets up its card, and mixer_dll_deinit()
 * when the card goes away.
 *
 * This file is the glue between io-snd and the codec core: it reads the
 * options, creates the six controls of the card, and answers the I2S
 * driver's stream callbacks. The codec itself is src/aic3104.c; docs/
 * architecture.md describes how the layers fit.
 */

#include <errno.h>
#include <pthread.h>
#include <snd/audio_driver.h>
#include <snd/mixer/i2s_codec_dll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "aic3104.h"
#include "aic3104_clock.h"
#include "aic3104_i2c.h"
#include "aic3104_opts.h"
#include "aic3104_regmap.h"
#include "version.h"

/* The entry points are the only symbols io-snd may see. */
#define AIC3104_EXPORT __attribute__((visibility("default")))

/* The longest option message: "key=value: reason". */
#define ERRLEN 128

/* The bus errors of the controls are logged at most this often. */
#define ERROR_LOG_INTERVAL_S 60

struct aic3104_mixer {
	ado_ctrl_t *ctrl;
	ado_ctrl_mixer_dll_t *mixer;
	struct aic3104_opts opts;
	struct aic3104_i2c i2c;
	bool i2c_open;
	/*
	 * One lock guards the codec core and its register cache: control
	 * callbacks run in io-snd's threads and stream callbacks in the I2S
	 * driver's. Nothing here calls the I2S driver while holding it.
	 */
	pthread_mutex_t lock;
	struct aic3104 codec;
	bool dac_in_use; /* a playback stream is open */
	bool adc_in_use; /* a capture stream is open */
	bool logged_error;
	time_t last_error_log;
	uint32_t suppressed_errors;
};

AIC3104_EXPORT void dll_version(int *const major, int *const minor,
    char const **const date);
AIC3104_EXPORT int32_t mixer_dll_init(ado_ctrl_t *const ctrl,
    ado_ctrl_mixer_dll_t *const mixer, void *const params,
    void *const callbacks, int const minor_version);
AIC3104_EXPORT void mixer_dll_deinit(ado_ctrl_mixer_dll_t *const mixer);

/* Finds an option of the [mixer] section; arg is the section's dictionary. */
static const char *
dict_lookup(void *arg, const char *key)
{
	const ado_dict_t *dict = arg;

	return (dict != NULL ? ado_dict_key_lookup(dict, key) : NULL);
}

/*
 * The word length of the I2S frame for the PCM format: the codec's serial
 * port has to match it. Returns 0 for a format the driver does not offer.
 */
static uint8_t
format_word_bits(int32_t format)
{
	switch (format) {
	case SND_PCM_FORMAT_S16_LE:
		return (16);
	case SND_PCM_FORMAT_S32_LE:
		return (32);
	default:
		return (0);
	}
}

/*
 * Checks that the codec can run at the rate and format the I2S driver
 * starts with, with this clock set-up. Returns 0 or EINVAL, after
 * logging why.
 */
static int
check_start_format(const struct aic3104_opts *opts,
    const ado_pcm_format_t *playback)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;

	req.word_bits = format_word_bits(playback->format);
	if (req.word_bits == 0) {
		ado_error_fmt("tlv320aic3104: the I2S driver starts with "
			      "PCM format %d: only S16_LE and S32_LE work",
		    (int)playback->format);
		return (EINVAL);
	}
	req.rate = (uint32_t)playback->rate;
	req.src = opts->clk_src;
	req.mclk_hz = opts->mclk_hz;
	if (aic3104_clk_plan(&req, &plan) != 0) {
		ado_error_fmt("tlv320aic3104: %d Hz is not possible with this "
			      "clock set-up; set the rate of the [ctrl] "
			      "section, such as rate=48000",
		    (int)playback->rate);
		return (EINVAL);
	}
	return (0);
}

/*
 * Whether a bus error should be logged now: the first one, then one a
 * minute, with the number of errors that were left out in between. Called
 * with the lock held.
 */
static bool
error_log_due(struct aic3104_mixer *m, uint32_t *suppressed)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	if (m->logged_error &&
	    ts.tv_sec - m->last_error_log < ERROR_LOG_INTERVAL_S) {
		m->suppressed_errors++;
		return (false);
	}
	m->logged_error = true;
	m->last_error_log = ts.tv_sec;
	*suppressed = m->suppressed_errors;
	m->suppressed_errors = 0;
	return (true);
}

/*
 * Logs one register write; the register map calls it with verbose=2. The
 * verbose option is the switch for these lines, so they use DB_LVL_NONE and
 * show without raising the io-snd verbosity.
 */
static void
trace_write(void *arg, uint8_t page, uint8_t reg, uint8_t val)
{
	(void)arg;
	ado_debug(DB_LVL_NONE,
	    "tlv320aic3104: write page %u register %u = 0x%02x", page, reg,
	    val);
}

/*
 * The control callbacks. io-snd calls one with set = 0 to read the values
 * and with set = 1 to change them, from one of its own threads. They
 * return 0 when nothing changed, 1 when the values changed, and a
 * negative errno when the codec could not be written; then the values
 * stay as they were.
 *
 * Both helpers take the lock, compare with the control values the core
 * keeps, and call the core's setter only for a real change.
 */

/* Logs a failed control change, if it is time to. Called without the lock. */
static void
log_control_error(const char *name, int error, bool due, uint32_t suppressed)
{
	if (due)
		ado_error_fmt("tlv320aic3104: %s: %s (%u more errors since the "
			      "last message)",
		    name, strerror(error), suppressed);
}

static int
switch_ctl(struct aic3104_mixer *m, int set, struct snd_ctl_elem_value *value,
    const char *name, const bool *state,
    int (*setter)(struct aic3104 *, const bool[2]))
{
	long *v = value->value.integer.value;
	bool want[2];
	uint32_t suppressed = 0;
	bool due = false;
	int i, error = 0;

	pthread_mutex_lock(&m->lock);
	if (!set) {
		for (i = 0; i < 2; i++)
			v[i] = state[i] ? 1 : 0;
		pthread_mutex_unlock(&m->lock);
		return (0);
	}
	for (i = 0; i < 2; i++)
		want[i] = v[i] != 0;
	if (want[0] == state[0] && want[1] == state[1]) {
		pthread_mutex_unlock(&m->lock);
		return (0);
	}
	error = setter(&m->codec, want);
	if (error != 0)
		due = error_log_due(m, &suppressed);
	pthread_mutex_unlock(&m->lock);

	if (error != 0) {
		log_control_error(name, error, due, suppressed);
		return (-error);
	}
	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_NONE, "tlv320aic3104: %s = %d %d", name,
		    want[0] ? 1 : 0, want[1] ? 1 : 0);
	return (1);
}

static int
volume_ctl(struct aic3104_mixer *m, int set, struct snd_ctl_elem_value *value,
    const char *name, const uint8_t *state,
    int (*setter)(struct aic3104 *, const uint8_t[2]),
    int (*from_ctl)(long, uint8_t *), long (*to_ctl)(uint8_t))
{
	long *v = value->value.integer.value;
	uint8_t want[2];
	uint32_t suppressed = 0;
	bool due = false;
	int i, error = 0;

	pthread_mutex_lock(&m->lock);
	if (!set) {
		for (i = 0; i < 2; i++)
			v[i] = to_ctl(state[i]);
		pthread_mutex_unlock(&m->lock);
		return (0);
	}
	for (i = 0; i < 2 && error == 0; i++)
		error = from_ctl(v[i], &want[i]);
	if (error == 0 && want[0] == state[0] && want[1] == state[1]) {
		pthread_mutex_unlock(&m->lock);
		return (0);
	}
	if (error == 0)
		error = setter(&m->codec, want);
	if (error != 0 && error != EINVAL)
		due = error_log_due(m, &suppressed);
	pthread_mutex_unlock(&m->lock);

	if (error != 0) {
		log_control_error(name, error, due, suppressed);
		return (-error);
	}
	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_NONE, "tlv320aic3104: %s = %ld %ld", name,
		    v[0], v[1]);
	return (1);
}

static int
master_volume_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (volume_ctl(m, set, value, "Master Playback Volume",
	    m->codec.state.dac_vol, aic3104_set_dac_vol,
	    aic3104_dac_vol_from_ctl, aic3104_dac_vol_to_ctl));
}

static int
master_switch_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (switch_ctl(m, set, value, "Master Playback Switch",
	    m->codec.state.dac_on, aic3104_set_dac_on));
}

static int
headphone_switch_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (switch_ctl(m, set, value, "Headphone Playback Switch",
	    m->codec.state.hp_on, aic3104_set_hp_on));
}

static int
speaker_switch_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (switch_ctl(m, set, value, "Speaker Playback Switch",
	    m->codec.state.spk_on, aic3104_set_spk_on));
}

static int
mic_volume_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (volume_ctl(m, set, value, "Mic Capture Volume",
	    m->codec.state.pga_gain, aic3104_set_pga, aic3104_pga_from_ctl,
	    aic3104_pga_to_ctl));
}

static int
mic_switch_ctl(ado_ctrl_delement_t *delem, int const set,
    struct snd_ctl_elem_value *const value)
{
	struct aic3104_mixer *m = delem->hwc;

	return (switch_ctl(m, set, value, "Mic Capture Switch",
	    m->codec.state.mic_on, aic3104_set_mic_on));
}

/* Creates one stereo volume control; returns 0 or an errno. */
static int
create_volume(struct aic3104_mixer *m, enum pcm_chn_type type, const char *name,
    const ado_ctrl_element_volume_range_t *range, ado_control_t cb)
{
	snd_ctl_elem_info_t info = { 0 };
	int error;

	error = ado_ctrl_volume_info_init(&info,
	    ado_ctrl_mixer_get_devno(m->mixer), type, name, 0, 2, range);
	if (error != 0)
		return (error);
	/* The range gives the dB scale that amixer shows. */
	if (ado_ctrl_volume_create(ado_ctrl_get_card(m->ctrl), &info, m, range,
		SNDRV_CTL_TLVT_DB_MINMAX, cb, NULL, NULL) == NULL)
		return (errno != 0 ? errno : ENOMEM);
	return (0);
}

/* Creates one stereo switch control; returns 0 or an errno. */
static int
create_switch(struct aic3104_mixer *m, enum pcm_chn_type type, const char *name,
    ado_control_t cb)
{
	snd_ctl_elem_info_t info = { 0 };
	int error;

	error = ado_ctrl_switch_info_init(&info,
	    ado_ctrl_mixer_get_devno(m->mixer), type, name, 0, 2);
	if (error != 0)
		return (error);
	if (ado_ctrl_switch_create(ado_ctrl_get_card(m->ctrl), &info, m, cb,
		NULL, NULL) == NULL)
		return (errno != 0 ? errno : ENOMEM);
	return (0);
}

/*
 * Creates the controls: Master volume and switch, a Headphone and a
 * Speaker switch for the outputs that are powered, and the Mic volume and
 * switch. Returns 0 or an errno; the card destroys what was created when
 * it goes away.
 */
static int
create_controls(struct aic3104_mixer *m)
{
	/*
	 * io-snd volumes start at the lowest step, so the ranges count up
	 * from 0 (the playback volume register counts down; see
	 * aic3104_dac_vol_from_ctl()).
	 */
	const ado_ctrl_element_volume_range_t master_range = {
		.min = 0,
		.max = AIC3104_DAC_VOL_MAX,
		.min_dB = AIC3104_DAC_VOL_DB_MIN,
		.max_dB = AIC3104_DAC_VOL_DB_MAX,
	};
	const ado_ctrl_element_volume_range_t mic_range = {
		.min = 0,
		.max = AIC3104_ADC_PGA_GAIN_MAX,
		.min_dB = AIC3104_PGA_DB_MIN,
		.max_dB = AIC3104_PGA_DB_MAX,
	};
	int error;

	error = create_volume(m, ADO_PCM_CHANNEL_PLAYBACK,
	    ADO_CTRL_ELEM_NAME_MASTER, &master_range, master_volume_ctl);
	if (error == 0)
		error = create_switch(m, ADO_PCM_CHANNEL_PLAYBACK,
		    ADO_CTRL_ELEM_NAME_MASTER, master_switch_ctl);
	if (error == 0 && m->opts.out_hp)
		error = create_switch(m, ADO_PCM_CHANNEL_PLAYBACK,
		    ADO_CTRL_ELEM_NAME_HP, headphone_switch_ctl);
	if (error == 0 && m->opts.out_spk)
		error = create_switch(m, ADO_PCM_CHANNEL_PLAYBACK,
		    ADO_CTRL_ELEM_NAME_SPK, speaker_switch_ctl);
	if (error == 0)
		error = create_volume(m, ADO_PCM_CHANNEL_CAPTURE,
		    ADO_CTRL_ELEM_NAME_MIC, &mic_range, mic_volume_ctl);
	if (error == 0)
		error = create_switch(m, ADO_PCM_CHANNEL_CAPTURE,
		    ADO_CTRL_ELEM_NAME_MIC, mic_switch_ctl);
	return (error);
}

/* The rate flags of the PCM capabilities and the rates they stand for. */
static const struct {
	uint32_t flag;
	uint32_t hz;
} rate_flags[] = {
	{ ADO_PCM_RATE_8000, 8000 },
	{ ADO_PCM_RATE_11025, 11025 },
	{ ADO_PCM_RATE_16000, 16000 },
	{ ADO_PCM_RATE_22050, 22050 },
	{ ADO_PCM_RATE_24000, 24000 },
	{ ADO_PCM_RATE_32000, 32000 },
	{ ADO_PCM_RATE_44100, 44100 },
	{ ADO_PCM_RATE_48000, 48000 },
};

/*
 * Called by the I2S driver right after it opened the mixer, once for
 * playback and once for capture (when the card has a capture device).
 * caps holds what the I2S driver can do; this narrows it to what the codec
 * can do with the clock set-up: S16_LE and S32_LE, the rates the clock
 * plan can make, two interleaved voices. Returns 0 or an errno.
 */
static int32_t
stream_capabilities(ado_ctrl_mixer_dll_t *const mixer, uint32_t const stream_id,
    ado_pcm_cap_t *const caps)
{
	struct aic3104_mixer *m = ado_ctrl_mixer_get_context(mixer);
	uint32_t rates = 0;
	size_t i;

	(void)stream_id; /* one DAC and one ADC: the stream is the direction */
	if (m == NULL) {
		ado_error_fmt("tlv320aic3104: no mixer context");
		return (EINVAL);
	}
	if ((caps->chn_flags & SNDRV_PCM_INFO_INTERLEAVED) == 0) {
		ado_error_fmt("tlv320aic3104: interleaved samples are needed");
		return (EINVAL);
	}
	caps->formats &= ADO_PCM_FMTBIT_S16_LE | ADO_PCM_FMTBIT_S32_LE;
	if (caps->formats == 0) {
		ado_error_fmt("tlv320aic3104: S16_LE or S32_LE is needed");
		return (EINVAL);
	}
	if (caps->min_voices > 2 || caps->max_voices < 2) {
		ado_error_fmt("tlv320aic3104: two voices are needed");
		return (EINVAL);
	}
	caps->min_voices = 2;
	caps->max_voices = 2;

	pthread_mutex_lock(&m->lock);
	for (i = 0; i < sizeof(rate_flags) / sizeof(rate_flags[0]); i++)
		if ((caps->rates & rate_flags[i].flag) != 0 &&
		    aic3104_rate_ok(&m->codec, rate_flags[i].hz))
			rates |= rate_flags[i].flag;
	pthread_mutex_unlock(&m->lock);
	caps->rates = rates;
	if (rates == 0) {
		ado_error_fmt("tlv320aic3104: none of the sample rates works "
			      "with this clock set-up");
		return (EINVAL);
	}
	return (0);
}

/*
 * Called by the I2S driver when a stream is opened and its rate is not the
 * one of the last open (so not at every open), with the I2S driver's lock
 * held. Playback and capture share the codec's clocks, so a change is
 * refused while the other direction is open. Returns 0 or an errno.
 */
static int32_t
stream_setup(ado_ctrl_mixer_dll_t *mixer, const ado_pcm_format_t *format,
    bool playback)
{
	struct aic3104_mixer *m = ado_ctrl_mixer_get_context(mixer);
	const char *dir = playback ? "playback" : "capture";
	uint8_t word_bits = format_word_bits(format->format);
	int error = 0;

	if (m == NULL) {
		ado_error_fmt("tlv320aic3104: no mixer context");
		return (EINVAL);
	}
	if (word_bits == 0)
		return (EINVAL);

	pthread_mutex_lock(&m->lock);
	if ((uint32_t)format->rate != m->codec.rate ||
	    word_bits != m->codec.word_bits) {
		if (playback ? m->adc_in_use : m->dac_in_use)
			error = EBUSY;
		else
			error = aic3104_set_rate(&m->codec,
			    (uint32_t)format->rate, word_bits);
	}
	if (error == 0) {
		if (playback)
			m->dac_in_use = true;
		else
			m->adc_in_use = true;
	}
	pthread_mutex_unlock(&m->lock);

	if (error == ETIMEDOUT)
		ado_error_fmt("tlv320aic3104: %s at %d Hz: the codec did not "
			      "power up (status bits 0x%02x missing)",
		    dir, (int)format->rate, m->codec.power_missing);
	else if (error != 0 && error != EBUSY)
		ado_error_fmt("tlv320aic3104: %s at %d Hz: %s", dir,
		    (int)format->rate, strerror(error));
	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: %s setup: %d Hz, format %d: %s", dir,
		    (int)format->rate, (int)format->format,
		    error == 0 ? "ok" : strerror(error));
	return (error);
}

static int32_t
playback_stream_setup(ado_ctrl_mixer_dll_t *const mixer,
    ado_pcm_format_t const *const format, uint32_t const stream_id)
{
	(void)stream_id;
	return (stream_setup(mixer, format, true));
}

static int32_t
capture_stream_setup(ado_ctrl_mixer_dll_t *const mixer,
    ado_pcm_format_t const *const format, uint32_t const stream_id)
{
	(void)stream_id;
	return (stream_setup(mixer, format, false));
}

/*
 * Called by the I2S driver at every close of a stream. Only the in-use
 * flag changes. The codec stays powered: the next open at the same rate
 * gets no setup call, so anything switched off here would stay off.
 */
static void
stream_release(ado_ctrl_mixer_dll_t *mixer, bool playback)
{
	struct aic3104_mixer *m = ado_ctrl_mixer_get_context(mixer);

	if (m == NULL)
		return;
	pthread_mutex_lock(&m->lock);
	if (playback)
		m->dac_in_use = false;
	else
		m->adc_in_use = false;
	pthread_mutex_unlock(&m->lock);
	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_NONE, "tlv320aic3104: %s release",
		    playback ? "playback" : "capture");
}

static void
playback_stream_release(ado_ctrl_mixer_dll_t *const mixer,
    uint32_t const stream_id)
{
	(void)stream_id;
	stream_release(mixer, true);
}

static void
capture_stream_release(ado_ctrl_mixer_dll_t *const mixer,
    uint32_t const stream_id)
{
	(void)stream_id;
	stream_release(mixer, false);
}

/*
 * Called by io-snd when it loads the DLL, to check that the DLL was built
 * for this io-snd: the major version of the audio driver interface and
 * the minor version of the I2S mixer interface.
 */
void
dll_version(int *const major, int *const minor, char const **const date)
{
	*major = ADO_MAJOR_VERSION;
	*minor = I2S_MIXER_MINOR_VERSION;
	*date = __DATE__;
}

/*
 * Called by the I2S driver during its card set-up, from io-snd's start-up
 * thread. params points to an ado_mixer_dll_params_i2s_t with the
 * formats the I2S driver starts with; callbacks to the table of stream
 * callbacks we fill in. Returns 0, or a negative errno, in which case the
 * I2S driver gives up its card and io-snd stops with all its cards.
 */
int32_t
mixer_dll_init(ado_ctrl_t *const ctrl, ado_ctrl_mixer_dll_t *const mixer,
    void *const params, void *const callbacks, int const minor_version)
{
	ado_mixer_dll_params_i2s_t *const p = params;
	ado_mixer_dll_callbacks_i2s_t *const cb = callbacks;
	struct aic3104_mixer *m;
	struct aic3104_cfg cfg;
	char err[ERRLEN];
	int error;

	if (mixer == NULL || p == NULL || cb == NULL) {
		ado_error_fmt("tlv320aic3104: called without %s",
		    mixer == NULL ? "a mixer" :
			p == NULL ? "parameters" :
				    "a callback table");
		return (-EINVAL);
	}

	m = ado_calloc(1, sizeof(*m));
	if (m == NULL) {
		ado_error_fmt("tlv320aic3104: out of memory");
		return (-ENOMEM);
	}
	m->ctrl = ctrl;
	m->mixer = mixer;

	error = aic3104_opts_parse(&m->opts, dict_lookup,
	    (void *)ado_ctrl_mixer_get_dict(mixer), err, sizeof(err));
	if (error != 0) {
		ado_error_fmt("tlv320aic3104: %s", err);
		goto out_free;
	}

	ado_debug(DB_LVL_MIXER,
	    "tlv320aic3104: playback %d Hz format %d voices %d, "
	    "capture %d Hz format %d voices %d, interface minor version %d",
	    p->playback_format.rate, p->playback_format.format,
	    p->playback_format.voices, p->capture_format.rate,
	    p->capture_format.format, p->capture_format.voices, minor_version);

	error = check_start_format(&m->opts, &p->playback_format);
	if (error != 0)
		goto out_free;

	cfg.master = m->opts.master;
	cfg.clk_src = m->opts.clk_src;
	cfg.mclk_hz = m->opts.mclk_hz;
	cfg.micbias = m->opts.micbias;
	cfg.out_hp = m->opts.out_hp;
	cfg.out_spk = m->opts.out_spk;
	cfg.nohw = m->opts.cache;

	if (m->opts.cache) {
		aic3104_attach(&m->codec, &cfg, NULL, NULL);
	} else {
		char path[16];

		snprintf(path, sizeof(path), "/dev/i2c%u", m->opts.i2cdev);
		error = aic3104_i2c_open(&m->i2c, path, m->opts.i2caddr);
		if (error != 0) {
			ado_error_fmt("tlv320aic3104: cannot open %s: %s", path,
			    strerror(error));
			goto out_free;
		}
		m->i2c_open = true;
		aic3104_attach(&m->codec, &cfg, &aic3104_i2c_ops, &m->i2c);
	}
	if (m->opts.verbose >= 2)
		aic3104_regmap_set_trace(&m->codec.rm, trace_write, NULL);

	error = pthread_mutex_init(&m->lock, NULL);
	if (error != 0) {
		ado_error_fmt("tlv320aic3104: cannot create the lock: %s",
		    strerror(error));
		goto out_close_i2c;
	}

	error = aic3104_probe(&m->codec);
	if (error != 0) {
		ado_error_fmt("tlv320aic3104: no TLV320AIC3104 at 0x%02x on "
			      "/dev/i2c%u: %s",
		    m->opts.i2caddr, m->opts.i2cdev, strerror(error));
		goto out_destroy_lock;
	}

	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: options: i2cdev=%u i2caddr=0x%02x "
		    "clk_mode=%s clk_src=%s mclk=%u micbias=%u output=%s "
		    "backend=%s",
		    m->opts.i2cdev, m->opts.i2caddr,
		    m->opts.master ? "master" : "slave",
		    m->opts.clk_src == AIC3104_CLK_MCLK ? "mclk" : "bclk",
		    m->opts.mclk_hz, m->opts.micbias,
		    m->opts.out_hp && m->opts.out_spk ? "all" :
			m->opts.out_hp		      ? "headphone" :
							"speaker",
		    m->opts.cache ? "cache" : "i2c");

	error = aic3104_init(&m->codec, (uint32_t)p->playback_format.rate,
	    format_word_bits(p->playback_format.format));
	if (error == ETIMEDOUT) {
		ado_error_fmt("tlv320aic3104: the codec did not power up "
			      "(status bits 0x%02x missing)",
		    m->codec.power_missing);
		goto out_shutdown;
	} else if (error != 0) {
		ado_error_fmt("tlv320aic3104: cannot set up the codec at "
			      "%d Hz: %s",
		    (int)p->playback_format.rate, strerror(error));
		goto out_shutdown;
	}

	error = create_controls(m);
	if (error != 0) {
		ado_error_fmt("tlv320aic3104: cannot create the controls: %s",
		    strerror(error));
		goto out_shutdown;
	}

	cb->playback_stream_capabilities = stream_capabilities;
	cb->playback_stream_setup = playback_stream_setup;
	cb->playback_stream_trigger = NULL;
	cb->playback_stream_release = playback_stream_release;
	cb->capture_stream_capabilities = stream_capabilities;
	cb->capture_stream_setup = capture_stream_setup;
	cb->capture_stream_trigger = NULL;
	cb->capture_stream_release = capture_stream_release;

	ado_ctrl_mixer_set_context(mixer, m);
	/* DB_LVL_NONE: logged at every io-snd verbosity. */
	if (m->opts.cache)
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: cache mode (no codec), %d Hz, %s, %s, "
		    "driver %s",
		    (int)p->playback_format.rate,
		    m->opts.master ? "master" : "slave",
		    m->opts.clk_src == AIC3104_CLK_MCLK ? "mclk" : "bclk",
		    AIC3104_VERSION);
	else
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: codec at 0x%02x on /dev/i2c%u, %d Hz, "
		    "%s, %s, driver %s",
		    m->opts.i2caddr, m->opts.i2cdev,
		    (int)p->playback_format.rate,
		    m->opts.master ? "master" : "slave",
		    m->opts.clk_src == AIC3104_CLK_MCLK ? "mclk" : "bclk",
		    AIC3104_VERSION);
	return (0);

out_shutdown:
	aic3104_shutdown(&m->codec);
out_destroy_lock:
	pthread_mutex_destroy(&m->lock);
out_close_i2c:
	if (m->i2c_open)
		aic3104_i2c_close(&m->i2c);
out_free:
	ado_free(m);
	return (-error);
}

/*
 * Called by the I2S driver when its card is destroyed, from io-snd's
 * thread that stops the card. Powers the codec down and frees what
 * mixer_dll_init() set up. The controls are gone by then: the card owns
 * them.
 */
void
mixer_dll_deinit(ado_ctrl_mixer_dll_t *const mixer)
{
	struct aic3104_mixer *m;
	uint32_t errors;

	m = ado_ctrl_mixer_get_context(mixer);
	if (m == NULL)
		return;
	ado_ctrl_mixer_set_context(mixer, NULL);

	pthread_mutex_lock(&m->lock);
	errors = m->codec.rm.errors;
	aic3104_shutdown(&m->codec);
	errors = m->codec.rm.errors - errors;
	pthread_mutex_unlock(&m->lock);
	if (errors != 0)
		ado_error_fmt("tlv320aic3104: %u transfers failed while "
			      "powering the codec down",
		    errors);

	pthread_mutex_destroy(&m->lock);
	if (m->i2c_open)
		aic3104_i2c_close(&m->i2c);
	ado_debug(DB_LVL_NONE, "tlv320aic3104: unloaded");
	ado_free(m);
}
