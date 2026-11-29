/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * A simulated TLV320AIC3104, for the host tests. It is written from the
 * TI datasheet SLAS510G alone (sections 10.5 and 10.6), not from the
 * driver, so that a driver that misreads the datasheet fails a test
 * instead of being matched by the same mistake. This file includes no
 * driver header: each test adapts the three functions below to the
 * driver's bus ops itself.
 *
 * The model has two pages of 128 registers with their reset values, the
 * page register, the soft reset, read-only bits, reserved registers, the
 * power status register that follows the power bits, the flags that clear
 * when read, and bus faults. It does not model audio. Where the datasheet
 * is silent the model makes a choice; each one is marked "Not in the
 * datasheet" below.
 *
 * Time is virtual: it moves only in sim_delay_ms(). Not thread-safe.
 */

#ifndef AIC3104_SIM_H
#define AIC3104_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Writes the model keeps in its log. Later ones are counted, not kept. */
#define SIM_LOG_MAX 512

/* One register write the codec took, in the order it came. */
struct sim_write {
	uint8_t page; /* the active page when the write arrived */
	uint8_t reg;
	uint8_t val;
};

struct sim_counters {
	uint32_t xfers;		  /* transfers started, answered or not */
	uint32_t nacks;		  /* transfers not acknowledged */
	uint32_t reads;		  /* registers read */
	uint32_t writes;	  /* registers written */
	uint32_t reserved_writes; /* writes to reserved registers, ignored */
	uint32_t resets;	  /* software resets */
	/*
	 * Not in the datasheet: a transfer that would run past register 127
	 * is not acknowledged and changes nothing.
	 */
	uint32_t bad_xfers;
	uint32_t elapsed_ms; /* virtual time, see sim_delay_ms() */
};

struct sim_codec {
	uint8_t reg[2][128];
	uint8_t page; /* the active page */

	/* Faults, see the sim_nack_*() and sim_stick_page() calls. */
	bool nack_all;
	bool limit_xfers;
	uint32_t xfers_left;
	int nack_reg;
	bool stuck_page;
	bool read_skew; /* see sim_set_read_skew() */

	/* The power status register, see sim_set_status_lag(). */
	uint32_t status_lag;
	uint32_t lag_left;
	uint8_t shown_status;

	uint8_t overflow; /* register 11 D7-D4, clear when read */
	bool bus_error;	  /* register 107 D0, clears when read */

	struct sim_counters count;
	struct sim_write log[SIM_LOG_MAX];
	uint32_t log_len;     /* entries kept */
	uint32_t log_dropped; /* writes after the log was full */
};

/* Power-on state: both pages at their reset values, page 0 active. */
void sim_init(struct sim_codec *sim);

/*
 * One I2C write transfer: len bytes to the registers from reg up, the
 * register number growing by one after each byte (SLAS510G
 * section 10.5.1). Returns 0, or EIO when the transfer is not
 * acknowledged.
 */
int sim_write(struct sim_codec *sim, uint8_t reg, const uint8_t *buf,
    size_t len);

/* One I2C read transfer of len bytes from reg up; the same returns. */
int sim_read(struct sim_codec *sim, uint8_t reg, uint8_t *buf, size_t len);

/* Moves the virtual time on by ms milliseconds. */
void sim_delay_ms(struct sim_codec *sim, uint32_t ms);

/*
 * Not in the datasheet, seen on the chip of the ReSpeaker 2-Mics Pi HAT
 * v2.0 on a Raspberry Pi 4B: every read transfer returns the data from
 * the register after the one it addresses, on both pages, so the page
 * register cannot be read back. Writes are not affected. An address past
 * register 127 reads as zero. Off after sim_init(); not a fault, so
 * sim_nack_clear() leaves it.
 */
void sim_set_read_skew(struct sim_codec *sim, bool on);

/*
 * Faults. A transfer that is not acknowledged returns EIO and changes
 * nothing, which is what the bus driver reports on a missing codec.
 */

/* Every transfer is not acknowledged: nothing is on the bus. */
void sim_nack_all(struct sim_codec *sim, bool on);
/* The next n transfers are acknowledged, the ones after them are not. */
void sim_nack_after(struct sim_codec *sim, uint32_t n);
/* Transfers that start at register reg are not acknowledged; -1 for none. */
void sim_nack_reg(struct sim_codec *sim, int reg);
/* Writes to the page register change nothing. */
void sim_stick_page(struct sim_codec *sim, bool on);
/* Takes every fault away. */
void sim_nack_clear(struct sim_codec *sim);

/*
 * Not in the datasheet: how long a power change takes to show. After a
 * write that changes a power bit of register 37, 51, 65, 86 or 93,
 * register 94 keeps showing its old value for n reads, then the new one.
 * With 0 (the default) it follows at once.
 */
void sim_set_status_lag(struct sim_codec *sim, uint32_t n);

/* Sets bits of register 11 D7-D4, which a read of the register clears. */
void sim_raise_overflow(struct sim_codec *sim, uint8_t flags);
/* Sets register 107 D0, which a read of the register clears. */
void sim_raise_bus_error(struct sim_codec *sim);

/* The value stored in a register, without the effects of a read. */
uint8_t sim_peek(const struct sim_codec *sim, uint8_t page, uint8_t reg);
/* Stores val in a register at once, as if the chip had changed it. */
void sim_poke(struct sim_codec *sim, uint8_t page, uint8_t reg, uint8_t val);

/* Forgets the log and the counters. */
void sim_log_clear(struct sim_codec *sim);

#endif /* AIC3104_SIM_H */
