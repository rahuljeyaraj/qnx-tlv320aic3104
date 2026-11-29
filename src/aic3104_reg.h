/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * TLV320AIC3104 register definitions, from the TI datasheet SLAS510G
 * (section 10.6, page 0 register map). Each register names the table that
 * describes it. Only the registers the driver uses are listed, followed by
 * those it never writes but whose reset value is not zero. <reg>_RESET is
 * the value after a reset.
 *
 * The codec has two pages of 128 registers. The driver uses page 0 only:
 * page 1 holds the coefficients of the digital effects filters.
 */

#ifndef AIC3104_REG_H
#define AIC3104_REG_H

#include <stdbool.h>
#include <stdint.h>

#define AIC3104_NPAGES	  2
#define AIC3104_NREGS	  128 /* registers on each page */
#define AIC3104_PAGE_MASK 0x01

/*
 * Register 0 of each page selects the active page (SLAS510G Table 10-6).
 * It is the same register on both pages.
 */
#define AIC3104_PAGE	   0
#define AIC3104_PAGE_RESET 0x00 /* page 0 */

/*
 * Page 0, register 1: software reset (SLAS510G Table 10-7). The register
 * is write-only. A reset puts both pages back to their reset values and
 * makes page 0 the active page.
 */
#define AIC3104_SOFT_RESET	 1
#define AIC3104_SOFT_RESET_EN	 0x80
#define AIC3104_SOFT_RESET_RESET 0x00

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
#define AIC3104_SAMPLE_RATE_RESET      0x00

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
#define AIC3104_PLL_C_RESET	 0x00
#define AIC3104_PLL_D		 6
#define AIC3104_PLL_D_D_SHIFT	 2 /* (D & 0x3f) << 2 */
#define AIC3104_PLL_D_D_LOW_MASK 0x3f
#define AIC3104_PLL_D_D_MASK	 0xfc /* D1-D0 are read-only */
#define AIC3104_PLL_D_MAX	 9999
#define AIC3104_PLL_D_RESET	 0x00

/* Page 0, register 7: codec data path setup (SLAS510G Table 10-13). */
#define AIC3104_DATAPATH	    7
#define AIC3104_DATAPATH_FSREF_44K1 0x80 /* 0: fs(ref) = 48 kHz */
#define AIC3104_DATAPATH_ADC_DUAL   0x40
#define AIC3104_DATAPATH_DAC_DUAL   0x20
#define AIC3104_DATAPATH_LDAC_MASK  0x18
#define AIC3104_DATAPATH_LDAC_LEFT  0x08 /* left DAC plays left data */
#define AIC3104_DATAPATH_RDAC_MASK  0x06
#define AIC3104_DATAPATH_RDAC_RIGHT 0x02 /* right DAC plays right data */
#define AIC3104_DATAPATH_RESET	    0x00

/*
 * Page 0, register 8: audio serial interface control A (SLAS510G Table
 * 10-14). BCLK and WCLK are outputs when the codec is the clock master.
 */
#define AIC3104_SERIAL_A	  8
#define AIC3104_SERIAL_A_BCLK_OUT 0x80
#define AIC3104_SERIAL_A_WCLK_OUT 0x40
/* The data output is high-impedance while it carries no valid data. */
#define AIC3104_SERIAL_A_DOUT_HIZ 0x20
/* A master keeps BCLK and WCLK running when the codec is powered down. */
#define AIC3104_SERIAL_A_KEEP_CLK 0x10
#define AIC3104_SERIAL_A_RESET	  0x00

