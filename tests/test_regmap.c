/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the register map (src/aic3104_regmap.c) on the simulated
 * codec: when the page is selected, what is cached, which registers and
 * bits may be written, how errors leave the map, and cache mode. The
 * bytes on the bus are the ones of SLAS510G section 10.5.1.
 */

#include <errno.h>
#include <string.h>

#include "aic3104_reg.h"
#include "aic3104_regmap.h"
#include "aic3104_sim.h"
#include "t.h"

/* One transfer the register map made, as the bus saw it. */
struct xfer {
	char dir; /* 'W' or 'R' */
	uint8_t reg;
	uint8_t len;
	uint8_t data[2];
	int error;
};

static struct sim_codec sim;
static struct aic3104_regmap rm;
static struct xfer xfers[512];
static unsigned nxfers;

/* The three-line adapter from the bus ops to the simulated codec. */
static int
bus_write(void *arg, uint8_t reg, const uint8_t *buf, size_t len)
{
	struct xfer *x = &xfers[nxfers++];

	(void)arg;
	x->dir = 'W';
	x->reg = reg;
	x->len = len;
	memcpy(x->data, buf, len < sizeof(x->data) ? len : sizeof(x->data));
	x->error = sim_write(&sim, reg, buf, len);
	return (x->error);
}

static int
bus_read(void *arg, uint8_t reg, uint8_t *buf, size_t len)
{
	struct xfer *x = &xfers[nxfers++];

	(void)arg;
	x->dir = 'R';
	x->reg = reg;
	x->len = len;
	x->error = sim_read(&sim, reg, buf, len);
	if (x->error == 0)
		memcpy(x->data, buf,
		    len < sizeof(x->data) ? len : sizeof(x->data));
	return (x->error);
}

static void
bus_delay(void *arg, uint32_t ms)
{
	(void)arg;
	sim_delay_ms(&sim, ms);
}

static const struct aic3104_bus_ops ops = { bus_write, bus_read, bus_delay };

static void
setup(void)
{
	sim_init(&sim);
	nxfers = 0;
	aic3104_regmap_init(&rm, &ops, NULL);
}

/* Checks that transfer i was a write or read of one byte. */
static void
expect(unsigned i, char dir, uint8_t reg, uint8_t val)
{
	if (!T_ASSERT(i < nxfers)) {
		t_diag("transfer %u: only %u were made", i, nxfers);
		return;
	}
	T_EQ_U32(xfers[i].dir, dir);
	T_EQ_U32(xfers[i].reg, reg);
	T_EQ_U32(xfers[i].len, 1);
	T_EQ_U32(xfers[i].data[0], val);
}

static unsigned
count_dir(char dir)
{
	unsigned i, n = 0;

	for (i = 0; i < nxfers; i++)
		if (xfers[i].dir == dir)
			n++;
	return (n);
}

static void
test_first_access_selects_page(void)
{
	setup();
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);
	/* Golden bytes: select page 0 (W 00 00), read it back (W 00, R 1). */
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_L, 0x00), 0);
	T_EQ_U32(nxfers, 3);
	expect(0, 'W', 0x00, 0x00);
	expect(1, 'R', 0x00, 0x00);
	expect(2, 'W', 0x2b, 0x00);
	T_EQ_U32(rm.page, 0);
	T_EQ_U32(sim_peek(&sim, 0, AIC3104_DAC_VOL_L), 0x00);
}

