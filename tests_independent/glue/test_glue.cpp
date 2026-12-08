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
// recorded apart from `alerts`, so the per-detection call lists above stay as they were
std::vector<std::vector<std::string>> live;   // each setLive() call's lines
std::vector<bool> prompt_led;                 // each setPrompt() argument
int state_now = 0;                            // what Alerts::state() returns
int16_t gyro_fake = 1;                        // every gyro axis of the fake samples
std::string command;                          // a command "written by the phone", taken once
std::vector<std::string> texts;               // Alerts::sendText() replies
bool cal_saved = false, cal_save_ok = true;   // the fake flash store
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
        for (int k = 0; k < 3; k++) { dst[i].acc[k] = (int16_t)(k == 2 ? 2048 : 3); dst[i].gyro[k] = g::gyro_fake; }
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
void setState(State s) { g::alerts.push_back({"setState", (int)s, g::pass}); g::state_now = (int)s; }
bool sendSuspectedEvent(uint8_t score) { g::alerts.push_back({"sendSuspectedEvent", score, g::pass}); g::state_now = 2; return true; }
bool sendTestEvent(uint8_t score) { g::alerts.push_back({"sendTestEvent", score, g::pass}); return true; }
bool isConnected() { return true; }
State state() { return (State)g::state_now; }
bool sendPrompt() { g::alerts.push_back({"sendPrompt", 0, g::pass}); return true; }
bool sendCancelled() { g::alerts.push_back({"sendCancelled", 0, g::pass}); return true; }
void setPrompt(bool on) { g::prompt_led.push_back(on); }
void endEpisode() { g::alerts.push_back({"endEpisode", 0, g::pass}); }
bool takeCommand(char *out, size_t cap)
{
    if (g::command.empty() || cap == 0) return false;
    std::snprintf(out, cap, "%s", g::command.c_str());
    g::command.clear();
    return true;
}
bool sendText(const char *msg) { g::texts.push_back(msg); return true; }
void setLive(const char *const lines[], unsigned count)
{
    std::vector<std::string> v;
    for (unsigned i = 0; i < count; i++) v.push_back(lines[i]);
    g::live.push_back(v);
}
}  // namespace Alerts

