/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the codec core (src/aic3104.c) on the simulated codec: the
 * init, shutdown and rate change sequences, the power-status wait, and
 * what happens when the codec stops answering.
 *
 * The golden lists of register writes were worked out by hand from the
 * datasheet (SLAS510G section 10.6, the registers in facts.md section 2)
 * and from the clock plans of facts.md section 4, not by printing what the
 * driver does. They list the writes in the order the codec saw them,
 * without the writes to the page register.
 */

#include <errno.h>
#include <string.h>

#include "aic3104.h"
#include "aic3104_reg.h"
#include "aic3104_sim.h"
#include "t.h"

/* One register write of a golden list. */
struct gw {
	uint8_t reg;
	uint8_t val;
};

#define NGW(list) (sizeof(list) / sizeof((list)[0]))

static struct sim_codec sim;
static struct aic3104 codec;

/* Test hooks in the bus adapter; -1 means off. */
static int status_override; /* what a read of register 94 returns */
static int reg3_override;   /* what a read of register 3 returns */
static unsigned reads_of[AIC3104_NREGS];
/* The write count at which a DAC was first unmuted; -1 while both are muted. */
static int unmuted_at;

/* The three-line adapter from the bus ops to the simulated codec. */
static int
bus_write(void *arg, uint8_t reg, const uint8_t *buf, size_t len)
{
	int error;

	(void)arg;
	error = sim_write(&sim, reg, buf, len);
	if (unmuted_at < 0 &&
	    ((sim_peek(&sim, 0, AIC3104_DAC_VOL_L) & AIC3104_DAC_VOL_MUTE) ==
		    0 ||
		(sim_peek(&sim, 0, AIC3104_DAC_VOL_R) & AIC3104_DAC_VOL_MUTE) ==
		    0))
		unmuted_at = (int)sim.count.writes;
	return (error);
}

static int
bus_read(void *arg, uint8_t reg, uint8_t *buf, size_t len)
{
	int error;

	(void)arg;
	error = sim_read(&sim, reg, buf, len);
	if (error == 0 && len == 1) {
		reads_of[reg & 0x7f]++;
		if (reg == AIC3104_POWER_STATUS && status_override >= 0)
			buf[0] = (uint8_t)status_override;
		if (reg == AIC3104_PLL_A && reg3_override >= 0)
			buf[0] = (uint8_t)reg3_override;
	}
	return (error);
}

static void
bus_delay(void *arg, uint32_t ms)
{
	(void)arg;
	sim_delay_ms(&sim, ms);
}

static const struct aic3104_bus_ops ops = { bus_write, bus_read, bus_delay };

/* The ReSpeaker HAT: codec master, MCLK 24.576 MHz, both outputs. */
static struct aic3104_cfg
hat_cfg(void)
{
	struct aic3104_cfg cfg;

	memset(&cfg, 0, sizeof(cfg));
	cfg.master = true;
	cfg.clk_src = AIC3104_CLK_MCLK;
	cfg.mclk_hz = 24576000;
	cfg.micbias = 2;
	cfg.out_hp = true;
	cfg.out_spk = true;
	return (cfg);
}

static void
setup_cfg(const struct aic3104_cfg *cfg)
{
	sim_init(&sim);
	status_override = -1;
	reg3_override = -1;
	memset(reads_of, 0, sizeof(reads_of));
	unmuted_at = -1;
	aic3104_attach(&codec, cfg, &ops, NULL);
}

static void
setup(void)
{
	struct aic3104_cfg cfg = hat_cfg();

	setup_cfg(&cfg);
}

/* Probes and initialises the codec; true if both worked. */
static bool
bring_up(uint32_t rate, uint8_t word_bits)
{
	if (!T_EQ_U32(aic3104_probe(&codec), 0))
		return (false);
	return (T_EQ_U32(aic3104_init(&codec, rate, word_bits), 0));
}

/*
 * Compares the writes the codec took with a golden list. The writes to
 * the page register are left out, and every other write must have been to
 * page 0.
 */
static void
expect_log(const struct gw *want, size_t n)
{
	size_t i, k = 0;

	for (i = 0; i < sim.log_len; i++) {
		if (sim.log[i].reg == AIC3104_PAGE)
			continue;
		T_EQ_U32(sim.log[i].page, 0);
		if (k < n &&
		    (sim.log[i].reg != want[k].reg ||
			sim.log[i].val != want[k].val))
			t_diag("write %zu: want register %u = 0x%02x, got "
			       "register %u = 0x%02x",
			    k, want[k].reg, want[k].val, sim.log[i].reg,
			    sim.log[i].val);
		T_ASSERT(k >= n ||
		    (sim.log[i].reg == want[k].reg &&
			sim.log[i].val == want[k].val));
		k++;
	}
	if (!T_EQ_U32(k, n))
		t_diag("the codec took %zu writes, the list has %zu", k, n);
	T_EQ_U32(sim.log_dropped, 0);
}