static void
test_page_selected_only_on_change(void)
{
	uint8_t v;

	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, 15, 0x10), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 0, 16, 0x20), 0);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 15, &v), 0);
	T_EQ_U32(v, 0x10);
	/* One select and read-back, then a write, a write and a read. */
	T_EQ_U32(nxfers, 5);
	T_EQ_U32(count_dir('W'), 3);

	/* Another page: selected, and read back, once. */
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x77), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 1, 6, 0x78), 0);
	T_EQ_U32(nxfers, 5 + 2 + 2);
	expect(5, 'W', 0x00, 0x01);
	expect(6, 'R', 0x00, 0x01);
	expect(7, 'W', 5, 0x77);
	T_EQ_U32(sim_peek(&sim, 1, 5), 0x77);
	T_EQ_U32(sim_peek(&sim, 0, 5), 0x00);
	T_EQ_U32(rm.page, 1);

	/* And back. */
	T_EQ_U32(aic3104_reg_read(&rm, 0, 16, &v), 0);
	T_EQ_U32(v, 0x20);
	expect(9, 'W', 0x00, 0x00);
}

static void
test_page_that_does_not_read_back(void)
{
	setup();
	sim_stick_page(&sim, true);
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x77), EIO);
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);
	T_EQ_U32(rm.errors, 1);
	/* The data was not written to the wrong page. */
	T_EQ_U32(count_dir('W'), 1);
	T_EQ_U32(aic3104_reg_cached(&rm, 1, 5), 0);
	T_EQ_U32(sim_peek(&sim, 0, 5), 0);
}

static void
test_page_unknown_after_error(void)
{
	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, 15, 0x10), 0);
	T_EQ_U32(rm.page, 0);

	sim_nack_reg(&sim, 16);
	T_EQ_U32(aic3104_reg_write(&rm, 0, 16, 0x20), EIO);
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);
	T_EQ_U32(rm.errors, 1);

	sim_nack_clear(&sim);
	nxfers = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, 16, 0x20), 0);
	/* The page is selected again before the write. */
	T_EQ_U32(nxfers, 3);
	expect(0, 'W', 0x00, 0x00);
	T_EQ_U32(rm.page, 0);

	/* Also after a failed read. */
	sim_nack_reg(&sim, 15);
	{
		uint8_t v;

		T_EQ_U32(aic3104_reg_read(&rm, 0, 15, &v), EIO);
	}
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);
	T_EQ_U32(rm.errors, 2);
}

static void
test_cache_changes_only_on_success(void)
{
	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_HPLOUT, 0x0d), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_HPLOUT), 0x0d);

	sim_nack_reg(&sim, AIC3104_HPLOUT);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_HPLOUT, 0x00), EIO);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_HPLOUT), 0x0d);
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0x08, 0x00), EIO);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_HPLOUT), 0x0d);
	T_EQ_U32(rm.errors, 2);
}

static void
test_errors_are_counted(void)
{
	uint8_t v;

	setup();
	sim_nack_all(&sim, true);
	T_EQ_U32(aic3104_reg_write(&rm, 0, 15, 0x10), EIO);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 15, &v), EIO);
	T_EQ_U32(aic3104_reg_update(&rm, 0, 15, 0x01, 0x01), EIO);
	/* Each attempt stops at the page select, the first transfer. */
	T_EQ_U32(rm.errors, 3);
	T_EQ_U32(nxfers, 3);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, 15), AIC3104_ADC_PGA_RESET);
}

static void
test_read_only_bits_are_not_written_or_cached(void)
{
	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_OVERFLOW, 0xff), 0);
	expect(2, 'W', AIC3104_OVERFLOW, 0x0f);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_OVERFLOW), 0x0f);

	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_HPROUT, 0xff), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_HPROUT), 0xfd);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_POWER_STATUS, 0xff), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_POWER_STATUS), 0);

	/* An update may not name a read-only bit. */
	nxfers = 0;
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_OVERFLOW, 0x80, 0x80),
	    EINVAL);
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0x02, 0x02),
	    EINVAL);
	T_EQ_U32(nxfers, 0);
	/* Its other bits are fine. */
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_OVERFLOW, 0x0f, 0x02), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_OVERFLOW), 0x02);
}

