"""Shelly H&T Gen1 (SHHT-1): sensor values from the STM co-processor over its SPI frame protocol.

Run on one real H&T (SHHT-1): values, hourly wake, button wake, shutdown, Home Assistant. Not tested: a full battery life,
`device: flood`. Protocol: docs/stm-protocol.md.
The STM decides when the ESP runs and when it loses power; this component reads the values, publishes them and then
tells the STM it is done (cmd 6 or the stock shutdown sequence). It is not used together with `deep_sleep`.
"""
import esphome.codegen as cg
import esphome.final_validate as fv
import esphome.config_validation as cv
from esphome import pins
from esphome.components import binary_sensor, sensor, text_sensor
from esphome.const import (
    CONF_ID, CONF_TEMPERATURE, CONF_HUMIDITY, DEVICE_CLASS_BATTERY, DEVICE_CLASS_DURATION, DEVICE_CLASS_HUMIDITY,
    DEVICE_CLASS_SIGNAL_STRENGTH, DEVICE_CLASS_TEMPERATURE, DEVICE_CLASS_VOLTAGE, ENTITY_CATEGORY_DIAGNOSTIC,
    PLATFORM_ESP8266, STATE_CLASS_MEASUREMENT, UNIT_CELSIUS, UNIT_DECIBEL_MILLIWATT, UNIT_PERCENT, UNIT_SECOND, UNIT_VOLT,
)

CODEOWNERS = []
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor"]

shelly_ht_gen1_ns = cg.esphome_ns.namespace("shelly_ht_gen1")
ShellyHTGen1 = shelly_ht_gen1_ns.class_("ShellyHTGen1", cg.Component)

CONF_MISO_PIN = "miso_pin"
CONF_MOSI_PIN = "mosi_pin"
CONF_CLK_PIN = "clk_pin"
CONF_CS_PIN = "cs_pin"
CONF_BATTERY_VOLTAGE = "battery_voltage"
CONF_BATTERY_LEVEL = "battery_level"
CONF_BUTTON = "button"
CONF_WAKE_REASON = "wake_reason"
CONF_REPORT_PERIOD = "report_period"
CONF_HUMIDITY_THRESHOLD = "humidity_threshold"
CONF_TEMPERATURE_THRESHOLD_RAW = "temperature_threshold_raw"
CONF_KEEP_AWAKE = "keep_awake"
CONF_BUTTON_KEEP_AWAKE = "button_keep_awake"
CONF_DONE_DELAY = "done_delay"
CONF_SEND_DONE = "send_done"
CONF_DONE_WHEN_SENT = "done_when_sent"
CONF_MIN_AWAKE = "min_awake"
CONF_SHUTDOWN_MODE = "shutdown_mode"
CONF_SHUTDOWN_FLAGS = "shutdown_flags"
CONF_STM_MINUTE_SECONDS = "stm_minute_seconds"
CONF_DEVICE = "device"
CONF_WIFI_CONNECT_TIME = "wifi_connect_time"
CONF_WIFI_SIGNAL = "wifi_signal"
CONF_STM_ERRORS = "stm_errors"
CONF_RESET_REASON = "reset_reason"

def _check_device(config):
    if config[CONF_DEVICE] == "flood" and CONF_HUMIDITY in config:
        raise cv.Invalid("The Flood has no humidity sensor: remove `humidity`", path=[CONF_HUMIDITY])
    return config


def _final_check(config):
    if not config[CONF_DONE_WHEN_SENT]:
        return config
    full = fv.full_config.get()
    if "api" not in full:
        raise cv.Invalid("`done_when_sent` needs `api:`", path=[CONF_DONE_WHEN_SENT])
    # A new image gets one boot to confirm itself: it must not lose the power before gen1_ota has done that.
    ota = full.get("gen1_ota")
    if ota is not None and "confirm_after" in ota and (
            ota["confirm_after"].total_milliseconds >= config[CONF_MIN_AWAKE].total_milliseconds):
        raise cv.Invalid("`min_awake` must be longer than `gen1_ota: confirm_after`", path=[CONF_MIN_AWAKE])
    return config


FINAL_VALIDATE_SCHEMA = _final_check