/* Page 0, register 9: audio serial interface control B (Table 10-15). */
#define AIC3104_SERIAL_B	   9
#define AIC3104_SERIAL_B_MODE_MASK 0xc0
#define AIC3104_SERIAL_B_MODE_I2S  0x00
#define AIC3104_SERIAL_B_WORD_MASK 0x30
#define AIC3104_SERIAL_B_WORD_16   0x00
#define AIC3104_SERIAL_B_WORD_20   0x10
#define AIC3104_SERIAL_B_WORD_24   0x20
#define AIC3104_SERIAL_B_WORD_32   0x30
/* 0: continuous transfer, BCLK = 2 x word length per frame. */
#define AIC3104_SERIAL_B_BCLK_256 0x08
#define AIC3104_SERIAL_B_RESET	  0x00

/* Page 0, register 10: audio serial interface control C (Table 10-16). */
#define AIC3104_SERIAL_C       10
#define AIC3104_SERIAL_C_RESET 0x00 /* data offset 0 BCLK */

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
 * Page 0, register 14: headset detection B. D7 tells the high-power
 * outputs how they are coupled (SLAS510G Table 10-20); 0 at reset is
 * capacitor-free.
 */
#define AIC3104_HEADSET_B	     14
#define AIC3104_HEADSET_B_AC_COUPLED 0x80
#define AIC3104_HEADSET_B_RESET	     0x00

/*
 * Page 0, registers 15 and 16: left and right ADC PGA gain (SLAS510G
 * Tables 10-21 and 10-22). The PGA is muted at reset.
 */
#define AIC3104_ADC_PGA_L	  15
#define AIC3104_ADC_PGA_R	  16
#define AIC3104_ADC_PGA_MUTE	  0x80
#define AIC3104_ADC_PGA_GAIN_MASK 0x7f
/* 0..119 is 0 to 59.5 dB in 0.5 dB steps; 120..127 is the same 59.5 dB. */
#define AIC3104_ADC_PGA_GAIN_MAX 119
#define AIC3104_ADC_PGA_RESET	 0x80

/*
 * Page 0, registers 19, 21, 22 and 24: the MIC1 pins into the ADC PGAs
 * (SLAS510G Tables 10-25, 10-27, 10-28 and 10-30). The registers share
 * one layout. 19 and 21 feed the left PGA from MIC1LP and MIC1RP, 22 and
 * 24 feed the right PGA from MIC1RP and MIC1LP. Only 19 and 22 have the
 * ADC power bit.
 */
#define AIC3104_MIC1LP_LADC 19
#define AIC3104_MIC1RP_LADC 21
#define AIC3104_MIC1RP_RADC 22
#define AIC3104_MIC1LP_RADC 24
/* 0: the input is single-ended. */
#define AIC3104_MIC1_DIFF	 0x80
#define AIC3104_MIC1_LEVEL_SHIFT 3
#define AIC3104_MIC1_LEVEL_MASK	 0x78
/* 0000 connects the input at 0 dB; 1111 leaves it unconnected. */
#define AIC3104_MIC1_LEVEL_0DB 0x00
#define AIC3104_MIC1_LEVEL_OFF 0x78
#define AIC3104_MIC1_ADC_ON    0x04 /* registers 19 and 22 only */
#define AIC3104_MIC1_STEP_MASK 0x03 /* PGA soft-stepping, 19 and 22 */
#define AIC3104_MIC1_RESET     0x78 /* not connected, ADC off */

/* Page 0, register 25: MICBIAS (SLAS510G Table 10-31). */
#define AIC3104_MICBIAS	      25
#define AIC3104_MICBIAS_MASK  0xc0
#define AIC3104_MICBIAS_OFF   0x00
#define AIC3104_MICBIAS_2V0   0x40
#define AIC3104_MICBIAS_2V5   0x80
#define AIC3104_MICBIAS_AVDD  0xc0
#define AIC3104_MICBIAS_RESET 0x00

/* Page 0, register 37: DAC power (SLAS510G Table 10-43). */
#define AIC3104_DAC_POWER	 37
#define AIC3104_DAC_POWER_LDAC	 0x80
#define AIC3104_DAC_POWER_RDAC	 0x40
#define AIC3104_DAC_POWER_HPLCOM 0x30 /* HPLCOM mode, unused */
#define AIC3104_DAC_POWER_RESET	 0x00

