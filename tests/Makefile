# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
#
# Host unit tests for the portable driver code. Needs a C99 compiler and
# GNU make, no QNX SDP.
#
#   make check
#   make check CC=gcc CFLAGS="-Wall -Wextra -Werror -fsanitize=address,undefined -g"

CC	?= cc
CFLAGS	?= -Wall -Wextra -Werror -g
# Kept out of CFLAGS so a CFLAGS given on the command line cannot drop it.
STD	= -std=c99 -pedantic
CPPFLAGS += -I../src -I../sim

BUILD	= ../build/host
TESTS	= test_clock test_sim test_regmap test_opts test_codec test_ctl
BINS	= $(TESTS:%=$(BUILD)/%)

# Sources each test program links besides its own file and the harness.
SRCS_test_clock = ../src/aic3104_clock.c
SRCS_test_sim = ../sim/aic3104_sim.c
SRCS_test_regmap = ../src/aic3104_regmap.c ../sim/aic3104_sim.c
SRCS_test_opts = ../src/aic3104_opts.c
SRCS_test_ctl = $(SRCS_test_codec)
SRCS_test_codec = ../src/aic3104.c ../src/aic3104_clock.c \
    ../src/aic3104_regmap.c ../sim/aic3104_sim.c

HARNESS	= t.c t.h
HDRS	= $(wildcard ../src/*.h ../sim/*.h)

.PHONY: all check clean FORCE
.DELETE_ON_ERROR:

all: $(BINS)

check: $(BINS)
	@fail=0; \
	for t in $(BINS); do \
		echo "# $${t##*/}"; \
		$$t || fail=1; \
	done; \
	exit $$fail

# Rebuild everything when the compiler or the flags change, so a run with
# sanitizers never reuses binaries built without them.
$(BUILD)/flags: FORCE | $(BUILD)
	@echo '$(CC) $(STD) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS)' | \
	    cmp -s - $@ || \
	    echo '$(CC) $(STD) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS)' > $@

.SECONDEXPANSION:
$(BINS): $(BUILD)/%: %.c $$(SRCS_$$*) $(HARNESS) $(HDRS) $(BUILD)/flags \
    | $(BUILD)
	$(CC) $(STD) $(CPPFLAGS) $(CFLAGS) -o $@ $< t.c $(SRCS_$*) $(LDFLAGS)

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)
