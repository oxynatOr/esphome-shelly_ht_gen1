#include "shelly_ht_gen1.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif

namespace esphome {
namespace shelly_ht_gen1 {

static const char *const TAG = "shelly_ht_gen1";
namespace stm = ::ht_stm;

void ShellyHTGen1::setup() {
  miso_->setup();
  mosi_->setup();
  clk_->setup();
  cs_->setup();
  miso_->pin_mode(gpio::FLAG_INPUT);
  mosi_->pin_mode(gpio::FLAG_OUTPUT);
  clk_->pin_mode(gpio::FLAG_OUTPUT);
  cs_->pin_mode(gpio::FLAG_OUTPUT);
  clk_->digital_write(true);  // mode 3 idles high
  cs_->digital_write(true);
  boot_ms_ = millis();
  ::ht_session::Config cfg;
  cfg.device = device_;
  cfg.period_s = period_s_;
  cfg.stm_minute_s = stm_minute_s_;
  cfg.temp_thr = temp_thr_;
  cfg.hum_thr = hum_thr_;
  cfg.keep_awake = keep_awake_;
  cfg.button_keep_awake = button_keep_awake_;
  cfg.done_delay_ms = done_delay_;
  cfg.send_done = send_done_;
  cfg.done_when_sent = done_when_sent_;
  cfg.min_awake_ms = min_awake_;
  cfg.stock_shutdown = stock_shutdown_;
  cfg.shutdown_flags = shutdown_flags_;
  session_ = new ::ht_session::Session(*this, cfg);
  session_->start(boot_ms_);
  if (reset_reason_ != nullptr) reset_reason_->publish_state(ESP.getResetReason().c_str());
}

uint8_t ShellyHTGen1::xfer_(uint8_t out) {
  uint8_t in = 0;
  cs_->digital_write(false);
  delayMicroseconds(2);
  for (int i = 0; i < 8; i++) {
    clk_->digital_write(false);            // data changes on the falling edge
    mosi_->digital_write((out & 0x80) != 0);
    out <<= 1;
    delayMicroseconds(2);
    clk_->digital_write(true);             // data is sampled on the rising edge
    in = static_cast<uint8_t>((in << 1) | (miso_->digital_read() ? 1 : 0));
    delayMicroseconds(2);
  }
  cs_->digital_write(true);
  delayMicroseconds(2);
  return in;
}

// One command. rx_len counts the checksum byte. Returns false after 3 failed attempts.
bool ShellyHTGen1::transact_(uint8_t cmd, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len) {
  auto frame = stm::build_request(cmd, tx, tx_len);
  for (int attempt = 0; attempt < 3; attempt++) {
    xfer_(stm::SYNC);
    // START, cmd, len | payload | checksum, with 50 us between the three groups as the stock does
    for (size_t i = 0; i < frame.size(); i++) {
      xfer_(frame[i]);
      if (i == 2 || i == frame.size() - 2) delayMicroseconds(50);
    }
    delayMicroseconds(50);
    uint8_t ack = 0;
    for (int k = 0; k < 4 && ack != stm::ACK && ack != stm::NACK; k++) ack = xfer_(stm::SYNC);
    if (ack == stm::NACK) {
      ESP_LOGW(TAG, "cmd %u NACK", cmd);
      stm_errors_++;
      continue;
    }
    if (ack != stm::ACK) {
      ESP_LOGW(TAG, "cmd %u: got %02x instead of ACK, resync", cmd, ack);
      stm_errors_++;
      for (int k = 0; k < 24; k++) xfer_(stm::SYNC);
      continue;
    }
    if (rx == nullptr || rx_len == 0) return true;
    for (size_t i = 0; i < rx_len; i++) rx[i] = xfer_(stm::SYNC);
    if (stm::response_ok(rx, rx_len)) return true;
    ESP_LOGW(TAG, "cmd %u: bad response checksum", cmd);
    stm_errors_++;
  }
  return false;
}

// Once, as soon as the WiFi link is up: how long that took and how strong it is. The values are cheap and tell a lot about a
// battery unit that nobody watches (a slow connect eats the done_delay window).
void ShellyHTGen1::report_wifi_() {
#ifdef USE_WIFI
  if (wifi_reported_ || wifi::global_wifi_component == nullptr || !wifi::global_wifi_component->is_connected()) return;
  wifi_reported_ = true;
  float secs = (millis() - boot_ms_) / 1000.0f;
  int rssi = wifi::global_wifi_component->wifi_rssi();
  ESP_LOGI(TAG, "WiFi up after %.1f s, %d dBm", secs, rssi);
  if (wifi_connect_time_ != nullptr) wifi_connect_time_->publish_state(secs);
  if (wifi_signal_ != nullptr) wifi_signal_->publish_state(rssi);
#endif
}

void ShellyHTGen1::loop() {
  report_wifi_();
  session_->step(millis());
}

void ShellyHTGen1::close_connections() {
  // Same as the deep_sleep component does before it sleeps: run the shutdown hooks and tear the components down, so the API sends a
  // DisconnectRequest to Home Assistant. HA then treats the disconnect as expected and (with the `deep_sleep:` flag in the config)
  // keeps the last values instead of marking the entities unavailable. The STM cuts the power right after.
  App.run_safe_shutdown_hooks();
  App.teardown_components(1500);
}

bool ShellyHTGen1::receiver_ready() {
#ifdef USE_API
  // wifi_reported_: the WiFi diagnostics are published, so they are part of the states the client gets.
  return wifi_reported_ && api::global_api_server != nullptr && api::global_api_server->is_connected_with_state_subscription();
#else
  return false;
#endif
}

void ShellyHTGen1::log(::ht_session::Level l, const char *msg) {
  switch (l) {
    case ::ht_session::Level::INFO: ESP_LOGI(TAG, "%s", msg); break;
    case ::ht_session::Level::WARN: ESP_LOGW(TAG, "%s", msg); break;
    case ::ht_session::Level::ERROR: ESP_LOGE(TAG, "%s", msg); break;
  }
}

void ShellyHTGen1::publish_(const stm::Status &s) {
  ESP_LOGI(TAG, "flags 0x%02x wake 0x%02x %.3f C %.1f %%RH batt %.2f V (%u)", s.flags, s.wake, s.temperature_c,
           s.humidity, s.battery_v, s.battery_raw);
  if (temperature_ != nullptr && s.temperature_valid) temperature_->publish_state(s.temperature_c);
  if (humidity_ != nullptr && s.humidity_valid) humidity_->publish_state(s.humidity);
  if (battery_voltage_ != nullptr) battery_voltage_->publish_state(s.battery_v);
  if (battery_level_ != nullptr) battery_level_->publish_state(s.battery_percent);
  if (stm_errors_sensor_ != nullptr) stm_errors_sensor_->publish_state(stm_errors_);
  // Flag 0x40 is latched by the STM until the next power-up (seen 2026-11-17: it stayed set on a periodic wake after a clean
  // button session), so it cannot say "pressed now". The wake reason can: the press is what woke the ESP.
  if (button_ != nullptr) button_->publish_state((s.wake & stm::WAKE_BUTTON) != 0);
  if (wake_reason_ != nullptr) {
    const char *r = "unknown";
    if (s.wake & stm::WAKE_BUTTON) r = "button";
    else if (s.wake & stm::WAKE_SENSOR) r = "sensor";
    else if (s.wake & stm::WAKE_PERIODIC) r = "periodic";
    else if (s.wake & stm::WAKE_POWERUP) r = "powerup";
    wake_reason_->publish_state(r);
  }
}

void ShellyHTGen1::dump_config() {
  ESP_LOGCONFIG(TAG, "Shelly Gen1 battery device (STM link), layout: %s",
                device_ == stm::Device::FLOOD ? "flood (untested)" : "ht");
  LOG_PIN("  MISO: ", miso_);
  LOG_PIN("  MOSI: ", mosi_);
  LOG_PIN("  CLK: ", clk_);
  LOG_PIN("  CS: ", cs_);
  ESP_LOGCONFIG(TAG, "  Wake interval: %u s (STM value %u, 1 STM unit = %.1f s), keep awake: %u s, send done: %s", (unsigned) period_s_, wake_value_(),
                stm_minute_s_, keep_awake_, YESNO(send_done_));
  ESP_LOGCONFIG(TAG, "  Done delay: %u ms, done when sent: %s (min awake %u ms)", (unsigned) done_delay_, YESNO(done_when_sent_),
                (unsigned) min_awake_);
  LOG_SENSOR("  ", "Temperature", temperature_);
  LOG_SENSOR("  ", "Humidity", humidity_);
}

}  // namespace shelly_ht_gen1
}  // namespace esphome
