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

[unreleased]: https://github.com/rahuljeyaraj/qnx-tlv320aic3104/commits/main
