/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the clock plan (src/aic3104_clock.c). The expected plans are
 * worked out by hand from SLAS510G section 10.3.3.1, for the 24.576 MHz
 * MCLK of the ReSpeaker 2-Mics Pi HAT v2.0 and for the bit clock as the
 * clock source, and taken from the example rows of SLAS510G Table 10-1.
 * Every plan is also checked against the datasheet limits on its own.
 */

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "aic3104_clock.h"
#include "aic3104_reg.h"
#include "t.h"

#define HAT_MCLK 24576000u

/* Data paths the codec core adds to register 7: left and right DAC on. */
#define DATAPATH_DACS (AIC3104_DATAPATH_LDAC_LEFT | AIC3104_DATAPATH_RDAC_RIGHT)

/* A request with the expected plan and its register values. */
struct vec {
	uint32_t rate;
	enum aic3104_clk_src src;
	uint32_t mclk_hz;
	uint8_t word_bits;
	bool pll;
	uint8_t q, p, j, r;
	uint16_t d;
	uint8_t ncodec_x2;
	/* registers 3, 4, 5, 6, 11, 101, 102, 2 and 7 (with the DACs) */
	uint8_t r3, r4, r5, r6, r11, r101, r102, r2, r7;
};

/* The HAT: codec master, clocks from the 24.576 MHz MCLK. */
static const struct vec hat[] = {
	{ 48000, AIC3104_CLK_MCLK, HAT_MCLK, 32, false, 4, 0, 0, 0, 0, 2, 0x20,
	    0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0x00, 0x0a },
	{ 32000, AIC3104_CLK_MCLK, HAT_MCLK, 32, false, 4, 0, 0, 0, 0, 3, 0x20,
	    0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0x11, 0x0a },
	{ 24000, AIC3104_CLK_MCLK, HAT_MCLK, 32, false, 4, 0, 0, 0, 0, 4, 0x20,
	    0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0x22, 0x0a },
	{ 16000, AIC3104_CLK_MCLK, HAT_MCLK, 32, false, 4, 0, 0, 0, 0, 6, 0x20,
	    0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0x44, 0x0a },
	{ 8000, AIC3104_CLK_MCLK, HAT_MCLK, 32, false, 4, 0, 0, 0, 0, 12, 0x20,
	    0x04, 0x00, 0x00, 0x01, 0x01, 0x02, 0xaa, 0x0a },
	{ 44100, AIC3104_CLK_MCLK, HAT_MCLK, 32, true, 0, 2, 7, 1, 3500, 2,
	    0x92, 0x1c, 0x36, 0xb0, 0x01, 0x00, 0x02, 0x00, 0x8a },
	{ 22050, AIC3104_CLK_MCLK, HAT_MCLK, 32, true, 0, 2, 7, 1, 3500, 4,
	    0x92, 0x1c, 0x36, 0xb0, 0x01, 0x00, 0x02, 0x22, 0x8a },
	{ 11025, AIC3104_CLK_MCLK, HAT_MCLK, 32, true, 0, 2, 7, 1, 3500, 8,
	    0x92, 0x1c, 0x36, 0xb0, 0x01, 0x00, 0x02, 0x66, 0x8a },
};

/* Codec slave, no MCLK: the PLL runs from BCLK = 2 x word x rate. */
static const struct vec bclk[] = {
	{ 48000, AIC3104_CLK_BCLK, 0, 32, true, 0, 1, 32, 1, 0, 2, 0x91, 0x80,
	    0x00, 0x00, 0x01, 0x00, 0xa2, 0x00, 0x0a },
	{ 48000, AIC3104_CLK_BCLK, 0, 16, true, 0, 1, 32, 2, 0, 2, 0x91, 0x80,
	    0x00, 0x00, 0x02, 0x00, 0xa2, 0x00, 0x0a },
	{ 44100, AIC3104_CLK_BCLK, 0, 32, true, 0, 1, 32, 1, 0, 2, 0x91, 0x80,
	    0x00, 0x00, 0x01, 0x00, 0xa2, 0x00, 0x8a },
	{ 16000, AIC3104_CLK_BCLK, 0, 32, true, 0, 1, 48, 2, 0, 6, 0x91, 0xc0,
	    0x00, 0x00, 0x02, 0x00, 0xa2, 0x44, 0x0a },
};