#if SYNAPSENSE_CALIBRATION
// ---- fakes: calibration_store.h (the real one writes the XIAO's flash)
#include "calibration_store.h"
bool cal_store_load(cal::Values *) { return false; }
bool cal_store_save(const cal::Values &) { g::cal_saved = g::cal_save_ok; return g::cal_save_ok; }
bool cal_store_clear(void) { g::cal_saved = false; return true; }
const char *cal_store_where(void) { return "fake store"; }
#endif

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
void board_battery_init(void) { g::board.push_back("battery_init"); }
bool board_battery_read(uint32_t *mv, bool *charging) { *mv = 3987; *charging = true; return true; }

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
    // (updated 2026-12-08: the battery divider's enable pin is set first, board_xiao.cpp)
    CHECK_EQ(order, std::string("reset_cause wdt_kick_all battery_init console_init imu_start wdt_kick_all Alerts::begin "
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

using synapsense::State;

// The live values (lib/imu_core/src/live_values.h): five lines after every detection, the
// state code as reported, the score clamped, no model with the Level 1 detector.
static void sc_live()
{
    boot(0);
    SECTION("six live lines per detection, after the state report");
    g::script.push_back({false, State::Candidate, 77, true});
    next_detection();
    CHECK_EQ(g::live.size(), (size_t)1);
    if (!g::live.empty()) {
        const auto &v = g::live.back();
        CHECK_EQ(v.size(), (size_t)6);
        if (v.size() == 6) {
            CHECK_EQ(v[0], std::string("D,1,77,-1,77,1"));   // Candidate, no model (Level 1), valid
            CHECK(v[1].compare(0, 2, "M,") == 0 && v[2].compare(0, 4, "H,1,") == 0);
            CHECK(v[3].compare(0, 2, "U,") == 0 && v[4].compare(0, 2, "G,") == 0);
            CHECK_EQ(v[5], std::string("B,3987,78,1"));   // 3987 mV: 78% (65% at 3.9 V, 80% at 4.0 V)
            for (auto &l : v) CHECK_MSG(l.size() <= 20, l);
        }
    }
    SECTION("score above 100 clamped; a sensor fault reported as state 4 with ok 0");
    g::script.push_back({false, State::Alert, 250, true});
    next_detection();
    if (!g::live.empty()) CHECK_EQ(g::live.back()[0], std::string("D,2,100,-1,100,1"));
    g::status.sensor_ok = false;
    next_detection();
    if (!g::live.empty() && g::live.back().size() == 6) {
        CHECK_EQ(g::live.back()[0].substr(0, 4), std::string("D,4,"));
        CHECK_EQ(g::live.back()[2].substr(0, 4), std::string("H,0,"));
    }
    g::status.sensor_ok = true;
}

#if SYNAPSENSE_CALIBRATION
#include "features.h"
// The first-wear calibration started by a phone command (rest_calibration.h has its own
// tests in host_tests/test_calibration.cpp; this checks main_xiao.cpp's wiring).
static void sc_calibration()
{
    boot(0);
    auto last_text = [] { return g::texts.empty() ? std::string() : g::texts.back(); };
    SECTION("K,get before any calibration: the defaults, not stored");
    g::command = "K,get";
    run_passes(2);
    CHECK_EQ(last_text(), std::string("K,now,1000,80,0"));
    SECTION("K,start: K,run,15, then after 15 s of still samples K,ok with the values, saved");
    g::command = "K,start";
    run_passes(2);
    CHECK_EQ(last_text(), std::string("K,run,15"));
    g::command = "K,start";
    run_passes(2);
    CHECK_EQ(last_text(), std::string("K,busy"));
    for (int i = 0; i < 18; i++) next_detection();
    CHECK_EQ(last_text(), std::string("K,ok,999,80,1"));   // |a| of (3, 3, 2048) counts: 0.9994 g
    CHECK(g::cal_saved);
    float ref = 0, dps = 0;
    synapsense::features_stillness(&ref, &dps);
    CHECK(fabsf(ref - 0.9994f) < 0.0005f && dps == 8.0f);
    g::command = "K,get";
    run_passes(2);
    CHECK_EQ(last_text(), std::string("K,now,999,80,1"));
    SECTION("moving during the calibration: K,fail,moved, nothing changed");
    g::command = "K,start";
    run_passes(2);
    g::gyro_fake = 600;   // 42 dps
    for (int i = 0; i < 3; i++) next_detection();
    CHECK_EQ(last_text(), std::string("K,fail,moved"));
    synapsense::features_stillness(&ref, &dps);
    CHECK(fabsf(ref - 0.9994f) < 0.0005f);
    g::gyro_fake = 1;
    SECTION("the flash write fails: in use anyway, reported as not saved");
    g::cal_save_ok = false;
    g::command = "K,start";
    run_passes(2);
    for (int i = 0; i < 18; i++) next_detection();
    CHECK_EQ(last_text(), std::string("K,ok,999,80,0"));
    g::cal_save_ok = true;
    SECTION("K,clear: back to the defaults");
    g::command = "K,clear";
    run_passes(2);
    CHECK_EQ(last_text(), std::string("K,now,1000,80,0"));
    synapsense::features_stillness(&ref, &dps);
    CHECK(ref == 1.0f && dps == 8.0f);
    SECTION("an unknown command: ignored, no reply");
    const size_t n = g::texts.size();
    g::command = "X,1";
    run_passes(2);
    CHECK_EQ(g::texts.size(), n);
}
#endif

#if SYNAPSENSE_TWO_STAGE
// ---------------------------------------------------------------- two-stage glue
// Level 1 type here: a hit is a valid run with score >= 70; no model, so every alert is a
// rule-based alert, which asks the wearer first (the team's choice, 2026-12-08: only the
// model's alerts go out at once), and the re-alert rule uses the score. The rules themselves are tested in host_tests/test_two_stage.cpp; these
// scenarios check main_xiao.cpp wires them to Alerts and to the gesture counter.
static int count(const std::vector<g::ACall> &v, const char *what)
{
    int n = 0;
    for (auto &c : v) n += c.what == what ? 1 : 0;
    return n;
}
static void sc_stage_alert()
{
    boot(0);
    SECTION("nobody responds: P with the rule's alert, never 'Alert' on the phone, the alert 15 s later");
    int prompt_at = -1, alert_at = -1, alert_score = -1;
    bool alert_state_early = false;
    for (int i = 0; i < 30; i++) {
        const bool ev = i == 6;
        const State s = i < 6 ? State::Candidate : State::Alert;
        g::script.push_back({ev, s, 85, true});
        const auto calls = next_detection();
        if (count(calls, "sendPrompt")) prompt_at = i;
        for (auto &c : calls) {
            if (c.what == "sendSuspectedEvent") { alert_at = i; alert_score = c.arg; }
            if (c.what == "setState" && c.arg == 2 && alert_at < 0) alert_state_early = true;
        }
    }
    CHECK_EQ(prompt_at, 6);
    CHECK_EQ(alert_at, 21);
    CHECK_EQ(alert_score, 85);
    CHECK(!alert_state_early);
    SECTION("the blue LED: on through the window, off after the alert");
    CHECK(g::prompt_led.size() >= 25);
    if (g::prompt_led.size() >= 25) {
        CHECK(!g::prompt_led[5] && g::prompt_led[6] && g::prompt_led[20] && !g::prompt_led[21]);
    }
}
static void sc_stage_gesture()
{
    boot(0);
    SECTION("the gesture in the window, movement stopped: C, no alert, the phone never sees 'Alert'");
    bool alerted = false, cancelled = false, alert_state = false;
    for (int i = 0; i < 40; i++) {
        const bool calm = i >= 10;  // stopped to make the gesture, and stays calm (else Level 1's
                                    // re-alert rule, score >= 70 in 18 of 20 runs, would fire)
        const State s = i < 9 ? State::Candidate : (i < 14 ? State::Alert : State::Cooldown);
        g::script.push_back({i == 9, s, calm ? 10u : 85u, true});
        if (i == 12) g::status.gestures++;   // after the prompt (run 9); seen before this detection
        const auto calls = next_detection();
        alerted = alerted || count(calls, "sendSuspectedEvent") > 0;
        cancelled = cancelled || count(calls, "sendCancelled") > 0;
        for (auto &c : calls) if (c.what == "setState" && c.arg == 2) alert_state = true;
    }
    CHECK(cancelled);
    CHECK(!alerted);
    CHECK(!alert_state);
    bool gesture_logged = false;
    for (auto &l : fake::console_printf_lines()) gesture_logged = gesture_logged || l.find("gesture at") != std::string::npos;
    CHECK(gesture_logged);
}
static void sc_stage_fault()
{
    boot(0);
    SECTION("the sensor fails during the window: the held alert still goes out, then Fault");
    int alert_at = -1;
    for (int i = 0; i < 30; i++) {
        if (i == 8) g::status.sensor_ok = false;
        const bool ok = i < 8;
        g::script.push_back({i == 6, ok ? (i < 6 ? State::Candidate : State::Alert) : State::Monitoring, 85, ok});
        const auto calls = next_detection();
        if (count(calls, "sendSuspectedEvent")) alert_at = i;
    }
    CHECK_EQ(alert_at, 21);
    CHECK_EQ(g::state_now, 4);
}
#endif

int main(int argc, char **argv)
{
    const std::string sc = argc > 1 ? argv[1] : "";
#if SYNAPSENSE_TWO_STAGE
    if (sc == "stage_alert") sc_stage_alert();
    else if (sc == "stage_gesture") sc_stage_gesture();
    else if (sc == "stage_fault") sc_stage_fault();
    else if (sc == "live") sc_live();
#if SYNAPSENSE_CALIBRATION
    else if (sc == "calibration") sc_calibration();
    else if (sc == "--list") { std::printf("stage_alert stage_gesture stage_fault live calibration\n"); return 0; }
#else
    else if (sc == "--list") { std::printf("stage_alert stage_gesture stage_fault live\n"); return 0; }
#endif
    else { std::printf("unknown scenario '%s'\n", sc.c_str()); return 2; }
    return chk::report(("glue two-stage:" + sc).c_str());
#endif
    if (sc == "setup") sc_setup();
    else if (sc == "cadence") sc_cadence();
    else if (sc == "jump") sc_jump();
    else if (sc == "wrap") sc_wrap();
    else if (sc == "mapping") sc_mapping();
    else if (sc == "json") sc_json();
    else if (sc == "live") sc_live();
    else if (sc == "--list") { std::printf("setup cadence jump wrap mapping json live\n"); return 0; }
    else { std::printf("unknown scenario '%s'\n", sc.c_str()); return 2; }
    return chk::report(("glue:" + sc).c_str());
}
