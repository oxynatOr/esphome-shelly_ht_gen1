# Shelly H&T Gen1 (SHHT-1) for ESPHome

ESPHome component for the **Shelly H&T Gen1**: an ESP8266 whose sensor, wake timer and power switch sit in an STM32 co-processor. The
component talks to the STM over its SPI frame protocol, publishes temperature, humidity and battery voltage, and then tells the STM it is
done so the STM cuts the power until the next wake. Updates over WiFi go through ESPHome's own OTA.

> **Status: run on one unit.** Hourly wake, button wake, Home Assistant, OTA from the ESPHome Builder, and one week on a battery cell
> without a missing report. Not tested: a whole battery life, other units, other STM versions, the `device: flood` option.
> **Flashing can brick the unit or break its link to the STM. Take a full flash dump first.** Not affiliated with or endorsed by
> Shelly / Allterco; "Shelly" is their trademark. Use at your own risk.

## What works

- STM link on GPIO12/13/14/15 (bit-banged SPI mode 3): version, wake reason, temperature, humidity, battery ADC, button.
- Battery mode: the STM wakes the ESP every hour (`report_period`), the ESP publishes and sends the stock shutdown sequence.
- Home Assistant over the Noise-encrypted API; values stay available while the unit sleeps.
- Button wake: the unit stays awake for an OTA update and ends the session itself (the STM would otherwise never arm its periodic timer).
- ESPHome Builder "Install -> Wirelessly" and `esphome upload`, through the `gen1_ota` component of the
  [Free-Shelly-OTA](https://github.com/oxynatOr/free-shelly-ota) project (rBoot layout of the Gen1 devices).
- Diagnostics per wake: WiFi connect time and signal, failed STM frames, reset reason.
- Host tests for the frame layer and the wake sequence (no hardware needed).

## One week on a battery (2026-11-27 to 2026-12-04, one unit, one LiFePO4 CR123A cell)

166 hourly wakes, no missing report, no STM error, no reset. Boot to boot median 3655 s (3647 to 3668 s). WiFi connect time median
6.9 s, 90 % under 11.2 s, maximum 19.3 s (hidden SSID). The cell went from 3.230 V to 3.182 V in the week (about 6.5 mV a day, on a flat
plateau), which says nothing about the remaining life; the `battery` percent of the stock mapping stayed at 100 % and is useless for this
cell type. Battery life is **not measured**. The unit was on `done_when_sent: true`, which shuts the ESP down about 2 s after Home
Assistant has the values (about 12 s awake instead of 30 s, inferred from the boot-to-boot times, not logged).

## Quick start

1. Read [docs/install.md](docs/install.md) (dump first, way back, UART or stock-updater route).
2. Copy `secrets.example.yaml` to `secrets.yaml` and fill it in (the file is git-ignored).
3. Start with `examples/example-first-run.yaml` (the ESP stays powered, good for a log and a first OTA), then move to
   `examples/example-battery.yaml`.

Both examples pull this component and `gen1_ota` through `external_components`. The Free-Shelly-OTA Gen1 part is still on a feature
branch (`feature/gen1-ota-component`); the examples name it until it is merged.

## Things to know

- **Never configure GPIO4 or GPIO5.** They are the STM's BOOT0 and NRST. The component only uses GPIO12/13/14/15.
- `shutdown_flags: 4` is required for the periodic wake: the STM only arms its timer when bit 2 of the last "state" frame is set.
- One STM time unit is about 52.5 s real on the tested unit (the STM's timer is inexact), `report_period` converts with
  `stm_minute_seconds`. The shortest interval is about 3 minutes; use 15 minutes or more for fresh values.
- `done_delay` must stay above `gen1_ota: confirm_after` plus the WiFi and API time. rBoot gives a new app one boot to confirm; if the
  STM cuts the power first, the next start falls back to the stock firmware in slot 1. With a hidden SSID 30 s was needed.
- Add the device to Home Assistant after it runs a config with the `deep_sleep:` flag block, otherwise HA shows it as unavailable.
- The ESPHome log prints "CRASH DETECTED ON PREVIOUS BOOT ... Hardware WDT" after each install: that is the planned restart of the
  install routine, not a crash.
- `device: flood` is the layout of the Shelly Flood taken from its stock app. It has never been run on a device.

## Protocol

[docs/stm-protocol.md](docs/stm-protocol.md): transport, frame, commands, the wake sequence, what was verified and what is open.
It contains protocol facts only; no Shelly firmware or flash dump is part of this repository and none should be added.

## Tests

```sh
sh tests/run.sh
```

Needs `g++`. In Docker with the project mounted read-only: the command is in the header of `tests/run.sh`.

## Credits

The Gen1 OTA part and the layouts come from [Free-Shelly-OTA](https://github.com/oxynatOr/free-shelly-ota). The ESPHome Builder OTA route
uses a backend derived in part from ESPHome's own (GPL-3.0), see that repository.

## Licence

MIT, see [LICENSE](LICENSE). The shelly_ht_gen1 component is compiled into ESPHome firmware, whose C++ is GPL-3.0; a firmware built with
the `esphome_ota` backend of `gen1_ota` is GPL-3.0-or-later. Shelly, ESPHome, Espressif, STMicroelectronics and Sensirion are trademarks
of their owners.
