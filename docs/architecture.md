<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Architecture

This describes how the driver is built and what it does to the codec. The
register facts are from the TI datasheet SLAS510G, in our own words; the
comments in the source name the table or section of each one.

## Layers

```
 aplay / arecord / amixer
        |
     io-snd ---- sndrv-ctrl-bcm2711_pcm (I2S, QNX)
        |              |  loads our DLL through mixer_id
        v              v
 +-----------------------------------------------------------+
 | aic3104_mixer.c  io-snd glue: options, controls, streams   |
 +-----------------------------------------------------------+
 | aic3104.c        codec core: init, shutdown, rate, setters |
 | aic3104_clock.c  clock plan                                |
 +-----------------------------------------------------------+
 | aic3104_regmap.c page select, register cache               |
 +---------------------+----------------+--------------------+
 | aic3104_i2c.c       | cache mode     | sim/ (host tests)  |
 | /dev/i2c<N>         | no bus         |                    |
 +---------------------+----------------+--------------------+
```

- **The glue** (`aic3104_mixer.c`) is the only file that includes the
  `io-snd` headers. It reads the options, creates the six controls, answers
  the I2S driver's stream callbacks and takes the one lock that protects
  the layers below it.
- **The codec core** (`aic3104.c`) holds the sequences and the values of
  the controls. It knows nothing about `io-snd`.
- **The clock plan** (`aic3104_clock.c`) turns a sample rate and a clock
  input into register values. It is a pure function.
- **The register map** (`aic3104_regmap.c`) hides the two register pages,
  keeps a copy of what was written and refuses the registers the datasheet
  says not to write.
- **The bus** is a table of three functions (write, read, delay). The
  `/dev/i2c<N>` backend, the simulated codec of the host tests and cache
  mode (no bus at all) plug in there.

Everything above the I2C backend is plain C99. The host tests build it with
a compiler on the development machine and run it against the simulated
codec in `sim/`, which is written from the datasheet alone.

Functions in the core return `0` or a positive `errno`. The glue turns
that into what `io-snd` expects: a negative `errno` from `mixer_dll_init`
and from the control callbacks, a positive one from the stream callbacks.

## Clocks

On the ReSpeaker HAT the codec is the I2S clock master and runs from the
board's 24.576 MHz oscillator on its MCLK pin. For 8, 16, 24, 32 and
48 kHz the codec's divider is enough. For 11.025, 22.05 and 44.1 kHz it
uses the PLL to make a 44.1 kHz reference. The plans are listed in
the tests (`tests/test_clock.c`).

For a board where the Pi has to be the clock master, `clk_mode=slave` and
`clk_src=bclk` run the codec's PLL from the bit clock instead.

## Starting the codec

`mixer_dll_init` does this once, when `io-snd` loads the DLL:

1. **Probe.** Select register page 1 and read address 0, to find out how
   the codec reads: the datasheet has a read return the register it
   addresses, but the codec on the ReSpeaker 2-Mics Pi HAT v2.0 returns
   the one after it. If the read gives the page register, the codec reads
   as the datasheet says; if not, every later read addresses one register
   lower, and the page register, which then cannot be read, is not
   checked after a page change. Then select page 0. A codec that is not
   on the bus does not acknowledge its address, and the load fails here
   with the error of the bus.
2. **Soft reset**, a 1 ms wait (the datasheet gives none), then check that
   register 3 reads back as its reset value. Registers 2 and 4 reset to
   other values, so a probe that got the reads wrong fails here.
3. **Clocks:** the clock input, the PLL fractions, the clock source and
   the PLL enable last, so the PLL turns on with its settings in place,
   then the sample rate divider and the data path.
4. **Serial port:** master or slave, I2S mode and the word length of the
   start format.
5. **Routing:** each DAC to its headphone and line output at 0 dB.
6. **Drivers** of the outputs that `output=` selects, powered, with the
   mute bit from the Headphone and Speaker switches.
7. **DACs on**, then wait until the power status register shows them and
   the drivers up (polled every 5 ms, up to 500 ms; the limit is ours, the
   datasheet gives no time). A timeout fails the load and names the bits.
8. **Capture:** the microphone bias, both ADCs on from the MIC1 pins,
   the input gain.
9. **Unmute last:** the DAC volume registers get their value and mute bit
   from the Master controls. Until this step the DACs are in their reset
   state, muted, so powering the drivers makes no sound.

Any failure after the reset powers the codec down again and the load fails
with the step named in the log.

## Stopping the codec

`mixer_dll_deinit` mutes the DACs and the input gain, then powers the
drivers, the DACs, the ADCs, the microphone bias and the PLL down and
puts the serial port back to slave, which releases the clock pins. Every
step is tried even if one fails, so a codec that stopped answering costs
one failed transfer per register and no waiting.

## Streams

The I2S driver calls the stream callbacks on our behalf:

| Callback | What the driver does |
|---|---|
| capabilities (once per direction at load) | Narrows the formats to S16_LE and S32_LE, the rates to those the clock plan can make, and requires two interleaved voices |
| setup (open, when the rate is not the last one's) | Changes the codec's rate or word length if they differ from the running ones; refuses with `EBUSY` while the other direction is open |
| trigger | Not provided |
| release (every close) | Only clears the "in use" flag |

**Power stays on between streams.** The I2S driver calls setup only when
the rate differs from the previous open, so a second open at the same rate
gets no call. Anything release switched off would stay off. The DACs and
drivers therefore stay powered from load to unload, so the driver powers
nothing up at the start of a stream. The cost is that the outputs are live
while no stream plays; the Master and output switches mute them.

## Changing the rate

Changing the sample rate or the word length stops the converters first:
the DACs and the input gain are muted, the DACs and ADCs power off, the PLL
turns off, the new plan and word length are written, the ADCs and DACs
power on, the driver waits for the power status, and the mutes are put back
as the controls say. The datasheet does not say whether the clocks may
change while the converters run, so they are stopped. If a step fails the
driver forgets the running rate, leaves the outputs muted and returns the
error, so the next setup tries again.

## Controls and locking

The control values live in the core (`struct aic3104_state`); a control
callback compares the new value with it, calls the core's setter for a real
change and returns 1 for a change, 0 for none and a negative `errno` for a
failure, in which case the values are as they were. One mutex guards the
core and the register cache: the control callbacks run in `io-snd`'s threads
and the stream callbacks in the I2S driver's. The driver never calls the
I2S driver while holding it.

## Cache mode

With `backend=cache` the register map has no bus. Writes only update the
cache, reads return the cache, the probe and the power-status wait are
skipped, and everything else runs as with the chip. `verbose=2` logs each
register write, so a run can be compared with the golden lists of
`tests/test_codec.c`.