/* Counts the writes the codec took to the page register. */
static unsigned
page_writes(void)
{
	unsigned i, n = 0;

	for (i = 0; i < sim.log_len; i++)
		if (sim.log[i].reg == AIC3104_PAGE)
			n++;
	return (n);
}

/* The writes of init from the soft reset to the end, 48 kHz, 32-bit words. */
static const struct gw init_48k_s32[] = {
	{ 1, 0x80 },   /* soft reset */
	{ 102, 0x02 }, /* clock input MCLK */
	{ 4, 0x04 },   /* J at its reset value, PLL off */
	{ 5, 0x00 },
	{ 6, 0x00 },
	{ 11, 0x01 },  /* R at its reset value */
	{ 101, 0x01 }, /* CODEC_CLKIN from the divider */
	{ 3, 0x20 },   /* PLL off, Q = 4: 24.576 MHz / (128 * 4) = 48 kHz */
	{ 2, 0x00 },   /* N = 1 */
	{ 7, 0x0a },   /* fs(ref) 48 kHz; each DAC plays its own channel */
	{ 8, 0xd0 },   /* master: BCLK and WCLK out, kept running */
	{ 9, 0x30 },   /* I2S, 32-bit words */
	{ 10, 0x00 },  /* data offset 0 */
	{ 14, 0x80 },  /* headphone outputs ac-coupled */
	{ 42, 0x64 },  /* driver power-on 100 ms, ramp steps 1 ms */
	{ 47, 0x80 },  /* DAC_L1 to HPLOUT */
	{ 64, 0x80 },  /* DAC_R1 to HPROUT */
	{ 82, 0x80 },  /* DAC_L1 to LEFT_LOP/M */
	{ 92, 0x80 },  /* DAC_R1 to RIGHT_LOP/M */
	{ 51, 0x0d },  /* HPLOUT: 0 dB, not muted, high-Z when off, power */
	{ 65, 0x0d },
	{ 86, 0x09 }, /* LEFT_LOP/M: 0 dB, not muted, power */
	{ 93, 0x09 },
	{ 37, 0xc0 }, /* both DACs on */
	{ 25, 0x80 }, /* MICBIAS 2.5 V */
	{ 19, 0x04 }, /* left ADC on, MIC1LP at 0 dB, single-ended */
	{ 22, 0x04 },
	{ 15, 0x28 }, /* PGA 20 dB, not muted */
	{ 16, 0x28 },
	{ 43, 0x28 }, /* DAC volume 20 dB down, not muted: last */
	{ 44, 0x28 },
};

/* Init at 44.1 kHz with 16-bit words: only these writes differ. */
static const struct gw init_44k1_s16[] = {
	{ 1, 0x80 },
	{ 102, 0x02 },
	{ 4, 0x1c }, /* J = 7 */
	{ 5, 0x36 }, /* D = 3500 */
	{ 6, 0xb0 },
	{ 11, 0x01 },  /* R = 1 */
	{ 101, 0x00 }, /* CODEC_CLKIN from the PLL */
	{ 3, 0x92 },   /* PLL on, P = 2 */
	{ 2, 0x00 },
	{ 7, 0x8a }, /* fs(ref) 44.1 kHz */
	{ 8, 0xd0 },
	{ 9, 0x00 }, /* 16-bit words */
	{ 10, 0x00 },
	{ 14, 0x80 },
	{ 42, 0x64 },
	{ 47, 0x80 },
	{ 64, 0x80 },
	{ 82, 0x80 },
	{ 92, 0x80 },
	{ 51, 0x0d },
	{ 65, 0x0d },
	{ 86, 0x09 },
	{ 93, 0x09 },
	{ 37, 0xc0 },
	{ 25, 0x80 },
	{ 19, 0x04 },
	{ 22, 0x04 },
	{ 15, 0x28 },
	{ 16, 0x28 },
	{ 43, 0x28 },
	{ 44, 0x28 },
};

static void
test_init_48k_s32(void)
{
	setup();
	if (!bring_up(48000, 32))
		return;
	expect_log(init_48k_s32, NGW(init_48k_s32));
	T_EQ_U32(codec.rate, 48000);
	T_EQ_U32(codec.word_bits, 32);
	/*
	 * The probe selects page 1 to find out how the codec reads, then
	 * page 0; page 0 is selected again after the reset.
	 */
	T_EQ_U32(page_writes(), 3);
	T_EQ_U32(sim.count.resets, 1);
	T_EQ_U32(sim.count.reserved_writes, 0);
	/* All modules are up. */
	T_EQ_U32(sim_peek(&sim, 0, 37), 0xc0);
}

