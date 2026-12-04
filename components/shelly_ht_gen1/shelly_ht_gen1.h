#pragma once
// ESPHome component for the Shelly H&T Gen1 (ESP8266 + STM32 sensor MCU). Run on a real H&T; Flood layout and battery operation untested.
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "session.h"
#include "stm_protocol.h"

namespace esphome {
namespace shelly_ht_gen1 {

class ShellyHTGen1 : public Component, public ::ht_session::Link {
 public:
  void set_pins(InternalGPIOPin *miso, InternalGPIOPin *mosi, InternalGPIOPin *clk, InternalGPIOPin *cs) {
    miso_ = miso; mosi_ = mosi; clk_ = clk; cs_ = cs;
  }
  void set_temperature_sensor(sensor::Sensor *s) { temperature_ = s; }
  void set_humidity_sensor(sensor::Sensor *s) { humidity_ = s; }
  void set_battery_voltage_sensor(sensor::Sensor *s) { battery_voltage_ = s; }
  void set_battery_level_sensor(sensor::Sensor *s) { battery_level_ = s; }
  void set_button_sensor(binary_sensor::BinarySensor *s) { button_ = s; }
  void set_wake_reason_sensor(text_sensor::TextSensor *s) { wake_reason_ = s; }
  void set_wifi_connect_time_sensor(sensor::Sensor *s) { wifi_connect_time_ = s; }
  void set_wifi_signal_sensor(sensor::Sensor *s) { wifi_signal_ = s; }
  void set_stm_errors_sensor(sensor::Sensor *s) { stm_errors_sensor_ = s; }
  void set_reset_reason_sensor(text_sensor::TextSensor *s) { reset_reason_ = s; }

  void set_device_flood(bool b) { device_ = b ? ::ht_stm::Device::FLOOD : ::ht_stm::Device::HT; }
  void set_report_period(uint32_t seconds) { period_s_ = seconds; }  // wanted real wake interval in seconds
  void set_stm_minute_seconds(float s) { stm_minute_s_ = s; }      // how many real seconds one STM "minute" lasts (measured 52.5)
  void set_temp_threshold_raw(uint16_t v) { temp_thr_ = v; }  // STM unit unknown, 0 = leave to the STM
  void set_humidity_threshold(uint8_t v) { hum_thr_ = v; }
  void set_keep_awake(uint16_t s) { keep_awake_ = s; }        // 0 = do not request
  void set_button_keep_awake(uint16_t s) { button_keep_awake_ = s; }  // only after a button wake, 0 = off
  void set_done_delay(uint32_t ms) { done_delay_ = ms; }
  void set_send_done(bool b) { send_done_ = b; }
  void set_done_when_sent(bool b) { done_when_sent_ = b; }
  void set_min_awake(uint32_t ms) { min_awake_ = ms; }
  void set_shutdown_flags(uint8_t f) { shutdown_flags_ = f; }  // extra bits for the flag byte of the cmd 2 pair (STM: values < 7)
  void set_stock_shutdown(bool b) { stock_shutdown_ = b; }  // mimic the stock shutdown sequence instead of a lone cmd 6

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

 protected:
  // bit-banged SPI mode 3, MSB first, one byte per call with CS low only around that byte
  uint8_t xfer_(uint8_t out);
  bool transact_(uint8_t cmd, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len);
  // ht_session::Link, used by the state machine in session.h
  bool transact(uint8_t cmd, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len) override {
    return transact_(cmd, tx, tx_len, rx, rx_len);
  }
  void delay_ms(uint32_t ms) override { delay(ms); }
  void publish(const ::ht_stm::Status &s) override { publish_(s); }
  void close_connections() override;
  bool receiver_ready() override;
  void log(::ht_session::Level l, const char *msg) override;
  void publish_(const ::ht_stm::Status &s);
  void report_wifi_();

  InternalGPIOPin *miso_{nullptr}, *mosi_{nullptr}, *clk_{nullptr}, *cs_{nullptr};
  sensor::Sensor *temperature_{nullptr}, *humidity_{nullptr}, *battery_voltage_{nullptr}, *battery_level_{nullptr};
  binary_sensor::BinarySensor *button_{nullptr};
  text_sensor::TextSensor *wake_reason_{nullptr}, *reset_reason_{nullptr};
  sensor::Sensor *wifi_connect_time_{nullptr}, *wifi_signal_{nullptr}, *stm_errors_sensor_{nullptr};
  uint16_t stm_errors_{0};     // failed STM frames in this wake
  bool wifi_reported_{false};  // connect time and RSSI are published once, when the link comes up

  ::ht_stm::Device device_{::ht_stm::Device::HT};
  uint32_t period_s_{3600};
  uint16_t temp_thr_{0}, keep_awake_{0}, button_keep_awake_{0};
  uint8_t hum_thr_{0};
  uint32_t done_delay_{15000};  // must stay above gen1_ota confirm_after, see README
  bool send_done_{true};
  bool done_when_sent_{false};
  uint32_t min_awake_{6000};
  bool stock_shutdown_{false};
  float stm_minute_s_{52.5f};
  // The value for cmd 3 (the STM's period unit). Measured on this unit with the ESP off: value 6 -> 315 s, value 12 -> 630 s (+ ~2 s boot),
  // i.e. exactly 52.5 s per unit (17,340 timer ticks at ~330 Hz; nominal 289 Hz). The same 330 Hz explains the keep-awake (300 s
  // requested -> ~262 s) and the first sensor check (86,700 ticks -> ~263 s). Short values do not work: value 2 (due after 105 s) woke
  // after 177 s, so the STM wakes the ESP no earlier than about 177 s. The wanted time is rounded to a whole unit.
  uint16_t wake_value_() const { return ::ht_session::wake_value(period_s_, stm_minute_s_); }
  uint8_t shutdown_flags_{0};

  uint32_t boot_ms_{0};
  ::ht_session::Session *session_{nullptr};  // the wake sequence (session.h), created in setup()
};

}  // namespace shelly_ht_gen1
}  // namespace esphome
