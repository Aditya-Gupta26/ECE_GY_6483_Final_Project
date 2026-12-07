// test_glue.cpp - src/main_xiao.cpp in the xiao_integrated configuration
// (SYNAPSENSE_DETECTION + SYNAPSENSE_BLE, watchdog on, recorder off), linked against
// fakes of imu_acquisition.h, the detector (motion_detector.h), Alerts.h, board.h and
// rtos::ThisThread::sleep_for. Every fake records its calls.
//
//   test_glue <scenario>      (setup()/loop() keep static state: one process per scenario)
//
// Expectations (from the task description, PART_B.md, Alerts.h and the code comments in
// main_xiao.cpp): the detector runs at most once per 1000 ms of imu_now_ms(), Alerts::update()
// on every loop pass; mapping: sensor fault -> Fault; valid + newEvent -> sendSuspectedEvent
// (score clamped to 100); valid otherwise -> setState(mapped state); full window but invalid
// -> Fault; warm-up (< a full window) -> no state report; one JSON line per detection in the
// PART_B.md format.
#include "Alerts.h"
#include "arduino_fake.h"
#include "board.h"
#include "check.h"
#include "imu_acquisition.h"
#include "motion_detector.h"

#include <climits>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

void setup();
void loop();

namespace g {
uint32_t imu_ms = 0;
uint32_t lcg = 1;
uint32_t extra_max = 0;           // random extra time per pass (scheduler, BLE, printing)
std::vector<uint32_t> sleeps;     // requested sleep lengths (ms)
long pass = 0;
// imu
uint32_t avail = imu::kWindowLen;
ImuStatus status = {};
long start_calls = 0;
struct GetCall { ImuSample *dst; uint32_t n; uint32_t at; };
std::vector<GetCall> gets;
// detector
struct DetCall { const ImuSample *p; unsigned count; uint32_t now; uint32_t imu_at_call; long pass; };
std::vector<DetCall> det;
std::deque<synapsense::Result> script;
synapsense::Result deflt = {false, synapsense::State::Monitoring, 0, true};
// alerts
struct ACall { std::string what; int arg; long pass; };
std::vector<ACall> alerts;
long updates = 0;
long loop_kicks = 0;   // board_watchdog_kick_loop() calls
// board
std::vector<std::string> board;
uint32_t wdt_timeout = 0;
}  // namespace g

// ---- fakes: imu_acquisition.h
bool imu_start(void) { g::start_calls++; g::board.push_back("imu_start"); return true; }
uint32_t imu_now_ms(void) { return g::imu_ms; }
uint32_t imu_get_latest(ImuSample *dst, uint32_t n)
{
    g::gets.push_back({dst, n, g::imu_ms});
    const uint32_t c = g::avail < n ? g::avail : n;
    for (uint32_t i = 0; i < c; i++) {
        dst[i].t_ms = g::imu_ms - 19u * (c - 1 - i);
        for (int k = 0; k < 3; k++) { dst[i].acc[k] = (int16_t)(k == 2 ? 2048 : 3); dst[i].gyro[k] = 1; }
    }
    return c;
}
ImuStatus imu_get_status(void) { return g::status; }
uint32_t imu_total_samples(void) { return 0; }

// ---- fakes: detector
namespace synapsense {
Result Detector::update(const ImuSample *samples, unsigned count, uint32_t nowMs)
{
    g::det.push_back({samples, count, nowMs, g::imu_ms, g::pass});
    Result r = g::deflt;
    if (!g::script.empty()) {
        r = g::script.front();
        g::script.pop_front();
    }
    state_ = r.state;   // (keeps the class's private members in use)
    since_ = nowMs;
    quiet_ = false;
    quietSince_ = nowMs;
    return r;
}
const char *stateName(State s)
{
    switch (s) {
        case State::Monitoring: return "Monitoring";
        case State::Candidate: return "Candidate";
        case State::Alert: return "Alert";
        case State::Cooldown: return "Cooldown";
    }
    return "?";
}
}  // namespace synapsense

// ---- fakes: Alerts.h
namespace Alerts {
void begin() { g::alerts.push_back({"begin", 0, g::pass}); g::board.push_back("Alerts::begin"); }
void update() { g::updates++; g::alerts.push_back({"update", 0, g::pass}); }
void setState(State s) { g::alerts.push_back({"setState", (int)s, g::pass}); }
bool sendSuspectedEvent(uint8_t score) { g::alerts.push_back({"sendSuspectedEvent", score, g::pass}); return true; }
bool sendTestEvent(uint8_t score) { g::alerts.push_back({"sendTestEvent", score, g::pass}); return true; }
bool isConnected() { return true; }
}  // namespace Alerts

