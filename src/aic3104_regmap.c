/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The register map of the TLV320AIC3104: page select, the cache and the
 * rules for which registers and bits may be written, from SLAS510G
 * section 10.5.2 and section 10.6. See aic3104_regmap.h.
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include "aic3104_reg.h"
#include "aic3104_regmap.h"

/* The registers of page 0 whose reset value is not zero. */
static const struct {
	uint8_t reg;
	uint8_t val;
} reset_values[] = {
	{ AIC3104_PLL_A, AIC3104_PLL_A_RESET },
	{ AIC3104_PLL_B, AIC3104_PLL_B_RESET },
	{ AIC3104_OVERFLOW, AIC3104_OVERFLOW_RESET },
	{ AIC3104_ADC_PGA_L, AIC3104_ADC_PGA_RESET },
	{ AIC3104_ADC_PGA_R, AIC3104_ADC_PGA_RESET },
	{ AIC3104_MIC2_LADC, AIC3104_MIC2_RESET },
	{ AIC3104_MIC2_RADC, AIC3104_MIC2_RESET },
	{ AIC3104_MIC1LP_LADC, AIC3104_MIC1_RESET },
	{ AIC3104_RESERVED_20, AIC3104_RESERVED_MIC_RESET },
	{ AIC3104_MIC1RP_LADC, AIC3104_MIC1_RESET },
	{ AIC3104_MIC1RP_RADC, AIC3104_MIC1_RESET },
	{ AIC3104_RESERVED_23, AIC3104_RESERVED_MIC_RESET },
	{ AIC3104_MIC1LP_RADC, AIC3104_MIC1_RESET },
	{ AIC3104_AGC_MAXGAIN_L, AIC3104_AGC_MAXGAIN_RESET },
	{ AIC3104_AGC_MAXGAIN_R, AIC3104_AGC_MAXGAIN_RESET },
	{ AIC3104_DAC_VOL_L, AIC3104_DAC_VOL_RESET },
	{ AIC3104_DAC_VOL_R, AIC3104_DAC_VOL_RESET },
	{ AIC3104_HPLOUT, AIC3104_HP_RESET },
	{ AIC3104_HPLCOM, AIC3104_HPCOM_RESET },
	{ AIC3104_HPROUT, AIC3104_HP_RESET },
	{ AIC3104_HPRCOM, AIC3104_HPCOM_RESET },
	{ AIC3104_RESERVED_79, AIC3104_RESERVED_79_RESET },
	{ AIC3104_CLKGEN, AIC3104_CLKGEN_RESET },
	{ AIC3104_ADC_PATH, AIC3104_ADC_PATH_RESET },
};

/*
 * The bits of a register the codec only reports: they are written as
 * zero and kept out of the cache. These are the status and flag bits and
 * the bits the datasheet marks read-only (SLAS510G section 10.6).
 */
static uint8_t
status_bits(uint8_t page, uint8_t reg)
{
	if (page != 0)
		return (0);
	switch (reg) {
	case AIC3104_PLL_D:
		return (0x03);
	case AIC3104_OVERFLOW:
		return (AIC3104_OVERFLOW_LADC | AIC3104_OVERFLOW_RADC |
		    AIC3104_OVERFLOW_LDAC | AIC3104_OVERFLOW_RDAC);
	case 13: /* headset type found */
		return (0x60);
	case 14: /* headset detection flag and reserved bits */
		return (0x37);
	case AIC3104_MIC1RP_LADC:
	case AIC3104_MIC1LP_RADC:
		return (0x07);
	case AIC3104_MICBIAS:
		return (0x3f);
	case AIC3104_DAC_POWER:
		return (0x0f);
	case AIC3104_HPLOUT:
	case AIC3104_HPLCOM:
	case AIC3104_HPROUT:
	case AIC3104_HPRCOM:
		return (AIC3104_DRV_GAINS_DONE);
	case AIC3104_LEFT_LOP:
	case AIC3104_RIGHT_LOP:
		return (AIC3104_DRV_GAINS_DONE | 0x04);
	case 32: /* gain the AGC applied */
	case 33:
	case 36: /* ADC status */
	case AIC3104_POWER_STATUS:
	case 95: /* short-circuit status */
	case 96: /* interrupt flags */
	case 97:
		return (0xff);
	case AIC3104_CLOCK:
		return (0xfe);
	case AIC3104_ADC_PATH:
		return (AIC3104_ADC_PATH_I2C_ERR | 0x02);
	default:
		return (0);
	}
}

/* Whether page and reg name a register the map lets a caller access. */
static int
check_reg(uint8_t page, uint8_t reg)
{
	if (page >= AIC3104_NPAGES || reg >= AIC3104_NREGS ||
	    reg == AIC3104_PAGE)
		return (EINVAL);
	return (0);
}

/* A transfer failed, so the active page of the codec is not known. */
static int
bus_failed(struct aic3104_regmap *rm, int error)
{
	rm->page = AIC3104_PAGE_UNKNOWN;
	rm->errors++;
	return (error);
}

/*
 * Makes page the active page. A page register that does not read back
 * as written is an I/O error: TI advises checking it (SLAS510G
 * section 10.5.2). A codec with a read skew cannot read the page
 * register, so the write is not checked there. Not called with no bus.
 */
