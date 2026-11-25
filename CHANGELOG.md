<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Build system and an empty io-snd mixer DLL, which loads next to the
  Raspberry Pi 4B's I2S driver but does not set up the codec yet.
- Register access for the codec over `/dev/i2c<N>`, and the options of the
  `[mixer]` section. The DLL checks them, finds the codec and fails to
  load, with a log line that says why, when nothing answers at its address.
- `backend=cache`, a test mode that runs the DLL with no codec.
- `aic3104-check`, a tool that probes the codec and reads and writes its
  registers over I2C.
- The codec is set up when the DLL loads and powered down when it unloads.
  The sample rate and the word length follow the stream that is opened,
  for S16_LE and S32_LE at 8 to 48 kHz.
- Six controls in `amixer`: Master playback volume and switch, Headphone
  and Speaker playback switches, Mic capture volume and switch.
- `verbose=2` logs every register write.
- The example configurations set free DMA channels for the I2S driver
  (`tx_dma=9`, `rx_dma=6`), and the usage page says which channels to use
  and which to avoid on the Raspberry Pi 4 image.

[unreleased]: https://github.com/rahuljeyaraj/qnx-tlv320aic3104/commits/main