# Pins as the stock app uses them; the SPI link was confirmed on one H&T.
CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ShellyHTGen1),
            # Payload layout of the STM commands. ht: verified on a real unit. flood: layout taken from the stock app only, never run on a device.
            cv.Optional(CONF_DEVICE, default="ht"): cv.one_of("ht", "flood", lower=True),
            cv.Optional(CONF_MISO_PIN, default=12): pins.internal_gpio_input_pin_schema,
            cv.Optional(CONF_MOSI_PIN, default=13): pins.internal_gpio_output_pin_schema,
            cv.Optional(CONF_CLK_PIN, default=14): pins.internal_gpio_output_pin_schema,
            cv.Optional(CONF_CS_PIN, default=15): pins.internal_gpio_output_pin_schema,
            cv.Optional(CONF_TEMPERATURE): sensor.sensor_schema(
                unit_of_measurement=UNIT_CELSIUS, accuracy_decimals=2, device_class=DEVICE_CLASS_TEMPERATURE,
                state_class=STATE_CLASS_MEASUREMENT),
            cv.Optional(CONF_HUMIDITY): sensor.sensor_schema(
                unit_of_measurement=UNIT_PERCENT, accuracy_decimals=1, device_class=DEVICE_CLASS_HUMIDITY,
                state_class=STATE_CLASS_MEASUREMENT),
            cv.Optional(CONF_BATTERY_VOLTAGE): sensor.sensor_schema(
                unit_of_measurement=UNIT_VOLT, accuracy_decimals=2, device_class=DEVICE_CLASS_VOLTAGE,
                state_class=STATE_CLASS_MEASUREMENT, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            cv.Optional(CONF_BATTERY_LEVEL): sensor.sensor_schema(
                unit_of_measurement=UNIT_PERCENT, accuracy_decimals=0, device_class=DEVICE_CLASS_BATTERY,
                state_class=STATE_CLASS_MEASUREMENT, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            cv.Optional(CONF_BUTTON): binary_sensor.binary_sensor_schema(),
            cv.Optional(CONF_WAKE_REASON): text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            # Diagnostics for a battery unit without a serial log: all are published once per wake, early enough to reach Home Assistant
            # before the STM cuts the power. wifi_connect_time: seconds from boot to the WiFi link; wifi_signal: RSSI at that moment;
            # stm_errors: failed STM frames in this wake (NACK, bad checksum, resync); reset_reason: why the chip started.
            cv.Optional(CONF_WIFI_CONNECT_TIME): sensor.sensor_schema(
                unit_of_measurement=UNIT_SECOND, accuracy_decimals=1, device_class=DEVICE_CLASS_DURATION,
                state_class=STATE_CLASS_MEASUREMENT, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            cv.Optional(CONF_WIFI_SIGNAL): sensor.sensor_schema(
                unit_of_measurement=UNIT_DECIBEL_MILLIWATT, accuracy_decimals=0, device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
                state_class=STATE_CLASS_MEASUREMENT, entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            cv.Optional(CONF_STM_ERRORS): sensor.sensor_schema(
                accuracy_decimals=0, state_class=STATE_CLASS_MEASUREMENT, entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                icon="mdi:alert-circle-outline"),
            cv.Optional(CONF_RESET_REASON): text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            # The wanted real wake interval (the STM wakes the ESP no earlier than ~177 s). It counts in its own units, 52.5 s each on the
            # tested unit (see stm_minute_seconds), from the moment the ESP is switched off.
            cv.Optional(CONF_REPORT_PERIOD, default="1h"): cv.All(
                cv.positive_time_period_seconds, cv.Range(max=cv.TimePeriod(hours=20))),
            cv.Optional(CONF_HUMIDITY_THRESHOLD, default=0): cv.int_range(0, 100),
            cv.Optional(CONF_TEMPERATURE_THRESHOLD_RAW, default=0): cv.int_range(0, 65535),
            cv.Optional(CONF_KEEP_AWAKE, default="0s"): cv.All(
                cv.positive_time_period_seconds, cv.Range(max=cv.TimePeriod(seconds=65535))),
            cv.Optional(CONF_BUTTON_KEEP_AWAKE, default="0s"): cv.All(
                cv.positive_time_period_seconds, cv.Range(max=cv.TimePeriod(seconds=65535))),
            cv.Optional(CONF_DONE_DELAY, default="15s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_SEND_DONE, default=True): cv.boolean,
            # Do not wait the whole done_delay: shut down 2 s after an API client has subscribed to the states (done_delay stays the
            # upper limit). min_awake: never earlier than this after the start.
            cv.Optional(CONF_DONE_WHEN_SENT, default=False): cv.boolean,
            cv.Optional(CONF_MIN_AWAKE, default="6s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_SHUTDOWN_MODE, default="done"): cv.one_of("done", "stock", lower=True),
            # Extra bits OR-ed into the flag byte of the final cmd 2 pair. The STM firmware tests bit 2 (value 4) of the last
            # cmd 2 flag byte in its main loop before it arms the periodic wake timer; the STM accepts values < 7 only.
            cv.Optional(CONF_SHUTDOWN_FLAGS, default=0): cv.int_range(0, 6),
            # Real seconds per STM period unit: 17,340 ticks of an inexact LSI-driven timer (measured 52.5 s on one unit, nominal 60); temperature changes it.
            cv.Optional(CONF_STM_MINUTE_SECONDS, default=52.5): cv.float_range(min=20.0, max=120.0),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on([PLATFORM_ESP8266]),
    _check_device,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_pins(
        await cg.gpio_pin_expression(config[CONF_MISO_PIN]),
        await cg.gpio_pin_expression(config[CONF_MOSI_PIN]),
        await cg.gpio_pin_expression(config[CONF_CLK_PIN]),
        await cg.gpio_pin_expression(config[CONF_CS_PIN]),
    ))
    for key, setter in (
        (CONF_TEMPERATURE, "set_temperature_sensor"), (CONF_HUMIDITY, "set_humidity_sensor"),
        (CONF_BATTERY_VOLTAGE, "set_battery_voltage_sensor"), (CONF_BATTERY_LEVEL, "set_battery_level_sensor"),
        (CONF_WIFI_CONNECT_TIME, "set_wifi_connect_time_sensor"), (CONF_WIFI_SIGNAL, "set_wifi_signal_sensor"),
        (CONF_STM_ERRORS, "set_stm_errors_sensor"),
    ):
        if key in config:
            cg.add(getattr(var, setter)(await sensor.new_sensor(config[key])))
    if CONF_BUTTON in config:
        cg.add(var.set_button_sensor(await binary_sensor.new_binary_sensor(config[CONF_BUTTON])))
    if CONF_WAKE_REASON in config:
        cg.add(var.set_wake_reason_sensor(await text_sensor.new_text_sensor(config[CONF_WAKE_REASON])))
    if CONF_RESET_REASON in config:
        cg.add(var.set_reset_reason_sensor(await text_sensor.new_text_sensor(config[CONF_RESET_REASON])))
    cg.add(var.set_device_flood(config[CONF_DEVICE] == "flood"))
    cg.add(var.set_report_period(int(config[CONF_REPORT_PERIOD].total_seconds)))
    cg.add(var.set_humidity_threshold(config[CONF_HUMIDITY_THRESHOLD]))
    cg.add(var.set_temp_threshold_raw(config[CONF_TEMPERATURE_THRESHOLD_RAW]))
    cg.add(var.set_keep_awake(config[CONF_KEEP_AWAKE].total_seconds))
    cg.add(var.set_button_keep_awake(config[CONF_BUTTON_KEEP_AWAKE].total_seconds))
    cg.add(var.set_done_delay(config[CONF_DONE_DELAY].total_milliseconds))
    cg.add(var.set_send_done(config[CONF_SEND_DONE]))
    cg.add(var.set_done_when_sent(config[CONF_DONE_WHEN_SENT]))
    cg.add(var.set_min_awake(config[CONF_MIN_AWAKE].total_milliseconds))
    cg.add(var.set_stock_shutdown(config[CONF_SHUTDOWN_MODE] == "stock"))
    cg.add(var.set_shutdown_flags(config[CONF_SHUTDOWN_FLAGS]))
    cg.add(var.set_stm_minute_seconds(config[CONF_STM_MINUTE_SECONDS]))