static void
test_init_44k1_s16(void)
{
	setup();
	if (!bring_up(44100, 16))
		return;
	expect_log(init_44k1_s16, NGW(init_44k1_s16));
	T_EQ_U32(codec.rate, 44100);
	T_EQ_U32(codec.word_bits, 16);
	T_EQ_U32(sim.count.reserved_writes, 0);
}

/* The Pi as clock master: the codec is a slave and runs from BCLK. */
static void
test_init_slave_from_bclk(void)
{
	static const struct gw want[] = {
		{ 1, 0x80 },
		{ 102, 0xa2 }, /* CLKDIV_IN and PLLCLK_IN from BCLK */
		{ 4, 0x80 },   /* J = 32 */
		{ 5, 0x00 },
		{ 6, 0x00 },
		{ 11, 0x01 },
		{ 101, 0x00 },
		{ 3, 0x91 }, /* PLL on, P = 1 */
		{ 2, 0x00 },
		{ 7, 0x0a },
		{ 8, 0x00 }, /* slave: BCLK and WCLK are inputs */
		{ 9, 0x30 },
		{ 10, 0x00 },
		{ 14, 0x80 },
		{ 42, 0x64 },
		{ 47, 0x80 },
		{ 64, 0x80 },
		{ 82, 0x80 },
		{ 92, 0x80 },
		{ 51, 0x0d },
		{ 65, 0x0d },
		{ 86, 0x09 },
		{ 93, 0x09 },
		{ 37, 0xc0 },
		{ 25, 0x00 }, /* MICBIAS off */
		{ 19, 0x04 },
		{ 22, 0x04 },
		{ 15, 0x28 },
		{ 16, 0x28 },
		{ 43, 0x28 },
		{ 44, 0x28 },
	};
	struct aic3104_cfg cfg = hat_cfg();

	cfg.master = false;
	cfg.clk_src = AIC3104_CLK_BCLK;
	cfg.mclk_hz = 0;
	cfg.micbias = 0;
	setup_cfg(&cfg);
	if (!bring_up(48000, 32))
		return;
	expect_log(want, NGW(want));
}

/* Writes of init that belong to one output only. */
static void
test_init_one_output(void)
{
	struct aic3104_cfg cfg = hat_cfg();
	size_t i;

	cfg.out_spk = false;
	setup_cfg(&cfg);
	if (!bring_up(48000, 32))
		return;
	/* No line output driver is written, and only HPLOUT/HPROUT are
	 * waited for. */
	for (i = 0; i < sim.log_len; i++)
		T_ASSERT(sim.log[i].reg != 86 && sim.log[i].reg != 93);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x0d);
	T_EQ_U32(sim_peek(&sim, 0, 86), 0x00);

	cfg = hat_cfg();
	cfg.out_hp = false;
	setup_cfg(&cfg);
	if (!bring_up(48000, 32))
		return;
	for (i = 0; i < sim.log_len; i++)
		T_ASSERT(sim.log[i].reg != 51 && sim.log[i].reg != 65);
	T_EQ_U32(sim_peek(&sim, 0, 86), 0x09);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x04);
}

/* The first write is the reset, and nothing is written to a reserved register.
 */
static void
test_reset_comes_first(void)
{
	setup();
	T_EQ_U32(aic3104_probe(&codec), 0);
	T_EQ_U32(sim.count.resets, 1);
	/*
	 * The probe selects page 1 and page 0, then resets; there is no
	 * other write.
	 */
	T_EQ_U32(sim.log_len, 4);
	T_EQ_U32(sim.log[0].reg, AIC3104_PAGE);
	T_EQ_U32(sim.log[0].val, 1);
	T_EQ_U32(sim.log[1].reg, AIC3104_PAGE);
	T_EQ_U32(sim.log[1].val, 0);
	T_EQ_U32(sim.log[2].reg, AIC3104_SOFT_RESET);
	T_EQ_U32(sim.log[2].val, AIC3104_SOFT_RESET_EN);
	T_EQ_U32(sim.log[3].reg, AIC3104_PAGE);
	/* The 1 ms wait after the reset. */
	T_EQ_U32(sim.count.elapsed_ms, 1);
}

static void
test_probe_checks_a_reset_value(void)
{
	setup();
	reg3_override = 0x55;
	T_EQ_U32(aic3104_probe(&codec), EIO);
	reg3_override = -1;
	T_EQ_U32(aic3104_probe(&codec), 0);
}

