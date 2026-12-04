// Host test for session.h (the wake sequence). Build: g++ -std=c++17 -Wall -I../components/shelly_ht_gen1 test_session.cpp
// A fake STM answers the commands; the test runs the state machine with a simulated clock and checks the command order and timing.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "session.h"

using namespace ht_session;
namespace stm = ht_stm;

struct Call {
  uint8_t cmd;
  std::vector<uint8_t> tx;
  uint32_t at;  // simulated time of the call
};

struct FakeLink : Link {
  uint32_t now{0};
  std::vector<Call> calls;
  std::vector<std::string> logs;
  std::vector<uint32_t> delays;
  std::vector<uint32_t> published_at, closed_at;
  int version_fail{0};   // number of cmd 5 calls that fail first
  int status_fail{0};    // number of cmd 1 calls that fail first
  int keep_awake_echo_wrong{0};
  // the receiver is there in [ready_from, ready_to) and from again_from on
  uint32_t ready_from{0xFFFFFFFFu}, ready_to{0xFFFFFFFFu}, again_from{0xFFFFFFFFu};
  uint8_t wake{stm::WAKE_PERIODIC};
  uint8_t flags{0};
  stm::Device device{stm::Device::HT};
  stm::Status last{};

  bool transact(uint8_t cmd, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t) override {
    calls.push_back({cmd, std::vector<uint8_t>(tx, tx + tx_len), now});
    if (cmd == stm::CMD_VERSION) {
      if (version_fail > 0) { version_fail--; return false; }
      uint8_t p[5] = {0, 0, 0, 0x34, 0};
      p[4] = stm::response_checksum(p, 4);
      memcpy(rx, p, 5);
    } else if (cmd == stm::CMD_STATUS) {
      if (status_fail > 0) { status_fail--; return false; }
      // flags, b1, wake, battery 1109, temp 25.875 C = 207, humidity 38.5 = 77 (HT only)
      uint8_t raw[12] = {flags, 0, wake, 0x04, 0x55, 0, 0, 0, 207, 0, 77, 0};
      size_t n = stm::status_payload_len(device);
      raw[n] = stm::response_checksum(raw, n);
      memcpy(rx, raw, n + 1);
    } else if (cmd == stm::CMD_KEEP_AWAKE && rx != nullptr) {
      uint16_t v = static_cast<uint16_t>(tx[0] << 8 | tx[1]);
      if (keep_awake_echo_wrong > 0) { keep_awake_echo_wrong--; v ^= 1; }
      uint8_t p[3] = {static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 0};
      p[2] = stm::response_checksum(p, 2);
      memcpy(rx, p, 3);
    }
    return true;
  }
  void delay_ms(uint32_t ms) override { delays.push_back(ms); }
  void publish(const stm::Status &s) override { published_at.push_back(now); last = s; }
  void close_connections() override { closed_at.push_back(now); }
  bool receiver_ready() override { return (now >= ready_from && now < ready_to) || now >= again_from; }
  void log(Level, const char *msg) override { logs.emplace_back(msg); }

  int count(uint8_t cmd) const { int n = 0; for (auto &c : calls) n += c.cmd == cmd; return n; }
  bool logged(const char *part) const { for (auto &l : logs) if (l.find(part) != std::string::npos) return true; return false; }
};

// Runs the session in 10 ms steps until `until` (ms) or until it is idle.
static void run(Session &s, FakeLink &l, uint32_t until) {
  for (; l.now <= until && s.state() != Session::State::IDLE; l.now += 10) s.step(l.now);
}

static Config battery() {
  Config c;
  c.send_done = true;
  c.stock_shutdown = true;
  c.shutdown_flags = 4;
  c.done_delay_ms = 30000;
  c.period_s = 3600;
  c.button_keep_awake = 900;
  return c;
}