/* The rows of SLAS510G Table 10-1 with P = 1 (all have R = 1). */
static const struct {
	uint32_t mclk_hz;
	uint32_t fsref;
	uint8_t j;
	uint16_t d;
} table_10_1[] = {
	{ 2822400, 44100, 32, 0 },
	{ 5644800, 44100, 16, 0 },
	{ 12000000, 44100, 7, 5264 },
	{ 13000000, 44100, 6, 9474 },
	{ 16000000, 44100, 5, 6448 },
	{ 19200000, 44100, 4, 7040 },
	{ 19680000, 44100, 4, 5893 },
	{ 2048000, 48000, 48, 0 },
	{ 3072000, 48000, 32, 0 },
	{ 4096000, 48000, 24, 0 },
	{ 6144000, 48000, 16, 0 },
	{ 8192000, 48000, 12, 0 },
	{ 12000000, 48000, 8, 1920 },
	{ 13000000, 48000, 7, 5618 },
	{ 16000000, 48000, 6, 1440 },
	{ 19200000, 48000, 5, 1200 },
	{ 19680000, 48000, 4, 9951 },
};

static const uint32_t all_rates[] = { 8000, 11025, 16000, 22050, 24000, 32000,
	44100, 48000 };

/* Value the plan gives the register at address addr. */
static uint8_t
reg_of(const struct aic3104_clk_plan *plan, uint8_t addr)
{
	size_t i;

	for (i = 0; i < AIC3104_CLK_NREGS; i++) {
		if (aic3104_clk_reg_addr[i] == addr)
			return (plan->reg[i]);
	}
	t_diag("register %u is not in the plan", addr);
	T_ASSERT(false);
	return (0);
}

static uint64_t
absdiff(uint64_t a, uint64_t b)
{
	return (a > b ? a - b : b - a);
}

/*
 * Checks a plan against the datasheet on its own: the register fields
 * decode to the plan's values, reserved bits are as required, the limits
 * of SLAS510G section 10.3.3.1 hold and the rate is within 10 ppm.
 */
