# YP3 NOVA OS

I wanted to browse a music library on a 128 × 160 MP3 player using a new interface while keeping the original audio decoder and drivers. The last hardware test got as far as the **“Músicas” screen**. The keys had no visible effect. About five seconds later, the player rebooted.

> [!WARNING]
> **Experimental firmware research. Development is on hold.** Installing a modified image can permanently disable the player. No recovery method has been demonstrated for a unit that stops booting. Read [SECURITY.md](SECURITY.md) first. You can run the [host tests](#building) without connecting a device.

[Leia em português](README.pt-BR.md) ·
[Current status](docs/CURRENT_STATUS.md) ·
[Roadmap](ROADMAP.md) ·
[History](docs/history/DEVELOPMENT_HISTORY.md) ·
[Contributing](CONTRIBUTING.md)

## What this is

NOVA is an experimental [LVGL](https://lvgl.io) interface that runs inside the original firmware of a **Smartlink SL6801** MP3 player. The name dates back to the first prototype. The scope is limited to the interface and its integration with the original firmware.

The test unit has an ARMv7-M processor, 2 MiB of SPI NOR flash and a 128 × 160 SPI display. **All stock addresses in this repository apply only to firmware YP3 2.0.43.**

- **Interface.** The LVGL 8.0.2 prototype includes a home carousel, library, search, now playing, favourites, settings, Bluetooth and a clock. Its library engine streams the existing music database. The device port calls functions identified in the original firmware to reuse its drivers, file system, audio decoder and Bluetooth stack.
- **Research.** The notes trace the flash layout, update format, boot sequence, RTOS tasks, page system, keypad and display. They record all eight physical tests, including the failed attempts.

## Why it is public

The simulator can draw an entire library. The real player stopped after one frame. I published the code and test history so someone picking up the project can see which assumptions held up on the hardware, which ones failed and what remains to be checked.

## Status at a glance

The last test on a physical device was a **single run of AG7 Hotfix** (`PROVEN_PHYSICAL`).

| Area | Evidence |
|---|---|
| Screen | The first frame of “Músicas” appeared on the player. The black stripes seen in the first AG7 build were gone. |
| Physical keys | No visible response during the five-second test window. |
| Stability | The player rebooted on its own. The cause remains open. |
| Return to the original interface | The reboot brought back the original Home screen. No normal exit from NOVA was observed. |
| Audio, Bluetooth, favourites and equaliser | Implemented in the source. Never tested on the device. |
| ARM payload | The source reproduces the last candidate, **AG7 Hotfix Final v2**, byte for byte. This build has never run on the player. |
| Host tests | CI runs eight test suites using fictional data. |
| Firmware research | The flash layout, `update.up` format, boot flow, hook and gate are documented. Hardware results cover only part of this work. |

[Current status](docs/CURRENT_STATUS.md) separates the two builds, lists the recorded SHA-256 values and explains what evidence is still missing.

## Screenshots

These images show the **Windows simulator with a fictional library**. The only record of NOVA on the physical device is the [written test history](docs/history/DEVELOPMENT_HISTORY.md). No device photographs were taken.

| Home | Tracks | Now playing | Search | Settings |
|---|---|---|---|---|
| ![Home](assets/screenshots/simulator/home.png) | ![Tracks](assets/screenshots/simulator/tracks.png) | ![Now playing](assets/screenshots/simulator/now_playing.png) | ![Search](assets/screenshots/simulator/search.png) | ![Settings](assets/screenshots/simulator/settings.png) |

![Home carousel](assets/screenshots/simulator/home_carousel.png)

## How it works

The diagram shows the intended path through the firmware. On hardware, only the initial screen appeared. Input and continued rendering remain unverified.

```mermaid
flowchart LR
    U["User selects<br/>'Gravador' on stock Home"] --> SP["stock switch_page<br/>(PreTask)"]
    SP -->|"patched call at 0x00D0DD34"| G["Gate<br/>checks payload CRC"]
    G -->|ok| E["nova_entry<br/>(PreTask)"]
    G -->|mismatch| R["stock recorder"]
    E -->|"registers 20 ms timer<br/>in stock LVGL"| VT["ViewTask runs pump()"]
    VT --> L["NOVA LVGL 8.0.2<br/>+ UI"]
    L -->|flush_cb| LCD["stock /dev/lcd<br/>SPI + DMA"]
    K["keys → stock mailbox"] --> L
```

- The original firmware boots as usual. Selecting **Gravador** (voice recorder) opens the path to NOVA in unused flash at `0x1A4000`. The player has returned to the stock Home screen after the observed crashes. Recovery is not guaranteed.
- A single redirected `bl` instruction in `switch_page` leads to a 136-byte Thumb-2 gate. It checks the payload trailer and CRC16. A mismatch sends control back to the original recorder.
- On the page task (PreTask), `nova_entry` calls the original page constructor, pauses the stock display refresh and registers a 20 ms timer.
- On the graphics task (ViewTask), the stock LVGL timer handler calls `pump` to drive a separate LVGL instance. The port reads the stock key mailbox and writes to the stock LCD driver over SPI and DMA.

[architecture](docs/architecture/ARCHITECTURE.md) ·
[firmware layout](docs/firmware/FIRMWARE_LAYOUT.md) ·
[`update.up`](docs/firmware/UPDATE_UP_FORMAT.md) ·
[bootloader](docs/bootloader/BOOTLOADER.md) ·
[RTOS tasks](docs/rtos/RTOS_TASKS.md) ·
[LVGL](docs/lvgl/LVGL_INTEGRATION.md) ·
[display](docs/display/DISPLAY_PIPELINE.md) ·
[keypad](docs/keypad/KEYPAD.md) ·
[memory map](docs/memory-map/MEMORY_MAP.md) ·
[hardware](docs/hardware/HARDWARE.md) ·
[stock symbols](docs/reverse-engineering/STOCK_SYMBOLS.md)

## Building

Development used Windows 11. Linux supports the tests and payload build. The simulator requires Windows. See the [build guide](docs/getting-started/BUILDING.md) for prerequisites.

```text
git clone --recurse-submodules https://github.com/victormrreis/yp3-nova-os.git
cd yp3-nova-os
python tests/run_host_tests.py          # host tests, fictional data
python tools/host/build_firmware.py     # ARM payload (arm-none-eabi-gcc 14.2.Rel1)
```

The ARM payload build reproduces `nova_fw.bin` for **AG7 Hotfix Final v2** without proprietary input. To create an installable package you need a flash dump from **your own** player.

```text
python tools/host/verify_stock.py my_dump.bin
python tools/host/build_firmware.py --stock my_dump.bin   # output stays in build/, never commit it
```

No stock firmware, dump, or vendor tool is distributed here.

## Risks

- The player can crash, enter a reboot loop, corrupt its firmware or stop booting.
- Every candidate that failed on hardware had passed offline validation.
- Returning to the stock Home screen after a reboot **does not restore the original firmware**. The modified image stays in flash.
- Neither ROM USB mode nor an external SPI programmer has been proven to recover a non-booting unit. Review [SECURITY.md](SECURITY.md) and the [recovery notes](docs/recovery/RECOVERY.md) before considering a hardware test.

## Repository layout

| Path | Content |
|---|---|
| [`src/`](src/) | `ui/`, `app/`, `core/`, `platform/sl6801/` (device port, linker script, gate), `lv_conf.h` |
| [`tests/`](tests/) | host unit tests + fixture generator + runner |
| [`sim/`](sim/) | Windows simulator |
| [`tools/host/`](tools/host/) | offline build, patch, package, verify |
| [`tools/device-readonly/`](tools/device-readonly/) | read-only USB tools (dump, diagnose) |
| [`tools/analysis/`](tools/analysis/) | reverse-engineering helpers |
| [`experiments/`](experiments/) | D1/D2 probes, AG6 patcher, AG7 hotfix scripts, legacy validator |
| [`docs/`](docs/) | curated technical documentation |
| [`research/reports/`](research/reports/) | original development reports, sanitized |
| [`third_party/lvgl`](third_party/) | LVGL v8.0.2 (submodule) |
| [`assets/`](assets/) | simulator screenshots |

## Contributing

The most useful starting point is [the list of open questions](docs/CURRENT_STATUS.md). Read [CONTRIBUTING.md](CONTRIBUTING.md) before submitting a finding, a documentation change or a fix. You can also [open an issue](https://github.com/victormrreis/yp3-nova-os/issues). Contributions are welcome, though reviews may take time while development is paused.

## Licence

The [MIT licence](LICENSE) covers the code. [CC BY 4.0](LICENSE-DOCS) covers the documentation and screenshots. See the [third-party notices](THIRD_PARTY_NOTICES.md) and the [provenance and licensing guide](docs/PROVENANCE_AND_LICENSING.md) for the source and terms of each type of material.

This project is independent of Smartlink and all device vendors.

## Acknowledgements

* [`smartlink_flash`](https://github.com/ilyakurdyukov/smartlink_flash) by
  Ilya Kurdyukov — the public documentation of the SL6801 USB commands and
  image formats that made the first read-only dump possible.
* [LVGL](https://lvgl.io) and the Montserrat font authors.
