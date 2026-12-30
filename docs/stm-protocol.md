# Shelly H&T Gen1 (SHHT-1): the link between the ESP8266 and the STM32

This is what the `shelly_ht_gen1` component speaks. It was worked out for interoperability: from the log lines and behaviour of the
stock app and from measurements on one real H&T. It contains protocol facts only, no firmware.

How sure is each part: **verified** = seen working on a real unit (one unit, first with STM `0x34`, after the stock 1.14.0 update with `0x3A`); **stock app only** = taken
from how the stock app uses it and never run by this component; **guess** = said so.

## Hardware

- ESP8266EX (QFN32, 26 MHz) + 2 MB SPI flash, a Sensirion SHT30 on the STM side, and an STM32L031 (28-pin UFQFPN) that owns the power switch
  of the ESP, the batteries' ADC, the sensor and the wake timer. The ESP never sees the sensor, the STM hands it the converted values.
- Link: bit-banged SPI, ESP = master. MISO GPIO12, MOSI GPIO13, SCLK GPIO14, CS GPIO15 (verified).
- **GPIO4 = STM BOOT0 and GPIO5 = STM NRST** (continuity measured on one unit, unpowered). They are how the stock app re-flashes the STM
  (stock 1.14.0 moved the unit's STM from `0x34` to `0x3A` this way). **A config must never touch GPIO4 or GPIO5.**

## Transport (verified)

SPI **mode 3**, MSB first, one byte per transaction (CS goes low for every single byte), full duplex. The STM only answers; "no data yet"
reads as `0x00`. Pauses of 50 us between header, payload and checksum.

## Frame (verified for cmd 1, 3, 4, 5; cmd 2, 6 and 7 are verified as sequence only)

Request:

```
0xAA                       dummy / sync
0x99                       start
cmd, len
payload[len]
chk = cmd ^ len ^ 0xFF ^ payload[0] ^ ... ^ payload[len-1]
```

Then clock `0xAA` until the answer byte arrives (up to 4 reads): `0x79` = ACK, `0x1F` = NACK (send the whole frame again, 3 attempts in
total), anything else: clock 24 times `0xAA` to resync and retry.

Response (only for commands that have one): the payload bytes, then `chk = payload[0] ^ ... ^ payload[n-1] ^ 0xFF`. The response checksum
does **not** include cmd and len.

## Commands

| cmd | tx | rx | Meaning |
| --- | --- | --- | --- |
| 1 | - | 11 bytes (H&T) | Read status and measurement (below) |
| 2 | 2 bytes `state`, `flags` (both must be < 7) | - | The ESP reports its state. The flag byte of the **last** cmd 2 decides whether the STM arms its periodic wake timer (see "Periodic wake") |
| 3 | 5 bytes: temperature threshold u16 BE, humidity threshold u8, period u16 BE | - | Set the wake parameters. Thresholds: temperature in 1/8 degC (8 = 1 degC), humidity in 0.5 %RH (cross-check: espQToggle). Period unit: see "Periodic wake" |
| 4 | 2 bytes: seconds u16 BE | 2 bytes echo | Keep the ESP powered for N seconds, `0` releases. The STM keeps it for about 88 % of the request (300 s gave about 265 s) |
| 5 | - | 4 bytes BE | STM firmware version. Seen: `0x34` (stock 1.11.0 era) and the stock 1.14.0 wants `0x3A` |
| 6 | - | - | "I am done": the STM cuts the ESP's power. The stock app sends it right after every successful cmd 1 |
| 7 | 5 bytes: register (bit 7 = write), value u32 BE | 4 bytes | RTC backup registers 0..4. Not used by this component |

### Cmd 1 payload (H&T, 11 bytes)

| byte | Meaning |
| --- | --- |
| 0 | flags: `0x04` alert, `0x10` reset to AP requested, `0x20` factory reset requested, `0x40` button pressed **since the last power-up** (latched, not "pressed now"); `0x02` was set on every power-up read, meaning unknown |
| 1 | unknown |
| 2 | **wake reason**: `0x01` button, `0x08` sensor threshold, `0x10` periodic, `0x20` power-up |
| 3-4 | battery ADC raw, u16 BE; volts = raw * 3.0 / 1024 |
| 5-8 | temperature, int32 BE; degC = raw * 0.125 |
| 9-10 | humidity, u16 BE; %RH = raw * 0.5 |

The sign of the temperature is right below 0 °C: in a freezer set to -18 °C the unit reported -11.9 °C, then -16.4 °C (2026-12-29, STM
`0x3A`, no reference thermometer next to it).

The Flood (SHWT-1) payload is 10 bytes (no humidity) and
its cmd 3 carries `temp threshold u16, period u16, rain_sensor u8`; that layout comes from the stock app only and the component's
`device: flood` has never been run.

## Sequence of one wake (verified)

1. The STM powers the ESP (button, periodic timer, sensor threshold or power-up). The wake reason is in cmd 1.
2. ESP: cmd 5 (expect `0x34`/`0x3A`, only warn on a different value), cmd 3 (period 0 as the stock does first), cmd 1.
3. Publish the values. The ESP must finish fast: WiFi (a hidden SSID often needs two attempts, 6 to 18 s), the API client and the boot
   confirmation of the OTA component all have to fit before the STM cuts power.
4. Shutdown, **stock sequence**: cmd 3 with the real wake value, cmd 2 `{1, 1|4}`, 100 ms, cmd 2 `{0, 4}`, cmd 4 `{0}`. The STM then removes
   power (a lone cmd 6 also cuts power, but then no periodic wake is armed).

## Periodic wake (verified on one unit)

- The STM only arms its wake timer if **bit 2 (value 4) of the flag byte of the last cmd 2** is set. Without it the unit wakes by button only.
  The component's `shutdown_flags: 4` does that.
- The period of cmd 3 is in STM units. One unit is **52.5 s** real on the tested unit (the timer runs from the STM's inexact internal
  oscillator): values 6 / 12 / 69 gave pauses of 317 s / 632 s / about 3631 s (including about 2 s to 9 s of ESP boot). The component
  takes the wanted real interval (`report_period`) and converts it with `stm_minute_seconds`.
- The shortest interval seen is about 177 s (value 2). Measurements are only refreshed if the ESP was off for more than about 7 minutes;
  use 15 minutes or more for fresh values.
- Over many one-hour cycles the pause stayed within 3631 to 3638 s (+-0.1 %); no temperature or supply dependence was visible.
- A temperature threshold other than 0 can wake the unit early (`wake 0x08`, a 1 degC threshold did, because the board cools after the
  ESP stops). `0` turns the sensor wake off.

## Button session (verified)

A button wake asks for a long keep-awake (cmd 4, `button_keep_awake`, 900 s) so there is time for an OTA update. The STM cuts the ESP
after about 88 % of it, and **if the STM cuts the power itself it never arms its periodic timer**: the unit then stays off until the next
button press. So the component ends the session itself at 80 % with the normal shutdown sequence; the periodic wake follows as usual.

## Home Assistant

HA keeps the last values of a sleeping ESPHome device only if the device announced `has_deep_sleep` and sent a DisconnectRequest before it
went away. The config therefore has an empty `deep_sleep:` block (flag only; the STM cuts the power, the ESP never sleeps by itself) and the
component runs `App.run_safe_shutdown_hooks(); App.teardown_components(1500);` before the shutdown sequence (verified).

## Cross-check: espQToggle

The [espQToggle](https://github.com/qtoggle/espqtoggle) firmware (Apache 2.0) has a driver for the H&T that was found independently of this work.
It uses the same frame (`AA 99`, cmd, len, payload, checksum `0xFF - XOR`), SPI mode 3 on GPIO12 to 15, ACK `0x79`, a pulse on GPIO5 as reset, and the
same measurement layout (temperature in 1/8 degC, humidity in 0.5 %RH). It keeps the unit awake with cmd 4 and has no wake cycle, shutdown or
OTA; its cmd 3 is not used. Nothing was copied from it.

## Other Gen1 battery devices

The stock packages of the Flood (SHWT-1), Smoke (SHSM-01), Door/Window (SHDW-1/2) and Button (SHBTN-1/2) use the same frame code and the
same command words as the H&T; only the payloads of cmd 1 and cmd 3 differ. Of those, only the Flood layout is in the component, from the
stock app, **untested**. Motion and TRV packages were not found.

## Open

- Meaning of status byte 1 and of flag `0x02`; sign range of the temperature.
- Cmd 2: [espQToggle](https://github.com/qtoggle/espqtoggle) uses it as an LED command, payload `{LED status, 0x04}` with 1 = on, 2 = off, 3 = slow
  blink, 4 = fast blink, and always `0x04` as the second byte. That may explain the `state` byte and the flag bit 2 seen here; not verified.
- Battery life with other cells, and a battery-percent curve for the cells in use (the stock's linear mapping up to 2.9 V does not suit LiFePO4).
- The short-interval timing (52.5 s per unit, about 177 s minimum) was measured on STM `0x34`. On `0x3A` the 1 h interval was
  confirmed (about 3634 s) and value 6 gave 317 s twice, but value 2 gave 211 s and 138 s, so the minimum on `0x3A` is not settled.
- The battery percent of the stock mapping is of little use for a 3.2 V LiFePO4 cell: it stayed at 100 % until about 2.9 V, then fell from 82 %
  to 19 % within a day (one charge, about 25 days of hourly wakes). Use the voltage sensor.
