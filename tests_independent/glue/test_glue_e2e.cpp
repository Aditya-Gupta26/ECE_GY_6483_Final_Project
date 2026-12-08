// test_glue_e2e.cpp - end to end on the host: src/main_xiao.cpp (xiao_integrated flags)
// + the real src/motion_detector.cpp + the real src/Alerts.cpp, with fakes only at the
// edges: imu_acquisition.h serves a generated 52.64 Hz sample stream, ArduinoBLE has a
// connected and subscribed phone, rtos sleep advances the clocks.
//
//   test_glue_e2e <scenario> [json-out-file]
//
// Expectations: what the phone should see (PART_B.md, Alerts.h, the brief): one E event per
// sustained shaking episode, status changes Monitoring -> Candidate -> Alert -> Cooldown ->
// Monitoring, device faults reported as status 4 and not during warm-up, LED blinking.
#include "Alerts.h"
#include "arduino_fake.h"
#include "board.h"
#include "check.h"
#include "gen.h"
#include "imu_acquisition.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

void setup();
void loop();

namespace e {
uint32_t imu_ms = 0;
const uint32_t kBootMs = 700;               // millis() at imu_start()
std::vector<ImuSample> stream;              // everything the sensor will deliver
uint32_t fault_from = 0, fault_to = 0;      // imu ms: sensor_ok false, no samples stored
bool race_armed = false;                    // inject a sample stamped after imu_now_ms()
uint32_t race_at = 0;
bool race_done = false;
uint32_t extra_lcg = 7;
}  // namespace e

// ---- imu_acquisition.h fake over a sample stream
bool imu_start(void) { return true; }
uint32_t imu_now_ms(void) { return e::imu_ms; }
static bool in_fault(uint32_t t) { return e::fault_to > e::fault_from && t >= e::fault_from && t < e::fault_to; }
ImuStatus imu_get_status(void)
{
    ImuStatus s = {};
    s.sensor_ok = !in_fault(e::imu_ms);
    return s;
}
uint32_t imu_get_latest(ImuSample *dst, uint32_t n)
{
    std::vector<const ImuSample *> have;
    for (auto &s : e::stream) {
        if ((int32_t)(s.t_ms - e::imu_ms) > 0) break;
        if (!in_fault(s.t_ms)) have.push_back(&s);
    }
    static ImuSample late;
    if (e::race_armed && !e::race_done && e::imu_ms >= e::race_at) {
        // The acquisition thread (higher priority) stored one more sample after loop()
        // read imu_now_ms() and before it took the copy: stamped 1 ms later.
        // The clock that stamped it has moved on too: anything that reads the clock
        // after this copy sees at least the sample's time.
        late = *have.back();
        late.t_ms = e::imu_ms + 1;
        have.push_back(&late);
        e::imu_ms = late.t_ms;
        fake::millis_now = e::imu_ms + e::kBootMs;
        e::race_done = true;
    }
    const uint32_t c = have.size() < n ? (uint32_t)have.size() : n;
    for (uint32_t i = 0; i < c; i++) dst[i] = *have[have.size() - c + i];
    return c;
}
uint32_t imu_total_samples(void) { return 0; }

// ---- board.h, sleep
const char *board_reset_cause(void) { return "power-on"; }
void board_watchdog_kick(void) {}
void board_watchdog_kick_all(void) {}
void board_watchdog_kick_loop(void) {}
void board_console_init(void) {}
void board_watchdog_start(uint32_t) {}
void board_imu_power_on(void) {}
void board_imu_power_set(bool) {}
size_t board_console_write(const char *, size_t n) { return n; }
bool board_console_detects_connection(void) { return true; }
void board_system_reset(void) {}
void board_battery_init(void) {}
bool board_battery_read(uint32_t *mv, bool *charging) { *mv = 4000; *charging = false; return true; }
namespace rtos { namespace ThisThread {
void sleep_for(Kernel::Clock::duration_u32 d)
{
    e::extra_lcg = e::extra_lcg * 1103515245u + 12345u;
    const uint32_t extra = (e::extra_lcg >> 16) % 3;   // 0-2 ms of other work per pass
    e::imu_ms += d.count() + extra;
    fake::millis_now = e::imu_ms + e::kBootMs;
}
}}  // namespace rtos::ThisThread

