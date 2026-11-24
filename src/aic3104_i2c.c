/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The /dev/i2c<N> backend of the register map. See aic3104_i2c.h.
 */

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <hw/i2c.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "aic3104_i2c.h"

/* The most data bytes of one transfer; the register map sends one. */
#define XFER_MAX 16

/* Tries of one transfer that the bus driver answers with EAGAIN. */
#define EAGAIN_TRIES 10

/* The message of one transfer: the driver's header, then the bytes. */
union msg {
	i2c_send_t send;
	i2c_sendrecv_t sendrecv;
	uint8_t bytes[sizeof(i2c_sendrecv_t) + XFER_MAX];
};

/* Remembers why the driver failed the last transfer, for the caller. */
static void
note_status(struct aic3104_i2c *i2c)
{
	i2c_status_t st = 0;

	if (devctl(i2c->fd, DCMD_I2C_STATUS, &st, sizeof(st), NULL) != EOK)
		st = 0;
	i2c->status = (uint32_t)st;
}

/*
 * Runs one devctl. The bus can be busy with another client of the same
 * bus, such as the touch driver, when the driver answers EAGAIN: wait a
 * little and try again.
 */
static int
transfer(struct aic3104_i2c *i2c, int cmd, union msg *m, size_t size)
{
	int error, tries;

	for (tries = 1;; tries++) {
		error = devctl(i2c->fd, cmd, m, size, NULL);
		if (error != EAGAIN || tries == EAGAIN_TRIES)
			break;
		delay(1);
	}
	if (error != EOK)
		note_status(i2c);
	return (error);
}

static int
i2c_write(void *arg, uint8_t reg, const uint8_t *buf, size_t len)
{
	struct aic3104_i2c *i2c = arg;
	union msg m;

	if (len > XFER_MAX)
		return (EINVAL);
	memset(&m.send, 0, sizeof(m.send));
	m.send.slave.addr = i2c->addr;
	m.send.slave.fmt = I2C_ADDRFMT_7BIT;
	m.send.len = (uint32_t)(len + 1);
	m.send.stop = 1;
	m.bytes[sizeof(m.send)] = reg;
	memcpy(&m.bytes[sizeof(m.send) + 1], buf, len);
	return (transfer(i2c, DCMD_I2C_SEND, &m, sizeof(m.send) + 1 + len));
}

static int
i2c_read(void *arg, uint8_t reg, uint8_t *buf, size_t len)
{
	struct aic3104_i2c *i2c = arg;
	union msg m;
	int error;

	if (len == 0 || len > XFER_MAX)
		return (EINVAL);
	memset(&m.sendrecv, 0, sizeof(m.sendrecv));
	m.sendrecv.slave.addr = i2c->addr;
	m.sendrecv.slave.fmt = I2C_ADDRFMT_7BIT;
	m.sendrecv.send_len = 1;
	m.sendrecv.recv_len = (uint32_t)len;
	m.sendrecv.stop = 1;
	m.bytes[sizeof(m.sendrecv)] = reg;
	/* The driver puts what it read where the register number was. */
	error = transfer(i2c, DCMD_I2C_SENDRECV, &m, sizeof(m.sendrecv) + len);
	if (error == EOK)
		memcpy(buf, &m.bytes[sizeof(m.sendrecv)], len);
	return (error);
}

static void
i2c_delay(void *arg, uint32_t ms)
{
	(void)arg;
	delay(ms);
}

const struct aic3104_bus_ops aic3104_i2c_ops = {
	.write = i2c_write,
	.read = i2c_read,
	.delay_ms = i2c_delay,
};

int
aic3104_i2c_open(struct aic3104_i2c *i2c, const char *path, uint8_t addr)
{
	i2c->fd = open(path, O_RDWR);
	if (i2c->fd == -1)
		return (errno);
	i2c->addr = addr;
	i2c->status = 0;
	return (0);
}

void
aic3104_i2c_close(struct aic3104_i2c *i2c)
{
	close(i2c->fd);
	i2c->fd = -1;
}