static void
test_cache_matches_the_chip(void)
{
	unsigned reg;

	/* Whatever the chip keeps of an all-ones write, the cache holds. */
	setup();
	for (reg = 2; reg < AIC3104_NREGS; reg++) {
		if (aic3104_reg_is_reserved(reg))
			continue;
		T_EQ_U32(aic3104_reg_write(&rm, 0, reg, 0xff), 0);
		if (!T_EQ_U32(aic3104_reg_cached(&rm, 0, reg),
			sim_peek(&sim, 0, reg)))
			t_diag("register %u", reg);
	}
}

static void
test_reserved_registers_are_refused(void)
{
	unsigned reg, refused = 0;
	uint8_t v;

	setup();
	for (reg = 0; reg < AIC3104_NREGS; reg++) {
		if (!aic3104_reg_is_reserved(reg))
			continue;
		refused++;
		if (!T_EQ_U32(aic3104_reg_write(&rm, 0, reg, 0x55), EINVAL))
			t_diag("register %u", reg);
		T_EQ_U32(aic3104_reg_update(&rm, 0, reg, 0x01, 0x01), EINVAL);
	}
	/* 14 single ones, 73 to 80, 98 to 100 and 110 to 127. */
	T_EQ_U32(refused, 14 + 8 + 3 + 18);
	T_EQ_U32(nxfers, 0);
	T_EQ_U32(sim.count.xfers, 0);
	T_EQ_U32(sim.count.reserved_writes, 0);

	/* Reading one is allowed. */
	T_EQ_U32(aic3104_reg_read(&rm, 0, 20, &v), 0);
	T_EQ_U32(v, 0x78);
	/* Page 1 has no reserved registers. */
	T_EQ_U32(aic3104_reg_write(&rm, 1, 20, 0x55), 0);
}

static void
test_registers_that_do_not_exist(void)
{
	uint8_t v;

	setup();
	/* The page register belongs to the register map. */
	T_EQ_U32(aic3104_reg_write(&rm, 0, 0, 0x01), EINVAL);
	T_EQ_U32(aic3104_reg_write(&rm, 1, 0, 0x01), EINVAL);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 0, &v), EINVAL);
	T_EQ_U32(aic3104_reg_update(&rm, 0, 0, 0x01, 0x01), EINVAL);
	T_EQ_U32(aic3104_reg_write(&rm, 0, 128, 0x00), EINVAL);
	T_EQ_U32(aic3104_reg_write(&rm, 0, 255, 0x00), EINVAL);
	T_EQ_U32(aic3104_reg_write(&rm, 2, 5, 0x00), EINVAL);
	T_EQ_U32(aic3104_reg_read(&rm, 2, 5, &v), EINVAL);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 128, &v), EINVAL);
	T_EQ_U32(aic3104_reg_cached(&rm, 2, 5), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, 128), 0);
	T_EQ_U32(nxfers, 0);
	T_EQ_U32(rm.errors, 0);
}

static void
test_read_goes_to_the_chip(void)
{
	uint8_t v;

	setup();
	/* The chip changes behind the driver's back, as a status does. */
	sim_poke(&sim, 0, 15, 0x12);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 15, &v), 0);
	T_EQ_U32(v, 0x12);
	/* A read does not touch the cache. */
	T_EQ_U32(aic3104_reg_cached(&rm, 0, 15), AIC3104_ADC_PGA_RESET);

	sim_raise_overflow(&sim, 0x40);
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_OVERFLOW, &v), 0);
	T_EQ_U32(v, 0x41);
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_OVERFLOW, &v), 0);
	T_EQ_U32(v, 0x01);

	/* Golden bytes of a read: W 5E, R 1. */
	nxfers = 0;
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_POWER_STATUS, &v), 0);
	T_EQ_U32(nxfers, 1);
	expect(0, 'R', 0x5e, 0x00);
}

