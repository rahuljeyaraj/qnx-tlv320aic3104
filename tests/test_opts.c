/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the checks of the [mixer] options (src/aic3104_opts.c): the
 * defaults, every key with values at and beside its limits, the
 * combination that does not work, and the message that names the key.
 */

#include <errno.h>
#include <string.h>

#include "aic3104_opts.h"
#include "t.h"

#define MAXKEYS 8

/* The [mixer] section of a configuration file, as key and value pairs. */
struct conf {
	const char *key[MAXKEYS];
	const char *value[MAXKEYS];
	unsigned n;
};

static const char *
lookup(void *arg, const char *key)
{
	const struct conf *c = arg;
	unsigned i;

	for (i = 0; i < c->n; i++)
		if (strcmp(c->key[i], key) == 0)
			return (c->value[i]);
	return (NULL);
}

static void
set(struct conf *c, const char *key, const char *value)
{
	c->key[c->n] = key;
	c->value[c->n] = value;
	c->n++;
}

static char err[128];

/* Parses a configuration of up to two keys; returns the result. */
static int
parse2(struct aic3104_opts *o, const char *k1, const char *v1, const char *k2,
    const char *v2)
{
	struct conf c;

	memset(&c, 0, sizeof(c));
	err[0] = '\0';
	if (k1 != NULL)
		set(&c, k1, v1);
	if (k2 != NULL)
		set(&c, k2, v2);
	return (aic3104_opts_parse(o, lookup, &c, err, sizeof(err)));
}

static int
parse1(struct aic3104_opts *o, const char *key, const char *value)
{
	return (parse2(o, key, value, NULL, NULL));
}

/* A value that must be refused, with the message that names the key. */
static void
refused(const char *key, const char *value, const char *message)
{
	struct aic3104_opts o, before;

	memset(&o, 0x5a, sizeof(o));
	before = o;
	if (!T_EQ_U32(parse1(&o, key, value), EINVAL))
		t_diag("%s=%s", key, value);
	T_ASSERT(memcmp(&o, &before, sizeof(o)) == 0);
	if (!T_ASSERT(strcmp(err, message) == 0))
		t_diag("message \"%s\", want \"%s\"", err, message);
}

static void
accepted(struct aic3104_opts *o, const char *key, const char *value)
{
	if (!T_EQ_U32(parse1(o, key, value), 0))
		t_diag("%s=%s: %s", key, value, err);
}

static void
test_defaults(void)
{
	struct aic3104_opts o;

	memset(&o, 0x5a, sizeof(o));
	T_EQ_U32(parse2(&o, NULL, NULL, NULL, NULL), 0);
	T_EQ_U32(o.i2cdev, 1);
	T_EQ_U32(o.i2caddr, 0x18);
	T_ASSERT(o.master);
	T_EQ_U32(o.clk_src, AIC3104_CLK_MCLK);
	T_EQ_U32(o.mclk_hz, 24576000);
	T_EQ_U32(o.micbias, 2);
	T_ASSERT(o.out_hp);
	T_ASSERT(o.out_spk);
	T_ASSERT(!o.cache);
	T_EQ_U32(o.verbose, 0);
}

static void
test_i2cdev(void)
{
	struct aic3104_opts o;

	accepted(&o, "i2cdev", "0");
	T_EQ_U32(o.i2cdev, 0);
	accepted(&o, "i2cdev", "9");
	T_EQ_U32(o.i2cdev, 9);
	accepted(&o, "i2cdev", "0x3");
	T_EQ_U32(o.i2cdev, 3);
	refused("i2cdev", "10", "i2cdev=10: must be 0 to 9");
	refused("i2cdev", "-1", "i2cdev=-1: must be 0 to 9");
	refused("i2cdev", "", "i2cdev=: must be 0 to 9");
	refused("i2cdev", "x", "i2cdev=x: must be 0 to 9");
	refused("i2cdev", "1a", "i2cdev=1a: must be 0 to 9");
	refused("i2cdev", "99", "i2cdev=99: must be 0 to 9");
}