// ---- fakes: board.h and rtos sleep
const char *board_reset_cause(void) { g::board.push_back("reset_cause"); return "power-on"; }
void board_watchdog_kick(void) { g::board.push_back("wdt_kick"); }
void board_watchdog_kick_all(void) { g::board.push_back("wdt_kick_all"); }
void board_watchdog_kick_loop(void) { g::loop_kicks++; }
void board_console_init(void) { g::board.push_back("console_init"); }
void board_watchdog_start(uint32_t t) { g::board.push_back("wdt_start"); g::wdt_timeout = t; }
void board_imu_power_on(void) {}
void board_imu_power_set(bool) {}
size_t board_console_write(const char *, size_t n) { return n; }
bool board_console_detects_connection(void) { return true; }
void board_system_reset(void) {}

namespace rtos { namespace ThisThread {
void sleep_for(Kernel::Clock::duration_u32 d)
{
    g::sleeps.push_back(d.count());
    uint32_t extra = 0;
    if (g::extra_max) {
        g::lcg = g::lcg * 1103515245u + 12345u;
        extra = (g::lcg >> 16) % (g::extra_max + 1);
    }
    g::imu_ms += d.count() + extra;
    fake::millis_now += d.count() + extra;
}
}}  // namespace rtos::ThisThread

// ---- helpers
static void boot(uint32_t imu_start_ms)
{
    g::imu_ms = imu_start_ms;
    g::status.sensor_ok = true;
    setup();
}
static void run_passes(long n)
{
    for (long i = 0; i < n; i++) { g::pass++; loop(); }
}
// Run until the detector has been called once more; returns the Alerts calls of that pass
// other than update().
static std::vector<g::ACall> next_detection()
{
    const size_t d0 = g::det.size();
    size_t a0 = g::alerts.size();
    for (int i = 0; i < 300 && g::det.size() == d0; i++) {
        a0 = g::alerts.size();
        g::pass++;
        loop();
    }
    std::vector<g::ACall> out;
    for (size_t i = a0; i < g::alerts.size(); i++)
        if (g::alerts[i].what != "update") out.push_back(g::alerts[i]);
    return out;
}
static std::string show(const std::vector<g::ACall> &v)
{
    std::string s;
    for (auto &c : v) s += c.what + "(" + std::to_string(c.arg) + ") ";
    return "[" + s + "]";
}
static std::string last_json()
{
    auto &w = fake::console_writes();
    return w.empty() ? std::string() : w.back();
}

// ---------------------------------------------------------------- scenarios
static void sc_setup()
{
    SECTION("setup order (integrated build)");
    boot(0);
    std::string order;
    for (auto &b : g::board) order += b + " ";
    // (updated 2026-12-05: every watchdog channel is fed between the slow start-up steps)
    CHECK_EQ(order, std::string("reset_cause wdt_kick_all console_init imu_start wdt_kick_all Alerts::begin "
                                "wdt_kick_all wdt_start "));
    CHECK_EQ(g::wdt_timeout, 2000u);
    CHECK_EQ(g::start_calls, 1L);
}

static void sc_cadence()
{
    boot(250);
    g::extra_max = 20;
    SECTION("Alerts::update every pass, detector at most once per 1000 ms of imu time");
    const long passes = 12000;
    run_passes(passes);
    CHECK_EQ(g::updates, passes);
    CHECK_EQ(g::loop_kicks, passes);     // the loop's watchdog channel is fed every pass
    long bad_sleep = 0;
    for (auto s : g::sleeps) bad_sleep += (s != 10);
    CHECK_EQ(bad_sleep, 0L);
    CHECK(g::det.size() > 100);
    long short_gap = 0, long_gap = 0;
    for (size_t i = 1; i < g::det.size(); i++) {
        const uint32_t dt = g::det[i].now - g::det[i - 1].now;
        if (dt < 1000) short_gap++;
        if (dt > 1000 + 10 + g::extra_max) long_gap++;
    }
    CHECK_EQ(short_gap, 0L);
    CHECK_EQ(long_gap, 0L);
    // first detection: the first pass where imu time has reached 1000 ms
    CHECK(!g::det.empty() && g::det[0].now >= 1000 && g::det[0].now < 1000 + 10 + g::extra_max);
    SECTION("each detection: now == imu_now_ms(), window from imu_get_latest(n = 208)");
    CHECK_EQ(g::gets.size(), g::det.size());
    long mism = 0;
    for (size_t i = 0; i < g::det.size() && i < g::gets.size(); i++) {
        if (g::det[i].now != g::det[i].imu_at_call) mism++;
        if (g::gets[i].n != imu::kWindowLen) mism++;
        if (g::det[i].p != g::gets[i].dst || g::det[i].p == nullptr) mism++;
        if (g::det[i].count != imu::kWindowLen) mism++;
    }
    CHECK_EQ(mism, 0L);
    SECTION("update() runs before the detection in the same pass");
    long order_bad = 0;
    for (auto &d : g::det) {
        bool seen_update = false;
        for (auto &a : g::alerts) if (a.pass == d.pass && a.what == "update") seen_update = true;
        if (!seen_update) order_bad++;
    }
    CHECK_EQ(order_bad, 0L);
    SECTION("one JSON line per detection");
    CHECK_EQ(fake::console_writes().size(), g::det.size());
}