static void
test_reset_register(void)
{
	uint8_t v;

	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_PLL_A, 0xa4), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_L, 0x05), 0);
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_SOFT_RESET, &v), EINVAL);

	/* Without the reset bit nothing happens. */
	nxfers = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SOFT_RESET, 0x7f), 0);
	expect(0, 'W', AIC3104_SOFT_RESET, 0x00);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_PLL_A), 0xa4);
	T_EQ_U32(sim.count.resets, 0);
	T_EQ_U32(rm.page, 0);

	/* Golden bytes of the reset: W 01 80. Only D7 is written. */
	nxfers = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SOFT_RESET, 0xff), 0);
	T_EQ_U32(nxfers, 1);
	expect(0, 'W', 0x01, 0x80);
	T_EQ_U32(sim.count.resets, 1);
	T_EQ_U32(sim_peek(&sim, 0, AIC3104_PLL_A), AIC3104_PLL_A_RESET);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_PLL_A),
	    AIC3104_PLL_A_RESET);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_DAC_VOL_L),
	    AIC3104_DAC_VOL_RESET);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_SOFT_RESET), 0);

	/* The page is selected again before the next access. */
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);
	nxfers = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SAMPLE_RATE, 0x00), 0);
	expect(0, 'W', 0x00, 0x00);
	T_EQ_U32(nxfers, 3);

	/* From page 1 the reset register is selected on page 0 first. */
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x11), 0);
	nxfers = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SOFT_RESET, 0x80), 0);
	T_EQ_U32(nxfers, 3);
	expect(2, 'W', 0x01, 0x80);
	T_EQ_U32(sim.count.resets, 2);
	T_EQ_U32(sim_peek(&sim, 1, 5), 0);
}

static void
test_reset_values_in_the_cache(void)
{
	unsigned page, reg;

	setup();
	/* The chip and the cache start from the same reset values. */
	for (page = 0; page < AIC3104_NPAGES; page++)
		for (reg = 1; reg < AIC3104_NREGS; reg++)
			if (!T_EQ_U32(aic3104_reg_cached(&rm, page, reg),
				sim_peek(&sim, page, reg)))
				t_diag("page %u register %u", page, reg);

	aic3104_reg_write(&rm, 0, 15, 0x01);
	aic3104_regmap_reset_cache(&rm);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, 15), AIC3104_ADC_PGA_RESET);
	T_EQ_U32(rm.page, 0);
}

static void
test_update_uses_the_cache(void)
{
	setup();
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_HPLOUT, 0x05), 0);
	nxfers = 0;

	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0x08, 0xff), 0);
	/* One write and no read: the other bits come from the cache. */
	T_EQ_U32(nxfers, 1);
	expect(0, 'W', AIC3104_HPLOUT, 0x0d);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_HPLOUT), 0x0d);

	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0xf0, 0x30), 0);
	expect(1, 'W', AIC3104_HPLOUT, 0x3d);

	/* The write is made even when the cache says nothing changes. */
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0xf0, 0x30), 0);
	T_EQ_U32(nxfers, 3);

	/* A change behind the driver's back stays: the cache decides. */
	sim_poke(&sim, 0, AIC3104_HPLOUT, 0xf5);
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_HPLOUT, 0x01, 0x00), 0);
	expect(3, 'W', AIC3104_HPLOUT, 0x3c);
}

static void
test_probe(void)
{
	setup();
	T_EQ_U32(aic3104_regmap_probe(&rm), 0);
	/* Page 1 reads back as 1: no skew. Then page 0, read back. */
	T_EQ_U32(nxfers, 4);
	expect(0, 'W', 0x00, 0x01);
	expect(1, 'R', 0x00, 0x01);
	expect(2, 'W', 0x00, 0x00);
	expect(3, 'R', 0x00, 0x00);
	T_EQ_U32(rm.read_skew, 0);
	T_EQ_U32(rm.page, 0);

	/* A probe checks again even when the page is known. */
	T_EQ_U32(aic3104_regmap_probe(&rm), 0);
	T_EQ_U32(nxfers, 8);
}

