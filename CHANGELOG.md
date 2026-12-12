<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-12

The first release.

### Added

- `sndrv-mixer-tlv320aic3104.so`, an `io-snd` mixer driver for one Texas
  Instruments TLV320AIC3104 codec on I2C, loaded by QNX's I2S driver
  `sndrv-ctrl-bcm2711_pcm` on the Raspberry Pi 4 Model B through
  `mixer_id`. It finds the codec, sets it up when `io-snd` loads it and
  powers it down when `io-snd` unloads it.
- The codec as the I2S clock master from the 24.576 MHz clock of the
  Seeed ReSpeaker 2-Mics Pi HAT v2.0, or as the clock slave with its PLL
  fed from the bit clock (`clk_mode=slave`, `clk_src=bclk`).
- Sample rates of 8, 11.025, 16, 22.05, 24, 32, 44.1 and 48 kHz, S16_LE
  and S32_LE, two channels. The codec follows the rate of the stream
  that is opened.
- Playback to the headphone and line outputs, and capture from both
  MIC1 inputs with the microphone bias on (`micbias=`).
- Six controls in `amixer`: Master playback volume and switch, Headphone
  and Speaker playback switches, Mic capture volume and switch.
- The options of the `[mixer]` section: I2C device and address, clock
  mode, clock source and MCLK frequency, microphone bias, outputs, and
  `verbose` (`verbose=2` logs every register write). A value that is
  not allowed stops the driver from loading, with a log line that names
  the option; so does a codec that does not answer.
- `backend=cache`, a test mode that runs the whole driver with no codec.
- `aic3104-check`, a tool that probes the codec and reads and writes its
  registers over I2C.
- Example `io-snd` configurations for the HAT and for cache mode, with
  DMA channels for the I2S driver that no other driver on the
  Raspberry Pi 4 image uses (`tx_dma=9`, `rx_dma=6`).
- Host tests of the codec code against a simulated TLV320AIC3104
  (`make check`), and documents on building, usage, the architecture and
  testing in `docs/`.
- `config/secpol.txt.example`, the rules for an `io-snd` with this driver in
  a QNX security policy, and how to run it without root.

[unreleased]: https://github.com/rahuljeyaraj/qnx-tlv320aic3104/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/rahuljeyaraj/qnx-tlv320aic3104/releases/tag/v0.1.0
