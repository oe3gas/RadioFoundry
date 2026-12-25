<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# OE3GAS fork

**Amateur radio extensions for DMR handhelds, starting with a packet radio TNC. Based on
[RadioFoundry](https://github.com/radiofoundry/radiofoundry), MIT licensed.**

This is a personal fork by Gerhard, OE3GAS. It isn't an official RadioFoundry release. Its purpose is to develop and
test extensions here, then offer them to the original project. The RadioFoundry maintainers decide whether they are
merged.

For the firmware itself, its features and the supported radios, read the [RadioFoundry README](../README.md).

## Extensions

| Extension | What it is for | Status |
|---|---|---|
| Packet TNC | Connected-mode AX.25 at 1200 baud: the radio passes every AX.25 frame between the air and a computer over KISS, for programs such as [TinyBox](https://github.com/oe3gas/tinybox). RadioFoundry's own KISS TNC is limited to APRS frames. | In development |
| AXUDP over DMR | AX.25 frames in UDP packets, carried by RadioFoundry's IP over DMR | Idea |
| SSTV | Slow-scan television pictures over FM | Idea |
| GUST | The [GUST](https://github.com/oe3gas/gust) digital mode, sent as tones over FM | Idea |

None of these extensions has been tested on a radio, and none is in this fork's `main` branch yet.

## Radio

The target is the **Baofeng DM-32UV** (`BOARD=dm32`). The code follows RadioFoundry's structure, so an extension can
also work on other radios with suitable hardware, but nobody has checked that here.

## Installing

This fork has no releases. The [web installer](https://radiofoundry.org/flash/index.html) installs the original
RadioFoundry, without these extensions. To try an extension, build its branch yourself:

1. Back up the radio first, as the [installation guide](../docs/user/02-installing.md) describes.
2. Install the compiler for the DM-32UV ([building](../docs/dev/building.md)).
3. Check out the extension's branch and run `make BOARD=dm32`.
4. Flash the result with `rfoundry`
   ([building it yourself](../docs/user/02-installing.md#building-it-yourself)).

DMR voice needs the codec from your own copy of the stock firmware. This repository doesn't contain it
([the codec](../docs/dev/codec.md)).

You are responsible for what you transmit. Use these extensions only on frequencies and in modes your license allows.

## How this fork works with the original

- Each extension has its own branch and pull request, so it can be offered to RadioFoundry separately.
- Extensions follow RadioFoundry's [contribution rules](../docs/dev/contributing.md) and
  [clean-room rules](../docs/CLEANROOM.md). No code comes from GPL firmware.
- This page belongs only to the fork and stays out of anything offered to the original. It is in `.github/`, where
  GitHub shows it in place of the original `README.md`, which stays unchanged.

Please don't report problems with these extensions to the RadioFoundry project.

## License and credits

The firmware is the work of the RadioFoundry authors and contributors ([AUTHORS](../AUTHORS),
[CONTRIBUTORS](../CONTRIBUTORS)) and is under the [MIT license](../LICENSE). Some third-party parts have their own
licenses ([LICENSES](../LICENSES/)). All original copyright notices are kept, as [FORKING.md](../FORKING.md) asks.
