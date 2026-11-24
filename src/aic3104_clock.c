/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Clock plan for the TLV320AIC3104 (SLAS510G section 10.3.3.1).
 *
 * The converters need CODEC_CLK = 256 x fs(ref), and run at
 * fs = fs(ref) / NCODEC. CODEC_CLK comes either from the Q divider,
 * fs(ref) = CLKDIV_IN / (128 x Q), or from the PLL,
 * fs(ref) = PLLCLK_IN x K x R / (2048 x P) with K = J.D.
 */

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "aic3104_clock.h"
#include "aic3104_reg.h"

/* MCLK input range (SLAS510G section 10.3.3.1). */
#define MCLK_MIN_HZ 512000u
#define MCLK_MAX_HZ 50000000u

/* fs(ref) = CLKDIV_IN / (128 x Q), Q = 2..17. */
#define Q_DIV 128u
#define Q_MIN 2u
#define Q_MAX 17u

/* fs(ref) = PLLCLK_IN x K x R / (2048 x P). */
#define PLL_DIV 2048u
#define P_MAX	8u
#define R_MAX	16u
/* K = J.D: D holds four decimal digits. */
#define K_SCALE 10000u

/*
 * Limits for the specified performance with the PLL on. With D = 0:
 * 512 kHz <= PLLCLK_IN / P <= 20 MHz and 4 <= J <= 55. With D != 0:
 * 10 MHz <= PLLCLK_IN / P <= 20 MHz, 4 <= J <= 11 and R = 1. Both:
 * 80 MHz <= PLLCLK_IN x K x R / P <= 110 MHz.
 */
#define PLL_IN_INT_MIN_HZ  512000u
#define PLL_IN_FRAC_MIN_HZ 10000000u
#define PLL_IN_MAX_HZ	   20000000u
#define PLL_OUT_MIN_HZ	   80000000u
#define PLL_OUT_MAX_HZ	   110000000u
#define J_MIN		   4u
#define J_INT_MAX	   55u
#define J_FRAC_MAX	   11u

/*
 * Largest rate error accepted from a fractional K, rounded to four
 * digits. The datasheet's own table of PLL settings (SLAS510G Table
 * 10-1) has errors up to about 7 ppm.
 */
#define MAX_ERR_PPM 10u

const uint8_t aic3104_clk_reg_addr[AIC3104_CLK_NREGS] = {
	[AIC3104_CLK_REG_CLKGEN] = AIC3104_CLKGEN,
	[AIC3104_CLK_REG_PLL_B] = AIC3104_PLL_B,
	[AIC3104_CLK_REG_PLL_C] = AIC3104_PLL_C,
	[AIC3104_CLK_REG_PLL_D] = AIC3104_PLL_D,
	[AIC3104_CLK_REG_OVERFLOW] = AIC3104_OVERFLOW,
	[AIC3104_CLK_REG_CLOCK] = AIC3104_CLOCK,
	[AIC3104_CLK_REG_PLL_A] = AIC3104_PLL_A,
	[AIC3104_CLK_REG_SAMPLE_RATE] = AIC3104_SAMPLE_RATE,
	[AIC3104_CLK_REG_DATAPATH] = AIC3104_DATAPATH,
};

/*
 * The supported rates. Register 7 knows two values of fs(ref), 48 kHz
 * and 44.1 kHz; each rate is one of them divided by NCODEC.
 */
static const struct {
	uint32_t rate;
	uint32_t fsref;
	uint8_t ncodec_x2;
} rates[] = {
	{ 8000, 48000, 12 },
	{ 11025, 44100, 8 },
	{ 16000, 48000, 6 },
	{ 22050, 44100, 4 },
	{ 24000, 48000, 4 },
	{ 32000, 48000, 3 },
	{ 44100, 44100, 2 },
	{ 48000, 48000, 2 },
};

static uint64_t
absdiff(uint64_t a, uint64_t b)
{
	return (a > b ? a - b : b - a);
}