/* A codec that reads one register on: the same writes, the same result. */
static void
test_bring_up_with_a_read_skew(void)
{
	setup();
	sim_set_read_skew(&sim, true);
	if (!bring_up(48000, 32))
		return;
	T_EQ_U32(codec.rm.read_skew, 1);
	expect_log(init_48k_s32, NGW(init_48k_s32));
	T_EQ_U32(page_writes(), 3);
	T_EQ_U32(codec.power_timeouts, 0);
	T_EQ_U32(sim_peek(&sim, 0, 37), 0xc0);
}

/*
 * A codec that reads one register on, with page 1 register 1 at 1: the
 * register map takes it for a codec without the skew, and the reset value
 * check catches the wrong reads.
 */
static void
test_probe_catches_a_wrong_read_skew(void)
{
	setup();
	sim_set_read_skew(&sim, true);
	sim_poke(&sim, 1, 1, 0x01);
	T_EQ_U32(aic3104_probe(&codec), EIO);
	T_EQ_U32(codec.rm.read_skew, 0);
}

/* The DACs stay muted from the reset until the last two writes of init. */
static void
test_dacs_muted_until_the_last_step(void)
{
	setup();
	if (!bring_up(48000, 32))
		return;
	T_EQ_U32(unmuted_at, (int)sim.count.writes - 1);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x28);
}

static void
test_init_refuses_what_the_clocks_cannot_do(void)
{
	setup();
	T_EQ_U32(aic3104_probe(&codec), 0);
	sim_log_clear(&sim);
	T_EQ_U32(aic3104_init(&codec, 96000, 32), EINVAL);
	T_EQ_U32(aic3104_init(&codec, 12000, 32), EINVAL);
	T_EQ_U32(aic3104_init(&codec, 0, 32), EINVAL);
	T_EQ_U32(aic3104_init(&codec, 48000, 24), EINVAL);
	T_EQ_U32(aic3104_init(&codec, 48000, 0), EINVAL);
	T_EQ_U32(sim.count.writes, 0);
	T_EQ_U32(codec.rate, 0);
}

/* Register 2 and the data path register for every rate, from facts.md. */
static void
test_every_rate(void)
{
	static const struct {
		uint32_t rate;
		uint8_t reg2;
		uint8_t reg7;
	} rates[] = {
		{ 48000, 0x00, 0x0a },
		{ 32000, 0x11, 0x0a },
		{ 24000, 0x22, 0x0a },
		{ 16000, 0x44, 0x0a },
		{ 8000, 0xaa, 0x0a },
		{ 44100, 0x00, 0x8a },
		{ 22050, 0x22, 0x8a },
		{ 11025, 0x66, 0x8a },
	};
	size_t i;

	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
		setup();
		if (!bring_up(rates[i].rate, 32))
			return;
		if (!T_EQ_U32(sim_peek(&sim, 0, 2), rates[i].reg2) ||
		    !T_EQ_U32(sim_peek(&sim, 0, 7), rates[i].reg7))
			t_diag("rate %u", (unsigned)rates[i].rate);
		T_EQ_U32(sim.count.reserved_writes, 0);
	}
}

static void
test_rate_ok(void)
{
	struct aic3104_cfg cfg = hat_cfg();
	static const uint32_t good[] = { 8000, 11025, 16000, 22050, 24000,
		32000, 44100, 48000 };
	static const uint32_t bad[] = { 0, 12000, 96000, 88200, 192000 };
	size_t i;

	setup();
	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++)
		if (!T_ASSERT(aic3104_rate_ok(&codec, good[i])))
			t_diag("rate %u", (unsigned)good[i]);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		if (!T_ASSERT(!aic3104_rate_ok(&codec, bad[i])))
			t_diag("rate %u", (unsigned)bad[i]);

	/* A 5 MHz clock has no plan for 44.1 kHz (facts.md section 4). */
	cfg.mclk_hz = 5000000;
	setup_cfg(&cfg);
	T_ASSERT(!aic3104_rate_ok(&codec, 44100));

	/* From the bit clock the plan depends on the word length. */
	cfg = hat_cfg();
	cfg.master = false;
	cfg.clk_src = AIC3104_CLK_BCLK;
	setup_cfg(&cfg);
	T_ASSERT(aic3104_rate_ok(&codec, 48000));
	T_ASSERT(aic3104_rate_ok(&codec, 44100));
	/* 8 kHz needs a bit clock of 512 kHz or more: only 32-bit words do. */
	T_ASSERT(aic3104_rate_ok(&codec, 8000));
	T_ASSERT(!aic3104_rate_ok(&codec, 96000));
}

