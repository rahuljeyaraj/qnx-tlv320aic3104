/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests for the simulated codec on its own, against the datasheet
 * SLAS510G: reset values, pages, the software reset, read-only bits,
 * reserved registers, status bits and the faults. The expected values were
 * worked out from section 10.6, independently of the simulator.
 */

#include <errno.h>
#include <string.h>

#include "aic3104_sim.h"
#include "t.h"

static struct sim_codec sim;

static uint8_t
rd(uint8_t reg)
{
	uint8_t v = 0xee;

	T_EQ_U32(sim_read(&sim, reg, &v, 1), 0);
	return (v);
}

static void
wr(uint8_t reg, uint8_t val)
{
	T_EQ_U32(sim_write(&sim, reg, &val, 1), 0);
}

/* Page 0 registers whose reset value is not zero (SLAS510G section 10.6). */
static const struct {
	uint8_t reg;
	uint8_t val;
} nonzero[] = {
	{ 3, 0x10 },
	{ 4, 0x04 },
	{ 11, 0x01 },
	{ 15, 0x80 },
	{ 16, 0x80 },
	{ 17, 0xff },
	{ 18, 0xff },
	{ 19, 0x78 },
	{ 20, 0x78 },
	{ 21, 0x78 },
	{ 22, 0x78 },
	{ 23, 0x78 },
	{ 24, 0x78 },
	{ 27, 0xfe },
	{ 30, 0xfe },
	{ 43, 0x80 },
	{ 44, 0x80 },
	{ 51, 0x04 },
	{ 58, 0x04 },
	{ 65, 0x04 },
	{ 72, 0x04 },
	{ 79, 0x02 },
	{ 102, 0x02 },
	{ 107, 0x30 },
};

static uint8_t
expected_reset(uint8_t reg)
{
	size_t i;

	for (i = 0; i < sizeof(nonzero) / sizeof(nonzero[0]); i++)
		if (nonzero[i].reg == reg)
			return (nonzero[i].val);
	return (0);
}

static void
test_reset_values(void)
{
	unsigned reg;

	sim_init(&sim);
	for (reg = 1; reg < 128; reg++) {
		/* Registers 36 and 94 are computed; both are zero at reset. */
		if (!T_EQ_U32(rd(reg), expected_reset(reg)))
			t_diag("page 0 register %u", reg);
		T_EQ_U32(sim_peek(&sim, 0, reg), expected_reset(reg));
		T_EQ_U32(sim_peek(&sim, 1, reg), 0);
	}
	T_EQ_U32(rd(0), 0);
}

static void
test_page_register(void)
{
	sim_init(&sim);
	wr(0, 0x01);
	T_EQ_U32(rd(0), 1);
	/* Page 1 is a separate set of registers. */
	wr(5, 0xab);
	T_EQ_U32(rd(5), 0xab);
	wr(0, 0x00);
	T_EQ_U32(rd(0), 0);
	T_EQ_U32(rd(5), 0x00);
	wr(0, 0x01);
	T_EQ_U32(rd(5), 0xab);
	/* Only D0 selects the page; D7-D1 are read-only (Table 10-6). */
	wr(0, 0x02);
	T_EQ_U32(rd(0), 0);
	wr(0, 0x03);
	T_EQ_U32(rd(0), 1);
	/* Register 1 of page 1 is a coefficient, not the reset. */
	wr(1, 0x80);
	T_EQ_U32(sim.count.resets, 0);
	T_EQ_U32(rd(1), 0x80);
}

static void
test_soft_reset(void)
{
	sim_init(&sim);
	wr(3, 0xa4);
	wr(43, 0x05);
	wr(0, 0x01);
	wr(9, 0x11);
	wr(0, 0x00);
	T_EQ_U32(rd(3), 0xa4);

	/* D7 = 0 does nothing (Table 10-7). */
	wr(1, 0x00);
	T_EQ_U32(rd(3), 0xa4);
	T_EQ_U32(sim.count.resets, 0);

	/* D7 = 1 resets both pages and makes page 0 active. */
	wr(0, 0x01);
	wr(1, 0x00);
	T_EQ_U32(rd(9), 0x11);
	wr(0, 0x00);
	sim_raise_overflow(&sim, 0x80);
	sim_raise_bus_error(&sim);
	wr(1, 0x80);
	T_EQ_U32(sim.count.resets, 1);
	/* The flags are registers too: a reset clears them. */
	T_EQ_U32(rd(11), 0x01);
	T_EQ_U32(rd(107), 0x30);
	T_EQ_U32(rd(3), 0x10);
	T_EQ_U32(rd(43), 0x80);
	T_EQ_U32(sim_peek(&sim, 1, 9), 0);
	T_EQ_U32(rd(0), 0);
	/* The register is write-only and reads as zero. */
	T_EQ_U32(rd(1), 0);

	/* A reset from page 1 is a write to a coefficient register. */
	wr(0, 0x01);
	wr(1, 0x80);
	T_EQ_U32(sim.count.resets, 1);
}

