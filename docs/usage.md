<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Usage

This describes what the driver does in this version: it checks its
options, finds the codec on the I2C bus and stays loaded in `io-snd`. It
does not set the codec up yet, so there is no sound and the card has no
controls of its own.

## Configuration

The driver is the `[mixer]` section of an `io-snd` configuration file. The
`[ctrl]` section of the I2S driver names it with `mixer_id`.
[config/io_snd.conf.example](../config/io_snd.conf.example) is a set-up
for the ReSpeaker 2-Mics Pi HAT v2.0, and
[config/io_snd-cache.conf.example](../config/io_snd-cache.conf.example)
runs the driver with no codec at all. Building the driver and starting
`io-snd` with one of them is described in [build.md](build.md).

The I2S driver starts at its highest rate unless the `[ctrl]` section sets
`rate`, such as `rate=48000`. The driver refuses a start rate or sample
format it cannot use and says so in the system log.

### Options

All options are optional. A value that is not allowed makes the driver
fail to load, with a log line that names the option.

| Option | Default | Meaning |
|---|---|---|
| `name` | none | `tlv320aic3104`, which loads `sndrv-mixer-tlv320aic3104.so` (needed by `io-snd`) |
| `id` | none | The `mixer_id` of the `[ctrl]` section (needed by `io-snd`) |
| `i2cdev` | `1` | The I2C device `/dev/i2c<N>`, `N` from 0 to 9 |
| `i2caddr` | `0x18` | The 7-bit I2C address, `0x08` to `0x77`. The codec has no address pins; other values are for testing |
| `clk_mode` | `master` | `master`: the codec drives the I2S bit and frame clocks, as on the HAT. `slave`: the I2S driver drives them |
| `clk_src` | `mclk` | The clock the codec runs from: `mclk` or `bclk`. `bclk` needs `clk_mode=slave` |
| `mclk` | `24576000` | The frequency of the MCLK pin in Hz, 512000 to 50000000 |
| `micbias` | `2.5` | The microphone bias voltage: `off`, `2.0`, `2.5` or `avdd` |
| `output` | `all` | The output drivers to power: `headphone`, `speaker` or `all` |
| `backend` | `i2c` | `cache`: no I2C at all, see below |
| `verbose` | `0` | `1` logs the options the driver found. The line shows only when `io-snd` runs with `-v` four times. `2` is accepted and, for now, the same as `1` |

Numbers can be written in decimal or as `0x` hexadecimal.

`io-snd` gives the driver no way to list the options of a section. A
misspelt option name is therefore not detected: the driver does not see
it and uses the default.

## Cache mode

With `backend=cache` the driver opens no I2C device and needs no codec.
It keeps what it would have written in memory and runs the rest as usual.
This is a test mode: it checks the build, the `io-snd` set-up and, in
later versions, the controls on a board that has no codec. It produces no
sound.

The I2S driver must be the clock master, as it is by default, because no
codec drives the clocks: leave `clk_mode=slave` out of its `[ctrl]`
section.

## When the codec does not answer

If nothing acknowledges the codec's address, `mixer_dll_init` fails and
the system log says, for example:

    no TLV320AIC3104 at 0x18 on /dev/i2c1: Input/output error

The I2S driver then gives up its card, and `io-snd` stops, with every
other card in the same configuration file. Run this card in an `io-snd` of
its own, so that a missing codec cannot take another sound card with it.

## aic3104-check

`make` also builds `aic3104-check`, a small tool that talks to the codec
over I2C through the same code as the driver, without `io-snd`. Use it
to see whether the codec answers before starting `io-snd`. It needs the
I2C device, so run it as a user that may open it. Do not use it on a codec
that a running `io-snd` is using: both would write registers.

```sh
aic3104-check probe                # does the codec answer?
aic3104-check dump                 # all registers of page 0, in hex
aic3104-check read 94              # one register
aic3104-check write 43 0           # one register, not a reserved one
aic3104-check -d /dev/i2c0 -a 0x18 probe
```

`-d` or `--dev` names the I2C device (default `/dev/i2c1`), `-a` or
`--addr` the 7-bit address (default `0x18`). The registers are those of
page 0 of the datasheet. `probe` selects page 0 and reads the page
register back. Without a codec on the bus it prints, and exits with
status 1:

    FAIL: no answer at 0x18 on /dev/i2c1: Input/output error (errno 5, I2C status 0x10)

`write` refuses the reserved registers that the datasheet says not to
write. Writing register 1 with the top bit set resets the codec.

`probe` and `dump` write to the codec's page register. Do not point the
tool at an address where some other device sits.
