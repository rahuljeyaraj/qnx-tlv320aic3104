/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * aic3104-check: reads and writes the registers of a TLV320AIC3104 over
 * /dev/i2c<N>, through the same register map and I2C code as the mixer
 * DLL. It is the bring-up tool for a new board: it shows whether the
 * codec answers and what its registers hold, before io-snd is involved.
 * See docs/usage.md.
 *
 *	aic3104-check [-d device] [-a address] probe
 *	aic3104-check [-d device] [-a address] dump
 *	aic3104-check [-d device] [-a address] read <register>
 *	aic3104-check [-d device] [-a address] write <register> <value>
 *
 * Registers are those of page 0. The exit status is 0 on success, 1 when
 * the codec or the register map refused, and 2 for a usage error.
 */

#include <errno.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aic3104_i2c.h"
#include "aic3104_opts.h"
#include "aic3104_regmap.h"
#include "version.h"

#define DEFAULT_DEVICE "/dev/i2c1"

static void
usage(void)
{
	fprintf(stderr,
	    "aic3104-check %s\n"
	    "usage: aic3104-check [-d device] [-a address] command\n"
	    "  -d, --dev <path>     I2C device (default %s)\n"
	    "  -a, --addr <addr>    7-bit address (default 0x%02x)\n"
	    "commands:\n"
	    "  probe                find the codec and how it reads\n"
	    "  dump                 read all registers of page 0\n"
	    "  read <reg>           read one register\n"
	    "  write <reg> <value>  write one register (not a reserved one)\n",
	    AIC3104_VERSION, DEFAULT_DEVICE, AIC3104_I2CADDR_DEFAULT);
}

/* Reads an unsigned number up to max, in decimal or as 0x hex. */
static bool
parse_number(const char *s, unsigned long max, unsigned long *out)
{
	char *end;

	if (*s == '\0' || *s == '-')
		return (false);
	errno = 0;
	*out = strtoul(s, &end, 0);
	return (errno == 0 && *end == '\0' && *out <= max);
}

struct tool {
	const char *dev;
	uint8_t addr;
	struct aic3104_i2c i2c;
	struct aic3104_regmap rm;
};

/*
 * Prints why the last access failed: the errno and what the I2C driver
 * said about the transfer.
 */
static void
report_failure(const struct tool *t, const char *what, int error)
{
	printf("FAIL: %s at 0x%02x on %s: %s (errno %d, I2C status 0x%x)\n",
	    what, t->addr, t->dev, strerror(error), error, t->i2c.status);
}

/* main() has probed the codec already; this says what the probe found. */
static int
cmd_probe(struct tool *t)
{
	printf("pass: the codec at 0x%02x on %s answers; a read returns %s\n",
	    t->addr, t->dev,
	    t->rm.read_skew != 0 ? "the register after the one it addresses, "
				   "which the register map allows for" :
				   "the register it addresses");
	return (0);
}

static int
cmd_read(struct tool *t, unsigned long reg)
{
	uint8_t v;
	int error;

	error = aic3104_reg_read(&t->rm, 0, (uint8_t)reg, &v);
	if (error != 0) {
		report_failure(t, "read failed", error);
		return (1);
	}
	printf("register %lu (0x%02lx) = 0x%02x\n", reg, reg, v);
	return (0);
}

static int
cmd_write(struct tool *t, unsigned long reg, unsigned long val)
{
	int error;

	error = aic3104_reg_write(&t->rm, 0, (uint8_t)reg, (uint8_t)val);
	if (error == EINVAL) {
		printf("refused: register %lu cannot be written\n", reg);
		return (1);
	}
	if (error != 0) {
		report_failure(t, "write failed", error);
		return (1);
	}
	printf("wrote register %lu (0x%02lx) = 0x%02lx\n", reg, reg, val);
	return (0);
}

/*
 * Reads registers 2 to 127 of page 0, 16 to a row; the page register and
 * the write-only reset register are not read. A register that cannot be
 * read shows as "??", and the exit status says so.
 */