static void
test_read_only_bits(void)
{
	sim_init(&sim);

	/* HPLOUT D1 is a status bit (Table 10-58). */
	wr(51, 0xff);
	T_EQ_U32(rd(51), 0xfd);
	/* LEFT_LOP/M D2 is reserved and D1 a status bit (Table 10-88). */
	wr(86, 0xff);
	T_EQ_U32(rd(86), 0xf9);
	/* Register 11 D7-D4 are flags (Table 10-17). */
	wr(11, 0xff);
	T_EQ_U32(rd(11), 0x0f);
	/* Register 25 holds only the level (Table 10-31). */
	wr(25, 0xff);
	T_EQ_U32(rd(25), 0xc0);
	/* Register 37 D3-D0 are read-only (Table 10-43). */
	wr(37, 0xff);
	T_EQ_U32(rd(37), 0xf0);
	/* Register 107 D1-D0 are read-only (Table 10-107). */
	wr(107, 0xff);
	T_EQ_U32(rd(107), 0xfc);
	/* The status registers take no writes. */
	wr(94, 0xff);
	T_EQ_U32(sim_peek(&sim, 0, 94), 0);
	wr(36, 0xff);
	T_EQ_U32(sim_peek(&sim, 0, 36), 0);
}

static bool
is_reserved(unsigned reg)
{
	static const uint8_t list[] = { 20, 23, 39, 45, 48, 52, 55, 59, 62, 66,
		69, 73, 74, 75, 76, 77, 78, 79, 80, 83, 87, 90, 98, 99, 100 };
	size_t i;

	for (i = 0; i < sizeof(list); i++)
		if (list[i] == reg)
			return (true);
	return (reg >= 110);
}

static void
test_reserved_registers(void)
{
	unsigned reg, want = 0;

	sim_init(&sim);
	for (reg = 2; reg < 128; reg++) {
		uint8_t before = sim_peek(&sim, 0, reg);

		wr(reg, 0x55);
		if (is_reserved(reg)) {
			want++;
			T_EQ_U32(sim_peek(&sim, 0, reg), before);
		}
		T_EQ_U32(sim.count.reserved_writes, want);
	}
}

static void
test_status_follows_power(void)
{
	sim_init(&sim);
	T_EQ_U32(rd(94), 0x00);
	wr(37, 0xc0);
	T_EQ_U32(rd(94), 0xc0);
	wr(86, 0x01); /* LEFT_LOP/M */
	T_EQ_U32(rd(94), 0xd0);
	wr(93, 0x01); /* RIGHT_LOP/M */
	T_EQ_U32(rd(94), 0xd8);
	wr(51, 0x05); /* HPLOUT */
	T_EQ_U32(rd(94), 0xdc);
	wr(65, 0x05); /* HPROUT */
	T_EQ_U32(rd(94), 0xde);
	wr(37, 0x00);
	T_EQ_U32(rd(94), 0x1e);

	/* The ADC power bits show in register 36 (Table 10-42). */
	T_EQ_U32(rd(36), 0x00);
	wr(19, 0x04);
	T_EQ_U32(rd(36), 0x40);
	wr(22, 0x04);
	T_EQ_U32(rd(36), 0x44);
}

static void
test_status_lag(void)
{
	sim_init(&sim);
	sim_set_status_lag(&sim, 2);
	wr(37, 0xc0);
	T_EQ_U32(rd(94), 0x00);
	T_EQ_U32(rd(94), 0x00);
	T_EQ_U32(rd(94), 0xc0);
	T_EQ_U32(rd(94), 0xc0);

	/* Turning a module off lags the same way. */
	wr(37, 0x00);
	T_EQ_U32(rd(94), 0xc0);
	T_EQ_U32(rd(94), 0xc0);
	T_EQ_U32(rd(94), 0x00);

	/* A write that changes no power bit starts no lag. */
	wr(37, 0x00);
	T_EQ_U32(rd(94), 0x00);
}

static void
test_clear_on_read(void)
{
	sim_init(&sim);
	sim_raise_overflow(&sim, 0x30);
	T_EQ_U32(rd(11), 0x31);
	T_EQ_U32(rd(11), 0x01);

	sim_raise_bus_error(&sim);
	T_EQ_U32(rd(107), 0x31);
	T_EQ_U32(rd(107), 0x30);
}

static void
test_auto_increment(void)
{
	/* SLAS510G section 10.5.1: DAC volumes 0 dB, unmuted, in one burst. */
	static const uint8_t burst[] = { 0x00, 0x00 };
	uint8_t got[2] = { 0xee, 0xee };

	sim_init(&sim);
	T_EQ_U32(sim_write(&sim, 43, burst, sizeof(burst)), 0);
	T_EQ_U32(sim_peek(&sim, 0, 43), 0x00);
	T_EQ_U32(sim_peek(&sim, 0, 44), 0x00);
	T_EQ_U32(sim.count.xfers, 1);
	T_EQ_U32(sim.log_len, 2);
	T_EQ_U32(sim.log[0].page, 0);
	T_EQ_U32(sim.log[0].reg, 43);
	T_EQ_U32(sim.log[1].reg, 44);

	wr(15, 0x12);
	wr(16, 0x34);
	T_EQ_U32(sim_read(&sim, 15, got, sizeof(got)), 0);
	T_EQ_U32(got[0], 0x12);
	T_EQ_U32(got[1], 0x34);
}