static int
select_page(struct aic3104_regmap *rm, uint8_t page)
{
	uint8_t v;
	int error;

	if (rm->page == page)
		return (0);
	v = page;
	error = rm->ops->write(rm->arg, AIC3104_PAGE, &v, 1);
	if (error != 0)
		return (bus_failed(rm, error));
	if (rm->read_skew != 0) {
		rm->page = page;
		return (0);
	}
	error = rm->ops->read(rm->arg, AIC3104_PAGE, &v, 1);
	if (error != 0)
		return (bus_failed(rm, error));
	if ((v & AIC3104_PAGE_MASK) != page)
		return (bus_failed(rm, EIO));
	rm->page = page;
	return (0);
}

void
aic3104_regmap_init(struct aic3104_regmap *rm,
    const struct aic3104_bus_ops *ops, void *arg)
{
	rm->ops = ops;
	rm->arg = arg;
	rm->trace = NULL;
	rm->trace_arg = NULL;
	rm->page = AIC3104_PAGE_UNKNOWN;
	rm->read_skew = 0;
	rm->errors = 0;
	aic3104_regmap_reset_cache(rm);
}

void
aic3104_regmap_set_trace(struct aic3104_regmap *rm, aic3104_trace_fn trace,
    void *arg)
{
	rm->trace = trace;
	rm->trace_arg = arg;
}

/*
 * SLAS510G Figure 10-25 shows a read returning the register it
 * addresses. The codec on the ReSpeaker 2-Mics Pi HAT v2.0, on a
 * Raspberry Pi 4B, returns the one after it, on both pages, while its
 * writes land where they should. The probe tells the two apart without
 * changing anything but the page: it selects page 1 and reads address 0.
 * Read as the datasheet says, that is the page register, which holds
 * exactly 1. Read one on, it is page 1 register 1, the high byte of a
 * filter coefficient, which this driver never sets to 1.
 */
int
aic3104_regmap_probe(struct aic3104_regmap *rm)
{
	uint8_t v;
	int error;

	if (rm->ops == NULL)
		return (0);
	rm->page = AIC3104_PAGE_UNKNOWN;
	rm->read_skew = 0;
	v = 1;
	error = rm->ops->write(rm->arg, AIC3104_PAGE, &v, 1);
	if (error != 0)
		return (bus_failed(rm, error));
	error = rm->ops->read(rm->arg, AIC3104_PAGE, &v, 1);
	if (error != 0)
		return (bus_failed(rm, error));
	if (v == 1)
		rm->page = 1;
	else
		rm->read_skew = 1;
	return (select_page(rm, AIC3104_PAGE_RESET));
}

int
aic3104_reg_write(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t val)
{
	bool reset;
	int error;

	error = check_reg(page, reg);
	if (error != 0)
		return (error);
	if (page == 0 && aic3104_reg_is_reserved(reg))
		return (EINVAL);

	/* The reset register has one bit, and nothing to remember. */
	reset = page == 0 && reg == AIC3104_SOFT_RESET;
	if (reset)
		val &= AIC3104_SOFT_RESET_EN;
	else
		val &= ~status_bits(page, reg);

	if (rm->ops != NULL) {
		error = select_page(rm, page);
		if (error != 0)
			return (error);
		error = rm->ops->write(rm->arg, reg, &val, 1);
		if (error != 0)
			return (bus_failed(rm, error));
	}
	if (reset) {
		if (val != 0) {
			aic3104_regmap_reset_cache(rm);
			rm->page = AIC3104_PAGE_UNKNOWN;
		}
	} else {
		rm->cache[page][reg] = val;
	}
	if (rm->trace != NULL)
		rm->trace(rm->trace_arg, page, reg, val);
	return (0);
}

int
aic3104_reg_read(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t *val)
{
	int error;

	error = check_reg(page, reg);
	if (error != 0)
		return (error);
	if (page == 0 && reg == AIC3104_SOFT_RESET)
		return (EINVAL);
	if (rm->ops == NULL) {
		*val = rm->cache[page][reg];
		return (0);
	}
	error = select_page(rm, page);
	if (error != 0)
		return (error);
	/* check_reg() keeps reg above the page register, so this is >= 0. */
	error = rm->ops->read(rm->arg, (uint8_t)(reg - rm->read_skew), val, 1);
	if (error != 0)
		return (bus_failed(rm, error));
	return (0);
}

int
aic3104_reg_update(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t mask, uint8_t val)
{
	int error;

	error = check_reg(page, reg);
	if (error != 0)
		return (error);
	if (page == 0 && reg == AIC3104_SOFT_RESET)
		return (EINVAL);
	if ((mask & status_bits(page, reg)) != 0)
		return (EINVAL);
	return (aic3104_reg_write(rm, page, reg,
	    (rm->cache[page][reg] & ~mask) | (val & mask)));
}

uint8_t
aic3104_reg_cached(const struct aic3104_regmap *rm, uint8_t page, uint8_t reg)
{
	if (page >= AIC3104_NPAGES || reg >= AIC3104_NREGS)
		return (0);
	return (rm->cache[page][reg]);
}

void
aic3104_regmap_reset_cache(struct aic3104_regmap *rm)
{
	size_t i;

	/*
	 * Page 1 holds the coefficients of the digital effects filters,
	 * which the driver does not use, so its cache stays at zero.
	 */
	memset(rm->cache, 0, sizeof(rm->cache));
	for (i = 0; i < sizeof(reset_values) / sizeof(reset_values[0]); i++)
		rm->cache[0][reset_values[i].reg] = reset_values[i].val;
}

void
aic3104_regmap_delay_ms(struct aic3104_regmap *rm, uint32_t ms)
{
	if (rm->ops != NULL && rm->ops->delay_ms != NULL)
		rm->ops->delay_ms(rm->arg, ms);
}
