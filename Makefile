# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
#
# Builds the io-snd mixer DLL sndrv-mixer-tlv320aic3104.so for QNX SDP 8.0
# (aarch64le) with qcc, and runs the host unit tests. See docs/build.md.
#
#   make          build build/aarch64le/sndrv-mixer-tlv320aic3104.so and
#                 the tool build/aarch64le/aic3104-check (needs the SDP
#                 environment: source <sdp>/qnxsdp-env.sh)
#   make check    build and run the host tests (gcc, no SDP needed)
#   make clean    remove build/
#   make help     list the targets

# io-snd loads sndrv-mixer-<name>.so for "name=<name>" in a [mixer]
# section, so the file has no version suffix, and the soname is the file
# name, as for the mixer DLLs that come with the SDP.
NAME	= sndrv-mixer-tlv320aic3104.so
OUT	= build/aarch64le
TARGET	= $(OUT)/$(NAME)
TOOL	= $(OUT)/aic3104-check

QCC	= qcc -Vgcc_ntoaarch64le
NM	= ntoaarch64-nm

# Each source file is built with one of two flag sets:
#   QNX   io-snd glue; QNX OS and io-snd (snd/) headers
#   PORT  portable C99; only standard C headers, also built by the host
#         tests
QNX_SRCS = src/aic3104_mixer.c src/aic3104_i2c.c
PORT_SRCS = src/aic3104.c src/aic3104_clock.c src/aic3104_regmap.c \
    src/aic3104_opts.c

QNX_CFLAGS = -std=gnu11 -Wall -Wextra -Werror
PORT_CFLAGS = -std=c99 -Wall -Wextra -Werror

# Only the entry points io-snd looks up are visible outside the DLL.
COMMON_CFLAGS = -O2 -g -fPIC -fvisibility=hidden $(DEPFLAGS)
EXPORTS	= dll_version mixer_dll_init mixer_dll_deinit
# Header dependencies. qcc ignores a bare -MMD, so pass it to the
# preprocessor directly, which also needs the object name (-MT).
DEPFLAGS = -Wp,-MMD,$(@:.o=.d),-MP,-MT,$@
# The ado_* functions the DLL calls are resolved from the io-snd process
# that loads it, so no library is linked for them. qcc links shared
# objects without -Bsymbolic unless asked to.
LDFLAGS = -shared -Wl,-h$(NAME)

QNX_OBJS = $(QNX_SRCS:src/%.c=$(OUT)/%.o)
PORT_OBJS = $(PORT_SRCS:src/%.c=$(OUT)/%.o)
OBJS	= $(QNX_OBJS) $(PORT_OBJS)
# The tool shares the I2C and register map code with the DLL.
TOOL_OBJS = $(OUT)/aic3104-check.o $(OUT)/aic3104_i2c.o \
    $(OUT)/aic3104_regmap.o

.DEFAULT_GOAL = all
.PHONY: all check clean help
# qcc can leave a partial object behind when the compiler fails.
.DELETE_ON_ERROR:

# Goals that run qcc. check, clean and help work without the SDP.
QCC_GOALS = $(filter-out check clean help,$(or $(MAKECMDGOALS),all))

ifneq ($(QCC_GOALS),)
ifeq ($(QNX_TARGET),)
$(error QNX_TARGET is not set. Run "source <sdp>/qnxsdp-env.sh" first; see docs/build.md)
endif
endif

all: $(TARGET) $(TOOL)

# The symbol check fails the build unless the functions the DLL defines
# for others are exactly the entry points. The linker's own section
# markers (_btext, _edata, _end, __bss_start, ...) are not functions and
# are left out.
$(TARGET): $(OBJS)
	$(QCC) $(LDFLAGS) -o $@ $(OBJS)
	@got=$$($(NM) -D --defined-only $@ | tr -d '\r' | \
	    sed -n 's/^.* T //p' | grep -vx _btext | sort | tr '\n' ' '); \
	want=$$(printf '%s\n' $(EXPORTS) | sort | tr '\n' ' '); \
	if [ "$$got" != "$$want" ]; then \
		echo "$@: exports \"$$got\", expected \"$$want\"" >&2; \
		rm -f $@; exit 1; \
	fi; \
	if $(NM) -D --defined-only $@ | grep -E ' aic3104_' >&2; then \
		echo "$@: exports the symbols above" >&2; rm -f $@; exit 1; \
	fi

$(TOOL): $(TOOL_OBJS)
	$(QCC) -o $@ $(TOOL_OBJS)

$(OUT)/aic3104-check.o: tools/aic3104-check.c | $(OUT)
	$(QCC) $(COMMON_CFLAGS) $(QNX_CFLAGS) -Isrc -c -o $@ $<

$(QNX_OBJS): $(OUT)/%.o: src/%.c | $(OUT)
	$(QCC) $(COMMON_CFLAGS) $(QNX_CFLAGS) -c -o $@ $<

$(PORT_OBJS): $(OUT)/%.o: src/%.c | $(OUT)
	$(QCC) $(COMMON_CFLAGS) $(PORT_CFLAGS) -c -o $@ $<

$(OUT):
	mkdir -p $@

check:
	$(MAKE) -C tests check

clean:
	rm -rf build

help:
	@echo "Targets:"
	@echo "  all    build $(TARGET)"
	@echo "         and $(TOOL)"
	@echo "         (default; needs the QNX SDP environment)"
	@echo "  check  build and run the host tests (needs gcc)"
	@echo "  clean  remove build/"

# Header dependencies from the last qcc build. Read only for qcc goals: on
# Windows they hold drive-letter paths that other hosts' make rejects.
ifneq ($(QCC_GOALS),)
-include $(OBJS:.o=.d) $(OUT)/aic3104-check.d
endif