/*
 * Page 0, register 41: DAC output switching (SLAS510G Table 10-47). 00 in
 * each DAC field sends the DAC to the DAC_L1 or DAC_R1 path.
 */
#define AIC3104_DAC_SWITCH	  41
#define AIC3104_DAC_SWITCH_L_MASK 0xc0
#define AIC3104_DAC_SWITCH_R_MASK 0x30
/* 00: independent volume registers for the two DACs. */
#define AIC3104_DAC_SWITCH_VOL_MASK 0x03
#define AIC3104_DAC_SWITCH_RESET    0x00

/* Page 0, register 42: output driver pop reduction (Table 10-48). */
#define AIC3104_POP		42
#define AIC3104_POP_DELAY_MASK	0xf0 /* driver power-on delay */
#define AIC3104_POP_DELAY_100MS 0x60
#define AIC3104_POP_STEP_MASK	0x0c /* ramp-up step time */
#define AIC3104_POP_STEP_1MS	0x04
#define AIC3104_POP_WEAK_CM	0x02
#define AIC3104_POP_RESET	0x00

/*
 * Page 0, registers 43 and 44: left and right DAC digital volume
 * (SLAS510G Tables 10-49 and 10-50). Muted at reset.
 */
#define AIC3104_DAC_VOL_L    43
#define AIC3104_DAC_VOL_R    44
#define AIC3104_DAC_VOL_MUTE 0x80
#define AIC3104_DAC_VOL_MASK 0x7f
/* 0..127 is 0 to -63.5 dB in 0.5 dB steps. */
#define AIC3104_DAC_VOL_MAX   127
#define AIC3104_DAC_VOL_RESET 0x80

/*
 * Page 0, registers 47, 64, 82 and 92: a DAC into an output mixer
 * (SLAS510G Tables 10-54, 10-71, 10-84 and 10-94). The registers share
 * one layout: a route bit and an analog volume (Table 10-51, 0 = 0 dB,
 * 118..127 = muted).
 */
#define AIC3104_DAC_L1_HPLOUT	 47
#define AIC3104_DAC_R1_HPROUT	 64
#define AIC3104_DAC_L1_LEFT_LOP	 82
#define AIC3104_DAC_R1_RIGHT_LOP 92
#define AIC3104_ROUTE_EN	 0x80
#define AIC3104_ROUTE_VOL_MASK	 0x7f
#define AIC3104_ROUTE_VOL_MUTE	 118
#define AIC3104_ROUTE_RESET	 0x00

/*
 * Page 0, registers 51, 65, 86 and 93: the output driver level controls
 * for HPLOUT, HPROUT, LEFT_LOP/M and RIGHT_LOP/M (SLAS510G Tables 10-58,
 * 10-72, 10-88 and 10-95). The four share one layout, except D2.
 */
#define AIC3104_HPLOUT		51
#define AIC3104_HPROUT		65
#define AIC3104_LEFT_LOP	86
#define AIC3104_RIGHT_LOP	93
#define AIC3104_DRV_LEVEL_SHIFT 4
#define AIC3104_DRV_LEVEL_MASK	0xf0 /* 0..9 dB of gain */
#define AIC3104_DRV_LEVEL_MAX	9
#define AIC3104_DRV_UNMUTE	0x08 /* 1: not muted */
#define AIC3104_HP_HIZ		0x04 /* HPLOUT, HPROUT: high-Z when off */
/* Read-only: 1 when the programmed gains have all taken effect. */
#define AIC3104_DRV_GAINS_DONE 0x02
#define AIC3104_DRV_POWER      0x01 /* 1: driver powered; reads 1 when up */
#define AIC3104_HP_RESET       0x04 /* high-Z when off */
#define AIC3104_LOP_RESET      0x00

