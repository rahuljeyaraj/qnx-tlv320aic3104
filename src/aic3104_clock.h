/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Clock plan for the TLV320AIC3104: from the converter rate and the
 * clock input, the divider or PLL settings and the register values that
 * produce them (SLAS510G section 10.3.3.1). Pure computation: no bus
 * access, no QNX headers.
 */

#ifndef AIC3104_CLOCK_H
#define AIC3104_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

enum aic3104_clk_src {
	AIC3104_CLK_MCLK, /* the MCLK pin */
	AIC3104_CLK_BCLK, /* the I2S bit clock; the codec is the slave */
};

struct aic3104_clk_req {
	uint32_t rate;		  /* converter rate, Hz */
	enum aic3104_clk_src src; /* clock input */
	uint32_t mclk_hz;	  /* MCLK frequency, with src = MCLK */
	/* I2S word length, 16 or 32; with src = BCLK, BCLK = 2 x word x rate */
	uint8_t word_bits;
};

/*
 * The registers a plan sets, in the order the codec core writes them:
 * the clock inputs first, then J, D and R, the CODEC_CLKIN source, then
 * register 3, so the PLL is enabled only once its settings are in place,
 * and the rate divider and fs(ref) last.
 */
enum aic3104_clk_reg_index {
	AIC3104_CLK_REG_CLKGEN,	     /* register 102 */
	AIC3104_CLK_REG_PLL_B,	     /* register 4 */
	AIC3104_CLK_REG_PLL_C,	     /* register 5 */
	AIC3104_CLK_REG_PLL_D,	     /* register 6 */
	AIC3104_CLK_REG_OVERFLOW,    /* register 11 */
	AIC3104_CLK_REG_CLOCK,	     /* register 101 */
	AIC3104_CLK_REG_PLL_A,	     /* register 3 */
	AIC3104_CLK_REG_SAMPLE_RATE, /* register 2 */
	/* register 7, fs(ref) bit only; the core adds the DAC data paths */
	AIC3104_CLK_REG_DATAPATH,
	AIC3104_CLK_NREGS
};

/* Register numbers, indexed by enum aic3104_clk_reg_index. */
extern const uint8_t aic3104_clk_reg_addr[AIC3104_CLK_NREGS];

struct aic3104_clk_plan {
	bool pll;	   /* PLL on; otherwise the Q divider */
	uint8_t q;	   /* 2..17, with the PLL off */
	uint8_t p, j, r;   /* with the PLL on: P 1..8, J 1..63, R 1..16 */
	uint16_t d;	   /* with the PLL on: 0..9999 */
	uint8_t ncodec_x2; /* 2 x NCODEC, 2..12: fs = fs(ref) / NCODEC */
	bool fsref_44k1;   /* fs(ref) 44.1 kHz; otherwise 48 kHz */
	uint8_t reg[AIC3104_CLK_NREGS];
};

/*
 * Finds the clock plan for req. With the PLL off, an integer Q divider
 * is used when one exists. Otherwise the PLL with an integer K, and last
 * the PLL with a fractional K that is within 10 ppm of the rate. Every
 * plan keeps to the limits of SLAS510G section 10.3.3.1.
 *
 * Returns 0 and fills plan, or EINVAL if the rate is not one of 8000,
 * 11025, 16000, 22050, 24000, 32000, 44100 or 48000 Hz, the request is
 * malformed, or no plan meets the limits.
 */
int aic3104_clk_plan(const struct aic3104_clk_req *req,
    struct aic3104_clk_plan *plan);

#endif /* AIC3104_CLOCK_H */