static void sc_jump()
{
    boot(0);
    run_passes(500);
    SECTION("imu clock jumps 5 s (e.g. a blocked console): one detection, no catch-up burst");
    const size_t d0 = g::det.size();
    g::imu_ms += 5000;
    g::pass++;
    loop();
    CHECK_EQ(g::det.size(), d0 + 1);
    run_passes(99);   // ~1 s more
    CHECK(g::det.size() <= d0 + 2);
    for (size_t i = d0 + 1; i < g::det.size(); i++) CHECK(g::det[i].now - g::det[i - 1].now >= 1000u);
}

static void sc_wrap()
{
    boot(4294967295u - 3500u);
    SECTION("detection cadence across the uint32 wrap of imu_now_ms()");
    run_passes(1500);   // ~15 s, wraps after ~3.5 s
    CHECK(g::det.size() >= 13);
    bool crossed = false;
    for (size_t i = 1; i < g::det.size(); i++) {
        const uint32_t dt = g::det[i].now - g::det[i - 1].now;
        CHECK_MSG(dt >= 1000 && dt <= 1010, std::to_string(dt));
        if (g::det[i].now < g::det[i - 1].now) crossed = true;
    }
    CHECK(crossed);
    chk::note("first detection ran at imu " + std::to_string(g::det.empty() ? 0 : g::det[0].now) +
              " (lastDetectionMs starts at 0)");
}

static void sc_mapping()
{
    using synapsense::Result;
    using synapsense::State;
    boot(0);
    struct Case {
        const char *name;
        bool sensor_ok;
        uint32_t avail;
        Result r;
        std::string want;
        bool expect_null;
    };
    const unsigned W = imu::kWindowLen;
    const Case cases[] = {
        {"sensor fault, full ring", false, W, {false, State::Monitoring, 0, false}, "[setState(4) ]", true},
        {"sensor fault during warm-up", false, 10, {false, State::Monitoring, 0, false}, "[setState(4) ]", true},
        {"valid, newEvent, score 92", true, W, {true, State::Alert, 92, true}, "[sendSuspectedEvent(92) ]", false},
        {"valid Monitoring", true, W, {false, State::Monitoring, 10, true}, "[setState(0) ]", false},
        {"valid Candidate", true, W, {false, State::Candidate, 75, true}, "[setState(1) ]", false},
        {"valid Alert (no newEvent)", true, W, {false, State::Alert, 90, true}, "[setState(2) ]", false},
        {"valid Cooldown", true, W, {false, State::Cooldown, 50, true}, "[setState(3) ]", false},
        {"full window but invalid", true, W, {false, State::Monitoring, 0, false}, "[setState(4) ]", false},
        {"full window invalid while Cooldown", true, W, {false, State::Cooldown, 0, false}, "[setState(4) ]", false},
        {"warm-up 207 samples", true, W - 1, {false, State::Monitoring, 0, false}, "[]", false},
        {"warm-up 100 samples", true, 100, {false, State::Monitoring, 0, false}, "[]", false},
        {"warm-up 1 sample", true, 1, {false, State::Monitoring, 0, false}, "[]", false},
        {"warm-up 0 samples", true, 0, {false, State::Monitoring, 0, false}, "[]", false},
        {"newEvent score 100", true, W, {true, State::Alert, 100, true}, "[sendSuspectedEvent(100) ]", false},
        {"newEvent score 0", true, W, {true, State::Alert, 0, true}, "[sendSuspectedEvent(0) ]", false},
        {"newEvent score 150 clamped", true, W, {true, State::Alert, 150, true}, "[sendSuspectedEvent(100) ]", false},
        {"newEvent score 300 clamped (not 300 % 256)", true, W, {true, State::Alert, 300, true}, "[sendSuspectedEvent(100) ]", false},
        {"newEvent score UINT_MAX clamped", true, W, {true, State::Alert, UINT_MAX, true}, "[sendSuspectedEvent(100) ]", false},
    };
    for (const Case &c : cases) {
        SECTION(std::string("mapping: ") + c.name);
        g::status.sensor_ok = c.sensor_ok;
        g::avail = c.avail;
        g::script.push_back(c.r);
        auto calls = next_detection();
        CHECK_EQ_MSG(show(calls), c.want, c.name);
        CHECK(!g::det.empty());
        if (!g::det.empty()) {
            CHECK_EQ_MSG(g::det.back().p == nullptr, c.expect_null, "window pointer");
            CHECK_EQ_MSG(g::det.back().count, (unsigned)(c.avail < W ? c.avail : W), "count");
        }
    }
    SECTION("mapping: sensor_ok false wins over a (impossible) valid newEvent");
    g::status.sensor_ok = false;
    g::avail = W;
    g::script.push_back({true, State::Alert, 99, true});
    auto calls = next_detection();
    CHECK_EQ(show(calls), std::string("[setState(4) ]"));
    chk::note("an event reported while sensor_ok is false would be dropped (cannot happen with the real detector: nullptr is never valid)");
}

