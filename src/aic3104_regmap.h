/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Register access for the TLV320AIC3104: the bus the codec sits on, the
 * two pages of registers, and a copy of what was written. Plain C99, no
 * QNX headers: the bus is a table of functions, so the same code runs on
 * the I2C device, on the simulated codec of the host tests, and with no
 * bus at all (cache mode).
 *
 * Functions return 0 or a positive errno. Nothing here locks: the caller
 * serialises access to one register map.
 */

#ifndef AIC3104_REGMAP_H
#define AIC3104_REGMAP_H

#include <stddef.h>
#include <stdint.h>

#include "aic3104_reg.h"

/* The value of the page field when the active page of the chip is not known. */
#define AIC3104_PAGE_UNKNOWN 0xff

/*
 * The bus the codec is on. Each function gets the pointer given to
 * aic3104_regmap_init() and returns 0 or an errno.
 */
struct aic3104_bus_ops {
	/*
	 * Writes len bytes starting at register reg in one transfer. The
	 * codec adds one to the register number after each byte
	 * (SLAS510G section 10.5.1).
	 */
	int (*write)(void *arg, uint8_t reg, const uint8_t *buf, size_t len);
	/* Reads len bytes starting at register reg in one transfer. */
	int (*read)(void *arg, uint8_t reg, uint8_t *buf, size_t len);
	/* Sleeps for at least ms milliseconds. */
	void (*delay_ms)(void *arg, uint32_t ms);
};

/*
 * Called after each register write that succeeded, with the page, the
 * register and the byte that was sent. The writes to the page register
 * that the map makes itself are not reported.
 */
typedef void (
    *aic3104_trace_fn)(void *arg, uint8_t page, uint8_t reg, uint8_t val);

struct aic3104_regmap {
	const struct aic3104_bus_ops *ops; /* NULL: cache only, no bus */
	void *arg;
	aic3104_trace_fn trace; /* NULL: no tracing */
	void *trace_arg;
	uint8_t page; /* the active page, or AIC3104_PAGE_UNKNOWN */
	/*
	 * 0, or 1 when a read returns the register after the one it
	 * addresses; set by aic3104_regmap_probe().
	 */
	uint8_t read_skew;
	/* What was last written; the status bits are always zero. */
	uint8_t cache[AIC3104_NPAGES][AIC3104_NREGS];
	uint32_t errors; /* failed transfers and failed page read-backs */
};

/*
 * Sets up rm for the bus ops, or for no bus when ops is NULL. The cache
 * holds the reset values and the active page is not known yet.
 */
void aic3104_regmap_init(struct aic3104_regmap *rm,
    const struct aic3104_bus_ops *ops, void *arg);

/* Makes rm report its register writes to trace; NULL stops the reports. */
void aic3104_regmap_set_trace(struct aic3104_regmap *rm, aic3104_trace_fn trace,
    void *arg);

/*
 * The first access to the codec: finds out how the codec reads (sets
 * rm->read_skew), then selects page 0, whatever page was thought to be
 * active. A codec that is not on the bus fails here, with the errno of
 * the bus. Returns 0 at once with no bus.
 */
int aic3104_regmap_probe(struct aic3104_regmap *rm);

/*
 * Writes val to register reg of page. The page is selected first if it
 * is not the active one, and read back. Writing register 1 with the reset
 * bit resets the codec: the cache goes back to the reset values and the
 * active page is not known afterwards. The cache changes only when the
 * write succeeded. Read-only bits are written as zero and not cached.
 *
 * Returns EINVAL for a page or register that does not exist, for the page
 * register itself (the register map owns it), and for a reserved register,
 * and in these cases the bus is not touched.
 */
int aic3104_reg_write(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t val);

/*
 * Reads register reg of page from the codec. With no bus it returns the
 * cached value. The cache is not changed. Returns EINVAL for a page or
 * register that does not exist and for the page and reset registers.
 */
int aic3104_reg_read(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t *val);

/*
 * Writes the bits of mask in register reg of page to the bits of val, and
 * the other bits to what the cache holds, without reading the codec. As
 * for aic3104_reg_write(); also EINVAL when mask covers a read-only bit.
 */
int aic3104_reg_update(struct aic3104_regmap *rm, uint8_t page, uint8_t reg,
    uint8_t mask, uint8_t val);

/* The cached value of a register; 0 for one that does not exist. */
uint8_t aic3104_reg_cached(const struct aic3104_regmap *rm, uint8_t page,
    uint8_t reg);

/* Puts the reset values of SLAS510G section 10.6 in the cache. */
void aic3104_regmap_reset_cache(struct aic3104_regmap *rm);

/* Sleeps for ms milliseconds on the bus's clock; does nothing with no bus. */
void aic3104_regmap_delay_ms(struct aic3104_regmap *rm, uint32_t ms);

#endif /* AIC3104_REGMAP_H */
