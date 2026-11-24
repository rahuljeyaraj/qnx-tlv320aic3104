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

## Status

Early development. The driver is not usable yet. Options, file names and
the source layout will change without notice until the first release.

## Planned supported hardware

| Part | Planned support |
|---|---|
| Board | Raspberry Pi 4 Model B, with QNX's I2S driver `sndrv-ctrl-bcm2711_pcm` |
| OS | QNX Software Development Platform (SDP) 8.0 with io-snd |
| Codec | Texas Instruments TLV320AIC3104 on I2C |
| Audio board | Seeed ReSpeaker 2-Mics Pi HAT v2.0: two microphones, headphone jack, speaker output |

Nothing in this table is tested yet. The table will list the SDP version
and BSP build each release was tested with.

## Building

See [docs/build.md](docs/build.md). You need your own QNX SDP 8.0
installation: this repository contains no QNX SDP files, and releases are
source only.

## Usage

See [docs/usage.md](docs/usage.md) for the options of the driver and the
`aic3104-check` tool.

## Licence

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE). Every
file states its copyright and licence in SPDX form, checked with
[REUSE](https://reuse.software/).

## Contributing

Bug reports, questions and patches are welcome. Read
[CONTRIBUTING.md](CONTRIBUTING.md) first. Report security problems
privately as described in [SECURITY.md](SECURITY.md). Everyone taking
part follows the [Code of Conduct](CODE_OF_CONDUCT.md).
