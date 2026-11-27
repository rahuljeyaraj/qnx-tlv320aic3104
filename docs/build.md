<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Building

The driver is an io-snd mixer DLL, `sndrv-mixer-tlv320aic3104.so`, built
with `qcc` from your own QNX Software Development Platform (SDP) 8.0
installation. This repository contains no SDP files.

## What you need

- QNX SDP 8.0 with the io-snd driver headers
  (`target/qnx/usr/include/snd`).
- A shell to run the SDP's environment script and `make`: Git Bash on
  Windows, or a shell on Linux.
- For the host tests only: gcc and GNU make on Linux, or in WSL on
  Windows. The host tests need no SDP.

Keep the SDP in a path without spaces.

## Build the driver

```sh
source <sdp>/qnxsdp-env.sh
make
```

`qnxsdp-env.sh` sets `QNX_HOST` and `QNX_TARGET` and puts `qcc` and the
SDP's `make` on the `PATH`. Without it, `make` stops and says so.

The result is `build/aarch64le/sndrv-mixer-tlv320aic3104.so`, and next to
it `build/aarch64le/aic3104-check`, a tool that reads and writes the codec's
registers over I2C (see [usage.md](usage.md)). After
linking, the build lists the functions the DLL exports with
`ntoaarch64-nm` and fails unless they are exactly the three that io-snd
calls: `dll_version`, `mixer_dll_init` and `mixer_dll_deinit`. Everything
else stays hidden, so the DLL cannot clash with symbols of io-snd or of
other DLLs. `make clean` removes `build/`.

## Run the host tests

The clock plan, the register map, the option checks, the codec sequences
and the control values are plain C99 and are tested on the build machine,
against a simulated codec, so the tests need no hardware (see
[testing.md](testing.md)):

```sh
make check
```

On Windows, run it in WSL:

```sh
wsl make -C /mnt/c/<path>/qnx-tlv320aic3104 check
```

CI runs the same tests with sanitizers:

```sh
make -C tests check CC=gcc CFLAGS="-Wall -Wextra -Werror -fsanitize=address,undefined -g"
```

## Try the DLL

io-snd looks for `sndrv-mixer-<name>.so` for `name=<name>` in a
`[mixer]` section, on the library path. Copy
`sndrv-mixer-tlv320aic3104.so` and
[config/io_snd.conf.example](../config/io_snd.conf.example) to one
directory on the target and start an io-snd of its own, as root:

```sh
cd <dir>
LD_LIBRARY_PATH=$PWD:/system/lib/dll:/system/lib io-snd -c $PWD/io_snd.conf.example
```

It runs next to the system's io-snd and adds a sound card of its own,
the next free number under `/dev/snd`. The driver logs a line with the
codec address, the start rate and its version to the system log
(`slog2info`) when it loads, and a line when it unloads. Stop this io-snd
with `kill <pid>`, not by name, so that the system's io-snd keeps running.

Without a codec, use
[config/io_snd-cache.conf.example](../config/io_snd-cache.conf.example)
instead: it runs the driver in cache mode. The options are described in
[usage.md](usage.md).

If the DLL fails to initialise, the I2S driver gives up its card and the
whole io-snd process exits, together with any other card in the same
configuration file. That is why the example configuration holds only
this card.
