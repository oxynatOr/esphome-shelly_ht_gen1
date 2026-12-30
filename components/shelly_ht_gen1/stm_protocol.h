// Frame layer for the ESP8266 <-> STM link of the Shelly Gen1 battery devices, pure C++ without ESPHome or Arduino
// so it can be tested on a host. See docs/stm-protocol.md. Tested on a device: H&T (SHHT-1) only.
// The frame layer and commands 2, 4, 6, 7 are shared (the same in the H&T and Flood stock apps); the payload of cmd 1 (status)
// and cmd 3 (params) is per device, see `Device` below.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ht_stm {

constexpr uint8_t SYNC = 0xAA;   // dummy byte, also what the master clocks to read
constexpr uint8_t START = 0x99;
constexpr uint8_t ACK = 0x79;
constexpr uint8_t NACK = 0x1F;

enum Cmd : uint8_t {
  CMD_STATUS = 1,      // rx 11 bytes
  CMD_STATE = 2,       // tx 2 bytes, meaning not decoded
  CMD_PARAMS = 3,      // tx 5 bytes: temp_thr u16, hum_thr u8, period u16 (big endian)
  CMD_KEEP_AWAKE = 4,  // tx u16 seconds, rx the same u16
  CMD_VERSION = 5,     // rx u32, stock wants 0x3A
  CMD_DONE = 6,        // no payload, no answer
  CMD_RTCREG = 7,      // tx reg|0x80 (write) + u32, rx u32
};

constexpr uint32_t EXPECTED_VERSION = 0x3A;

// Devices with a known payload layout. HT: verified on a real unit. FLOOD: layout taken from the stock app only, never run on a device.
enum class Device : uint8_t { HT, FLOOD };

// Payload bytes of the cmd 1 answer, without the checksum byte.
inline size_t status_payload_len(Device d) { return d == Device::FLOOD ? 10 : 11; }

// Request checksum: cmd ^ len ^ 0xFF ^ payload...
inline uint8_t request_checksum(uint8_t cmd, const uint8_t *payload, size_t len) {
  uint8_t c = cmd ^ static_cast<uint8_t>(len) ^ 0xFF;
  for (size_t i = 0; i < len; i++) c ^= payload[i];
  return c;
}

// Response checksum: payload... ^ 0xFF (cmd and len are NOT part of it)
inline uint8_t response_checksum(const uint8_t *payload, size_t len) {
  uint8_t c = 0xFF;
  for (size_t i = 0; i < len; i++) c ^= payload[i];
  return c;
}

// Bytes the master sends after the 0xAA dummy: START, cmd, len, payload, checksum (pauses are the caller's job).
inline std::vector<uint8_t> build_request(uint8_t cmd, const uint8_t *payload, size_t len) {
  std::vector<uint8_t> f;
  f.push_back(START);
  f.push_back(cmd);
  f.push_back(static_cast<uint8_t>(len));
  for (size_t i = 0; i < len; i++) f.push_back(payload[i]);
  f.push_back(request_checksum(cmd, payload, len));
  return f;
}

// `raw` is payload + checksum byte, as read from the wire.
inline bool response_ok(const uint8_t *raw, size_t total) {
  return total >= 2 && response_checksum(raw, total - 1) == raw[total - 1];
}

inline uint16_t be16(const uint8_t *p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
inline uint32_t be32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

// cmd 3 payload, always 5 bytes, big endian. HT: temp_thr u16, hum_thr u8, period u16. FLOOD: temp_thr u16, period u16, rain_sensor u8.
// `extra` is the humidity threshold (HT) or the rain_sensor setting (FLOOD). `period` is in STM units (see the timing notes).
inline void build_params(Device d, uint16_t temp_thr, uint8_t extra, uint16_t period, uint8_t out[5]) {
  out[0] = static_cast<uint8_t>(temp_thr >> 8);
  out[1] = static_cast<uint8_t>(temp_thr);
  if (d == Device::FLOOD) {
    out[2] = static_cast<uint8_t>(period >> 8);
    out[3] = static_cast<uint8_t>(period);
    out[4] = extra;
  } else {
    out[2] = extra;
    out[3] = static_cast<uint8_t>(period >> 8);
    out[4] = static_cast<uint8_t>(period);
  }
}

enum Flags : uint8_t { FLAG_ALERT = 0x04, FLAG_RESET_AP = 0x10, FLAG_FACTORY_RESET = 0x20, FLAG_BUTTON = 0x40 };
enum Wake : uint8_t { WAKE_BUTTON = 0x01, WAKE_SENSOR = 0x08, WAKE_PERIODIC = 0x10, WAKE_POWERUP = 0x20 };

struct Status {
  uint8_t flags;
  uint8_t unknown1;
  uint8_t wake;
  uint16_t battery_raw;
  int32_t temp_raw;   // 1/8 degC, signed (checked down to -16.4 degC)
  uint16_t hum_raw;   // 0.5 %RH, the stock clamps to 200 (0 on devices without humidity)
  bool humidity_valid;  // false on FLOOD
  float temperature_c;
  float humidity;
  float battery_v;
  uint8_t battery_percent;
  bool temperature_valid;  // stock: -40..125 degC else "unreal temperature"
};

// `raw` = payload + checksum byte (HT: 12 bytes, FLOOD: 11). Returns false on a bad checksum.
inline bool decode_status(const uint8_t *raw, Status &s, Device d = Device::HT) {
  if (!response_ok(raw, status_payload_len(d) + 1)) return false;
  s.flags = raw[0];
  s.unknown1 = raw[1];
  s.wake = raw[2];
  s.battery_raw = be16(raw + 3);
  s.temp_raw = static_cast<int32_t>(be32(raw + 5));
  s.humidity_valid = d != Device::FLOOD;
  s.hum_raw = s.humidity_valid ? be16(raw + 9) : 0;
  s.temperature_c = s.temp_raw * 0.125f;
  uint16_t h = s.hum_raw > 200 ? 200 : s.hum_raw;
  s.humidity = h * 0.5f;
  s.battery_v = s.battery_raw * 3.0f / 1024.0f;
  if (s.battery_v >= 2.9f)
    s.battery_percent = 100;
  else if (s.battery_v > 2.65f)
    s.battery_percent = static_cast<uint8_t>((s.battery_v - 2.65f) * 100.0f / 0.3f);
  else
    s.battery_percent = 0;
  s.temperature_valid = s.temperature_c >= -40.0f && s.temperature_c <= 125.0f;
  return true;
}

}  // namespace ht_stm
