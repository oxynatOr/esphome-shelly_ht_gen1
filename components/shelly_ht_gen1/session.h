// The wake session of the Shelly Gen1 battery devices (H&T, Flood) as a state machine, pure C++ without ESPHome or Arduino so it
// can be tested on a host (tests/test_session.cpp). The component only supplies the Link (SPI transfers, time-consuming calls,
// publishing) and calls step() once per loop() pass. Behaviour and log texts are those of the version that ran on the H&T.
#pragma once
#include <cstdint>
#include <cstdio>

#include "stm_protocol.h"

namespace ht_session {

enum class Level : uint8_t { INFO, WARN, ERROR };

// What the session needs from the outside.
struct Link {
  virtual ~Link() = default;
  // One STM command with retries. rx_len counts the checksum byte. False if all attempts failed.
  virtual bool transact(uint8_t cmd, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len) = 0;
  virtual void delay_ms(uint32_t ms) = 0;
  virtual void publish(const ht_stm::Status &s) = 0;
  // Run the shutdown hooks and tear the components down, so the API sends a DisconnectRequest to Home Assistant.
  virtual void close_connections() = 0;
  // True while a receiver of the values is there (an API client that subscribed to the states). Only used with done_when_sent.
  virtual bool receiver_ready() { return false; }
  virtual void log(Level l, const char *msg) = 0;
};

struct Config {
  ht_stm::Device device{ht_stm::Device::HT};
  uint32_t period_s{3600};         // wanted real wake interval
  float stm_minute_s{52.5f};       // real seconds of one STM period unit
  uint16_t temp_thr{0};
  uint8_t hum_thr{0};
  uint16_t keep_awake{0};          // 0 = do not request
  uint16_t button_keep_awake{0};   // only after a button wake, 0 = off
  uint32_t done_delay_ms{15000};
  // Shut down as soon as the receiver has had the values, done_delay stays the upper limit. Needs send_done.
  bool done_when_sent{false};
  uint32_t sent_settle_ms{2000};  // the receiver must be there this long, so the initial states are on the wire
  uint32_t min_awake_ms{6000};    // counted from start(); must be longer than gen1_ota confirm_after
  bool send_done{true};
  bool stock_shutdown{false};
  uint8_t shutdown_flags{0};
};

// The value for cmd 3 (the STM's period unit): the wanted time rounded to a whole unit, 0 = no periodic wake, at least 1.
inline uint16_t wake_value(uint32_t period_s, float stm_minute_s) {
  if (period_s == 0) return 0;
  float v = period_s / (stm_minute_s > 1.0f ? stm_minute_s : 36.0f);
  uint32_t r = static_cast<uint32_t>(v + 0.5f);
  return static_cast<uint16_t>(r < 1 ? 1 : (r > 65535 ? 65535 : r));
}

// The STM keeps the ESP for about 88 % of a keep-awake request and then cuts the power itself, without arming its periodic
// timer. A button session is therefore ended by the ESP at 80 % of the request.
inline uint32_t button_session_ms(uint16_t button_keep_awake) { return static_cast<uint32_t>(button_keep_awake) * 800u; }

class Session {
 public:
  enum class State : uint8_t { VERSION, PARAMS, KEEP_AWAKE, READ, PUBLISH, BUTTON_WAIT, DONE_WAIT, DONE, IDLE };

  Session(Link &link, const Config &cfg) : link_(link), cfg_(cfg) {}

  void start(uint32_t now) { t0_ = start_ = now; }
  State state() const { return state_; }
  const ht_stm::Status &status() const { return status_; }