static void
test_i2caddr(void)
{
	struct aic3104_opts o;

	accepted(&o, "i2caddr", "0x18");
	T_EQ_U32(o.i2caddr, 0x18);
	accepted(&o, "i2caddr", "24");
	T_EQ_U32(o.i2caddr, 0x18);
	accepted(&o, "i2caddr", "0x5D");
	T_EQ_U32(o.i2caddr, 0x5d);
	accepted(&o, "i2caddr", "0x08");
	T_EQ_U32(o.i2caddr, 0x08);
	accepted(&o, "i2caddr", "0x77");
	T_EQ_U32(o.i2caddr, 0x77);
	refused("i2caddr", "0x07", "i2caddr=0x07: must be 0x08 to 0x77");
	refused("i2caddr", "0x78", "i2caddr=0x78: must be 0x08 to 0x77");
	refused("i2caddr", "0", "i2caddr=0: must be 0x08 to 0x77");
	refused("i2caddr", "0x", "i2caddr=0x: must be 0x08 to 0x77");
	refused("i2caddr", "0x1g", "i2caddr=0x1g: must be 0x08 to 0x77");
	refused("i2caddr", "0x100000018",
	    "i2caddr=0x100000018: must be 0x08 to 0x77");
}

static void
test_clock_options(void)
{
	struct aic3104_opts o;

	accepted(&o, "clk_mode", "master");
	T_ASSERT(o.master);
	accepted(&o, "clk_mode", "slave");
	T_ASSERT(!o.master);
	refused("clk_mode", "Master",
	    "clk_mode=Master: must be master or slave");
	refused("clk_mode", "", "clk_mode=: must be master or slave");

	accepted(&o, "clk_src", "mclk");
	T_EQ_U32(o.clk_src, AIC3104_CLK_MCLK);
	refused("clk_src", "pll", "clk_src=pll: must be mclk or bclk");

	/* The bit clock as the clock source needs the codec as the slave. */
	refused("clk_src", "bclk", "clk_src=bclk: needs clk_mode=slave");
	T_EQ_U32(parse2(&o, "clk_src", "bclk", "clk_mode", "master"), EINVAL);
	T_ASSERT(strcmp(err, "clk_src=bclk: needs clk_mode=slave") == 0);
	T_EQ_U32(parse2(&o, "clk_src", "bclk", "clk_mode", "slave"), 0);
	T_EQ_U32(o.clk_src, AIC3104_CLK_BCLK);
	T_ASSERT(!o.master);
	/* The order in the file does not matter. */
	T_EQ_U32(parse2(&o, "clk_mode", "slave", "clk_src", "bclk"), 0);

	accepted(&o, "mclk", "12288000");
	T_EQ_U32(o.mclk_hz, 12288000);
	accepted(&o, "mclk", "512000");
	T_EQ_U32(o.mclk_hz, 512000);
	accepted(&o, "mclk", "50000000");
	T_EQ_U32(o.mclk_hz, 50000000);
	accepted(&o, "mclk", "0x1770000");
	T_EQ_U32(o.mclk_hz, 24576000);
	refused("mclk", "511999", "mclk=511999: must be 512000 to 50000000");
	refused("mclk", "50000001",
	    "mclk=50000001: must be 512000 to 50000000");
	refused("mclk", "24.576M", "mclk=24.576M: must be 512000 to 50000000");
	refused("mclk", "4294967296",
	    "mclk=4294967296: must be 512000 to 50000000");
	refused("mclk", "24576000 ",
	    "mclk=24576000 : must be 512000 to 50000000");
}

