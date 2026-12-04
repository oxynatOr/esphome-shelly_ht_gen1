# Installing ESPHome on a Shelly H&T Gen1

**You can brick the unit, or leave it unable to talk to its STM. Take a full flash dump first and keep it.** Nothing here is endorsed by
Shelly / Allterco.

The OTA part (rBoot layout, slots, `gen1_ota` component, packages for the stock updater, way back) is documented in the
[Free-Shelly-OTA Gen1 README](https://github.com/oxynatOr/free-shelly-ota/tree/feature/gen1-ota-component/experimental/gen1). This page only
lists what is specific to the H&T.

## What is specific to the H&T

- Layout file: `partitions: SHHT-1-stock.csv` (rBoot config at `0x7000`, slot 0 at `0x8000`, slot 1 at `0x108000`, 2 MB flash, same numbers
  as the Plug S). ESPHome runs only from slot 0.
- The ESP sees nothing of the sensor: it talks to an STM32 over bit-banged SPI on GPIO12/13/14/15 (see [stm-protocol.md](stm-protocol.md)).
  **Never configure GPIO4 or GPIO5**: they are the STM's BOOT0 and NRST lines.
- The STM decides when the ESP has power. For the first runs use `examples/example-first-run.yaml` (`keep_awake`, `send_done: false`),
  switch to `examples/example-battery.yaml` once the values and the OTA path work.
- A new app gets exactly **one** boot to confirm in rBoot. If the STM cuts the power before `gen1_ota` has confirmed (`confirm_after`, 2 s),
  the next start falls back to the stock in slot 1. So `done_delay` must stay well above `confirm_after` plus the time for WiFi and API
  (30 s with a hidden SSID, which needed 18 s when the first attempt failed).
- The stock updater of firmware 1.14.0 also re-flashes the STM (version `0x34` to `0x3A`; seen on the tested unit). The component reads
  both. The short-interval wake timing was measured on `0x34`, the 1 h interval on both.

## Route 1: first flash over UART (what was used)

1. Open the unit, connect a serial adapter (3.3 V logic) to the UART pads, hold GPIO0 low at power-up.
2. `esptool read-flash 0x0 0x200000 dump.bin` and keep `dump.bin` (it holds the stock firmware and the file system; it is yours, do not publish it).
3. Build the config (`esphome compile`), convert `firmware.bin` into the rBoot image with `tools/gen1_ota.py convert` from the
   Free-Shelly-OTA repository and write it to slot 0 (`0x8000`). Write the unit's own stock app and file system to slot 1 as the fallback,
   and the rBoot config sector at `0x7000` = "slot 0, previous 1, unconfirmed". Do **not** write the loader at `0x0` or anything from `0x1FB000` on (RF calibration and SDK parameters).
4. Release GPIO0, power-cycle, read the log at 115200 baud. The log shows the SSID and IP of your network: keep it private.
5. Way back: write the original dump to `0x0`.

## Route 2: over the stock updater, no serial adapter (run once on one unit)

The Free-Shelly-OTA Gen1 README describes the sequence ESPHome package, stock package, ESPHome package through the stock updater
(`/ota?url=`) that puts ESPHome into slot 0. On the tested H&T it was done from the factory dump: official update to 1.14.0 first (the
stock re-flashed the STM from `0x34` to `0x3A`), then the three packages. ESPHome came up, confirmed its boot and read the STM. One unit
only; if you try it, write down what the stock does in an issue.

## Updating afterwards

The unit is only awake for a few seconds per wake. Press the button: the component asks the STM to keep the ESP awake (`button_keep_awake`,
900 s; the STM keeps about 88 %, and the component ends the session itself at 80 %). Within that window:

- ESPHome Builder "Install -> Wirelessly" or `esphome upload` (needs `gen1_ota: esphome_ota: true` and an `ota:` entry, see
  `examples/example-battery.yaml`; verified with ESPHome 2026.10.2 and 2026.11.0 and `encryption:`), or
- `python tools/gen1_ota.py send <image> --host <ip> --partitions SHHT-1-stock.csv` (emergency route, TCP 8267).

Start early: a transfer that is still running when the session ends is cut, and a cut copy falls back to the stock slot.

The first switch to an image that has `esphome_ota` goes over port 8267.

## Home Assistant

Add the device **after** it runs a config with the `deep_sleep:` flag block (otherwise remove and re-add it), with the same
`api_encryption_key`. New diagnostic entities may need a reload of the ESPHome integration entry.