  // One step per loop() pass so WiFi and the API are never starved by the bit-banged transfers.
  void step(uint32_t now) {
    namespace stm = ht_stm;
    uint8_t buf[12];
    char msg[200];
    switch (state_) {
      case State::VERSION:
        if (now - t0_ < 500) return;  // the stock waits 500 ms after enabling the link
        if (link_.transact(stm::CMD_VERSION, nullptr, 0, buf, 5)) {
          // The stock 1.14.0 wants 0x3A and flashes the STM otherwise. An older unit (stock 1.11.0) may report another value: that
          // is only a warning here, the link works as long as the STM answers. Read-only, nothing is flashed.
          uint32_t ver = stm::be32(buf);
          if (ver == stm::EXPECTED_VERSION) {
            snprintf(msg, sizeof msg, "STM version 0x%08x", (unsigned) ver);
            link_.log(Level::INFO, msg);
          } else {
            snprintf(msg, sizeof msg, "STM version 0x%08x, stock 1.14.0 expects 0x%02x: continuing", (unsigned) ver,
                     (unsigned) stm::EXPECTED_VERSION);
            link_.log(Level::WARN, msg);
          }
          tries_ = 0;
          state_ = State::PARAMS;
        } else if (++tries_ >= 6) {
          // Still go through the normal "done" wait: a dead link must not keep the ESP (and the battery) running for ever.
          link_.log(Level::ERROR, "STM did not answer the version request, giving up (shutdown follows after done_delay if send_done)");
          t0_ = now;
          state_ = State::DONE_WAIT;
        } else {
          t0_ = now;
        }
        break;
      case State::PARAMS: {
        // Stock mode: like the stock's boot-time cmd 3 ("temp threshold 8, period 0"); the real wake interval follows at shutdown.
        uint16_t per = cfg_.stock_shutdown ? 0 : wake_value(cfg_.period_s, cfg_.stm_minute_s);
        uint8_t p[5];
        stm::build_params(cfg_.device, cfg_.temp_thr, cfg_.hum_thr, per, p);
        if (!link_.transact(stm::CMD_PARAMS, p, 5, nullptr, 0)) link_.log(Level::WARN, "set params failed");
        state_ = cfg_.keep_awake ? State::KEEP_AWAKE : State::READ;
        break;
      }
      case State::KEEP_AWAKE: {
        uint8_t p[2] = {static_cast<uint8_t>(cfg_.keep_awake >> 8), static_cast<uint8_t>(cfg_.keep_awake)};
        if (link_.transact(stm::CMD_KEEP_AWAKE, p, 2, buf, 3) && stm::be16(buf) == cfg_.keep_awake) {
          snprintf(msg, sizeof msg, "keep awake for %u s", cfg_.keep_awake);
          link_.log(Level::INFO, msg);
        } else {
          link_.log(Level::WARN, "keep awake not confirmed");
        }
        state_ = State::READ;
        break;
      }
      case State::READ:
        if (link_.transact(stm::CMD_STATUS, nullptr, 0, buf, stm::status_payload_len(cfg_.device) + 1) &&
            stm::decode_status(buf, status_, cfg_.device)) {
          // The stock app sends cmd 6 right after every successful cmd 1. In stock shutdown mode we do the same.
          if (cfg_.stock_shutdown) link_.transact(stm::CMD_DONE, nullptr, 0, nullptr, 0);
          state_ = State::PUBLISH;
        } else if (++tries_ >= 9) {
          link_.log(Level::ERROR, "status read failed (shutdown follows after done_delay if send_done)");
          t0_ = now;
          state_ = State::DONE_WAIT;
        }
        break;
      case State::PUBLISH:
        link_.publish(status_);
        published_ = true;
        if ((status_.wake & stm::WAKE_BUTTON) && cfg_.button_keep_awake != 0) {
          // Battery mode: a button wake is the way to reach the OTA port. Stay awake for the session.
          uint8_t p[2] = {static_cast<uint8_t>(cfg_.button_keep_awake >> 8), static_cast<uint8_t>(cfg_.button_keep_awake)};
          if (link_.transact(stm::CMD_KEEP_AWAKE, p, 2, buf, 3) && stm::be16(buf) == cfg_.button_keep_awake) {
            snprintf(msg, sizeof msg, "button wake: staying awake for %u s", cfg_.button_keep_awake);
            link_.log(Level::INFO, msg);
          } else {
            link_.log(Level::WARN, "button wake: keep awake not confirmed");
          }
          // The STM cuts the power by itself after ~88 % of the requested time and then never arms its periodic timer (seen
          // 2026-11-16: no wake for 2 h). So end the session ourselves, a bit earlier, with the normal shutdown sequence (needs send_done).
          if (cfg_.send_done) {
            t0_ = now;
            button_end_ms_ = button_session_ms(cfg_.button_keep_awake);
            snprintf(msg, sizeof msg, "button wake: regular shutdown after %u s", (unsigned) (button_end_ms_ / 1000));
            link_.log(Level::INFO, msg);
            state_ = State::BUTTON_WAIT;
          } else {
            state_ = State::IDLE;
          }
          break;
        }
        t0_ = now;
        state_ = State::DONE_WAIT;
        break;
      case State::BUTTON_WAIT:
        if (now - t0_ >= button_end_ms_) state_ = State::DONE;
        break;
      case State::DONE_WAIT:
        // Give WiFi/API time to deliver the values AND gen1_ota time to confirm the boot to rBoot before the STM may cut power.
        if (now - t0_ >= cfg_.done_delay_ms) {
          state_ = cfg_.send_done ? State::DONE : State::IDLE;
          break;
        }
        // Early end: only after a good publish (never on the failure paths above) and only while the receiver stays there.
        if (!cfg_.done_when_sent || !cfg_.send_done || !published_) return;
        if (!link_.receiver_ready()) {
          ready_ = false;
        } else if (!ready_) {
          ready_ = true;
          ready_since_ = now;
        } else if (now - ready_since_ >= cfg_.sent_settle_ms && now - start_ >= cfg_.min_awake_ms) {
          snprintf(msg, sizeof msg, "values delivered: shutting down %.1f s after the start", (now - start_) / 1000.0f);
          link_.log(Level::INFO, msg);
          state_ = State::DONE;
        }
        break;
      case State::DONE:
        // Same as the deep_sleep component does before it sleeps: the API sends a DisconnectRequest to Home Assistant, which then
        // treats the disconnect as expected and (with the `deep_sleep:` flag in the config) keeps the last values.
        link_.log(Level::INFO, "closing connections before the shutdown");
        link_.close_connections();
        if (cfg_.stock_shutdown) {
          // The stock sequence ("going down", then "stes shutdown now"): cmd 3 with the wake interval,
          // cmd 2 {1, 1|flags}, 100 ms, cmd 2 {0, flags}, then cmd 4 with 0 seconds = no more keep-awake.
          uint16_t value = wake_value(cfg_.period_s, cfg_.stm_minute_s);
          snprintf(msg, sizeof msg,
                   "stock shutdown sequence: cmd 3 (wanted %u s = STM value %u), cmd 2, cmd 2, cmd 4 (0 s); the STM removes power now",
                   (unsigned) cfg_.period_s, (unsigned) value);
          link_.log(Level::INFO, msg);
          uint8_t a[2] = {1, static_cast<uint8_t>(1 | cfg_.shutdown_flags)}, b[2] = {0, cfg_.shutdown_flags}, z[2] = {0, 0}, rx[3];
          uint8_t p[5];
          stm::build_params(cfg_.device, cfg_.temp_thr, cfg_.hum_thr, value, p);
          if (!link_.transact(stm::CMD_PARAMS, p, 5, nullptr, 0)) link_.log(Level::WARN, "set wake interval failed");
          link_.transact(stm::CMD_STATE, a, 2, nullptr, 0);
          link_.delay_ms(100);
          link_.transact(stm::CMD_STATE, b, 2, nullptr, 0);
          link_.transact(stm::CMD_KEEP_AWAKE, z, 2, rx, 3);
        } else {
          link_.log(Level::INFO, "telling the STM we are done (it removes power now)");
          link_.transact(stm::CMD_DONE, nullptr, 0, nullptr, 0);  // the STM removes power after this
        }
        state_ = State::IDLE;
        break;
      case State::IDLE:
        break;
    }
  }

 private:
  Link &link_;
  Config cfg_;
  State state_{State::VERSION};
  uint8_t tries_{0};
  uint32_t t0_{0};
  uint32_t button_end_ms_{0};
  uint32_t start_{0}, ready_since_{0};
  bool ready_{false}, published_{false};
  ht_stm::Status status_{};
};

}  // namespace ht_session