/* A codec that reads one register on, as the one on the HAT does. */
static void
test_probe_finds_a_read_skew(void)
{
	uint8_t v;

	setup();
	sim_set_read_skew(&sim, true);
	T_EQ_U32(aic3104_regmap_probe(&rm), 0);
	/* Address 0 on page 1 gives page 1 register 1; page 0 is not read. */
	T_EQ_U32(nxfers, 3);
	expect(0, 'W', 0x00, 0x01);
	expect(1, 'R', 0x00, 0x00);
	expect(2, 'W', 0x00, 0x00);
	T_EQ_U32(rm.read_skew, 1);
	T_EQ_U32(rm.page, 0);

	/* Register 15 is read at address 14, and the last one at 126. */
	sim_poke(&sim, 0, 15, 0x85);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 15, &v), 0);
	T_EQ_U32(v, 0x85);
	expect(3, 'R', 14, 0x85);
	sim_poke(&sim, 0, 127, 0x5a);
	T_EQ_U32(aic3104_reg_read(&rm, 0, 127, &v), 0);
	T_EQ_U32(v, 0x5a);
	expect(4, 'R', 126, 0x5a);

	/* Another page is selected without a read-back. */
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x77), 0);
	T_EQ_U32(nxfers, 7);
	expect(5, 'W', 0x00, 0x01);
	expect(6, 'W', 5, 0x77);
	T_EQ_U32(sim_peek(&sim, 1, 5), 0x77);
	T_EQ_U32(rm.page, 1);
}

static void
test_probe_without_a_codec(void)
{
	setup();
	sim_nack_all(&sim, true);
	T_EQ_U32(aic3104_regmap_probe(&rm), EIO);
	/* It stops at the first transfer. */
	T_EQ_U32(nxfers, 1);
	T_EQ_U32(rm.errors, 1);
	T_EQ_U32(rm.page, AIC3104_PAGE_UNKNOWN);

	/* A codec that answers the write but not the read. */
	sim_nack_clear(&sim);
	sim_nack_reg(&sim, 0);
	nxfers = 0;
	T_EQ_U32(aic3104_regmap_probe(&rm), EIO);
	T_EQ_U32(nxfers, 1);
}

static void
test_cache_mode(void)
{
	uint8_t v = 0;

	sim_init(&sim);
	nxfers = 0;
	aic3104_regmap_init(&rm, NULL, NULL);
	T_EQ_U32(aic3104_regmap_probe(&rm), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_L, 0x12), 0);
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_DAC_VOL_L, &v), 0);
	T_EQ_U32(v, 0x12);
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_DAC_VOL_L, 0x0f, 0x03), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_DAC_VOL_L), 0x13);
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x33), 0);
	T_EQ_U32(aic3104_reg_read(&rm, 1, 5, &v), 0);
	T_EQ_U32(v, 0x33);
	/* The rules still hold. */
	T_EQ_U32(aic3104_reg_write(&rm, 0, 20, 0x00), EINVAL);
	T_EQ_U32(aic3104_reg_read(&rm, 0, AIC3104_SOFT_RESET, &v), EINVAL);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_OVERFLOW, 0xff), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_OVERFLOW), 0x0f);

	/* A reset puts the reset values back. */
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SOFT_RESET, 0x80), 0);
	T_EQ_U32(aic3104_reg_cached(&rm, 0, AIC3104_DAC_VOL_L),
	    AIC3104_DAC_VOL_RESET);

	aic3104_regmap_delay_ms(&rm, 10);
	T_EQ_U32(sim.count.xfers, 0);
	T_EQ_U32(sim.count.elapsed_ms, 0);
	T_EQ_U32(rm.errors, 0);
}

static void
test_delay(void)
{
	setup();
	aic3104_regmap_delay_ms(&rm, 4);
	T_EQ_U32(sim.count.elapsed_ms, 4);
}

/* One write the trace hook reported. */
struct traced {
	uint8_t page;
	uint8_t reg;
	uint8_t val;
};