/* Shutdown after a 48 kHz init, all outputs. */
static void
test_shutdown_order(void)
{
	static const struct gw want[] = {
		{ 43, 0xa8 },		    /* DACs muted */
		{ 44, 0xa8 }, { 15, 0xa8 }, /* ADC PGAs muted */
		{ 16, 0xa8 }, { 51, 0x04 }, /* drivers off */
		{ 65, 0x04 }, { 86, 0x00 }, { 93, 0x00 },
		{ 37, 0x00 },		    /* DACs off */
		{ 19, 0x00 },		    /* ADCs off */
		{ 22, 0x00 }, { 25, 0x00 }, /* MICBIAS off */
		{ 3, 0x20 },		    /* PLL off (it already was) */
		{ 8, 0x00 }, /* serial port a slave: the pins go high-Z */
	};

	setup();
	if (!bring_up(48000, 32))
		return;
	sim_log_clear(&sim);
	aic3104_shutdown(&codec);
	expect_log(want, NGW(want));
	T_EQ_U32(codec.rate, 0);
	T_EQ_U32(sim.count.reserved_writes, 0);
	/* Nothing is left on. */
	T_EQ_U32(sim_peek(&sim, 0, 37), 0);
}

static void
test_shutdown_after_pll_and_one_output(void)
{
	static const struct gw want[] = {
		{ 43, 0xa8 },
		{ 44, 0xa8 },
		{ 15, 0xa8 },
		{ 16, 0xa8 },
		{ 86, 0x00 },
		{ 93, 0x00 },
		{ 37, 0x00 },
		{ 19, 0x00 },
		{ 22, 0x00 },
		{ 25, 0x00 },
		{ 3, 0x12 }, /* PLL on, P = 2: the enable bit goes */
		{ 8, 0x00 },
	};
	struct aic3104_cfg cfg = hat_cfg();

	cfg.out_hp = false;
	setup_cfg(&cfg);
	if (!bring_up(44100, 16))
		return;
	sim_log_clear(&sim);
	aic3104_shutdown(&codec);
	expect_log(want, NGW(want));
}

static const struct gw to_44k1_s16[] = {
	{ 43, 0xa8 }, /* the DACs and the PGAs are muted first */
	{ 44, 0xa8 },
	{ 15, 0xa8 },
	{ 16, 0xa8 },
	{ 37, 0x00 }, /* the converters stop */
	{ 19, 0x00 },
	{ 22, 0x00 },
	{ 3, 0x20 },   /* the PLL (already off) */
	{ 102, 0x02 }, /* the plan of the new rate */
	{ 4, 0x1c },
	{ 5, 0x36 },
	{ 6, 0xb0 },
	{ 11, 0x01 },
	{ 101, 0x00 },
	{ 3, 0x92 },
	{ 2, 0x00 },
	{ 7, 0x8a },
	{ 9, 0x00 },  /* 16-bit words */
	{ 19, 0x04 }, /* the converters start */
	{ 22, 0x04 },
	{ 37, 0xc0 },
	{ 43, 0x28 }, /* the mutes come back as the controls say */
	{ 44, 0x28 },
	{ 15, 0x28 },
	{ 16, 0x28 },
};

static const struct gw to_48k_s32[] = {
	{ 43, 0xa8 },
	{ 44, 0xa8 },
	{ 15, 0xa8 },
	{ 16, 0xa8 },
	{ 37, 0x00 },
	{ 19, 0x00 },
	{ 22, 0x00 },
	{ 3, 0x12 }, /* the PLL goes off */
	{ 102, 0x02 },
	{ 4, 0x04 },
	{ 5, 0x00 },
	{ 6, 0x00 },
	{ 11, 0x01 },
	{ 101, 0x01 },
	{ 3, 0x20 },
	{ 2, 0x00 },
	{ 7, 0x0a },
	{ 9, 0x30 },
	{ 19, 0x04 },
	{ 22, 0x04 },
	{ 37, 0xc0 },
	{ 43, 0x28 },
	{ 44, 0x28 },
	{ 15, 0x28 },
	{ 16, 0x28 },
};

static void
test_rate_change_order(void)
{
	uint32_t t0;

	setup();
	if (!bring_up(48000, 32))
		return;
	sim_log_clear(&sim);
	t0 = sim.count.elapsed_ms;
	T_EQ_U32(aic3104_set_rate(&codec, 44100, 16), 0);
	expect_log(to_44k1_s16, NGW(to_44k1_s16));
	T_EQ_U32(codec.rate, 44100);
	T_EQ_U32(codec.word_bits, 16);
	/* The PLL turns on, and is given time to settle. */
	T_ASSERT(sim.count.elapsed_ms - t0 >= AIC3104_PLL_SETTLE_MS);

	sim_log_clear(&sim);
	t0 = sim.count.elapsed_ms;
	T_EQ_U32(aic3104_set_rate(&codec, 48000, 32), 0);
	expect_log(to_48k_s32, NGW(to_48k_s32));
	T_EQ_U32(sim.count.reserved_writes, 0);
	/* No PLL: no settling wait. */
	T_ASSERT(sim.count.elapsed_ms - t0 < AIC3104_PLL_SETTLE_MS);
}

