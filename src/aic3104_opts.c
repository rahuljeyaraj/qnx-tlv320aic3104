/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The checks of the [mixer] options. See aic3104_opts.h.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "aic3104_opts.h"

/*
 * Reads an unsigned number, in decimal or in hexadecimal with a 0x
 * prefix, and nothing else: no sign, no blanks, no trailing text.
 */
static bool
parse_number(const char *s, uint32_t *out)
{
	uint64_t n = 0;
	unsigned base = 10, digit;

	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		base = 16;
		s += 2;
	}
	if (*s == '\0')
		return (false);
	for (; *s != '\0'; s++) {
		if (*s >= '0' && *s <= '9')
			digit = *s - '0';
		else if (base == 16 && *s >= 'a' && *s <= 'f')
			digit = *s - 'a' + 10;
		else if (base == 16 && *s >= 'A' && *s <= 'F')
			digit = *s - 'A' + 10;
		else
			return (false);
		n = n * base + digit;
		if (n > UINT32_MAX)
			return (false);
	}
	*out = (uint32_t)n;
	return (true);
}

static int
fail(char *err, size_t errlen, const char *key, const char *value,
    const char *why)
{
	if (errlen > 0)
		snprintf(err, errlen, "%s=%s: %s", key, value, why);
	return (EINVAL);
}

/* A number from min to max, for the option key; returns the value. */
static int
number_option(aic3104_opt_lookup lookup, void *arg, const char *key,
    uint32_t min, uint32_t max, const char *why, uint32_t *out, char *err,
    size_t errlen)
{
	const char *v;
	uint32_t n;

	v = lookup(arg, key);
	if (v == NULL)
		return (0);
	if (!parse_number(v, &n) || n < min || n > max)
		return (fail(err, errlen, key, v, why));
	*out = n;
	return (0);
}

/* One of the words in names, for the option key; returns its index. */
static int
word_option(aic3104_opt_lookup lookup, void *arg, const char *key,
    const char *const *names, size_t nnames, const char *why, unsigned *out,
    char *err, size_t errlen)
{
	const char *v;
	size_t i;

	v = lookup(arg, key);
	if (v == NULL)
		return (0);
	for (i = 0; i < nnames; i++) {
		if (strcmp(v, names[i]) == 0) {
			*out = (unsigned)i;
			return (0);
		}
	}
	return (fail(err, errlen, key, v, why));
}

#define NELEM(a) (sizeof(a) / sizeof((a)[0]))

int
aic3104_opts_parse(struct aic3104_opts *o, aic3104_opt_lookup lookup, void *arg,
    char *err, size_t errlen)
{
	static const char *const clk_modes[] = { "master", "slave" };
	static const char *const clk_srcs[] = { "mclk", "bclk" };
	/* In the order of the codes of register 25 D7-D6. */
	static const char *const micbias[] = { "off", "2.0", "2.5", "avdd" };
	static const char *const outputs[] = { "all", "headphone", "speaker" };
	static const char *const backends[] = { "i2c", "cache" };
	struct aic3104_opts t;
	unsigned mode, src, bias, output, backend;
	uint32_t n;
	int error;

	t.i2cdev = AIC3104_I2CDEV_DEFAULT;
	t.i2caddr = AIC3104_I2CADDR_DEFAULT;
	t.master = true;
	t.clk_src = AIC3104_CLK_MCLK;
	t.mclk_hz = AIC3104_MCLK_DEFAULT;
	t.micbias = 2;
	t.out_hp = true;
	t.out_spk = true;
	t.cache = false;
	t.verbose = 0;
	mode = 0;
	src = 0;
	bias = t.micbias;
	output = 0;
	backend = 0;

	n = t.i2cdev;
	error = number_option(lookup, arg, "i2cdev", 0, AIC3104_I2CDEV_MAX,
	    "must be 0 to 9", &n, err, errlen);
	if (error != 0)
		return (error);
	t.i2cdev = (uint8_t)n;

	n = t.i2caddr;
	error = number_option(lookup, arg, "i2caddr", AIC3104_I2CADDR_MIN,
	    AIC3104_I2CADDR_MAX, "must be 0x08 to 0x77", &n, err, errlen);
	if (error != 0)
		return (error);
	t.i2caddr = (uint8_t)n;

	error = word_option(lookup, arg, "clk_mode", clk_modes,
	    NELEM(clk_modes), "must be master or slave", &mode, err, errlen);
	if (error != 0)
		return (error);
	t.master = mode == 0;

	error = word_option(lookup, arg, "clk_src", clk_srcs, NELEM(clk_srcs),
	    "must be mclk or bclk", &src, err, errlen);
	if (error != 0)
		return (error);
	t.clk_src = src == 0 ? AIC3104_CLK_MCLK : AIC3104_CLK_BCLK;
	if (t.clk_src == AIC3104_CLK_BCLK && t.master)
		return (fail(err, errlen, "clk_src", "bclk",
		    "needs clk_mode=slave"));

	error = number_option(lookup, arg, "mclk", AIC3104_MCLK_MIN,
	    AIC3104_MCLK_MAX, "must be 512000 to 50000000", &t.mclk_hz, err,
	    errlen);
	if (error != 0)
		return (error);

	error = word_option(lookup, arg, "micbias", micbias, NELEM(micbias),
	    "must be off, 2.0, 2.5 or avdd", &bias, err, errlen);
	if (error != 0)
		return (error);
	t.micbias = (uint8_t)bias;

	error = word_option(lookup, arg, "output", outputs, NELEM(outputs),
	    "must be headphone, speaker or all", &output, err, errlen);
	if (error != 0)
		return (error);
	t.out_hp = output != 2;
	t.out_spk = output != 1;

	error = word_option(lookup, arg, "backend", backends, NELEM(backends),
	    "must be i2c or cache", &backend, err, errlen);
	if (error != 0)
		return (error);
	t.cache = backend == 1;

	n = t.verbose;
	error = number_option(lookup, arg, "verbose", 0, AIC3104_VERBOSE_MAX,
	    "must be 0, 1 or 2", &n, err, errlen);
	if (error != 0)
		return (error);
	t.verbose = (uint8_t)n;

	*o = t;
	return (0);
}