static void
test_past_the_last_register(void)
{
	uint8_t buf[2] = { 0, 0 };

	sim_init(&sim);
	T_EQ_U32(sim_read(&sim, 127, buf, sizeof(buf)), EIO);
	T_EQ_U32(sim_write(&sim, 127, buf, sizeof(buf)), EIO);
	T_EQ_U32(sim.count.bad_xfers, 2);
	T_EQ_U32(sim.count.writes, 0);
	T_EQ_U32(sim.log_len, 0);
	T_EQ_U32(sim_read(&sim, 126, buf, sizeof(buf)), 0);
}

static void
test_nack_all(void)
{
	uint8_t v = 0;

	sim_init(&sim);
	sim_nack_all(&sim, true);
	T_EQ_U32(sim_write(&sim, 3, &v, 1), EIO);
	T_EQ_U32(sim_read(&sim, 3, &v, 1), EIO);
	T_EQ_U32(sim.count.xfers, 2);
	T_EQ_U32(sim.count.nacks, 2);
	T_EQ_U32(sim.count.writes, 0);
	T_EQ_U32(sim_peek(&sim, 0, 3), 0x10);

	sim_nack_clear(&sim);
	T_EQ_U32(sim_read(&sim, 3, &v, 1), 0);
}

static void
test_nack_after(void)
{
	uint8_t v = 0x40;

	sim_init(&sim);
	sim_nack_after(&sim, 2);
	T_EQ_U32(sim_write(&sim, 3, &v, 1), 0);
	T_EQ_U32(sim_read(&sim, 3, &v, 1), 0);
	T_EQ_U32(v, 0x40);
	v = 0x00;
	T_EQ_U32(sim_write(&sim, 3, &v, 1), EIO);
	T_EQ_U32(sim_read(&sim, 3, &v, 1), EIO);
	T_EQ_U32(sim_peek(&sim, 0, 3), 0x40);
	T_EQ_U32(sim.count.nacks, 2);
}

static void
test_nack_reg(void)
{
	uint8_t v = 0x20;

	sim_init(&sim);
	sim_nack_reg(&sim, 5);
	T_EQ_U32(sim_write(&sim, 5, &v, 1), EIO);
	T_EQ_U32(sim_read(&sim, 5, &v, 1), EIO);
	T_EQ_U32(sim_write(&sim, 6, &v, 1), 0);
	T_EQ_U32(sim_peek(&sim, 0, 5), 0);
	T_EQ_U32(sim_peek(&sim, 0, 6), 0x20);
}

static void
test_stuck_page(void)
{
	sim_init(&sim);
	sim_stick_page(&sim, true);
	wr(0, 0x01);
	T_EQ_U32(rd(0), 0);
	sim_nack_clear(&sim);
	wr(0, 0x01);
	T_EQ_U32(rd(0), 1);
}

static void
test_log(void)
{
	unsigned i;

	sim_init(&sim);
	wr(15, 0x01);
	wr(0, 0x01);
	wr(9, 0x02);
	T_EQ_U32(sim.log_len, 3);
	T_EQ_U32(sim.log[0].page, 0);
	T_EQ_U32(sim.log[0].reg, 15);
	T_EQ_U32(sim.log[0].val, 0x01);
	/* The page register is logged with the page that was active. */
	T_EQ_U32(sim.log[1].page, 0);
	T_EQ_U32(sim.log[1].reg, 0);
	T_EQ_U32(sim.log[2].page, 1);
	T_EQ_U32(sim.log[2].reg, 9);

	sim_log_clear(&sim);
	T_EQ_U32(sim.log_len, 0);
	for (i = 0; i < SIM_LOG_MAX + 3; i++)
		wr(15, i);
	T_EQ_U32(sim.log_len, SIM_LOG_MAX);
	T_EQ_U32(sim.log_dropped, 3);
}

static void
test_delay(void)
{
	sim_init(&sim);
	sim_delay_ms(&sim, 3);
	sim_delay_ms(&sim, 4);
	T_EQ_U32(sim.count.elapsed_ms, 7);
}

static const struct t_case cases[] = {
	T_CASE(test_reset_values),
	T_CASE(test_page_register),
	T_CASE(test_soft_reset),
	T_CASE(test_read_only_bits),
	T_CASE(test_reserved_registers),
	T_CASE(test_status_follows_power),
	T_CASE(test_status_lag),
	T_CASE(test_clear_on_read),
	T_CASE(test_auto_increment),
	T_CASE(test_past_the_last_register),
	T_CASE(test_nack_all),
	T_CASE(test_nack_after),
	T_CASE(test_nack_reg),
	T_CASE(test_stuck_page),
	T_CASE(test_log),
	T_CASE(test_delay),
};

int
main(void)
{
	return (t_main(cases, T_NCASES(cases)));
}