/*
 * Page 0, register 94: module power status, read-only (SLAS510G Table
 * 10-96). A bit is 1 when its module is powered up.
 */
#define AIC3104_POWER_STATUS	       94
#define AIC3104_POWER_STATUS_LDAC      0x80
#define AIC3104_POWER_STATUS_RDAC      0x40
#define AIC3104_POWER_STATUS_LEFT_LOP  0x10
#define AIC3104_POWER_STATUS_RIGHT_LOP 0x08
#define AIC3104_POWER_STATUS_HPLOUT    0x04
#define AIC3104_POWER_STATUS_HPROUT    0x02
#define AIC3104_POWER_STATUS_RESET     0x00

/*
 * Page 0, register 101: clock (SLAS510G Table 10-101). D7-D1 must be
 * written as zero.
 */
#define AIC3104_CLOCK 101
/* 1: CODEC_CLKIN from CLKDIV_OUT (PLL off); 0: from PLLDIV_OUT. */
#define AIC3104_CLOCK_CLKDIV 0x01
#define AIC3104_CLOCK_RESET  0x00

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
#define AIC3104_CLKGEN_RESET 0x02

/*
 * Page 0, register 107: ADC digital path and I2C bus condition (SLAS510G
 * Table 10-107). D5-D4 must be written as 11. D0 is read-only: it reports
 * a bad I2C condition and clears when read.
 */
#define AIC3104_ADC_PATH	 107
#define AIC3104_ADC_PATH_FIXED	 0x30
#define AIC3104_ADC_PATH_I2C_OFF 0x04 /* the bus condition detector */
#define AIC3104_ADC_PATH_I2C_ERR 0x01
#define AIC3104_ADC_PATH_RESET	 0x30

/*
 * Registers the driver never writes, whose reset value is not zero
 * (SLAS510G section 10.6). The names say what the register does.
 */
/* Registers 17 and 18: MIC2 inputs to the ADC PGAs, not connected. */
#define AIC3104_MIC2_LADC  17
#define AIC3104_MIC2_RADC  18
#define AIC3104_MIC2_RESET 0xff
/* Registers 27 and 30: AGC maximum gain, 127 steps. */
#define AIC3104_AGC_MAXGAIN_L	  27
#define AIC3104_AGC_MAXGAIN_R	  30
#define AIC3104_AGC_MAXGAIN_RESET 0xfe
/* Registers 58 and 72: HPLCOM and HPRCOM level, high-Z when off. */
#define AIC3104_HPLCOM	    58
#define AIC3104_HPRCOM	    72
#define AIC3104_HPCOM_RESET 0x04
/* Registers 20 and 23: reserved. */
#define AIC3104_RESERVED_20	   20
#define AIC3104_RESERVED_23	   23
#define AIC3104_RESERVED_MIC_RESET 0x78
/* Register 79: reserved. */
#define AIC3104_RESERVED_79	  79
#define AIC3104_RESERVED_79_RESET 0x02

/*
 * Whether reg on page 0 is reserved: the datasheet says not to write it
 * (SLAS510G section 10.6, the "Reserved" tables 10-26, 10-29, 10-45,
 * 10-52, 10-55, 10-59, 10-62, 10-66, 10-69, 10-73, 10-76, 10-80 to 10-82,
 * 10-85, 10-89, 10-92, 10-100 and 10-110). Register 0 is the page select
 * and register 1 the reset; neither is reserved.
 */
static inline bool
aic3104_reg_is_reserved(uint8_t reg)
{
	switch (reg) {
	case 20:
	case 23:
	case 39:
	case 45:
	case 48:
	case 52:
	case 55:
	case 59:
	case 62:
	case 66:
	case 69:
	case 83:
	case 87:
	case 90:
		return (true);
	default:
		return ((reg >= 73 && reg <= 80) || (reg >= 98 && reg <= 100) ||
		    reg >= 110);
	}
}

#endif /* AIC3104_REG_H */
