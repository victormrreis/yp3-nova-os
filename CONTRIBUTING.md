# Contributing

Thanks for looking. The original author has paused development; there is
**no promise of quick reviews or ongoing maintenance**. Contributions that
stand on their own — clear evidence, small changes, good write-ups — have the
best chance of being useful to the next person, whether or not they are
merged quickly.

## Ground rules

1. **Never commit stock firmware**, dumps, extracted partitions, packages
   built from them, vendor tools, or personal data (USB serials, Bluetooth
   addresses, `DBROOT` files, local paths with your user name). If in doubt,
   leave it out and describe it instead.
2. **Label your claims** with the [evidence levels](docs/EVIDENCE_LEVELS.md).
   "I saw it on my player" (`PROVEN_PHYSICAL`) and "the disassembly suggests"
   (`SUPPORTED_INFERENCE`) are both valuable; mixing them up is what slowed
   this project down.
3. **Report failures too.** A well-documented failed physical test is a
   contribution.
4. Physical tests are **your** responsibility and risk. Read
   [SECURITY.md](SECURITY.md).

## Ways to help

| Kind | Needs a device? | Start here |
|---|---|---|
| Documentation fixes, translation, diagrams | No | `docs/` |
| Host tests, build scripts, CI | No | `tests/`, `tools/host/` |
| Static reverse engineering (from your own dump) | A dump | [methodology](docs/reverse-engineering/METHODOLOGY.md) |
| Hardware observation (keys, panel marking, voltages) | Yes, no flashing | [hardware](docs/hardware/HARDWARE.md) |
| Firmware experiments | Yes, with flashing | [current status](docs/CURRENT_STATUS.md), [roadmap](ROADMAP.md) |

## Reporting a physical test

Use the **Hardware test report** issue template. Include: the exact build
(commit and SHA-256 of `nova_fw.bin`; never attach the package), stock
version (`verify_stock.py` output), install method, what you did, what you
saw with timings, and anything you changed. Photos of the screen are welcome
— crop out anything personal.

## Pull requests

* One topic per PR. Explain *why*, and what evidence supports it.
* Run `python tests/run_host_tests.py` and `python tools/host/build_firmware.py`.
  If your change alters `nova_fw.bin`, say so — the reproducible hash in the
  docs then needs updating.
  During development, `python tests/run_host_tests.py -k NAME` runs only the
  host tests whose names contain `NAME`; run the full command before opening a
  pull request.
* Keep the existing code style (tabs in C, short comments that say why).
* Do not add tools that write to a device without discussion first.
* By contributing you agree your code is MIT-licensed and your documentation
  CC BY 4.0, like the rest of the repository.

## Reproducing a bug offline

Most bugs in `src/app`, `src/core` and `src/ui` can be reproduced in the host
tests or the Windows simulator ([building](docs/getting-started/BUILDING.md)).
Device-only behaviour (`src/platform/sl6801/port.c`) cannot; describe the
stock-firmware assumption you think is wrong and how to check it.
