/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The TLV320AIC3104 codec core: the sequences that bring the codec up and
 * down, change its sample rate, and set the values behind the mixer
 * controls. Plain C99, no QNX headers: it reaches the codec only through
 * the register map, so the same code runs on the I2C device, on the
 * simulated codec of the host tests, and in cache mode.
 *
 * Functions return 0 or a positive errno. The core does not lock: the
 * caller serialises every call on one struct aic3104.
 */

#ifndef AIC3104_H
#define AIC3104_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aic3104_clock.h"
#include "aic3104_regmap.h"

/*
 * The control values the driver starts with. The volumes use the coding of
 * the registers: 0 is 0 dB.
 */
#define AIC3104_DEFAULT_DAC_VOL	 40 /* 20 dB below full scale */
#define AIC3104_DEFAULT_PGA_GAIN 40 /* 20 dB */

/*
 * The range of the playback volume control and the microphone gain
 * control, in hundredths of a dB (SLAS510G Tables 10-49 and 10-21).
 */
#define AIC3104_DAC_VOL_DB_MIN (-6350)
#define AIC3104_DAC_VOL_DB_MAX 0
#define AIC3104_PGA_DB_MIN     0
#define AIC3104_PGA_DB_MAX     5950

/*
 * How long to wait for the modules to power up, and how often to look
 * (SLAS510G section 10.6, register 94). The datasheet gives no time.
 */
#define AIC3104_POWER_POLL_MS	 5
#define AIC3104_POWER_TIMEOUT_MS 500

/*
 * How long the PLL is given to settle after it is turned on, before the
 * converters start. The datasheet gives no time; without a wait, a rate
 * change onto the PLL starts with a pop on the HAT.
 */
#define AIC3104_PLL_SETTLE_MS 100

struct aic3104_cfg { /* from the [mixer] options */
	bool master; /* the codec drives BCLK and WCLK */
	enum aic3104_clk_src clk_src;
	uint32_t mclk_hz;
	/* Register 25 D7-D6: 0 off, 1 2.0 V, 2 2.5 V, 3 AVDD. */
	uint8_t micbias;
	bool out_hp;  /* power the headphone drivers */
	bool out_spk; /* power the line output drivers */
	bool nohw;    /* cache mode: no probe check, no power-status wait */
};

/*
 * The values of the controls. They are kept across rate changes and are
 * what the registers hold once the setters have succeeded. Index 0 is the
 * left channel, 1 the right.
 */
struct aic3104_state {
	uint8_t dac_vol[2];  /* 0..127, register coding: 0 is 0 dB */
	bool dac_on[2];	     /* false: the DAC is muted */
	bool hp_on[2];	     /* false: the headphone driver is muted */
	bool spk_on[2];	     /* false: the line output driver is muted */
	uint8_t pga_gain[2]; /* 0..119, 0.5 dB steps */
	bool mic_on[2];	     /* false: the ADC PGA is muted */
};

struct aic3104 {
	struct aic3104_cfg cfg;
	struct aic3104_state state;
	struct aic3104_regmap rm; /* rm.errors counts the failed transfers */
	uint32_t rate;		  /* the running rate, 0 until it is set up */
	uint8_t word_bits;	  /* the running I2S word length, 16 or 32 */
	uint32_t power_timeouts;  /* power-status waits that ran out */
	/* The power-status bits that never came up in the last timeout. */
	uint8_t power_missing;
};

/*
 * Sets up a for cfg on the bus ops, or on no bus when ops is NULL, with
 * every control at its default and nothing sent to the codec. Called by the
 * mixer DLL when io-snd loads it.
 */
void aic3104_attach(struct aic3104 *a, const struct aic3104_cfg *cfg,
    const struct aic3104_bus_ops *ops, void *arg);

/*
 * Finds the codec and resets it (SLAS510G section 10.3.1): the first
 * access to the chip. Returns the errno of the bus when nothing answers,
 * or EIO if a register that must read back as its reset value does not.
 * With cfg.nohw nothing is checked and no read is made.
 */
int aic3104_probe(struct aic3104 *a);

/*
 * Brings the codec up for rate and word_bits (16 or 32) after a reset.
 * Everything is set up with the DACs muted, which are unmuted last, so
 * that no sound comes out while drivers power on. Returns EINVAL for a
 * rate or word length the clock set-up cannot do, ETIMEDOUT if a module
 * never powers up, or the errno of the bus. After a failure the caller
 * calls aic3104_shutdown().
 */
int aic3104_init(struct aic3104 *a, uint32_t rate, uint8_t word_bits);

/*
 * Changes the sample rate or the word length of the running codec. The
 * converters are stopped while the clocks change. Does nothing when both
 * are as they are. On failure a->rate is 0 and the codec is muted.
 */
int aic3104_set_rate(struct aic3104 *a, uint32_t rate, uint8_t word_bits);

/*
 * Powers the codec down in the order of SLAS510G section 10.3. Best
 * effort: a failed write is counted in a->rm.errors and the rest still
 * runs, so it also cleans up after a failed aic3104_init().
 */
void aic3104_shutdown(struct aic3104 *a);

/*
 * The setters write the registers and change a->state only for the
 * channels that were written. Each returns EINVAL for a value out of range
 * before it writes anything. The mute setters and aic3104_set_hp_on() and
 * aic3104_set_spk_on() take the channels' on states; the last two return
 * ENODEV when that output driver is not powered (cfg.out_hp, cfg.out_spk).
 */
int aic3104_set_dac_vol(struct aic3104 *a, const uint8_t v[2]);
int aic3104_set_dac_on(struct aic3104 *a, const bool on[2]);
int aic3104_set_hp_on(struct aic3104 *a, const bool on[2]);
int aic3104_set_spk_on(struct aic3104 *a, const bool on[2]);
int aic3104_set_pga(struct aic3104 *a, const uint8_t gain[2]);
int aic3104_set_mic_on(struct aic3104 *a, const bool on[2]);

/*
 * Whether the clock set-up can run the converters at rate. With the bit
 * clock as the source, the answer holds when either word length works.
 */
bool aic3104_rate_ok(const struct aic3104 *a, uint32_t rate);

/*
 * Control values and register values. The playback volume control counts
 * up from the quietest step (0 is -63.5 dB), the register counts the
 * attenuation. The gain control and the register are the same number.
 * The from_ctl functions return EINVAL for a value out of range and then
 * leave *reg alone.
 */
int aic3104_dac_vol_from_ctl(long ctl, uint8_t *reg);
long aic3104_dac_vol_to_ctl(uint8_t reg);
int aic3104_pga_from_ctl(long ctl, uint8_t *reg);
long aic3104_pga_to_ctl(uint8_t reg);

#endif /* AIC3104_H */
