<!-- Improved compatibility of back to top link -->
<a id="readme-top"></a>

<!-- PROJECT SHIELDS -->
<div align="center">

[![Stargazers][stars-shield]][stars-url]
[![Issues][issues-shield]][issues-url]
[![License][license-shield]][license-url]
![ESPHome](https://img.shields.io/badge/ESPHome-external__component-000000?style=for-the-badge&logo=esphome&logoColor=white)
![Status](https://img.shields.io/badge/status-run%20on%20one%20unit-orange?style=for-the-badge)

</div>

<br />

<h1 align="center">🌡️ Shelly H&amp;T Gen1 — ESPHome Component</h1>

<p align="center">
<b>ESPHome for the Shelly H&amp;T Gen1 (SHHT-1)</b> — talks to the STM32 sensor co-processor over its SPI protocol,<br>
runs on a battery with an hourly wake, reports to Home Assistant and updates over WiFi from the ESPHome Builder.
</p>

> [!WARNING]
> **Run on one unit only.** Flashing can brick the unit or break its link to the STM32. **Take a full flash dump first** and keep it private.
> Unofficial, not affiliated with or endorsed by Shelly / Allterco. Use at your own risk.

---

## ✨ Features

- 🌡️ **Temperature, humidity, battery voltage** read from the STM32 (the ESP never sees the SHT30 sensor itself)
- 🔋 **Battery mode** — the STM wakes the ESP every hour, the ESP publishes and tells the STM it is done, the STM cuts the power
- 🏠 **Home Assistant** over the Noise-encrypted API; values stay available while the unit sleeps
- 🔘 **Button wake** — stays awake for an OTA update and ends the session itself
- 📡 **OTA from the ESPHome Builder** ("Install → Wirelessly") through [`gen1_ota`](https://github.com/oxynatOr/free-shelly-ota) (rBoot layout of the Gen1 devices)
- 🩺 **Diagnostics per wake** — WiFi connect time, WiFi signal, failed STM frames, reset reason
- 🧪 **Host tests** for the frame layer and the whole wake sequence (no hardware needed)

---

## 📊 On a battery: about 25 days on one charge

*One unit, one LiFePO4 CR123A cell, hourly wake, put in on 2026-11-20 (charge level unknown)*

| | |
|:--|:--|
| ⏱️ Hourly wakes | 166 in one week and 238 in ten days: **no missing report**, no STM error |
| 🔁 Boot to boot | median **3654 to 3655 s** |
| 📶 WiFi connect | median **6.6 to 6.9 s**, max 23.6 s (hidden SSID), no worse at low voltage |

| Date (daily mean) | 11-27 | 12-04 | 12-06 | 12-10 | 12-12 | 12-13 | 12-14 | 12-15 | 12-16 (last value) |
|:--|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Cell voltage | 3.23 V | 3.18 V | 3.16 V | 3.15 V | 3.10 V | 3.05 V | 2.97 V | 2.86 V | 2.71 V |

> [!IMPORTANT]
> The voltage stays flat for weeks and then drops within days: **the warning time is short**. The `battery` percent of the stock mapping stayed
> at 100 % until about 2.9 V and then fell from 82 % to 19 % within a day, so watch the voltage (for example an alert below 3.05 V), not the percent.
> Take a LiFePO4 cell out before it gets down to about 2.5 V.

This is one data point, not a rating: the cell's capacity and starting charge are unknown, and the first week ran 30 s awake per wake
instead of about 12 s (`done_when_sent: true`, inferred from the boot-to-boot times, not logged).

---

## 🧩 Hardware

| Part | Chip | Link | Notes |
|:-----|:-----|:----:|:------|
| MCU | ESP8266EX, 2 MB flash | — | runs ESPHome |
| Co-processor | STM32L031 (28-pin) | SPI | owns sensor, wake timer, ESP power switch |
| Sensor | Sensirion SHT30 | I²C (STM side) | converted values reach the ESP over SPI |

### 📍 GPIO mapping

| Function | GPIO | Notes |
|:---------|:----:|:------|
| MISO | GPIO12 | bit-banged SPI **mode 3**, CS toggles per byte |
| MOSI | GPIO13 | |
| SCLK | GPIO14 | |
| CS | GPIO15 | |
| STM BOOT0 | GPIO4 | ⛔ **never configure** |
| STM NRST | GPIO5 | ⛔ **never configure** |

> [!CAUTION]
> GPIO4 and GPIO5 are the lines the stock app uses to re-flash the STM. Driving them can put the STM into its bootloader.

### 🔄 One wake

```
STM wakes the ESP (timer / button / power-up)
 └─ ESP: version → params → status (temperature, humidity, battery, wake reason)
     └─ publish to Home Assistant
         └─ shutdown sequence  →  STM cuts the power, arms the timer for the next wake
```

Details and every frame: [**docs/stm-protocol.md**](docs/stm-protocol.md).

---

## 🚀 Quick start

> [!IMPORTANT]
> UART flashing is easy, **but a plain `esphome run` / `write_flash` of an ESPHome image over the stock firmware is the way to brick this
> unit**: ESPHome does not know Shelly's rBoot layout, and the STM decides how long the ESP has power. Follow the layout below.

### 🗺️ Flash layout (2 MB) — what `gen1_ota` needs to know

ESPHome runs from **slot 0**; the stock firmware stays in **slot 1** as the way back. rBoot decides which slot starts.

| Region | Address | Size | Content |
|:-------|:-------:|:----:|:--------|
| rBoot loader | `0x0` | 4 kB | **never write** |
| rBoot config | `0x7000` | 4 kB | current slot, previous slot, unconfirmed flag, attempts |
| App slot 0 | `0x8000` | 716 kB | **ESPHome** (installed here) |
| File system 0 | `0xBB000` | 256 kB | stock file system (the staging area for OTA uses its end) |
| App slot 1 | `0x108000` | 716 kB | stock app (the fallback) |
| File system 1 | `0x1BB000` | 256 kB | stock file system of slot 1 |
| RF calibration / SDK parameters | `0x1FB000` … `0x200000` | 20 kB | **never write** |

The same table as a file: [`SHHT-1-stock.csv`](https://github.com/oxynatOr/free-shelly-ota/blob/main/experimental/gen1/components/gen1_ota/partitions/SHHT-1-stock.csv),
shipped with `gen1_ota`. **Use this CSV for the H&T**: the rBoot config sits at `0x7000` here (at `0x1000` on e.g. the Shelly 1), and a build with the
wrong CSV reads the wrong sector, never confirms its boot and falls back to the stock.

### ✅ Before you flash

1. 💾 **Dump the whole flash** and keep it (it holds your WiFi data): `esptool read-flash 0x0 0x200000 dump.bin`. Way back: write it to `0x0`.
2. 🔑 Copy `secrets.example.yaml` to `secrets.yaml` and fill it in (git-ignored).
3. 🧩 Use the config below as it is: `partitions: SHHT-1-stock.csv`, `confirm_after: 2s`, `done_delay` above it, `shutdown_flags: 4`.
4. 🧪 Start with [`examples/example-first-run.yaml`](examples/example-first-run.yaml) (the ESP stays powered, good for a log and a first OTA), then move to
   [`examples/example-battery.yaml`](examples/example-battery.yaml).
5. 🔧 Write the image **converted to the rBoot format** to slot 0 (`tools/gen1_ota.py convert`, from Free-Shelly-OTA), keep the stock app and
   file system in slot 1, and set the rBoot config to "slot 0, previous 1, unconfirmed". Never write the loader at `0x0` or `0x1FB000` and above.
   Full steps for the UART route and for the route over the stock updater without a serial adapter: [**docs/install.md**](docs/install.md).
6. 🚫 Never configure GPIO4 or GPIO5 in your YAML.

### 📄 Minimal config

```yaml
esphome:
  name: shelly-ht-gen1

esp8266:
  board: esp_wroom_02

external_components:
  - source: github://oxynatOr/esphome-shelly_ht_gen1
    components: [shelly_ht_gen1]
  - source:
      type: git
      url: https://github.com/oxynatOr/free-shelly-ota
      ref: main
      path: experimental/gen1/components
    components: [gen1_ota]

wifi:
  networks:
    - ssid: !secret wifi_ssid
      password: !secret wifi_password
      hidden: true                      # only if your SSID is hidden
logger:
api:
  encryption:
    key: !secret api_encryption_key

# ESPHome's own OTA, through the rBoot backend of gen1_ota (a plain `ota: esphome` would destroy the layout)
ota:
  - platform: esphome
    encryption:
safe_mode:
  boot_is_good_after: 20s               # must stay below done_delay

gen1_ota:
  esphome_ota: true
  own_protocol: true                    # TCP 8267 + gen1_ota.py stays as the emergency route
  password: !secret gen1_ota_password
  partitions: SHHT-1-stock.csv          # THE H&T LAYOUT, see above
  confirm_after: 2s                     # must happen before the STM cuts the power

shelly_ht_gen1:
  send_done: true
  shutdown_mode: stock
  shutdown_flags: 4                     # REQUIRED for the periodic wake
  report_period: 1h
  done_delay: 30s                       # above confirm_after + WiFi + API
  temperature: { name: Temperature }
  humidity: { name: Humidity }
  battery_voltage: { name: Battery voltage }

deep_sleep:                             # only sets the flag Home Assistant needs, the STM cuts the power
```

> [!TIP]
> Updating later: press the button (the unit stays awake), then ESPHome Builder "Install → Wirelessly" or
> `python tools/gen1_ota.py push <firmware.bin> --host <ip> --partitions SHHT-1-stock.csv`. A crashing or unconfirmed image falls back to the stock slot.

---

## 📝 Things to know

<details>
<summary><b>⏰ Wake timing</b></summary>
<br>

- `shutdown_flags: 4` is **required** for the periodic wake: the STM only arms its timer when bit 2 of the last "state" frame is set.
- One STM time unit is about **52.5 s** real on the tested unit (the STM's timer is inexact). `report_period` converts with `stm_minute_seconds`.
- The shortest interval is about 3 minutes; use 15 minutes or more for fresh values.
- Measured on STM `0x34` (short intervals) and `0x3A` (1 h interval).

</details>

<details>
<summary><b>🛟 Boot confirmation and <code>done_delay</code></b></summary>
<br>

rBoot gives a new app **one** boot to confirm. If the STM cuts the power before `gen1_ota` has confirmed, the next start falls back to the
stock firmware in slot 1. So `done_delay` must stay above `gen1_ota: confirm_after` plus the WiFi and API time. With a hidden SSID 30 s was needed (18 s seen when the first attempt fails).

</details>

<details>
<summary><b>🏠 Home Assistant</b></summary>
<br>

Add the device **after** it runs a config with the empty `deep_sleep:` block (it only sets the `has_deep_sleep` flag, the STM cuts the power),
otherwise HA shows it as unavailable. The component sends a DisconnectRequest before the shutdown. New diagnostic entities may need a reload of the integration entry.

</details>

<details>
<summary><b>🔘 Button session</b></summary>
<br>

A button wake keeps the ESP awake for `button_keep_awake` (900 s). If the STM cuts the power itself it **never arms its periodic timer**, so the
component ends the session at 80 % with the normal shutdown sequence. Start an OTA early in that window.

</details>

<details>
<summary><b>⚠️ Odd log lines</b></summary>
<br>

"CRASH DETECTED ON PREVIOUS BOOT … Hardware WDT" after an install is the planned restart of the install routine, not a crash.

</details>

<details>
<summary><b>🚫 Not tested</b></summary>
<br>

Battery life with other cells, other units, `device: flood` (layout taken from the Flood stock app, never run), the Smoke / Door-Window / Button Gen1 devices.

</details>

---

## 🧪 Tests

```sh
sh tests/run.sh
```

Needs `g++`. In Docker with the project mounted read-only: the command is in the header of `tests/run.sh`.

---

## 🔗 Requires

[**Free-Shelly-OTA**](https://github.com/oxynatOr/free-shelly-ota) (`gen1_ota`): rBoot layout, boot confirmation and the OTA routes for the Gen1 devices.

## 🙏 Credits

- [**ESPHome**](https://esphome.io/) — the framework this is a component for. The `esphome_ota` backend of `gen1_ota` is derived in part from ESPHome's own OTA backend (GPL-3.0).
- [**espQToggle**](https://github.com/qtoggle/espqtoggle) — its H&T driver found the same SPI frame independently; used as a cross-check (temperature and humidity threshold units). No code was taken from it.
- **STMicroelectronics** (datasheet DS10668) and **Sensirion** (SHT30) — the pin functions of the STM32 were read from the public datasheet and checked on the board.
- Everyone who tries this on their own unit and reports back: you will be listed here.

## 📄 License

**MIT**, see [`LICENSE`][license-url]. The component is compiled into ESPHome firmware, whose C++ is GPL-3.0; a firmware built with the
`esphome_ota` backend of `gen1_ota` is GPL-3.0-or-later. No Shelly firmware or flash dump is part of this repository and none should be added.
Shelly, ESPHome, Espressif, STMicroelectronics and Sensirion are trademarks of their owners.

<p align="right">(<a href="#readme-top">⬆️ back to top</a>)</p>

---

<!-- MARKDOWN LINKS & IMAGES -->
[stars-shield]: https://img.shields.io/github/stars/oxynatOr/esphome-shelly_ht_gen1.svg?style=for-the-badge
[stars-url]: https://github.com/oxynatOr/esphome-shelly_ht_gen1/stargazers
[issues-shield]: https://img.shields.io/github/issues/oxynatOr/esphome-shelly_ht_gen1.svg?style=for-the-badge
[issues-url]: https://github.com/oxynatOr/esphome-shelly_ht_gen1/issues
[license-shield]: https://img.shields.io/github/license/oxynatOr/esphome-shelly_ht_gen1.svg?style=for-the-badge
[license-url]: https://github.com/oxynatOr/esphome-shelly_ht_gen1/blob/main/LICENSE