static void
test_micbias(void)
{
	static const char *const words[] = { "off", "2.0", "2.5", "avdd" };
	struct aic3104_opts o;
	unsigned i;

	for (i = 0; i < 4; i++) {
		accepted(&o, "micbias", words[i]);
		T_EQ_U32(o.micbias, i);
	}
	refused("micbias", "3.0", "micbias=3.0: must be off, 2.0, 2.5 or avdd");
	refused("micbias", "AVDD",
	    "micbias=AVDD: must be off, 2.0, 2.5 or avdd");
}

static void
test_output_and_backend(void)
{
	struct aic3104_opts o;

	accepted(&o, "output", "all");
	T_ASSERT(o.out_hp && o.out_spk);
	accepted(&o, "output", "headphone");
	T_ASSERT(o.out_hp && !o.out_spk);
	accepted(&o, "output", "speaker");
	T_ASSERT(!o.out_hp && o.out_spk);
	refused("output", "both",
	    "output=both: must be headphone, speaker or all");

	accepted(&o, "backend", "i2c");
	T_ASSERT(!o.cache);
	accepted(&o, "backend", "cache");
	T_ASSERT(o.cache);
	refused("backend", "i2c ", "backend=i2c : must be i2c or cache");
	refused("backend", "sim", "backend=sim: must be i2c or cache");
}

static void
test_verbose(void)
{
	struct aic3104_opts o;

	accepted(&o, "verbose", "0");
	T_EQ_U32(o.verbose, 0);
	accepted(&o, "verbose", "1");
	T_EQ_U32(o.verbose, 1);
	accepted(&o, "verbose", "2");
	T_EQ_U32(o.verbose, 2);
	refused("verbose", "3", "verbose=3: must be 0, 1 or 2");
}

static void
test_whole_conf(void)
{
	/* The HAT's example configuration, and one that tests without it. */
	static const char *const hat_k[] = { "i2cdev", "i2caddr", "clk_mode",
		"mclk" };
	static const char *const hat_v[] = { "1", "0x18", "master",
		"24576000" };
	static const char *const cache_k[] = { "backend", "output", "verbose" };
	static const char *const cache_v[] = { "cache", "speaker", "2" };
	struct aic3104_opts o;
	struct conf c;
	unsigned i;

	memset(&c, 0, sizeof(c));
	for (i = 0; i < 4; i++)
		set(&c, hat_k[i], hat_v[i]);
	T_EQ_U32(aic3104_opts_parse(&o, lookup, &c, err, sizeof(err)), 0);
	T_EQ_U32(o.i2cdev, 1);
	T_ASSERT(o.master);

	memset(&c, 0, sizeof(c));
	for (i = 0; i < 3; i++)
		set(&c, cache_k[i], cache_v[i]);
	T_EQ_U32(aic3104_opts_parse(&o, lookup, &c, err, sizeof(err)), 0);
	T_ASSERT(o.cache);
	T_ASSERT(!o.out_hp && o.out_spk);
	T_EQ_U32(o.verbose, 2);
}

static void
test_message_is_cut_not_overrun(void)
{
	struct aic3104_opts o;
	struct conf c;
	char small[10];

	memset(&c, 0, sizeof(c));
	set(&c, "i2caddr", "0x1234");
	memset(small, 'x', sizeof(small));
	T_EQ_U32(aic3104_opts_parse(&o, lookup, &c, small, 8), EINVAL);
	T_EQ_U32(strlen(small), 7);
	T_EQ_U32(small[8], 'x');
	/* No room for a message at all is fine. */
	T_EQ_U32(aic3104_opts_parse(&o, lookup, &c, NULL, 0), EINVAL);
}

static const struct t_case cases[] = {
	T_CASE(test_defaults),
	T_CASE(test_i2cdev),
	T_CASE(test_i2caddr),
	T_CASE(test_clock_options),
	T_CASE(test_micbias),
	T_CASE(test_output_and_backend),
	T_CASE(test_verbose),
	T_CASE(test_whole_conf),
	T_CASE(test_message_is_cut_not_overrun),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}
