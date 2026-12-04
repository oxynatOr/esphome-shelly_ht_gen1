// Host test for stm_protocol.h. Build: g++ -std=c++17 -Wall -I../components/shelly_ht_gen1 test_stm_protocol.cpp
#include <cassert>
#include <cstdio>
#include <cstring>

#include "stm_protocol.h"

using namespace ht_stm;

int main() {
  // request without payload: cmd 1 -> checksum 1 ^ 0 ^ 0xFF = 0xFE
  auto f = build_request(CMD_STATUS, nullptr, 0);
  assert((f == std::vector<uint8_t>{0x99, 0x01, 0x00, 0xFE}));

  // cmd 4, keep awake 0x0168: checksum = 4 ^ 2 ^ 0xFF ^ 0x01 ^ 0x68
  uint8_t ka[2] = {0x01, 0x68};
  f = build_request(CMD_KEEP_AWAKE, ka, 2);
  assert(f.size() == 6 && f[5] == (4 ^ 2 ^ 0xFF ^ 0x01 ^ 0x68));

  // status frame: flags 0x04, b1 0, wake 0x10, battery raw 1000, 22.5 C (180), 55.0 %RH (110)
  uint8_t raw[12] = {0x04, 0x00, 0x10, 0x03, 0xE8, 0x00, 0x00, 0x00, 0xB4, 0x00, 0x6E, 0};
  raw[11] = response_checksum(raw, 11);
  Status s;
  assert(decode_status(raw, s));
  assert(s.flags == FLAG_ALERT && s.wake == WAKE_PERIODIC);
  assert(s.temperature_c == 22.5f && s.humidity == 55.0f);
  assert(s.battery_raw == 1000 && s.battery_percent == 100);  // 2.93 V
  assert(s.temperature_valid);

  // bad checksum is refused
  raw[11] ^= 1;
  assert(!decode_status(raw, s));
  raw[11] ^= 1;

  // negative temperature: -5.0 C = -40 -> 0xFFFFFFD8
  raw[5] = 0xFF; raw[6] = 0xFF; raw[7] = 0xFF; raw[8] = 0xD8;
  raw[11] = response_checksum(raw, 11);
  assert(decode_status(raw, s) && s.temperature_c == -5.0f);

  // humidity clamp: 250 raw -> 100 %
  raw[9] = 0x00; raw[10] = 0xFA;
  raw[11] = response_checksum(raw, 11);
  assert(decode_status(raw, s) && s.humidity == 100.0f);

  // battery percent: 2.8 V -> (0.15 / 0.3) = 50 %  (raw = 2.8 * 1024 / 3 = 955.7 -> 956 gives 2.80078 V)
  raw[3] = 0x03; raw[4] = 0xBC;
  raw[11] = response_checksum(raw, 11);
  assert(decode_status(raw, s) && s.battery_percent == 50);

  // version answer 0x0000003A + checksum
  uint8_t ver[5] = {0, 0, 0, 0x3A, 0};
  ver[4] = response_checksum(ver, 4);
  assert(response_ok(ver, 5) && be32(ver) == EXPECTED_VERSION);

  // params: HT = temp_thr, hum_thr, period (value 69 = 0x0045); FLOOD = temp_thr, period, rain_sensor
  uint8_t pr[5];
  build_params(Device::HT, 0, 0, 69, pr);
  assert(pr[0] == 0 && pr[1] == 0 && pr[2] == 0 && pr[3] == 0 && pr[4] == 69);
  build_params(Device::HT, 0x0108, 50, 0x0123, pr);
  assert(pr[0] == 0x01 && pr[1] == 0x08 && pr[2] == 50 && pr[3] == 0x01 && pr[4] == 0x23);
  build_params(Device::FLOOD, 0x0108, 1, 0x0123, pr);
  assert(pr[0] == 0x01 && pr[1] == 0x08 && pr[2] == 0x01 && pr[3] == 0x23 && pr[4] == 1);

  // FLOOD status: 10 payload bytes + checksum, no humidity; same fields up to the temperature
  assert(status_payload_len(Device::HT) == 11 && status_payload_len(Device::FLOOD) == 10);
  uint8_t fr[11] = {0x00, 0x00, 0x10, 0x03, 0xE8, 0x00, 0x00, 0x00, 0xB4, 0};
  fr[10] = response_checksum(fr, 10);
  Status fs;
  assert(decode_status(fr, fs, Device::FLOOD));
  assert(fs.wake == WAKE_PERIODIC && fs.temperature_c == 22.5f && !fs.humidity_valid && fs.hum_raw == 0);
  fr[10] ^= 1;
  assert(!decode_status(fr, fs, Device::FLOOD));

  puts("ok");
  return 0;
}