/* Q divider, PLL off. */
static bool
plan_div(uint32_t clkin, uint32_t fsref, struct aic3104_clk_plan *plan)
{
	uint32_t q;

	if (clkin % (Q_DIV * fsref) != 0)
		return (false);
	q = clkin / (Q_DIV * fsref);
	if (q < Q_MIN || q > Q_MAX)
		return (false);
	/* Odd Q is not allowed with a fractional NCODEC. */
	if (plan->ncodec_x2 % 2 != 0 && q % 2 != 0)
		return (false);
	plan->pll = false;
	plan->q = (uint8_t)q;
	return (true);
}

/* PLL with an integer K (D = 0) that gives fs(ref) exactly. */
static bool
plan_pll_int(uint32_t clkin, uint32_t fsref, struct aic3104_clk_plan *plan)
{
	uint64_t in, num, den, j, out;
	uint32_t p, r;

	in = clkin;
	for (p = 1; p <= P_MAX; p++) {
		if (in < (uint64_t)PLL_IN_INT_MIN_HZ * p ||
		    in > (uint64_t)PLL_IN_MAX_HZ * p)
			continue;
		for (r = 1; r <= R_MAX; r++) {
			num = (uint64_t)PLL_DIV * p * fsref;
			den = in * r;
			if (num % den != 0)
				continue;
			j = num / den;
			if (j < J_MIN || j > J_INT_MAX)
				continue;
			out = in * j * r;
			if (out < (uint64_t)PLL_OUT_MIN_HZ * p ||
			    out > (uint64_t)PLL_OUT_MAX_HZ * p)
				continue;
			plan->pll = true;
			plan->p = (uint8_t)p;
			plan->j = (uint8_t)j;
			plan->r = (uint8_t)r;
			plan->d = 0;
			return (true);
		}
	}
	return (false);
}

/* PLL with K rounded to four decimal digits, R = 1. */
static bool
plan_pll_frac(uint32_t clkin, uint32_t fsref, struct aic3104_clk_plan *plan)
{
	uint64_t in, want, k, out;
	uint32_t p;

	in = clkin;
	for (p = 1; p <= P_MAX; p++) {
		if (in < (uint64_t)PLL_IN_FRAC_MIN_HZ * p ||
		    in > (uint64_t)PLL_IN_MAX_HZ * p)
			continue;
		/* fs(ref) x 2048 x P x 10^4, the exact PLLCLK_IN x K x 10^4. */
		want = (uint64_t)fsref * PLL_DIV * p * K_SCALE;
		k = (2 * want + in) / (2 * in);
		if (k / K_SCALE < J_MIN || k / K_SCALE > J_FRAC_MAX)
			continue;
		out = in * k;
		if (out < (uint64_t)PLL_OUT_MIN_HZ * p * K_SCALE ||
		    out > (uint64_t)PLL_OUT_MAX_HZ * p * K_SCALE)
			continue;
		if (absdiff(out, want) > want * MAX_ERR_PPM / 1000000u)
			continue;
		plan->pll = true;
		plan->p = (uint8_t)p;
		plan->j = (uint8_t)(k / K_SCALE);
		plan->d = (uint16_t)(k % K_SCALE);
		plan->r = 1;
		return (true);
	}
	return (false);
}