static void
test_rate_change_keeps_the_control_values(void)
{
	const uint8_t vol[2] = { 10, 20 };
	const bool dac_on[2] = { false, true };
	const bool mic_on[2] = { true, false };

	setup();
	if (!bring_up(48000, 32))
		return;
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), 0);
	T_EQ_U32(aic3104_set_dac_on(&codec, dac_on), 0);
	T_EQ_U32(aic3104_set_mic_on(&codec, mic_on), 0);
	T_EQ_U32(aic3104_set_rate(&codec, 22050, 16), 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x8a); /* muted, 10 */
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x14); /* not muted, 20 */
	T_EQ_U32(sim_peek(&sim, 0, 15), 0x28);
	T_EQ_U32(sim_peek(&sim, 0, 16), 0xa8); /* muted */
}

static void
test_rate_change_to_the_same_rate(void)
{
	setup();
	if (!bring_up(48000, 32))
		return;
	sim_log_clear(&sim);
	T_EQ_U32(aic3104_set_rate(&codec, 48000, 32), 0);
	T_EQ_U32(sim.count.xfers, 0);

	/* A rate the clocks cannot do is refused before anything is written. */
	T_EQ_U32(aic3104_set_rate(&codec, 96000, 32), EINVAL);
	T_EQ_U32(aic3104_set_rate(&codec, 0, 32), EINVAL);
	T_EQ_U32(aic3104_set_rate(&codec, 44100, 24), EINVAL);
	T_EQ_U32(sim.count.xfers, 0);
	T_EQ_U32(codec.rate, 48000);

	/* Only the word length changes: the registers are set up again. */
	T_EQ_U32(aic3104_set_rate(&codec, 48000, 16), 0);
	T_EQ_U32(sim_peek(&sim, 0, 9), 0x00);
	T_EQ_U32(codec.word_bits, 16);
}

/* Register 94 shows the modules a few reads late: the wait covers it. */
static void
test_power_wait_succeeds_after_a_delay(void)
{
	setup();
	sim_set_status_lag(&sim, 3);
	T_EQ_U32(aic3104_init(&codec, 48000, 32), 0);
	/* Three reads show the old status, the fourth the new one. */
	T_EQ_U32(reads_of[AIC3104_POWER_STATUS], 4);
	T_EQ_U32(sim.count.elapsed_ms, 15);
	T_EQ_U32(codec.power_timeouts, 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);
}

static void
test_power_wait_times_out_in_init(void)
{
	setup();
	sim_set_status_lag(&sim, 1000000);
	T_EQ_U32(aic3104_init(&codec, 48000, 32), ETIMEDOUT);
	T_EQ_U32(sim.count.elapsed_ms, 500);
	T_EQ_U32(codec.power_timeouts, 1);
	T_EQ_U32(codec.power_missing, 0xde);
	T_EQ_U32(codec.rate, 0);
	/* Init stopped there: the DACs are still muted, nothing is captured. */
	T_EQ_U32(unmuted_at, -1);
	T_EQ_U32(sim_peek(&sim, 0, 25), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 19) & 0x04, 0);
}

static void
test_power_wait_names_the_missing_modules(void)
{
	struct aic3104_cfg cfg = hat_cfg();

	cfg.out_spk = false;
	setup_cfg(&cfg);
	T_EQ_U32(aic3104_probe(&codec), 0);
	/* The right DAC and HPROUT never come up. */
	status_override = 0x80 | 0x04;
	T_EQ_U32(aic3104_init(&codec, 48000, 32), ETIMEDOUT);
	T_EQ_U32(codec.power_missing, 0x40 | 0x02);
}

static void
test_power_wait_times_out_in_a_rate_change(void)
{
	setup();
	if (!bring_up(48000, 32))
		return;
	status_override = 0xde & ~0x80;
	sim_log_clear(&sim);
	T_EQ_U32(aic3104_set_rate(&codec, 44100, 16), ETIMEDOUT);
	T_EQ_U32(codec.rate, 0);
	T_EQ_U32(codec.power_timeouts, 1);
	T_EQ_U32(codec.power_missing, 0x80);
	/* The outputs are still muted. */
	T_EQ_U32(sim_peek(&sim, 0, 43) & 0x80, 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 44) & 0x80, 0x80);

	/* The next try, once the codec behaves, succeeds. */
	status_override = -1;
	T_EQ_U32(aic3104_set_rate(&codec, 44100, 16), 0);
	T_EQ_U32(codec.rate, 44100);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);
}

