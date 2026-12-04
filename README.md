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

## 📊 One week on a battery

*2026-11-27 → 2026-12-04, one unit, one LiFePO4 CR123A cell, `done_when_sent: true`*

| | |
|:--|:--|
| ⏱️ Hourly wakes | **166**, no missing report, no STM error, no reset |
| 🔁 Boot to boot | median **3655 s** (3647 – 3668 s) |
| 📶 WiFi connect | median **6.9 s**, 90 % under 11.2 s, max 19.3 s (hidden SSID) |
| 🔋 Cell voltage | 3.230 V → 3.182 V (about 6.5 mV a day, flat plateau) |

> [!NOTE]
> The voltage trend says nothing about the remaining life, and the `battery` percent of the stock mapping stayed at 100 % for this
> cell type. **Battery life is not measured.** About 12 s awake per wake instead of 30 s is inferred from the boot-to-boot times, not logged.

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

1. 📖 Read [**docs/install.md**](docs/install.md) — dump first, way back, UART route or stock-updater route.
2. 🔑 Copy `secrets.example.yaml` to `secrets.yaml` and fill it in (git-ignored).
3. 🧪 Start with [`examples/example-first-run.yaml`](examples/example-first-run.yaml): the ESP stays powered, good for a log and a first OTA.
4. 🔋 Move to [`examples/example-battery.yaml`](examples/example-battery.yaml): hourly wake, Home Assistant, ESPHome OTA.

```yaml
external_components:
  - source: github://oxynatOr/esphome-shelly_ht_gen1
    components: [shelly_ht_gen1]
  - source:
      type: git
      url: https://github.com/oxynatOr/free-shelly-ota
      ref: feature/gen1-ota-component   # until it is merged
      path: experimental/gen1/components
    components: [gen1_ota]

shelly_ht_gen1:
  send_done: true
  shutdown_mode: stock
  shutdown_flags: 4          # REQUIRED for the periodic wake
  report_period: 1h
  done_delay: 30s
  temperature: { name: Temperature }
  humidity: { name: Humidity }
  battery_voltage: { name: Battery voltage }
```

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

A whole battery life, other units, `device: flood` (layout taken from the Flood stock app, never run), the Smoke / Door-Window / Button Gen1 devices.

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
