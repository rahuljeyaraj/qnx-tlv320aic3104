/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 *
 * io-snd API usage modelled on QNX sndrv-mixer-wm8960 (Apache-2.0).
 */

/*
 * The io-snd mixer DLL entry points. The I2S driver sndrv-ctrl-bcm2711_pcm
 * loads this DLL when its [ctrl] section names our [mixer] section with
 * mixer_id, calls mixer_dll_init() while it sets up its card, and
 * mixer_dll_deinit() when the card goes away.
 *
 * This version checks the options, finds the codec on the I2C bus (or
 * runs without one with backend=cache), and does nothing more with it.
 * It gives the I2S driver no stream callbacks and the card no controls.
 */

#include <errno.h>
#include <snd/audio_driver.h>
#include <snd/mixer/i2s_codec_dll.h>
#include <stdio.h>
#include <string.h>

#include "aic3104_clock.h"
#include "aic3104_i2c.h"
#include "aic3104_opts.h"
#include "aic3104_regmap.h"
#include "version.h"

/* The entry points are the only symbols io-snd may see. */
#define AIC3104_EXPORT __attribute__((visibility("default")))

/* The longest option message: "key=value: reason". */
#define ERRLEN 128

struct aic3104_mixer {
	ado_ctrl_t *ctrl;
	ado_ctrl_mixer_dll_t *mixer;
	struct aic3104_opts opts;
	struct aic3104_i2c i2c;
	bool i2c_open;
	struct aic3104_regmap rm;
	int32_t rate;
	uint8_t word_bits;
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
 * The word length of the I2S frame for the PCM format the I2S driver
 * starts with: the codec's serial port has to match it. Returns 0 for a
 * format the driver does not offer.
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
check_start_format(const struct aic3104_mixer *m,
    const ado_pcm_format_t *playback)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;

	if (format_word_bits(playback->format) == 0) {
		ado_error_fmt("tlv320aic3104: the I2S driver starts with "
			      "PCM format %d: only S16_LE and S32_LE work",
		    (int)playback->format);
		return (EINVAL);
	}
	req.rate = (uint32_t)playback->rate;
	req.src = m->opts.clk_src;
	req.mclk_hz = m->opts.mclk_hz;
	req.word_bits = m->word_bits;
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
	m->rate = p->playback_format.rate;
	m->word_bits = format_word_bits(p->playback_format.format);

	ado_debug(DB_LVL_MIXER,
	    "tlv320aic3104: playback %d Hz format %d voices %d, "
	    "capture %d Hz format %d voices %d, interface minor version %d",
	    p->playback_format.rate, p->playback_format.format,
	    p->playback_format.voices, p->capture_format.rate,
	    p->capture_format.format, p->capture_format.voices, minor_version);

	error = check_start_format(m, &p->playback_format);
	if (error != 0)
		goto out_free;

	if (m->opts.cache) {
		aic3104_regmap_init(&m->rm, NULL, NULL);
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
		aic3104_regmap_init(&m->rm, &aic3104_i2c_ops, &m->i2c);
	}

	error = aic3104_regmap_probe(&m->rm);
	if (error != 0) {
		ado_error_fmt("tlv320aic3104: no TLV320AIC3104 at 0x%02x on "
			      "/dev/i2c%u: %s",
		    m->opts.i2caddr, m->opts.i2cdev, strerror(error));
		goto out_close_i2c;
	}

	if (m->opts.verbose >= 1)
		ado_debug(DB_LVL_MIXER,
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

	/* No stream callbacks yet: the I2S driver skips NULL entries. */
	cb->playback_stream_capabilities = NULL;
	cb->playback_stream_setup = NULL;
	cb->playback_stream_trigger = NULL;
	cb->playback_stream_release = NULL;
	cb->capture_stream_capabilities = NULL;
	cb->capture_stream_setup = NULL;
	cb->capture_stream_trigger = NULL;
	cb->capture_stream_release = NULL;

	ado_ctrl_mixer_set_context(mixer, m);
	/* DB_LVL_NONE: logged at every io-snd verbosity. */
	if (m->opts.cache)
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: cache mode (no codec), %d Hz, %s, %s, "
		    "driver %s",
		    m->rate, m->opts.master ? "master" : "slave",
		    m->opts.clk_src == AIC3104_CLK_MCLK ? "mclk" : "bclk",
		    AIC3104_VERSION);
	else
		ado_debug(DB_LVL_NONE,
		    "tlv320aic3104: codec at 0x%02x on /dev/i2c%u, %d Hz, "
		    "%s, %s, driver %s",
		    m->opts.i2caddr, m->opts.i2cdev, m->rate,
		    m->opts.master ? "master" : "slave",
		    m->opts.clk_src == AIC3104_CLK_MCLK ? "mclk" : "bclk",
		    AIC3104_VERSION);
	return (0);

out_close_i2c:
	if (m->i2c_open)
		aic3104_i2c_close(&m->i2c);
out_free:
	ado_free(m);
	return (-error);
}

/*
 * Called by the I2S driver when its card is destroyed, from io-snd's
 * thread that stops the card. Frees what mixer_dll_init() set up.
 */
void
mixer_dll_deinit(ado_ctrl_mixer_dll_t *const mixer)
{
	struct aic3104_mixer *m;

	m = ado_ctrl_mixer_get_context(mixer);
	if (m == NULL)
		return;
	ado_ctrl_mixer_set_context(mixer, NULL);
	if (m->i2c_open)
		aic3104_i2c_close(&m->i2c);
	ado_debug(DB_LVL_NONE, "tlv320aic3104: unloaded");
	ado_free(m);
}
