<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Testing

The driver is tested in two ways: host tests, which run on the build
machine against a simulated codec on every change and in CI, and checks
on the Raspberry Pi, which the maintainer runs before a release. Each
check below says what passes. The release notes say which checks a
release passed.

## Host tests

The portable code (the clock plan, the register map, the option checks,
the codec sequences and the control values) is built with the host's
compiler and run against the simulated TLV320AIC3104 in `sim/`. The
simulated codec is written from the datasheet alone, not from the
driver, so a driver that misreads the datasheet fails a test instead of
being matched by the same mistake.

```sh
make check
make -C tests check CC=gcc CFLAGS="-Wall -Wextra -Werror -fsanitize=address,undefined -g"
```

The second line is what CI runs. On Windows, run them in WSL (see
[build.md](build.md)). The output follows the Test Anything Protocol.
**Pass:** every test prints `ok`, `make` exits with status 0, and with
the sanitizers no runtime error is reported.

| Program | What it checks |
|---|---|
| `test_clock` | The clock plan for every supported rate from the HAT's 24.576 MHz MCLK and from the bit clock, the example rows of the datasheet's PLL table, the requests that must fail, and every plan against the datasheet's limits |
| `test_sim` | The simulated codec itself: reset values, pages, soft reset, read-only bits, reserved registers, the power status register and the bus faults |
| `test_regmap` | Page selection, the register cache, read-only bits, refused reserved registers, what happens after a bus error, cache mode |
| `test_opts` | The `[mixer]` options: defaults, every key at and beside its limits, the combinations that do not work, the message that names the key |
| `test_codec` | The register writes of init, shutdown and rate changes against lists worked out by hand from the datasheet; the DACs stay muted until the last step; the power-status wait and its timeout; a codec that stops answering at every step of init and of a rate change |
| `test_ctl` | Each control's value against its register, the defaults, the ends of each range, values that stay unchanged when a write fails, the `output=` choices |

## On the Raspberry Pi

Build as in [build.md](build.md) and copy the DLL, `aic3104-check` and
the configuration to a directory on the Pi. Each check starts an
`io-snd` of its own, as root, next to the system's:

```sh
LD_LIBRARY_PATH=$PWD:/system/lib/dll:/system/lib io-snd -c $PWD/<conf> &
```

Stop it with `kill <pid>`, never by name. Read the driver's lines with
`slog2info` as root; they all start with `tlv320aic3104:`. After each
check the system's `io-snd` must still run with its own cards, and
`/dev/snd` must be as it was before.

### Build

`make` with the SDP environment. **Pass:** `make` exits with status 0.
The flags include `-Werror`, and the build fails unless the DLL exports
exactly `dll_version`, `mixer_dll_init` and `mixer_dll_deinit`.

### Cache mode

Use [config/io_snd-cache.conf.example](../config/io_snd-cache.conf.example)
with `verbose=2` added to its `[mixer]` section. Nothing may be wired to
the I2S pins (GPIO18 to GPIO21), because the I2S driver drives them.

1. **Load.** **Pass:** a new card appears under `/dev/snd`, and the log
   shows `tlv320aic3104: cache mode (no codec), 48000 Hz, master, mclk,
   driver <version>`. The register writes logged at load are those of
   `init_48k_s32` in `tests/test_codec.c`, in the same order.
2. **Controls.** `amixer -c <card> controls` and `contents`; then
   `amixer -c <card> cset` on each control. **Pass:** the six controls
   of [usage.md](usage.md#controls) are listed with their defaults; a
   new value is kept and logs the register write that
   `tests/test_ctl.c` expects for it; setting the same value again
   writes nothing; a value outside the range is refused and the old value
   stays.
3. **Streams.** `aplay -D hw:<card>,0` a 48 kHz file, the same file
   again, then a 44.1 kHz file and a 48 kHz file. **Pass:** each plays to
   the end; the first open at the start rate and the reopen log no
   register write; each change of rate logs the stream set-up and the
   writes of a rate change (see `test_rate_change_order`); every close
   logs a release. A 96 kHz file is refused.
4. **Unload.** `kill <pid>`. **Pass:** the log shows the shutdown writes
   (`test_shutdown_order`) and `tlv320aic3104: unloaded`.
5. **Restart.** Change the Master volume, stop and start `io-snd` again.
   **Pass:** the controls are back at their defaults.

### No codec on the bus

With nothing at address 0x18 on `/dev/i2c1`:

1. `aic3104-check probe`. **Pass:** it prints `FAIL: no answer at 0x18
   on /dev/i2c1: Input/output error (errno 5, I2C status 0x10)` and
   exits with status 1.
2. Start `io-snd` with a configuration that uses the I2C backend, such
   as [config/io_snd.conf.example](../config/io_snd.conf.example).
   **Pass:** the log shows `tlv320aic3104: no
   TLV320AIC3104 at 0x18 on /dev/i2c1: Input/output error`, no new card
   appears, and this `io-snd` exits.

### With the codec

The checks with the codec on the ReSpeaker 2-Mics Pi HAT v2.0
(playback, capture, every rate, rate changes and restarts) are not
described here yet, because the driver has not run with the codec yet.