static struct traced traced[8];
static unsigned ntraced;

static void
trace(void *arg, uint8_t page, uint8_t reg, uint8_t val)
{
	T_EQ_U32((uintptr_t)arg, 0x77);
	if (ntraced < sizeof(traced) / sizeof(traced[0])) {
		traced[ntraced].page = page;
		traced[ntraced].reg = reg;
		traced[ntraced].val = val;
	}
	ntraced++;
}

/* The hook sees the writes that went through, with the byte that was sent. */
static void
test_trace(void)
{
	setup();
	ntraced = 0;
	aic3104_regmap_set_trace(&rm, trace, (void *)(uintptr_t)0x77);
	/* The page select the map does for itself is not reported. */
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_L, 0x12), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 1, 5, 0x33), 0);
	T_EQ_U32(aic3104_reg_update(&rm, 0, AIC3104_DAC_VOL_L, 0x0f, 0x03), 0);
	/* Read-only bits are reported as they were sent: as zero. */
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_OVERFLOW, 0xff), 0);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_SOFT_RESET, 0x80), 0);
	T_EQ_U32(ntraced, 5);
	T_EQ_U32(traced[0].page, 0);
	T_EQ_U32(traced[0].reg, AIC3104_DAC_VOL_L);
	T_EQ_U32(traced[0].val, 0x12);
	T_EQ_U32(traced[1].page, 1);
	T_EQ_U32(traced[1].reg, 5);
	T_EQ_U32(traced[1].val, 0x33);
	T_EQ_U32(traced[2].val, 0x13);
	T_EQ_U32(traced[3].val, 0x0f);
	T_EQ_U32(traced[4].reg, AIC3104_SOFT_RESET);
	T_EQ_U32(traced[4].val, 0x80);

	/* Nothing is reported for a write that failed or was refused. */
	ntraced = 0;
	T_EQ_U32(aic3104_reg_write(&rm, 0, 20, 0x00), EINVAL);
	sim_nack_reg(&sim, AIC3104_DAC_VOL_R);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_R, 0x01), EIO);
	T_EQ_U32(ntraced, 0);

	/* The hook can be taken away; cache mode reports writes too. */
	aic3104_regmap_set_trace(&rm, NULL, NULL);
	sim_nack_clear(&sim);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_R, 0x01), 0);
	T_EQ_U32(ntraced, 0);
	aic3104_regmap_init(&rm, NULL, NULL);
	aic3104_regmap_set_trace(&rm, trace, (void *)(uintptr_t)0x77);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_R, 0x01), 0);
	T_EQ_U32(ntraced, 1);
	/* Re-initialising the map takes the hook away. */
	aic3104_regmap_init(&rm, NULL, NULL);
	T_EQ_U32(aic3104_reg_write(&rm, 0, AIC3104_DAC_VOL_R, 0x02), 0);
	T_EQ_U32(ntraced, 1);
}

static const struct t_case cases[] = {
	T_CASE(test_first_access_selects_page),
	T_CASE(test_page_selected_only_on_change),
	T_CASE(test_page_that_does_not_read_back),
	T_CASE(test_page_unknown_after_error),
	T_CASE(test_cache_changes_only_on_success),
	T_CASE(test_errors_are_counted),
	T_CASE(test_read_only_bits_are_not_written_or_cached),
	T_CASE(test_cache_matches_the_chip),
	T_CASE(test_reserved_registers_are_refused),
	T_CASE(test_registers_that_do_not_exist),
	T_CASE(test_read_goes_to_the_chip),
	T_CASE(test_reset_register),
	T_CASE(test_reset_values_in_the_cache),
	T_CASE(test_update_uses_the_cache),
	T_CASE(test_probe),
	T_CASE(test_probe_finds_a_read_skew),
	T_CASE(test_probe_without_a_codec),
	T_CASE(test_cache_mode),
	T_CASE(test_delay),
	T_CASE(test_trace),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}
