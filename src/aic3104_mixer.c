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
 * This version does not talk to the codec. It checks what io-snd passes
 * in, logs it, and gives the I2S driver no stream callbacks and the card
 * no controls.
 */

#include <snd/audio_driver.h>
#include <snd/mixer/i2s_codec_dll.h>

#include "version.h"

/* The entry points are the only symbols io-snd may see. */
#define AIC3104_EXPORT __attribute__((visibility("default")))

/* /dev/i2c<N> numbers accepted for the i2cdev option. */
#define I2CDEV_DEFAULT 1
#define I2CDEV_MAX     9

struct aic3104_mixer {
	ado_ctrl_t *ctrl;
	ado_ctrl_mixer_dll_t *mixer;
	int i2cdev;
	int32_t rate;
};

AIC3104_EXPORT void dll_version(int *const major, int *const minor,
    char const **const date);
AIC3104_EXPORT int32_t mixer_dll_init(ado_ctrl_t *const ctrl,
    ado_ctrl_mixer_dll_t *const mixer, void *const params,
    void *const callbacks, int const minor_version);
AIC3104_EXPORT void mixer_dll_deinit(ado_ctrl_mixer_dll_t *const mixer);

/*
 * Reads the i2cdev option of our [mixer] section: a single digit, the N
 * of /dev/i2c<N>. Returns 0 or EINVAL.
 */
static int
parse_i2cdev(const ado_dict_t *dict, int *i2cdev)
{
	const char *v;

	*i2cdev = I2CDEV_DEFAULT;
	v = dict != NULL ? ado_dict_key_lookup(dict, "i2cdev") : NULL;
	if (v == NULL)
		return (0);
	if (v[0] < '0' || v[0] > '0' + I2CDEV_MAX || v[1] != '\0') {
		ado_error_fmt("tlv320aic3104: i2cdev=%s: must be 0 to %d", v,
		    I2CDEV_MAX);
		return (EINVAL);
	}
	*i2cdev = v[0] - '0';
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

	error = parse_i2cdev(ado_ctrl_mixer_get_dict(mixer), &m->i2cdev);
	if (error != 0)
		goto out_free;
	m->rate = p->playback_format.rate;

	ado_debug(DB_LVL_MIXER,
	    "tlv320aic3104: playback %d Hz format %d voices %d, "
	    "capture %d Hz format %d voices %d, interface minor version %d",
	    p->playback_format.rate, p->playback_format.format,
	    p->playback_format.voices, p->capture_format.rate,
	    p->capture_format.format, p->capture_format.voices, minor_version);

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
	ado_debug(DB_LVL_NONE,
	    "tlv320aic3104: /dev/i2c%d, %d Hz, driver %s (no codec access)",
	    m->i2cdev, m->rate, AIC3104_VERSION);
	return (0);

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
	ado_debug(DB_LVL_NONE, "tlv320aic3104: unloaded");
	ado_free(m);
}