static void
check_limits(const struct aic3104_clk_req *req,
    const struct aic3104_clk_plan *plan)
{
	uint64_t clkin, k, fsref_x, want;
	uint32_t fsref;
	uint8_t v, q, p, r;

	if (req->src == AIC3104_CLK_BCLK)
		clkin = 2u * req->word_bits * req->rate;
	else
		clkin = req->mclk_hz;
	T_ASSERT(plan->ncodec_x2 >= 2 && plan->ncodec_x2 <= 12);
	fsref = plan->fsref_44k1 ? 44100 : 48000;

	/* Register 2: both nibbles 2N - 2. */
	v = reg_of(plan, AIC3104_SAMPLE_RATE);
	T_EQ_U32(v >> 4, v & 0x0f);
	T_EQ_U32((v & 0x0f) + 2u, plan->ncodec_x2);
	/* fs = fs(ref) / N, exactly. */
	T_EQ_U32((uint32_t)req->rate * plan->ncodec_x2, 2u * fsref);

	T_EQ_U32(reg_of(plan, AIC3104_DATAPATH),
	    plan->fsref_44k1 ? AIC3104_DATAPATH_FSREF_44K1 : 0);
	T_EQ_U32(reg_of(plan, AIC3104_CLKGEN) & 0x0f, 0x02);
	T_EQ_U32(reg_of(plan, AIC3104_PLL_B) & 0x03, 0);
	T_EQ_U32(reg_of(plan, AIC3104_PLL_D) & 0x03, 0);
	T_EQ_U32(reg_of(plan, AIC3104_CLOCK) & 0xfe, 0);
	if (req->src == AIC3104_CLK_BCLK)
		T_EQ_U32(reg_of(plan, AIC3104_CLKGEN), 0xa2);
	else
		T_EQ_U32(reg_of(plan, AIC3104_CLKGEN), 0x02);

	v = reg_of(plan, AIC3104_PLL_A);
	q = (v >> 3) & 0x0f;
	if (q < 2)
		q += 16;
	p = v & 0x07;
	if (p == 0)
		p = 8;
	r = reg_of(plan, AIC3104_OVERFLOW) & 0x0f;
	if (r == 0)
		r = 16;

	if (!plan->pll) {
		T_EQ_U32(v & 0x80, 0);
		T_EQ_U32(reg_of(plan, AIC3104_CLOCK), 1);
		T_EQ_U32(q, plan->q);
		T_ASSERT(q >= 2 && q <= 17);
		if (plan->ncodec_x2 % 2 != 0)
			T_EQ_U32(q % 2, 0);
		/* fs(ref) = CLKDIV_IN / (128 x Q), exactly. */
		T_EQ_U32((uint32_t)clkin, 128u * q * fsref);
		return;
	}

	T_EQ_U32(v & 0x80, 0x80);
	T_EQ_U32(reg_of(plan, AIC3104_CLOCK), 0);
	T_EQ_U32(p, plan->p);
	T_EQ_U32(r, plan->r);
	T_EQ_U32(reg_of(plan, AIC3104_PLL_B) >> 2, plan->j);
	T_EQ_U32((uint32_t)reg_of(plan, AIC3104_PLL_C) << 6 |
		reg_of(plan, AIC3104_PLL_D) >> 2,
	    plan->d);
	T_ASSERT(plan->d <= 9999);

	k = plan->j * 10000u + plan->d;
	T_ASSERT(clkin * k * r >= 80000000ull * p * 10000);
	T_ASSERT(clkin * k * r <= 110000000ull * p * 10000);
	T_ASSERT(clkin <= 20000000ull * p);
	if (plan->d == 0) {
		T_ASSERT(clkin >= 512000ull * p);
		T_ASSERT(plan->j >= 4 && plan->j <= 55);
	} else {
		T_ASSERT(clkin >= 10000000ull * p);
		T_ASSERT(plan->j >= 4 && plan->j <= 11);
		T_EQ_U32(r, 1);
	}

	/* fs(ref) x 2048 x P x 10^4, achieved and wanted. */
	fsref_x = clkin * k * r;
	want = (uint64_t)fsref * 2048 * p * 10000;
	if (!T_ASSERT(absdiff(fsref_x, want) * 100000 <= want))
		t_diag("rate error above 10 ppm");
}

static void
check_vec(const struct vec *v)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;
	int error;

	req.rate = v->rate;
	req.src = v->src;
	req.mclk_hz = v->mclk_hz;
	req.word_bits = v->word_bits;
	error = aic3104_clk_plan(&req, &plan);
	if (!T_EQ_U32(error, 0)) {
		t_diag("rate %u, src %d, mclk %u, word %u", v->rate, v->src,
		    v->mclk_hz, v->word_bits);
		return;
	}
	T_EQ_U32(plan.pll, v->pll);
	if (v->pll) {
		T_EQ_U32(plan.p, v->p);
		T_EQ_U32(plan.j, v->j);
		T_EQ_U32(plan.d, v->d);
		T_EQ_U32(plan.r, v->r);
	} else {
		T_EQ_U32(plan.q, v->q);
	}
	T_EQ_U32(plan.ncodec_x2, v->ncodec_x2);
	T_EQ_U32(plan.fsref_44k1, (v->r7 & AIC3104_DATAPATH_FSREF_44K1) != 0);
	T_EQ_U32(reg_of(&plan, AIC3104_PLL_A), v->r3);
	T_EQ_U32(reg_of(&plan, AIC3104_PLL_B), v->r4);
	T_EQ_U32(reg_of(&plan, AIC3104_PLL_C), v->r5);
	T_EQ_U32(reg_of(&plan, AIC3104_PLL_D), v->r6);
	T_EQ_U32(reg_of(&plan, AIC3104_OVERFLOW), v->r11);
	T_EQ_U32(reg_of(&plan, AIC3104_CLOCK), v->r101);
	T_EQ_U32(reg_of(&plan, AIC3104_CLKGEN), v->r102);
	T_EQ_U32(reg_of(&plan, AIC3104_SAMPLE_RATE), v->r2);
	T_EQ_U32(reg_of(&plan, AIC3104_DATAPATH) | DATAPATH_DACS, v->r7);
	check_limits(&req, &plan);
}