// ---- helpers
struct Note { std::string v; uint32_t imu_ms; };
static std::vector<Note> notes()   // delivered notifications, imu time
{
    std::vector<Note> out;
    for (auto &w : fake::ble().writes)
        if (w.delivered) out.push_back({w.value, w.t_ms - e::kBootMs});
    return out;
}
// Status changes and events, with consecutive repeats (periodic status) removed.
static std::string story(const std::vector<Note> &n)
{
    std::string s, last_status;
    for (auto &x : n) {
        if (x.v[0] == 'E' || x.v[0] == 'T') { s += "E "; continue; }
        if (x.v == last_status) continue;
        s += x.v.substr(2) + " ";
        last_status = x.v;
    }
    return s;
}
static void run_until(uint32_t imu_end)
{
    while ((int32_t)(e::imu_ms - imu_end) < 0) loop();
}
static void start(const gen::Motion &m, double seconds)
{
    gen::Opts o;
    o.rate_hz = 52.64;
    o.t0_ms = 300;   // first sample after the 250 ms settle time
    o.seed = 5;
    e::stream = gen::make(m, seconds, o);
    fake::ble().connected = true;
    fake::ble().subscribed = true;
    e::imu_ms = 0;
    fake::millis_now = e::kBootMs;
    setup();
}
static void dump_json(const char *path)
{
    if (!path) return;
    std::ofstream f(path);
    for (auto &w : fake::console_writes()) f << w;
}
static int count_json(const char *needle)
{
    int n = 0;
    for (auto &w : fake::console_writes()) n += w.find(needle) != std::string::npos;
    return n;
}

// ---------------------------------------------------------------- scenarios
static void sc_episode(const char *json_out)
{
    const double on = 15.3, off = 45.3;
    gen::Shake s = gen::matched_shake(4.0, 3.0);
    start([s, on, off](double t) { return gen::shake_at(s, t, on - 0.3, off - 0.3); }, 80.0);
    run_until(80000);
    auto n = notes();
    SECTION("episode: what the phone receives");
    std::string st = story(n);
    CHECK_EQ(st, std::string("0 1 2 E 3 0 "));
    int events = 0;
    uint32_t ev_t = 0;
    unsigned ev_score = 0;
    for (auto &x : n) {
        if (x.v[0] == 'E') {
            events++;
            ev_t = x.imu_ms;
            unsigned seq = 0, score = 0;
            unsigned long up = 0;
            CHECK(std::sscanf(x.v.c_str(), "E,%u,%lu,%u", &seq, &up, &score) == 3);
            CHECK_EQ(seq, 1u);
            CHECK_EQ(up, (unsigned long)(x.imu_ms + e::kBootMs));   // uptime is millis()
            ev_score = score;
        }
        CHECK(x.v != "S,4");
    }
    CHECK_EQ(events, 1);
    CHECK(ev_score >= 70 && ev_score <= 100);
    const double latency = (ev_t - on * 1000.0) / 1000.0;
    CHECK_MSG(latency > 0 && latency < 8.0, "event " + std::to_string(latency) + " s after onset");
    chk::note("event " + std::to_string(latency).substr(0, 4) + " s after shaking onset; story " + st);
    // back to Monitoring after 10 s of quiet (revised detector, 2026-12-05): the score
    // drops within ~1 s of the end (newest-second intensity), then 10 s (+ update grid)
    uint32_t back = 0;
    for (auto &x : n) if (x.imu_ms > off * 1000 && x.v == "S,0" && !back) back = x.imu_ms;
    CHECK_MSG(back >= off * 1000 + 10000 && back < off * 1000 + 13000, "rearmed at " + std::to_string(back));
    SECTION("episode: the event's 4 s window is saved and written out (# ev,<csv>)");
    {
        int headers = 0, rows = 0;
        long first_t = -1, last_t = -1;
        size_t header_at = 0;
        unsigned long header_t = 0;
        const auto &lines = fake::console_printf_lines();
        for (size_t i = 0; i < lines.size(); i++) {
            const std::string &l = lines[i];
            if (l.rfind("event at t_ms=", 0) == 0) {
                headers++;
                header_at = i;
                CHECK(std::sscanf(l.c_str(), "event at t_ms=%lu", &header_t) == 1);
            }
            if (l.rfind("ev,", 0) == 0) {
                rows++;
                long t = -1;
                CHECK(std::sscanf(l.c_str(), "ev,%ld,", &t) == 1);
                if (first_t < 0) first_t = t;
                last_t = t;
            }
        }
        CHECK_EQ(headers, 1);
        CHECK_EQ(rows, (int)imu::kWindowLen);
        // the window ends at the event and spans ~4 s
        CHECK_MSG(last_t <= (long)ev_t && last_t > (long)ev_t - 250, "last " + std::to_string(last_t));
        CHECK_MSG(last_t - first_t > 3800 && last_t - first_t < 4100, "span " + std::to_string(last_t - first_t));
        // The header gives the detection time (IMU clock, like the rows), and the alert
        // goes out BEFORE the window is written: on the board the 208 lines take ~90 ms
        // while a computer is listening, and the phone's E must not wait for them
        // (measured 2026-12-06: E was 91 ms after the detection when it came second).
        CHECK_MSG(header_t == ev_t, "header t_ms " + std::to_string(header_t) + " vs event " + std::to_string(ev_t));
        size_t e_written_at = lines.size() + 1;
        for (auto &w : fake::ble().writes)
            if (!w.value.empty() && w.value[0] == 'E') e_written_at = w.console_lines;
        CHECK_MSG(e_written_at <= header_at, "E written after " + std::to_string(e_written_at) +
                  " console lines, window header is line " + std::to_string(header_at));
    }
    SECTION("episode: LED blinks after the event");
    int pulses = 0;
    uint32_t first_on = 0;
    for (auto &w : fake::pin_writes())
        if (w.pin == LED_BUILTIN && w.value == LOW) { if (!pulses) first_on = w.t_ms - e::kBootMs; pulses++; }
    CHECK(pulses >= 13 && pulses <= 14);   // 10-12 ms passes can merge the last short phase
    CHECK(first_on >= ev_t && first_on <= ev_t + 15);
    SECTION("episode: JSON lines");
    CHECK_EQ(count_json("\"newEvent\":true"), 1);
    CHECK(count_json("\"valid\":false") <= 5);   // warm-up only
    CHECK(count_json("\"state\":\"Cooldown\"") > 20);
    dump_json(json_out);
}

