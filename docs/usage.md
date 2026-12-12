<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Usage

This describes what the driver does in this version: it checks its
options, finds the codec on the I2C bus, sets it up, adds six controls to
its sound card and follows the sample rate of the streams that are opened.
How the parts fit together is in [architecture.md](architecture.md).

## Configuration

The driver is the `[mixer]` section of an `io-snd` configuration file. The
`[ctrl]` section of the I2S driver names it with `mixer_id`.
[config/io_snd.conf.example](../config/io_snd.conf.example) is a set-up
for the ReSpeaker 2-Mics Pi HAT v2.0, and
[config/io_snd-cache.conf.example](../config/io_snd-cache.conf.example)
runs the driver with no codec at all. Building the driver and starting
`io-snd` with one of them is described in [build.md](build.md).

The I2S driver starts at the highest rate it offers, and that is the rate
the codec is set up for. Without `rate` that is 192000 Hz, which the codec
cannot do, so set it in the `[ctrl]` section: `rate=8000:48000` offers
every rate the codec supports and starts at 48000 Hz. The driver refuses a
start rate or sample format it cannot use and says so in the system log.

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
| `verbose` | `0` | `1` logs the options the driver found, every control change and every stream set-up and release. `2` also logs every register write (page, register, value). The lines are logged at the normal `io-snd` verbosity |

Numbers can be written in decimal or as `0x` hexadecimal.

`io-snd` gives the driver no way to list the options of a section. A
misspelt option name is therefore not detected: the driver does not see
it and uses the default.

### DMA channels

The I2S driver moves the samples with one DMA channel for playback and
one for capture, set with `tx_dma` and `rx_dma` in the `[ctrl]` section.
A channel that another driver also uses breaks the stream. On the QNX 8.0
Raspberry Pi 4 image:

- **Use 6 and 9.** No other driver uses them. The example configurations
  set `tx_dma=9` and `rx_dma=6`; 7 and 10 are free too.
- **Avoid 0 to 3.** The SPI driver (`spi-bcm2711`) holds them, and the
  firmware keeps 1 and 3 for itself.
- **Avoid 4.** The graphics driver (`drm-rpi5`) uses it.
- **Avoid 5.** The audio driver of the headphone jack uses it.

Channels 11 to 14 were not tried.

A clash shows in one of two ways: the stream never starts (`aplay` waits
and plays nothing), or playback runs but clicks. Pick another free
channel.

## Controls

The card gets these controls. All are stereo; `amixer -c <card> controls`
lists them, and `amixer -c <card> contents` shows their values.

| Control | Range | Default |
|---|---|---|
| `Master Playback Volume` | 0 to 127, from -63.5 dB to 0 dB in 0.5 dB steps | 87 (-20 dB) |
| `Master Playback Switch` | on or off (off mutes the DACs) | on |
| `Headphone Playback Switch` | on or off | on |
| `Speaker Playback Switch` | on or off | on |
| `Mic Capture Volume` | 0 to 119, from 0 dB to 59.5 dB in 0.5 dB steps | 40 (20 dB) |
| `Mic Capture Switch` | on or off (off mutes the input) | on |

`output=headphone` leaves out the Speaker switch and `output=speaker` the
Headphone switch, because that output driver is not powered then.

The values are kept only while the driver is loaded. After `io-snd`
restarts they are back at the defaults. A change is written to the codec
at once. If the codec does not answer, `amixer` reports an error and the
control keeps its old value.

## Streams

The sound card accepts two channels and the sample rates 8000, 11025,
16000, 22050, 24000, 32000, 44100 and 48000 Hz that the clock set-up can
make and that the `rate` of the `[ctrl]` section allows. The I2S driver
offers one sample format at a time: S32_LE by default, S16_LE with
`formats=s16l` in the `[ctrl]` section. The driver follows the rate of the
stream that is opened. The codec runs one rate for playback and capture
together, so while one direction is open the other has to use the same
rate; the I2S driver refuses a different one.

The codec stays powered from the moment the driver loads. Opening and
closing a stream does not switch anything off. Use the Master and output
switches to silence an output.

## Cache mode

With `backend=cache` the driver opens no I2C device and needs no codec.
It keeps what it would have written in memory and runs the rest as usual,
including the controls and the stream callbacks. This is a test mode: it
checks the build, the `io-snd` set-up and the controls on a board that has
no codec. It produces no sound.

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

## Running with a security policy

A QNX security policy gives a process a type, and its rules say what a
process of that type may do.
[config/secpol.txt.example](../config/secpol.txt.example) has the rules
for an `io-snd` that runs the I2S driver and this driver, with the type
`io_snd_t` and a comment for each right. Put them in your own policy and
compile that with `secpolcompile`.

With the policy in force, `io-snd` needs no root. Start it with its type
and as a user of its own, with the group of the I2C device:

```sh
on -T io_snd_t -u <uid>:<gid>,<i2c gid> io-snd -c <file>
```

- `io-snd` changes to the type `io_snd_t__run` after its start, which
  `pidin -f an_U` shows.
- This driver needs only the right to connect to the I2C driver. The
  interrupts and addresses in the rules are for the I2S driver and DMA
  channels 6 and 9. Change them when you use other channels.
- To set a control, for example with `amixer`, a program needs a
  permission from `io-snd`. The example says how to give it.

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
page 0 of the datasheet. Every command first probes the codec, as the
driver does (see [architecture.md](architecture.md)), and `probe` says
what it found: whether a read returns the register it addresses, or the
one after it, as on the ReSpeaker 2-Mics Pi HAT v2.0. Either way, `read`
and `dump` show each register at its own number. Without a codec on the
bus it prints, and exits with status 1:

    FAIL: no answer at 0x18 on /dev/i2c1: Input/output error (errno 5, I2C status 0x10)

`write` refuses the reserved registers that the datasheet says not to
write. Writing register 1 with the top bit set resets the codec.

`probe` and `dump` write to the codec's page register. Do not point the
tool at an address where some other device sits.
