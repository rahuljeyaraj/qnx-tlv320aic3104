/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The options of the [mixer] section of the io-snd configuration file,
 * checked and turned into one structure. Plain C99, no QNX headers: the
 * caller supplies the lookup of a key, so the checks run in the host
 * tests. docs/usage.md describes each option.
 */

#ifndef AIC3104_OPTS_H
#define AIC3104_OPTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aic3104_clock.h"

/* The defaults, for the Seeed ReSpeaker 2-Mics Pi HAT v2.0. */
#define AIC3104_I2CDEV_DEFAULT	1
#define AIC3104_I2CDEV_MAX	9
#define AIC3104_I2CADDR_DEFAULT 0x18
/* The 7-bit addresses outside the ranges reserved by the I2C bus. */
#define AIC3104_I2CADDR_MIN  0x08
#define AIC3104_I2CADDR_MAX  0x77
#define AIC3104_MCLK_DEFAULT 24576000u
/* The MCLK input range (SLAS510G section 10.3.3). */
#define AIC3104_MCLK_MIN    512000u
#define AIC3104_MCLK_MAX    50000000u
#define AIC3104_VERBOSE_MAX 2

struct aic3104_opts {
	uint8_t i2cdev;	 /* /dev/i2c<N> */
	uint8_t i2caddr; /* 7-bit address */
	bool master;	 /* the codec drives BCLK and WCLK */
	enum aic3104_clk_src clk_src;
	uint32_t mclk_hz;
	/* Register 25 D7-D6: 0 off, 1 2.0 V, 2 2.5 V, 3 AVDD. */
	uint8_t micbias;
	bool out_hp;	 /* power the headphone drivers */
	bool out_spk;	 /* power the line output drivers */
	bool cache;	 /* backend=cache: no codec, no I2C */
	uint8_t verbose; /* 0, 1 or 2 */
};

/*
 * Returns the value of key, or NULL if the configuration has none. The
 * string stays valid for the duration of aic3104_opts_parse().
 */
typedef const char *(*aic3104_opt_lookup)(void *arg, const char *key);

/*
 * Fills o from the options that lookup finds, with the default for each
 * one it does not find. Called by the mixer DLL when io-snd loads it.
 *
 * Returns 0, or EINVAL for a value that is not allowed or a combination
 * that does not work. Then o is not changed, and err holds a message that
 * names the key, such as "i2caddr=0x78: must be 0x08 to 0x77".
 */
int aic3104_opts_parse(struct aic3104_opts *o, aic3104_opt_lookup lookup,
    void *arg, char *err, size_t errlen);

#endif /* AIC3104_OPTS_H */