static void sc_fault(const char *json_out)
{
    e::fault_from = 20000;
    e::fault_to = 23000;
    start(gen::still, 60.0);
    run_until(60000);
    auto n = notes();
    SECTION("sensor fault: Fault reported, then Monitoring once the window is clean");
    uint32_t f_on = 0, f_off = 0;
    for (auto &x : n) {
        if (x.v == "S,4" && !f_on) f_on = x.imu_ms;
        if (f_on && x.v == "S,0" && !f_off) f_off = x.imu_ms;
        CHECK(x.v[0] != 'E');
    }
    CHECK_MSG(f_on >= 20000 && f_on <= 21100, "fault reported at " + std::to_string(f_on));
    // after recovery at 23 s the window holds the gap for 4 s more
    CHECK_MSG(f_off >= 23000 && f_off <= 28200, "monitoring again at " + std::to_string(f_off));
    CHECK_EQ(story(n), std::string("0 4 0 "));
    for (auto &x : n) CHECK_MSG(!(x.v == "S,4" && x.imu_ms < 19000), "Fault during warm-up / healthy period");
    dump_json(json_out);
}

static void sc_warmup(const char *json_out)
{
    start(gen::still, 12.0);
    run_until(12000);
    auto n = notes();
    SECTION("warm-up: no Fault while the ring holds less than one window");
    for (auto &x : n) CHECK_MSG(x.v == "S,0", x.v);
    int invalid = count_json("\"valid\":false");
    CHECK(invalid >= 3 && invalid <= 5);   // first full window at ~4.3 s of imu time
    CHECK(count_json("\"valid\":true") >= 6);
    dump_json(json_out);
}

static void sc_race(const char *json_out)
{
    e::race_armed = true;
    e::race_at = 30000;
    start(gen::still, 50.0);
    run_until(50000);
    auto n = notes();
    SECTION("race: a sample stored between imu_now_ms() and imu_get_latest()");
    CHECK(e::race_done);
    // Regression check: main_xiao.cpp used to read imu_now_ms() BEFORE the copy, so this
    // sample looked newer than "now", the window was judged stale and the phone got S,4
    // (Fault) with a healthy sensor. It now reads the clock after the copy.
    bool fault = false;
    for (auto &x : n) fault = fault || x.v == "S,4";
    CHECK_MSG(!fault, "healthy sensor, one sample stored between the clock read and the copy -> phone got "
                      "S,4 (Fault), story " + story(n));
    dump_json(json_out);
}

int main(int argc, char **argv)
{
    const std::string sc = argc > 1 ? argv[1] : "";
    const char *out = argc > 2 ? argv[2] : nullptr;
    if (sc == "episode") sc_episode(out);
    else if (sc == "fault") sc_fault(out);
    else if (sc == "warmup") sc_warmup(out);
    else if (sc == "race") sc_race(out);
    else if (sc == "--list") { std::printf("episode fault warmup race\n"); return 0; }
    else { std::printf("unknown scenario '%s'\n", sc.c_str()); return 2; }
    return chk::report(("glue e2e:" + sc).c_str());
}
