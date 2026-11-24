/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The bus of the codec on QNX: a /dev/i2c<N> device of the I2C driver
 * (i2c-bcm2711 on the Raspberry Pi 4B), as the bus ops of the register
 * map. This file and its .c are, with the tool in tools/, the only code
 * that includes QNX's <hw/i2c.h>.
 */

#ifndef AIC3104_I2C_H
#define AIC3104_I2C_H

#include <stdint.h>

#include "aic3104_regmap.h"

struct aic3104_i2c {
	int fd;
	uint8_t addr; /* 7-bit address of the codec */
	/* I2C_STATUS_* bits of <hw/i2c.h> of the last failed transfer. */
	uint32_t status;
};

/*
 * Bus ops for aic3104_regmap_init(), with a struct aic3104_i2c, opened
 * with aic3104_i2c_open(), as their argument. No logging: an errno goes
 * up to the caller. A write is one transfer of the register number and
 * the data, with a stop. A read sends the register number, then repeats
 * the start and reads (SLAS510G section 10.5.1). A transfer that fails
 * with EAGAIN is tried again, as the bus may be in use by another driver.
 */
extern const struct aic3104_bus_ops aic3104_i2c_ops;

/*
 * Opens the I2C device at path for the codec at the 7-bit address addr.
 * Returns 0, or the errno of open(); then i2c is not open.
 */
int aic3104_i2c_open(struct aic3104_i2c *i2c, const char *path, uint8_t addr);

/* Closes the device. Only after aic3104_i2c_open() returned 0. */
void aic3104_i2c_close(struct aic3104_i2c *i2c);

#endif /* AIC3104_I2C_H */