static void
test_hat_mclk(void)
{
	size_t i;

	for (i = 0; i < T_NCASES(hat); i++)
		check_vec(&hat[i]);
}

/* The HAT plans do not depend on the word length. */
static void
test_hat_mclk_16bit(void)
{
	struct vec v;
	size_t i;

	for (i = 0; i < T_NCASES(hat); i++) {
		v = hat[i];
		v.word_bits = 16;
		check_vec(&v);
	}
}

static void
test_bclk(void)
{
	size_t i;

	for (i = 0; i < T_NCASES(bclk); i++)
		check_vec(&bclk[i]);
}

static void
test_table_10_1(void)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;
	size_t i;

	for (i = 0; i < T_NCASES(table_10_1); i++) {
		req.rate = table_10_1[i].fsref;
		req.src = AIC3104_CLK_MCLK;
		req.mclk_hz = table_10_1[i].mclk_hz;
		req.word_bits = 32;
		if (!T_EQ_U32(aic3104_clk_plan(&req, &plan), 0)) {
			t_diag("MCLK %u Hz", table_10_1[i].mclk_hz);
			continue;
		}
		T_ASSERT(plan.pll);
		T_EQ_U32(plan.p, 1);
		T_EQ_U32(plan.r, 1);
		T_EQ_U32(plan.j, table_10_1[i].j);
		T_EQ_U32(plan.d, table_10_1[i].d);
		check_limits(&req, &plan);
	}
}

/*
 * The 48 MHz rows of Table 10-1 use P = 4. Other P values meet the
 * limits too, so only the limits and the rate error are checked.
 */
static void
test_table_10_1_48mhz(void)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;

	req.src = AIC3104_CLK_MCLK;
	req.mclk_hz = 48000000;
	req.word_bits = 32;
	req.rate = 44100;
	if (T_EQ_U32(aic3104_clk_plan(&req, &plan), 0))
		check_limits(&req, &plan);
	req.rate = 48000;
	if (T_EQ_U32(aic3104_clk_plan(&req, &plan), 0))
		check_limits(&req, &plan);
}

/* Every plan found for common MCLK values meets the limits. */
static void
test_limits_sweep(void)
{
	static const uint32_t mclks[] = { 512000, 2048000, 2822400, 4096000,
		5644800, 6144000, 11289600, 12000000, 12288000, 13000000,
		16000000, 16934400, 18432000, 19200000, 19680000, 22579200,
		24000000, 24576000, 25000000, 27000000, 33868800, 36864000,
		45158400, 48000000, 49152000, 50000000 };
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;
	size_t i, k, found;

	found = 0;
	for (i = 0; i < T_NCASES(mclks); i++) {
		for (k = 0; k < T_NCASES(all_rates); k++) {
			req.rate = all_rates[k];
			req.src = AIC3104_CLK_MCLK;
			req.mclk_hz = mclks[i];
			req.word_bits = 32;
			if (aic3104_clk_plan(&req, &plan) != 0)
				continue;
			found++;
			check_limits(&req, &plan);
		}
	}
	/* Most of them have a plan; make sure the sweep checked some. */
	T_ASSERT(found > T_NCASES(mclks) * T_NCASES(all_rates) / 2);

	for (k = 0; k < T_NCASES(all_rates); k++) {
		req.rate = all_rates[k];
		req.src = AIC3104_CLK_BCLK;
		req.mclk_hz = 0;
		req.word_bits = 32;
		if (aic3104_clk_plan(&req, &plan) == 0)
			check_limits(&req, &plan);
		req.word_bits = 16;
		if (aic3104_clk_plan(&req, &plan) == 0)
			check_limits(&req, &plan);
	}
}