static void
test_nack_at_probe(void)
{
	setup();
	sim_nack_all(&sim, true);
	T_EQ_U32(aic3104_probe(&codec), EIO);
	T_EQ_U32(sim.count.writes, 0);
	T_EQ_U32(sim.count.reads, 0);
	T_EQ_U32(sim.count.resets, 0);
	T_ASSERT(codec.rm.errors > 0);
}

/* A reset that is not acknowledged is also "no codec". */
static void
test_nack_at_reset(void)
{
	setup();
	sim_nack_reg(&sim, AIC3104_SOFT_RESET);
	T_EQ_U32(aic3104_probe(&codec), EIO);
	T_EQ_U32(sim.count.resets, 0);
}

/* The codec is quiet: what shutdown leaves, wherever init stopped. */
static void
expect_quiet(void)
{
	T_EQ_U32(sim_peek(&sim, 0, 37), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 51), 0x04);
	T_EQ_U32(sim_peek(&sim, 0, 65), 0x04);
	T_EQ_U32(sim_peek(&sim, 0, 86), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 93), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 19) & 0x04, 0);
	T_EQ_U32(sim_peek(&sim, 0, 22) & 0x04, 0);
	T_EQ_U32(sim_peek(&sim, 0, 25), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 3) & 0x80, 0);
	T_EQ_U32(sim_peek(&sim, 0, 8), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 43) & 0x80, 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 44) & 0x80, 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 15) & 0x80, 0x80);
	T_EQ_U32(sim_peek(&sim, 0, 16) & 0x80, 0x80);
}

/*
 * The codec stops answering after n transfers of init, for every n. Init
 * returns the error, shutdown comes back at once while the codec is still
 * silent, and runs through when the codec answers again.
 */
static void
test_nack_at_every_step_of_init(void)
{
	uint32_t total, n;

	setup();
	T_EQ_U32(aic3104_probe(&codec), 0);
	total = sim.count.xfers;
	T_EQ_U32(aic3104_init(&codec, 48000, 32), 0);
	total = sim.count.xfers - total;
	/* 30 writes after the reset, and one read of the power status. */
	T_EQ_U32(total, 31);

	for (n = 0; n <= total; n++) {
		setup();
		T_EQ_U32(aic3104_probe(&codec), 0);
		sim_nack_after(&sim, n);
		if (!T_EQ_U32(aic3104_init(&codec, 48000, 32),
			n < total ? EIO : 0)) {
			t_diag("the codec stopped answering after %u of %u "
			       "transfers",
			    (unsigned)n, (unsigned)total);
			continue;
		}
		T_EQ_U32(codec.rate, n < total ? 0 : 48000);

		sim.count.writes = 0;
		aic3104_shutdown(&codec);
		/* The codec is silent: shutdown writes nothing and does not
		 * wait. */
		T_EQ_U32(sim.count.writes, 0);
		T_ASSERT(sim.count.elapsed_ms < AIC3104_POWER_TIMEOUT_MS);

		sim_nack_clear(&sim);
		aic3104_shutdown(&codec);
		expect_quiet();
		T_EQ_U32(sim.count.reserved_writes, 0);
	}
}

/* A codec that does not answer the status read ends the wait at once. */
static void
test_nack_while_waiting(void)
{
	setup();
	T_EQ_U32(aic3104_probe(&codec), 0);
	sim_nack_reg(&sim, AIC3104_POWER_STATUS);
	T_EQ_U32(aic3104_init(&codec, 48000, 32), EIO);
	T_EQ_U32(sim.count.elapsed_ms, 1);
	T_EQ_U32(codec.power_timeouts, 0);
}

static void
test_nack_at_every_step_of_a_rate_change(void)
{
	uint32_t total, n;

	setup();
	if (!bring_up(48000, 32))
		return;
	total = sim.count.xfers;
	T_EQ_U32(aic3104_set_rate(&codec, 44100, 16), 0);
	total = sim.count.xfers - total;

	for (n = 0; n <= total; n++) {
		setup();
		if (!bring_up(48000, 32))
			return;
		sim_nack_after(&sim, n);
		if (!T_EQ_U32(aic3104_set_rate(&codec, 44100, 16),
			n < total ? EIO : 0)) {
			t_diag("the codec stopped answering after %u of %u "
			       "transfers",
			    (unsigned)n, (unsigned)total);
			continue;
		}
		T_EQ_U32(codec.rate, n < total ? 0 : 44100);

		/* The caller can try again, and then the rate is set. */
		sim_nack_clear(&sim);
		T_EQ_U32(aic3104_set_rate(&codec, 44100, 16), 0);
		T_EQ_U32(codec.rate, 44100);
		T_EQ_U32(sim_peek(&sim, 0, 7), 0x8a);
		T_EQ_U32(sim_peek(&sim, 0, 9), 0x00);
		T_EQ_U32(sim_peek(&sim, 0, 37), 0xc0);
		T_EQ_U32(sim_peek(&sim, 0, 43), 0x28);
		T_EQ_U32(sim_peek(&sim, 0, 15), 0x28);
	}
}

