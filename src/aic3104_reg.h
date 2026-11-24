/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * TLV320AIC3104 register definitions, from the TI datasheet SLAS510G
 * (section 10.6, page 0 register map). Each register names the table that
 * describes it. Only the registers the driver uses are listed.
 */

#ifndef AIC3104_REG_H
#define AIC3104_REG_H

/* Page 0, register 2: codec sample rate select (SLAS510G Table 10-8). */
#define AIC3104_SAMPLE_RATE 2
/*
 * fs = fs(ref) / N, N = 1, 1.5, ..., 6. The field holds 2N - 2. The ADC
 * and DAC fields must hold the same value on this device.
 */
#define AIC3104_SAMPLE_RATE_ADC_SHIFT  4
#define AIC3104_SAMPLE_RATE_ADC_MASK   0xf0
#define AIC3104_SAMPLE_RATE_DAC_SHIFT  0
#define AIC3104_SAMPLE_RATE_DAC_MASK   0x0f
#define AIC3104_SAMPLE_RATE_N_MAX_CODE 10 /* N = 6 */

/* Page 0, register 3: PLL programming A (SLAS510G Table 10-9). */
#define AIC3104_PLL_A	 3
#define AIC3104_PLL_A_EN 0x80
/* Q = 2..15 is stored as is, 16 as 0 and 17 as 1. */
#define AIC3104_PLL_A_Q_SHIFT 3
#define AIC3104_PLL_A_Q_MASK  0x78
/* P = 1..7 is stored as is, 8 as 0. */
#define AIC3104_PLL_A_P_SHIFT 0
#define AIC3104_PLL_A_P_MASK  0x07
#define AIC3104_PLL_A_RESET   0x10 /* PLL off, Q = 2, P = 8 */

/* Page 0, register 4: PLL programming B (SLAS510G Table 10-10). */
#define AIC3104_PLL_B 4
/* J = 1..63; 0 is reserved. D1-D0 must be written as zero. */
#define AIC3104_PLL_B_J_SHIFT 2
#define AIC3104_PLL_B_J_MASK  0xfc
#define AIC3104_PLL_B_RESET   0x04 /* J = 1 */

/*
 * Page 0, registers 5 and 6: PLL programming C and D, the 14-bit fraction
 * D = 0..9999 (SLAS510G Tables 10-11 and 10-12). Register 5 holds
 * D[13:6], register 6 D7-D2 holds D[5:0]. Whenever D changes, register 5
 * is written first and register 6 right after it, both of them.
 */
#define AIC3104_PLL_C		 5
#define AIC3104_PLL_C_D_SHIFT	 6 /* D >> 6 */
#define AIC3104_PLL_D		 6
#define AIC3104_PLL_D_D_SHIFT	 2 /* (D & 0x3f) << 2 */
#define AIC3104_PLL_D_D_LOW_MASK 0x3f
#define AIC3104_PLL_D_MAX	 9999

/* Page 0, register 7: codec data path setup (SLAS510G Table 10-13). */
#define AIC3104_DATAPATH	    7
#define AIC3104_DATAPATH_FSREF_44K1 0x80 /* 0: fs(ref) = 48 kHz */
#define AIC3104_DATAPATH_ADC_DUAL   0x40
#define AIC3104_DATAPATH_DAC_DUAL   0x20
#define AIC3104_DATAPATH_LDAC_MASK  0x18
#define AIC3104_DATAPATH_LDAC_LEFT  0x08 /* left DAC plays left data */
#define AIC3104_DATAPATH_RDAC_MASK  0x06
#define AIC3104_DATAPATH_RDAC_RIGHT 0x02 /* right DAC plays right data */

/*
 * Page 0, register 11: overflow flags and PLL R (SLAS510G Table 10-17).
 * D7-D4 are read-only flags that clear when read.
 */
#define AIC3104_OVERFLOW      11
#define AIC3104_OVERFLOW_LADC 0x80
#define AIC3104_OVERFLOW_RADC 0x40
#define AIC3104_OVERFLOW_LDAC 0x20
#define AIC3104_OVERFLOW_RDAC 0x10
/* R = 1..15 is stored as is, 16 as 0. */
#define AIC3104_OVERFLOW_R_SHIFT 0
#define AIC3104_OVERFLOW_R_MASK	 0x0f
#define AIC3104_OVERFLOW_RESET	 0x01 /* R = 1 */

/*
 * Page 0, register 101: clock (SLAS510G Table 10-101). D7-D1 must be
 * written as zero.
 */
#define AIC3104_CLOCK 101
/* 1: CODEC_CLKIN from CLKDIV_OUT (PLL off); 0: from PLLDIV_OUT. */
#define AIC3104_CLOCK_CLKDIV 0x01

/* Page 0, register 102: clock generation control (SLAS510G Table 10-102). */
#define AIC3104_CLKGEN		      102
#define AIC3104_CLKGEN_CLKDIV_IN_MASK 0xc0
#define AIC3104_CLKGEN_CLKDIV_IN_MCLK 0x00
#define AIC3104_CLKGEN_CLKDIV_IN_BCLK 0x80
#define AIC3104_CLKGEN_PLLCLK_IN_MASK 0x30
#define AIC3104_CLKGEN_PLLCLK_IN_MCLK 0x00
#define AIC3104_CLKGEN_PLLCLK_IN_BCLK 0x20
/* D3-D0 must always be written as 0010. */
#define AIC3104_CLKGEN_FIXED 0x02

#endif /* AIC3104_REG_H */