static int
cmd_dump(struct tool *t)
{
	unsigned reg;
	uint8_t v;
	int error = 0, failed = 0;

	printf("page 0, registers in hex; -- is not readable\n");
	printf("     ");
	for (reg = 0; reg < 16; reg++)
		printf(" %x ", reg);
	for (reg = 0; reg < AIC3104_NREGS; reg++) {
		if (reg % 16 == 0)
			printf("\n%02x:  ", reg);
		if (reg == AIC3104_PAGE || reg == AIC3104_SOFT_RESET) {
			printf("-- ");
			continue;
		}
		error = aic3104_reg_read(&t->rm, 0, (uint8_t)reg, &v);
		if (error != 0) {
			printf("?? ");
			failed = 1;
			continue;
		}
		printf("%02x ", v);
	}
	printf("\n");
	if (failed != 0) {
		report_failure(t, "some registers were not read", error);
		return (1);
	}
	return (0);
}

int
main(int argc, char **argv)
{
	static const struct option longopts[] = {
		{ "dev", required_argument, NULL, 'd' },
		{ "addr", required_argument, NULL, 'a' },
		{ NULL, 0, NULL, 0 },
	};
	struct tool t;
	unsigned long n, reg, val;
	const char *cmd;
	int c, error, rc;

	t.dev = DEFAULT_DEVICE;
	t.addr = AIC3104_I2CADDR_DEFAULT;
	while ((c = getopt_long(argc, argv, "d:a:", longopts, NULL)) != -1) {
		switch (c) {
		case 'd':
			t.dev = optarg;
			break;
		case 'a':
			if (!parse_number(optarg, AIC3104_I2CADDR_MAX, &n) ||
			    n < AIC3104_I2CADDR_MIN) {
				fprintf(stderr,
				    "aic3104-check: -a %s: must be 0x08 to "
				    "0x77\n",
				    optarg);
				return (2);
			}
			t.addr = (uint8_t)n;
			break;
		default:
			usage();
			return (2);
		}
	}
	if (optind >= argc) {
		usage();
		return (2);
	}
	cmd = argv[optind++];
	argc -= optind;
	argv += optind;

	reg = val = 0;
	if (strcmp(cmd, "probe") == 0 || strcmp(cmd, "dump") == 0) {
		if (argc != 0) {
			usage();
			return (2);
		}
	} else if (strcmp(cmd, "read") == 0 || strcmp(cmd, "write") == 0) {
		bool is_write = cmd[0] == 'w';

		if (argc != (is_write ? 2 : 1) ||
		    !parse_number(argv[0], AIC3104_NREGS - 1, &reg) ||
		    (is_write && !parse_number(argv[1], 0xff, &val))) {
			usage();
			return (2);
		}
	} else {
		usage();
		return (2);
	}

	error = aic3104_i2c_open(&t.i2c, t.dev, t.addr);
	if (error != 0) {
		printf("FAIL: cannot open %s: %s\n", t.dev, strerror(error));
		return (1);
	}
	aic3104_regmap_init(&t.rm, &aic3104_i2c_ops, &t.i2c);

	/*
	 * Every command probes first: the probe finds out how the codec
	 * reads, which reads need (see aic3104_regmap.c).
	 */
	error = aic3104_regmap_probe(&t.rm);
	if (error != 0) {
		report_failure(&t, "no answer", error);
		aic3104_i2c_close(&t.i2c);
		return (1);
	}
	if (strcmp(cmd, "probe") == 0)
		rc = cmd_probe(&t);
	else if (strcmp(cmd, "dump") == 0)
		rc = cmd_dump(&t);
	else if (strcmp(cmd, "read") == 0)
		rc = cmd_read(&t, reg);
	else
		rc = cmd_write(&t, reg, val);

	aic3104_i2c_close(&t.i2c);
	return (rc);
}
