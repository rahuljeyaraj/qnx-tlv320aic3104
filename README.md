<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# qnx-tlv320aic3104

An audio codec driver for QNX 8.0. It sets up the Texas Instruments
TLV320AIC3104 codec over I2C and plugs into QNX's `io-snd` audio service
as the mixer driver `sndrv-mixer-tlv320aic3104.so`, next to the board's
I2S driver. Applications then play, record and set volumes through the
ALSA interface (`aplay`, `arecord`, `amixer`) as with any other `io-snd`
sound card. The first target is the Raspberry Pi 4 Model B with the
Seeed ReSpeaker 2-Mics Pi HAT v2.0.

The driver powers the codec up when `io-snd` loads it and down when it
unloads, follows the sample rate of the stream that is opened (8 to
48 kHz, S16_LE and S32_LE, two channels), and adds six controls to the
sound card: Master playback volume and switch, Headphone and Speaker
playback switches, and Mic capture volume and switch. A cache mode runs
the whole driver with no codec attached, and `aic3104-check` reads and
writes the codec's registers over I2C.

## Status

0.1.0 is the first release. The codec code is tested on the build
machine against a simulated TLV320AIC3104. On the Raspberry Pi 4 the
driver has run in `io-snd` in cache mode, with no codec attached, and
with the codec on the ReSpeaker 2-Mics Pi HAT v2.0. With the HAT it plays
sound at 44.1 and 48 kHz, through the headphone jack and the speaker
output, and the Master volume and the headphone switch were checked by
ear. With no codec on the bus the driver refuses to load and says why.
Recording has not been shown to work with the HAT yet.

