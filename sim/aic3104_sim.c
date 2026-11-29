/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The simulated TLV320AIC3104. See aic3104_sim.h. Register numbers and bit
 * values are written out here and not taken from the driver's header on
 * purpose: SLAS510G section 10.6 is the only source.
 */

#include <errno.h>
#include <string.h>

#include "aic3104_sim.h"

/* Registers of page 0 with a reset value other than zero (Tables 10-6 to
 * 10-110). */
static const struct {
	uint8_t reg;
	uint8_t val;
} reset_values[] = {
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

/*
 * Whether the datasheet marks a page 0 register as reserved and says not
 * to write it (Tables 10-26, 10-29, 10-45, 10-52, 10-55, 10-59, 10-62,
 * 10-66, 10-69, 10-73, 10-76, 10-80 to 10-82, 10-85, 10-89, 10-92,
 * 10-100 and 10-110).
 */
static bool
reserved(uint8_t reg)
{
	static const uint8_t single[] = { 20, 23, 39, 45, 48, 52, 55, 59, 62,
		66, 69, 83, 87, 90 };
	size_t i;

	for (i = 0; i < sizeof(single); i++)
		if (single[i] == reg)
			return (true);
	return ((reg >= 73 && reg <= 80) || (reg >= 98 && reg <= 100) ||
	    reg >= 110);
}

/*
 * The bits of a page 0 register that a write changes: those the datasheet
 * marks R/W. The registers the driver does not use are plain R/W unless
 * the datasheet says otherwise.
 */
static uint8_t
writable(uint8_t reg)
{
	switch (reg) {
	case 6: /* D1-D0 read-only */
		return (0xfc);
	case 11: /* D7-D4 overflow flags */
		return (0x0f);
	case 13: /* D6-D5 headset type */
		return (0x9f);
	case 14:
		return (0xc8);
	case 21: /* D2-D0 reserved, read-only */
	case 24:
		return (0xf8);
	case 25: /* only the level is writable */
		return (0xc0);
	case 32: /* gains applied by the AGC */
	case 33:
	case 36: /* ADC flags */
	case 94: /* power status */
	case 95: /* short-circuit status */
	case 96: /* sticky flags */
	case 97: /* real-time flags */
		return (0x00);
	case 37: /* D3-D0 read-only */
		return (0xf0);
	case 51: /* D1 gains applied */
	case 58:
	case 65:
	case 72:
		return (0xfd);
	case 86: /* D2 reserved, D1 gains applied */
	case 93:
		return (0xf9);
	case 101:
		return (0x01);
	case 107: /* D1-D0 read-only */
		return (0xfc);
	default:
		return (0xff);
	}
}

/* Register 94: a bit is 1 when its module is on (Table 10-96). */
static uint8_t
power_status(const struct sim_codec *sim)
{
	const uint8_t *r = sim->reg[0];
	uint8_t st = 0;

	st |= r[37] & 0xc0; /* left and right DAC */
	if ((r[86] & 0x01) != 0)
		st |= 0x10; /* LEFT_LOP/M */
	if ((r[93] & 0x01) != 0)
		st |= 0x08; /* RIGHT_LOP/M */
	if ((r[51] & 0x01) != 0)
		st |= 0x04; /* HPLOUT */
	if ((r[65] & 0x01) != 0)
		st |= 0x02; /* HPROUT */
	return (st);
}

/* Register 36: ADC power, from the power bits of registers 19 and 22. */
static uint8_t
adc_flags(const struct sim_codec *sim)
{
	uint8_t st = 0;

	if ((sim->reg[0][19] & 0x04) != 0)
		st |= 0x40;
	if ((sim->reg[0][22] & 0x04) != 0)
		st |= 0x04;
	return (st);
}

static void
reset_registers(struct sim_codec *sim)
{
	size_t i;

	memset(sim->reg, 0, sizeof(sim->reg));
	for (i = 0; i < sizeof(reset_values) / sizeof(reset_values[0]); i++)
		sim->reg[0][reset_values[i].reg] = reset_values[i].val;
	sim->page = 0;
	sim->overflow = 0;
	sim->bus_error = false;
	sim->lag_left = 0;
	sim->shown_status = 0;
}

void
sim_init(struct sim_codec *sim)
{
	memset(sim, 0, sizeof(*sim));
	sim->nack_reg = -1;
	reset_registers(sim);
}

/* Starts a transfer; returns EIO if the codec does not answer it. */
static int
start_xfer(struct sim_codec *sim, uint8_t reg, size_t len)
{
	sim->count.xfers++;
	if (sim->nack_all)
		goto nack;
	if (sim->limit_xfers) {
		if (sim->xfers_left == 0)
			goto nack;
		sim->xfers_left--;
	}
	if (sim->nack_reg == reg)
		goto nack;
	if ((size_t)reg + len > 128) {
		sim->count.bad_xfers++;
		goto nack;
	}
	return (0);
nack:
	sim->count.nacks++;
	return (EIO);
}

static void
log_write(struct sim_codec *sim, uint8_t reg, uint8_t val)
{
	if (sim->log_len == SIM_LOG_MAX) {
		sim->log_dropped++;
		return;
	}
	sim->log[sim->log_len].page = sim->page;
	sim->log[sim->log_len].reg = reg;
	sim->log[sim->log_len].val = val;
	sim->log_len++;
}

/* The bits of the registers that turn a module on or off. */
static bool
is_power_reg(uint8_t reg)
{
	return (reg == 37 || reg == 51 || reg == 65 || reg == 86 || reg == 93);
}

static void
write_one(struct sim_codec *sim, uint8_t reg, uint8_t val)
{
	uint8_t old_status, mask;

	sim->count.writes++;
	log_write(sim, reg, val);

	if (reg == 0) { /* the page register, on both pages (Table 10-6) */
		if (!sim->stuck_page)
			sim->page = val & 0x01;
		return;
	}
	if (sim->page == 1) { /* the filter coefficients, all writable */
		sim->reg[1][reg] = val;
		return;
	}
	if (reg == 1) { /* Table 10-7: D7 resets, nothing is stored */
		if ((val & 0x80) != 0) {
			sim->count.resets++;
			reset_registers(sim);
		}
		return;
	}
	if (reserved(reg)) {
		sim->count.reserved_writes++;
		return;
	}
	if (is_power_reg(reg)) {
		/* Note what register 94 shows now, before it changes. */
		old_status = power_status(sim);
		if (sim->lag_left == 0)
			sim->shown_status = old_status;
	}
	mask = writable(reg);
	sim->reg[0][reg] = (sim->reg[0][reg] & ~mask) | (val & mask);
	if (is_power_reg(reg) && power_status(sim) != old_status)
		sim->lag_left = sim->status_lag;
}

int
sim_write(struct sim_codec *sim, uint8_t reg, const uint8_t *buf, size_t len)
{
	size_t i;

	if (start_xfer(sim, reg, len) != 0)
		return (EIO);
	for (i = 0; i < len; i++)
		write_one(sim, reg + i, buf[i]);
	return (0);
}

static uint8_t
read_one(struct sim_codec *sim, uint8_t reg)
{
	uint8_t v;

	sim->count.reads++;
	if (reg == 0)
		return (sim->page);
	if (sim->page == 1)
		return (sim->reg[1][reg]);
	switch (reg) {
	case 1: /* write-only; not in the datasheet: reads as zero */
		return (0);
	case 11: /* the flags clear when read (Table 10-17) */
		v = (sim->reg[0][11] & 0x0f) | sim->overflow;
		sim->overflow = 0;
		return (v);
	case 36:
		return (adc_flags(sim));
	case 94:
		if (sim->lag_left > 0) {
			sim->lag_left--;
			return (sim->shown_status);
		}
		sim->shown_status = power_status(sim);
		return (sim->shown_status);
	case 107: /* D0 clears when read (Table 10-107) */
		v = (sim->reg[0][107] & ~0x01) | (sim->bus_error ? 1 : 0);
		sim->bus_error = false;
		return (v);
	default:
		return (sim->reg[0][reg]);
	}
}

int
sim_read(struct sim_codec *sim, uint8_t reg, uint8_t *buf, size_t len)
{
	size_t i;

	if (start_xfer(sim, reg, len) != 0)
		return (EIO);
	for (i = 0; i < len; i++) {
		/*
		 * Not in the datasheet, seen on the chip: with the skew on,
		 * a read starts at the register after reg, and an address
		 * past register 127 reads as zero.
		 */
		if (sim->read_skew && (size_t)reg + 1 + i > 127)
			buf[i] = 0;
		else
			buf[i] = read_one(sim,
			    (uint8_t)(reg + i + (sim->read_skew ? 1 : 0)));
	}
	return (0);
}

void
sim_set_read_skew(struct sim_codec *sim, bool on)
{
	sim->read_skew = on;
}

void
sim_delay_ms(struct sim_codec *sim, uint32_t ms)
{
	sim->count.elapsed_ms += ms;
}

void
sim_nack_all(struct sim_codec *sim, bool on)
{
	sim->nack_all = on;
}

void
sim_nack_after(struct sim_codec *sim, uint32_t n)
{
	sim->limit_xfers = true;
	sim->xfers_left = n;
}

void
sim_nack_reg(struct sim_codec *sim, int reg)
{
	sim->nack_reg = reg;
}

void
sim_stick_page(struct sim_codec *sim, bool on)
{
	sim->stuck_page = on;
}

void
sim_nack_clear(struct sim_codec *sim)
{
	sim->nack_all = false;
	sim->limit_xfers = false;
	sim->nack_reg = -1;
	sim->stuck_page = false;
}

void
sim_set_status_lag(struct sim_codec *sim, uint32_t n)
{
	sim->status_lag = n;
}

void
sim_raise_overflow(struct sim_codec *sim, uint8_t flags)
{
	sim->overflow |= flags & 0xf0;
}

void
sim_raise_bus_error(struct sim_codec *sim)
{
	sim->bus_error = true;
}

uint8_t
sim_peek(const struct sim_codec *sim, uint8_t page, uint8_t reg)
{
	return (sim->reg[page & 1][reg & 0x7f]);
}

void
sim_poke(struct sim_codec *sim, uint8_t page, uint8_t reg, uint8_t val)
{
	sim->reg[page & 1][reg & 0x7f] = val;
}

void
sim_log_clear(struct sim_codec *sim)
{
	sim->log_len = 0;
	sim->log_dropped = 0;
	memset(&sim->count, 0, sizeof(sim->count));
}