/* Every supported rate has a plan on the HAT, at both word lengths. */
static void
test_hat_all_rates(void)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;
	size_t k;

	for (k = 0; k < T_NCASES(all_rates); k++) {
		req.rate = all_rates[k];
		req.src = AIC3104_CLK_MCLK;
		req.mclk_hz = HAT_MCLK;
		req.word_bits = 32;
		if (!T_EQ_U32(aic3104_clk_plan(&req, &plan), 0))
			t_diag("rate %u", all_rates[k]);
	}
}

static void
expect_einval(uint32_t rate, enum aic3104_clk_src src, uint32_t mclk_hz,
    uint8_t word_bits)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan, before;

	req.rate = rate;
	req.src = src;
	req.mclk_hz = mclk_hz;
	req.word_bits = word_bits;
	memset(&plan, 0x5a, sizeof(plan));
	memcpy(&before, &plan, sizeof(plan));
	if (!T_EQ_U32(aic3104_clk_plan(&req, &plan), EINVAL))
		t_diag("rate %u, src %d, mclk %u, word %u", rate, src, mclk_hz,
		    word_bits);
	/* A failed call leaves the plan alone. */
	T_EQ_BYTES((const uint8_t *)&plan, (const uint8_t *)&before,
	    sizeof(plan));
}

static void
test_fail(void)
{
	/* Dual rate is not supported. */
	expect_einval(96000, AIC3104_CLK_MCLK, HAT_MCLK, 32);
	/* io-snd has no rate flag for 12 kHz. */
	expect_einval(12000, AIC3104_CLK_MCLK, HAT_MCLK, 32);
	expect_einval(0, AIC3104_CLK_MCLK, HAT_MCLK, 32);
	expect_einval(48000, AIC3104_CLK_MCLK, 0, 32);
	/*
	 * 5 MHz at 44.1 kHz: no integer Q, no integer K, and a fractional
	 * K needs PLLCLK_IN / P of at least 10 MHz.
	 */
	expect_einval(44100, AIC3104_CLK_MCLK, 5000000, 32);
	/* 9 MHz is below the 10 MHz a fractional K needs. */
	expect_einval(44100, AIC3104_CLK_MCLK, 9000000, 32);
	/* The nearest four-digit K, 4.5263, is 11 ppm off. */
	expect_einval(44100, AIC3104_CLK_MCLK, 19954000, 32);
	/* Outside the MCLK input range. */
	expect_einval(48000, AIC3104_CLK_MCLK, 511999, 32);
	expect_einval(48000, AIC3104_CLK_MCLK, 50000001, 32);
	/* BCLK needs a word length the I2S frame supports. */
	expect_einval(48000, AIC3104_CLK_BCLK, 0, 24);
	expect_einval(48000, AIC3104_CLK_BCLK, 0, 0);
	expect_einval(48000, (enum aic3104_clk_src)7, HAT_MCLK, 32);
}

static void
test_null(void)
{
	struct aic3104_clk_req req;
	struct aic3104_clk_plan plan;

	req.rate = 48000;
	req.src = AIC3104_CLK_MCLK;
	req.mclk_hz = HAT_MCLK;
	req.word_bits = 32;
	T_EQ_U32(aic3104_clk_plan(NULL, &plan), EINVAL);
	T_EQ_U32(aic3104_clk_plan(&req, NULL), EINVAL);
}

/* The core writes the registers in this order (see aic3104_clock.h). */
static void
test_reg_order(void)
{
	static const uint8_t order[AIC3104_CLK_NREGS] = { 102, 4, 5, 6, 11, 101,
		3, 2, 7 };

	T_EQ_BYTES(aic3104_clk_reg_addr, order, sizeof(order));
}

static const struct t_case cases[] = {
	T_CASE(test_hat_mclk),
	T_CASE(test_hat_mclk_16bit),
	T_CASE(test_bclk),
	T_CASE(test_table_10_1),
	T_CASE(test_table_10_1_48mhz),
	T_CASE(test_limits_sweep),
	T_CASE(test_hat_all_rates),
	T_CASE(test_fail),
	T_CASE(test_null),
	T_CASE(test_reg_order),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}