int main() {
  // wake_value: 1 h at 52.5 s per unit is 69, rounding, bounds
  assert(wake_value(3600, 52.5f) == 69);
  assert(wake_value(0, 52.5f) == 0);
  assert(wake_value(1, 52.5f) == 1);       // never below 1 when a period is wanted
  assert(wake_value(120, 52.5f) == 2);
  assert(wake_value(630, 52.5f) == 12);
  assert(wake_value(20 * 3600, 1.0f) <= 65535);
  // the button session ends before the STM cuts the power at ~88 %
  assert(button_session_ms(900) == 720000u);
  assert(button_session_ms(900) < 900u * 880u);

  // 1. periodic wake, stock shutdown: command order and timing
  {
    FakeLink l;
    Session s(l, battery());
    s.start(0);
    run(s, l, 60000);
    assert(s.state() == Session::State::IDLE);
    // nothing before 500 ms
    assert(l.calls.front().cmd == stm::CMD_VERSION && l.calls.front().at >= 500);
    std::vector<uint8_t> order;
    for (auto &c : l.calls) order.push_back(c.cmd);
    // version, params (period 0 in stock mode), status, cmd 6 right after the status, then at the end the shutdown sequence
    std::vector<uint8_t> want = {stm::CMD_VERSION, stm::CMD_PARAMS, stm::CMD_STATUS, stm::CMD_DONE,
                                 stm::CMD_PARAMS, stm::CMD_STATE, stm::CMD_STATE, stm::CMD_KEEP_AWAKE};
    assert(order == want);
    // first cmd 3: period 0 (HT: temp u16 0, hum u8 0, period u16 0)
    assert((l.calls[1].tx == std::vector<uint8_t>{0, 0, 0, 0, 0}));
    // the shutdown cmd 3 carries the real value 69 = 0x0045
    assert((l.calls[4].tx == std::vector<uint8_t>{0, 0, 0, 0, 69}));
    // cmd 2 pair with the flag byte 4: {1, 1|4} then {0, 4}, 100 ms in between; cmd 4 with 0 s
    assert((l.calls[5].tx == std::vector<uint8_t>{1, 5}));
    assert((l.calls[6].tx == std::vector<uint8_t>{0, 4}));
    assert((l.calls[7].tx == std::vector<uint8_t>{0, 0}));
    assert(l.delays.size() == 1 && l.delays[0] == 100);
    // values are published once, the connections are closed once, and not before done_delay (30 s) after the publish
    assert(l.published_at.size() == 1 && l.closed_at.size() == 1);
    assert(l.closed_at[0] - l.published_at[0] >= 30000 && l.closed_at[0] - l.published_at[0] < 30100);
    // the shutdown commands come after the connections are closed
    assert(l.calls[4].at >= l.closed_at[0]);
    assert(l.logged("closing connections before the shutdown"));
    assert(l.logged("wanted 3600 s = STM value 69"));
    assert(l.logged("expects 0x3a"));  // the unit reports 0x34
    assert(l.last.wake == stm::WAKE_PERIODIC && l.last.temperature_c == 25.875f);
  }

  // 2. button wake: stays awake, ends itself at 80 % (720 s) with the normal sequence
  {
    FakeLink l;
    l.wake = stm::WAKE_BUTTON;
    l.flags = 0x42;
    Session s(l, battery());
    s.start(0);
    run(s, l, 600000);
    assert(s.state() == Session::State::BUTTON_WAIT);
    assert(l.closed_at.empty());
    // cmd 4 with 900 s = 0x0384 was sent after the status, and nothing else yet (no shutdown sequence)
    assert(l.count(stm::CMD_STATE) == 0);
    bool ka = false;
    for (auto &c : l.calls) if (c.cmd == stm::CMD_KEEP_AWAKE && c.tx == std::vector<uint8_t>{0x03, 0x84}) ka = true;
    assert(ka);
    assert(l.logged("staying awake for 900 s") && l.logged("regular shutdown after 720 s"));
    run(s, l, 800000);
    assert(s.state() == Session::State::IDLE);
    assert(l.closed_at.size() == 1);
    uint32_t pub = l.published_at[0];
    assert(l.closed_at[0] - pub >= 720000 && l.closed_at[0] - pub < 720100);
    // the same sequence as after a periodic wake: cmd 3 with 69, cmd 2 pair, cmd 4 = 0
    assert(l.count(stm::CMD_STATE) == 2);
    assert(l.calls.back().cmd == stm::CMD_KEEP_AWAKE && l.calls.back().tx == std::vector<uint8_t>({0, 0}));
  }

  // 3. button wake with send_done false: stays awake, no shutdown at all
  {
    FakeLink l;
    l.wake = stm::WAKE_BUTTON;
    Config c = battery();
    c.send_done = false;
    Session s(l, c);
    s.start(0);
    run(s, l, 100000);
    assert(s.state() == Session::State::IDLE);
    assert(l.closed_at.empty() && l.count(stm::CMD_STATE) == 0);
  }

  // 4. button wake, button_keep_awake 0: handled like a normal wake (done after done_delay)
  {
    FakeLink l;
    l.wake = stm::WAKE_BUTTON;
    Config c = battery();
    c.button_keep_awake = 0;
    Session s(l, c);
    s.start(0);
    run(s, l, 60000);
    assert(s.state() == Session::State::IDLE && l.closed_at.size() == 1);
    assert(l.closed_at[0] - l.published_at[0] < 30100);
  }

  // 5. other wake reasons are not a button session
  for (uint8_t w : {uint8_t(stm::WAKE_SENSOR), uint8_t(stm::WAKE_POWERUP)}) {
    FakeLink l;
    l.wake = w;
    Session s(l, battery());
    s.start(0);
    run(s, l, 60000);
    assert(s.state() == Session::State::IDLE && l.closed_at.size() == 1 && l.closed_at[0] < 31000);
  }

  // 6. the STM does not answer the version request: 6 tries, then the normal wait and the shutdown (the battery is protected)
  {
    FakeLink l;
    l.version_fail = 100;
    Session s(l, battery());
    s.start(0);
    run(s, l, 120000);
    assert(s.state() == Session::State::IDLE);
    assert(l.count(stm::CMD_VERSION) == 6);
    assert(l.count(stm::CMD_STATUS) == 0 && l.published_at.empty());
    assert(l.logged("did not answer the version request"));
    assert(l.closed_at.size() == 1);
    assert(l.count(stm::CMD_STATE) == 2);  // still the shutdown sequence
  }

  // 7. the version request works on the 4th try
  {
    FakeLink l;
    l.version_fail = 3;
    Session s(l, battery());
    s.start(0);
    run(s, l, 60000);
    assert(l.count(stm::CMD_VERSION) == 4 && l.published_at.size() == 1);
  }

  // 8. the status read fails 9 times: error, shutdown after done_delay, nothing published
  {
    FakeLink l;
    l.status_fail = 100;
    Session s(l, battery());
    s.start(0);
    run(s, l, 120000);
    assert(s.state() == Session::State::IDLE);
    assert(l.count(stm::CMD_STATUS) == 9 && l.published_at.empty());
    assert(l.logged("status read failed"));
    assert(l.closed_at.size() == 1 && l.count(stm::CMD_DONE) == 0);  // no cmd 6 without a status
  }

  // 9. send_done false: values published, nothing is shut down
  {
    FakeLink l;
    Config c = battery();
    c.send_done = false;
    Session s(l, c);
    s.start(0);
    run(s, l, 120000);
    assert(s.state() == Session::State::IDLE && l.published_at.size() == 1);
    assert(l.closed_at.empty() && l.count(stm::CMD_STATE) == 0 && l.count(stm::CMD_DONE) == 1);  // only the cmd 6 after the status
  }

  // 10. plain mode (no stock sequence): the params carry the real period at the start, the end is a lone cmd 6
  {
    FakeLink l;
    Config c = battery();
    c.stock_shutdown = false;
    c.hum_thr = 5;
    Session s(l, c);
    s.start(0);
    run(s, l, 60000);
    assert((l.calls[1].tx == std::vector<uint8_t>{0, 0, 5, 0, 69}));
    assert(l.count(stm::CMD_STATE) == 0 && l.count(stm::CMD_DONE) == 1);
    assert(l.calls.back().cmd == stm::CMD_DONE && l.closed_at.size() == 1);
    assert(l.logged("telling the STM we are done"));
  }

  // 11. keep_awake from the config: requested before the status, a wrong echo is only a warning
  {
    FakeLink l;
    Config c = battery();
    c.keep_awake = 300;
    Session s(l, c);
    s.start(0);
    run(s, l, 60000);
    assert(l.calls[2].cmd == stm::CMD_KEEP_AWAKE && l.calls[2].tx == std::vector<uint8_t>({0x01, 0x2C}));
    assert(l.logged("keep awake for 300 s"));
    FakeLink m;
    m.keep_awake_echo_wrong = 1;
    Session t(m, c);
    t.start(0);
    run(t, m, 60000);
    assert(m.logged("keep awake not confirmed") && m.published_at.size() == 1);
  }

  // 12. Flood layout: a 10 byte status, params in the Flood order, no humidity
  {
    FakeLink l;
    l.device = stm::Device::FLOOD;
    Config c = battery();
    c.device = stm::Device::FLOOD;
    Session s(l, c);
    s.start(0);
    run(s, l, 60000);
    assert(s.state() == Session::State::IDLE && l.published_at.size() == 1);
    assert(!l.last.humidity_valid);
    assert((l.calls[4].tx == std::vector<uint8_t>{0, 0, 0, 69, 0}));  // shutdown cmd 3: temp u16, period u16, rain_sensor u8
  }

  // 13. a clock that wraps (49 days) does not break the waits
  {
    FakeLink l;
    l.now = 0xFFFFFF00u;
    Session s(l, battery());
    s.start(l.now);
    for (int i = 0; i < 8000 && s.state() != Session::State::IDLE; i++, l.now += 10) s.step(l.now);
    assert(s.state() == Session::State::IDLE && l.closed_at.size() == 1);
    assert(l.closed_at[0] - l.published_at[0] >= 30000);
  }

  // 14. done_when_sent: 2 s after the receiver shows up, with the normal shutdown sequence
  Config early = battery();
  early.done_when_sent = true;
  {
    FakeLink l;
    l.ready_from = 10000;
    Session s(l, early);
    s.start(0);
    run(s, l, 60000);
    assert(s.state() == Session::State::IDLE && l.closed_at.size() == 1);
    assert(l.closed_at[0] >= 12000 && l.closed_at[0] < 12100);
    assert(l.count(stm::CMD_STATE) == 2 && l.logged("values delivered"));
  }
  // 15. a receiver that is there at once: not before min_awake (6 s)
  {
    FakeLink l;
    l.ready_from = 0;
    Session s(l, early);
    s.start(0);
    run(s, l, 60000);
    assert(l.closed_at.size() == 1 && l.closed_at[0] >= 6000 && l.closed_at[0] < 6100);
  }
  // 16. the receiver drops before the settle time is over: the 2 s start again
  {
    FakeLink l;
    l.ready_from = 10000;
    l.ready_to = 11000;
    l.again_from = 15000;
    Session s(l, early);
    s.start(0);
    run(s, l, 60000);
    assert(l.closed_at.size() == 1 && l.closed_at[0] >= 17000 && l.closed_at[0] < 17100);
  }
  // 17. no receiver, option off, or a failed status read: done_delay as before
  {
    FakeLink l;
    Session s(l, early);
    s.start(0);
    run(s, l, 60000);
    assert(l.closed_at.size() == 1 && l.closed_at[0] - l.published_at[0] >= 30000 && !l.logged("values delivered"));
    FakeLink m;
    m.ready_from = 0;
    Session t(m, battery());
    t.start(0);
    run(t, m, 60000);
    assert(m.closed_at.size() == 1 && m.closed_at[0] >= 30000);
    FakeLink n;
    n.ready_from = 0;
    n.status_fail = 100;
    Session u(n, early);
    u.start(0);
    run(u, n, 120000);
    assert(n.closed_at.size() == 1 && n.closed_at[0] >= 30000 && !n.logged("values delivered"));
  }
  // 18. a button session is not shortened, and with send_done false nothing is shut down
  {
    FakeLink l;
    l.wake = stm::WAKE_BUTTON;
    l.ready_from = 0;
    Session s(l, early);
    s.start(0);
    run(s, l, 600000);
    assert(s.state() == Session::State::BUTTON_WAIT && l.closed_at.empty());
    FakeLink m;
    m.ready_from = 0;
    Config c = early;
    c.send_done = false;
    Session t(m, c);
    t.start(0);
    run(t, m, 60000);
    assert(t.state() == Session::State::IDLE && m.closed_at.empty());
  }

  puts("session tests ok");
  return 0;
}