/* Cache mode: no bus, no probe, no waiting. */
static void
test_nohw(void)
{
	struct aic3104_cfg cfg = hat_cfg();
	struct aic3104 a;

	cfg.nohw = true;
	aic3104_attach(&a, &cfg, NULL, NULL);
	T_EQ_U32(aic3104_probe(&a), 0);
	T_EQ_U32(aic3104_init(&a, 48000, 32), 0);
	T_EQ_U32(a.rate, 48000);
	/* The cache holds what the codec would have. */
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 37), 0xc0);
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 8), 0xd0);
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 43), 0x28);
	T_EQ_U32(aic3104_set_rate(&a, 44100, 16), 0);
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 7), 0x8a);
	T_EQ_U32(a.power_timeouts, 0);
	aic3104_shutdown(&a);
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 37), 0x00);
	T_EQ_U32(aic3104_reg_cached(&a.rm, 0, 8), 0x00);

	/* The same flag on a bus: nothing is read to check the codec. */
	cfg = hat_cfg();
	cfg.nohw = true;
	setup_cfg(&cfg);
	T_EQ_U32(aic3104_probe(&codec), 0);
	T_EQ_U32(aic3104_init(&codec, 48000, 32), 0);
	T_EQ_U32(reads_of[AIC3104_PLL_A], 0);
	T_EQ_U32(reads_of[AIC3104_POWER_STATUS], 0);
}

/* Whatever ran, no reserved register was written. */
static void
test_no_reserved_register_is_written(void)
{
	const uint8_t vol[2] = { 1, 2 };
	const bool off[2] = { false, false };

	setup();
	if (!bring_up(44100, 16))
		return;
	T_EQ_U32(aic3104_set_dac_vol(&codec, vol), 0);
	T_EQ_U32(aic3104_set_dac_on(&codec, off), 0);
	T_EQ_U32(aic3104_set_hp_on(&codec, off), 0);
	T_EQ_U32(aic3104_set_spk_on(&codec, off), 0);
	T_EQ_U32(aic3104_set_pga(&codec, vol), 0);
	T_EQ_U32(aic3104_set_mic_on(&codec, off), 0);
	T_EQ_U32(aic3104_set_rate(&codec, 8000, 32), 0);
	aic3104_shutdown(&codec);
	T_EQ_U32(sim.count.reserved_writes, 0);
	T_EQ_U32(sim.count.bad_xfers, 0);
}

static const struct t_case cases[] = {
	T_CASE(test_init_48k_s32),
	T_CASE(test_init_44k1_s16),
	T_CASE(test_init_slave_from_bclk),
	T_CASE(test_init_one_output),
	T_CASE(test_reset_comes_first),
	T_CASE(test_probe_checks_a_reset_value),
	T_CASE(test_bring_up_with_a_read_skew),
	T_CASE(test_probe_catches_a_wrong_read_skew),
	T_CASE(test_dacs_muted_until_the_last_step),
	T_CASE(test_init_refuses_what_the_clocks_cannot_do),
	T_CASE(test_every_rate),
	T_CASE(test_rate_ok),
	T_CASE(test_shutdown_order),
	T_CASE(test_shutdown_after_pll_and_one_output),
	T_CASE(test_rate_change_order),
	T_CASE(test_rate_change_keeps_the_control_values),
	T_CASE(test_rate_change_to_the_same_rate),
	T_CASE(test_power_wait_succeeds_after_a_delay),
	T_CASE(test_power_wait_times_out_in_init),
	T_CASE(test_power_wait_names_the_missing_modules),
	T_CASE(test_power_wait_times_out_in_a_rate_change),
	T_CASE(test_nack_at_probe),
	T_CASE(test_nack_at_reset),
	T_CASE(test_nack_at_every_step_of_init),
	T_CASE(test_nack_while_waiting),
	T_CASE(test_nack_at_every_step_of_a_rate_change),
	T_CASE(test_nohw),
	T_CASE(test_no_reserved_register_is_written),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}