static void sc_json()
{
    using synapsense::Result;
    using synapsense::State;
    boot(0);
    SECTION("JSON status line: exact PART_B.md format, \"t\" = the detector's nowMs");
    // The expected text has the "t" value appended from the detector call actually made,
    // so the check is that "t" equals the nowMs the detector was given (windowNow).
    struct J { Result r; const char *want; };
    const J cases[] = {
        {{true, State::Alert, 92, true}, "{\"newEvent\":true,\"state\":\"Alert\",\"score\":92,\"valid\":true,\"t\":"},
        {{false, State::Monitoring, 0, false}, "{\"newEvent\":false,\"state\":\"Monitoring\",\"score\":0,\"valid\":false,\"t\":"},
        {{false, State::Candidate, 70, true}, "{\"newEvent\":false,\"state\":\"Candidate\",\"score\":70,\"valid\":true,\"t\":"},
        {{false, State::Cooldown, 100, true}, "{\"newEvent\":false,\"state\":\"Cooldown\",\"score\":100,\"valid\":true,\"t\":"},
        {{false, State::Alert, UINT_MAX, true}, "{\"newEvent\":false,\"state\":\"Alert\",\"score\":4294967295,\"valid\":true,\"t\":"},
    };
    for (const J &c : cases) {
        const size_t n0 = fake::console_writes().size();
        g::script.push_back(c.r);
        next_detection();
        CHECK_EQ(fake::console_writes().size(), n0 + 1);
        CHECK(!g::det.empty());
        CHECK(g::det.back().now > 0u);   // a real time, not a default 0
        CHECK_EQ(last_json(), std::string(c.want) + std::to_string(g::det.back().now) + "}\n");
    }
    SECTION("\"t\" across the uint32 wrap prints as an unsigned 10-digit number");
    {
        const size_t n0 = fake::console_writes().size();
        g::imu_ms = 4294967295u - 200u;   // the next detection runs just before or after the wrap
        g::script.push_back({false, State::Monitoring, 0, true});
        next_detection();
        CHECK_EQ(fake::console_writes().size(), n0 + 1);
        const std::string line = last_json();
        const std::string tail = std::to_string(g::det.back().now) + "}\n";
        CHECK(line.size() > tail.size() && line.compare(line.size() - tail.size(), tail.size(), tail) == 0);
        CHECK(line.find("\"t\":-") == std::string::npos);
    }
    SECTION("JSON line also printed during a sensor fault and warm-up");
    g::status.sensor_ok = false;
    size_t n0 = fake::console_writes().size();
    next_detection();
    CHECK_EQ(fake::console_writes().size(), n0 + 1);
    g::status.sensor_ok = true;
    g::avail = 3;
    n0 = fake::console_writes().size();
    next_detection();
    CHECK_EQ(fake::console_writes().size(), n0 + 1);
    SECTION("JSON line is not interleaved with '# ' debug lines (written in one console_write)");
    for (auto &w : fake::console_writes()) {
        CHECK(!w.empty() && w[0] == '{' && w.back() == '\n');
        CHECK(w.find('\n') == w.size() - 1);
    }
}

int main(int argc, char **argv)
{
    const std::string sc = argc > 1 ? argv[1] : "";
    if (sc == "setup") sc_setup();
    else if (sc == "cadence") sc_cadence();
    else if (sc == "jump") sc_jump();
    else if (sc == "wrap") sc_wrap();
    else if (sc == "mapping") sc_mapping();
    else if (sc == "json") sc_json();
    else if (sc == "--list") { std::printf("setup cadence jump wrap mapping json\n"); return 0; }
    else { std::printf("unknown scenario '%s'\n", sc.c_str()); return 2; }
    return chk::report(("glue:" + sc).c_str());
}