/* Register values for a plan whose settings are filled in. */
static void
plan_regs(enum aic3104_clk_src src, struct aic3104_clk_plan *plan)
{
	uint8_t *reg;
	unsigned int n, q, p, r;

	reg = plan->reg;
	/*
	 * Divider and PLL take the same input. With BCLK as the PLL input,
	 * CLKDIV_IN must be BCLK as well (SLAS510G section 10.3.3.1).
	 */
	if (src == AIC3104_CLK_BCLK)
		reg[AIC3104_CLK_REG_CLKGEN] = AIC3104_CLKGEN_CLKDIV_IN_BCLK |
		    AIC3104_CLKGEN_PLLCLK_IN_BCLK | AIC3104_CLKGEN_FIXED;
	else
		reg[AIC3104_CLK_REG_CLKGEN] = AIC3104_CLKGEN_CLKDIV_IN_MCLK |
		    AIC3104_CLKGEN_PLLCLK_IN_MCLK | AIC3104_CLKGEN_FIXED;

	/*
	 * With the PLL off, J, D and R get their reset values, so every
	 * plan leaves the same registers in a known state.
	 */
	if (plan->pll) {
		/* P = 8 and R = 16 are stored as 0. */
		p = plan->p % 8;
		r = plan->r % 16;
		reg[AIC3104_CLK_REG_PLL_B] = (uint8_t)(plan->j
		    << AIC3104_PLL_B_J_SHIFT);
		reg[AIC3104_CLK_REG_PLL_C] = (uint8_t)(plan->d >>
		    AIC3104_PLL_C_D_SHIFT);
		n = plan->d & AIC3104_PLL_D_D_LOW_MASK;
		reg[AIC3104_CLK_REG_PLL_D] = (uint8_t)(n
		    << AIC3104_PLL_D_D_SHIFT);
		reg[AIC3104_CLK_REG_OVERFLOW] = (uint8_t)r;
		reg[AIC3104_CLK_REG_CLOCK] = 0;
		/* Q is unused with the PLL on and keeps its reset value. */
		q = AIC3104_PLL_A_RESET & AIC3104_PLL_A_Q_MASK;
		reg[AIC3104_CLK_REG_PLL_A] = (uint8_t)(AIC3104_PLL_A_EN | q |
		    p << AIC3104_PLL_A_P_SHIFT);
	} else {
		/* Q = 16 and 17 are stored as 0 and 1. P keeps 0. */
		q = plan->q % 16;
		reg[AIC3104_CLK_REG_PLL_B] = AIC3104_PLL_B_RESET;
		reg[AIC3104_CLK_REG_PLL_C] = 0;
		reg[AIC3104_CLK_REG_PLL_D] = 0;
		reg[AIC3104_CLK_REG_OVERFLOW] = AIC3104_OVERFLOW_RESET;
		reg[AIC3104_CLK_REG_CLOCK] = AIC3104_CLOCK_CLKDIV;
		reg[AIC3104_CLK_REG_PLL_A] = (uint8_t)(q
		    << AIC3104_PLL_A_Q_SHIFT);
	}

	/* Same NCODEC for the ADC and the DAC, stored as 2N - 2. */
	n = plan->ncodec_x2 - 2u;
	reg[AIC3104_CLK_REG_SAMPLE_RATE] = (uint8_t)(n
		<< AIC3104_SAMPLE_RATE_ADC_SHIFT |
	    n << AIC3104_SAMPLE_RATE_DAC_SHIFT);
	if (plan->fsref_44k1)
		reg[AIC3104_CLK_REG_DATAPATH] = AIC3104_DATAPATH_FSREF_44K1;
	else
		reg[AIC3104_CLK_REG_DATAPATH] = 0;
}

int
aic3104_clk_plan(const struct aic3104_clk_req *req,
    struct aic3104_clk_plan *plan)
{
	struct aic3104_clk_plan p;
	uint32_t clkin, fsref;
	size_t i;

	if (req == NULL || plan == NULL)
		return (EINVAL);

	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
		if (rates[i].rate == req->rate)
			break;
	}
	if (i == sizeof(rates) / sizeof(rates[0]))
		return (EINVAL);
	fsref = rates[i].fsref;

	switch (req->src) {
	case AIC3104_CLK_MCLK:
		if (req->mclk_hz < MCLK_MIN_HZ || req->mclk_hz > MCLK_MAX_HZ)
			return (EINVAL);
		clkin = req->mclk_hz;
		break;
	case AIC3104_CLK_BCLK:
		/* I2S, continuous BCLK: two words per frame. */
		if (req->word_bits != 16 && req->word_bits != 32)
			return (EINVAL);
		clkin = 2u * req->word_bits * req->rate;
		break;
	default:
		return (EINVAL);
	}

	memset(&p, 0, sizeof(p));
	p.ncodec_x2 = rates[i].ncodec_x2;
	p.fsref_44k1 = fsref == 44100;
	if (!plan_div(clkin, fsref, &p) && !plan_pll_int(clkin, fsref, &p) &&
	    !plan_pll_frac(clkin, fsref, &p))
		return (EINVAL);
	plan_regs(req->src, &p);
	*plan = p;
	return (0);
}