The versions follow [Semantic Versioning](https://semver.org/). What
they cover: the file name of the DLL, the options of the `[mixer]`
section, the names, ranges and defaults of the controls, and the
supported SDP, board and audio board. Until 1.0 these may still change
between minor versions; [CHANGELOG.md](CHANGELOG.md) says what changed.

## Supported hardware

| Part | Supported |
|---|---|
| Board | Raspberry Pi 4 Model B, with QNX's I2S driver `sndrv-ctrl-bcm2711_pcm` |
| OS | QNX Software Development Platform (SDP) 8.0 with `io-snd` |
| Codec | Texas Instruments TLV320AIC3104 on I2C |
| Audio board | Seeed ReSpeaker 2-Mics Pi HAT v2.0: two microphones, headphone jack, speaker output |

Tested with: QNX SDP 8.0 and the QNX SDP 8.0 Quick Start Target Image
for the Raspberry Pi 4, on a Raspberry Pi 4 Model B, with the image's
`sndrv-ctrl-bcm2711_pcm`, in cache mode, against an empty I2C bus, and
with the ReSpeaker 2-Mics Pi HAT v2.0 for playback. The checks that need
no codec are in [docs/testing.md](docs/testing.md).

## Quick start

Build as in [docs/build.md](docs/build.md) and copy
`sndrv-mixer-tlv320aic3104.so` and one of the example configurations to
a directory on the Pi. Start an `io-snd` of its own with it, as root,
next to the system's:

```sh
cd <dir>
LD_LIBRARY_PATH=$PWD:/system/lib/dll:/system/lib \
    io-snd -c $PWD/io_snd-cache.conf.example &
amixer -c <card> controls
```

[config/io_snd-cache.conf.example](config/io_snd-cache.conf.example)
runs the driver in cache mode and needs nothing on the I2S or I2C pins;
it produces no sound. With the HAT on the Pi's I2C1 and I2S pins, use
[config/io_snd.conf.example](config/io_snd.conf.example) instead and play
with `aplay -D hw:<card>,0 <file.wav>`. `<card>` is the number the new
card gets under `/dev/snd`. The driver logs a line with its version
to the system log (`slog2info`) when it loads. Stop this `io-snd` with
`kill <pid>`, not by name, so the system's `io-snd` keeps running.

## Building

See [docs/build.md](docs/build.md). You need your own QNX SDP 8.0
installation: this repository contains no QNX SDP files, and releases
are source only. `make check` runs the host tests, which need no SDP.

## Usage

[docs/usage.md](docs/usage.md) describes the configuration, the options,
the DMA channels of the I2S driver, the controls, streams, cache mode,
what happens when the codec does not answer, and `aic3104-check`. The
other documents:

- [docs/architecture.md](docs/architecture.md): how the driver is put
  together and what it does to the codec.
- [docs/testing.md](docs/testing.md): the host tests and the checks on
  the Pi, each with what passes.

## Known limitations

- Recording has not been shown to work with the codec yet. One try with
  the HAT's microphones did not pick up a tone from the speaker.
- With the codec, playback has run at 44.1 and 48 kHz only. The other
  rates are tested against the simulated TLV320AIC3104 only.
- The headphones pop when `io-snd` starts and the codec powers up.
- The simulated codec follows the datasheet. Where the datasheet leaves
  a detail open, it makes its own choice, marked "Not in the datasheet"
  in [sim/aic3104_sim.h](sim/aic3104_sim.h).
- TLV320AIC3104 only, one codec per `io-snd` card, on the Raspberry
  Pi 4 Model B with `sndrv-ctrl-bcm2711_pcm` only.
- Sample rates from 8 to 48 kHz; 88.2 and 96 kHz are not offered. S16_LE
  and S32_LE only, two channels. The I2S driver offers one sample format
  at a time (`formats=` in its `[ctrl]` section), and playback and
  capture always run at the same rate.
- Playback goes to the headphone and line outputs, capture comes from
  the MIC1 inputs. The other inputs and outputs, the automatic gain
  control and the digital effects of the codec are not used. There is
  one volume for both outputs; the Headphone and Speaker controls are
  switches only.
- The headphones and the speaker play at the same time: plugging in
  headphones does not switch the speaker off. The HAT's speaker
  amplifier is always powered; the driver silences the speaker by
  muting the codec's line outputs.
- The codec stays powered from load to unload, also while no stream
  plays. Use the Master and output switches to silence it.
- The control values are not saved: after `io-snd` restarts they are
  back at the defaults.
- If the codec loses power or stops answering while the driver runs,
  the driver does not set it up again. While the codec does not answer,
  controls and stream set-up return errors; once it answers again it is
  in its reset state. Restart `io-snd`.
- A misspelt option in the `[mixer]` section is not detected: `io-snd`
  gives the driver no way to list the options, so the default is used.
- If the driver fails to load, the I2S driver gives up its card and
  `io-snd` exits with every other card in the same configuration file.
  Run this card in an `io-snd` of its own.
- The I2S driver needs DMA channels that no other driver uses. With a
  shared channel, a stream does not start or playback clicks; the
  driver cannot detect or prevent this. The example configurations set
  `tx_dma=9` and `rx_dma=6`; see
  [docs/usage.md](docs/usage.md#dma-channels) for the channels to avoid
  on the Raspberry Pi 4 image.
- The HAT's LEDs and button are not used.

## Licence and provenance

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE). Every
file states its copyright and licence in SPDX form or in
[REUSE.toml](REUSE.toml), checked with [REUSE](https://reuse.software/).

The driver is our own work. The register definitions, the clock plan,
the codec sequences and the simulated codec in `sim/` are written from
the TI TLV320AIC3104 datasheet (SLAS510G); the comments name the section
or table of each fact. The use of the `io-snd` mixer interface in
`src/aic3104_mixer.c` is modelled on QNX's Apache-2.0 sample mixer
driver `sndrv-mixer-wm8960`; no code is copied from it. The test harness
in `tests/` comes from the author's
[qnx-gt911](https://github.com/rahuljeyaraj/qnx-gt911) driver, under the
same licence. No code comes from other drivers for this codec.

## Contributing

Bug reports, questions and patches are welcome. Read
[CONTRIBUTING.md](CONTRIBUTING.md) first. Report security problems
privately as described in [SECURITY.md](SECURITY.md). Everyone taking
part follows the [Code of Conduct](CODE_OF_CONDUCT.md).
