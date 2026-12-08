// test_acquisition.cpp - src/imu_acquisition.cpp on the host.
//
// The .cpp is #included so its static state is reachable. It runs against the fake
// Mbed API (fakes/mbed.h), the real src/lsm6.cpp driver, and a simulated LSM6
// (fakes/lsm6_sim.*) with LATCHED data-ready: the INT1 line rises when new data
// arrives and stays high until the data is read, calling the code's own ISR on each
// rising edge. The thread loop runs synchronously and ends via sim::Stop.
//
// Recovery/escalation expectations follow the updated specification:
//   attempts = re-initialisations since the last "changing data" (a stored sample whose
//   six values differ from the previous stored sample since the last re-init); the
//   imu_start() configuration counts as attempt 1 if it failed. On first detection of
//   a fault the next re-init is at detection + (attempts == 0 ? 0 : backoff(attempts));
//   after the Nth failed attempt the wait is backoff(N); backoff = 200, 1000, 5000 ms.
//   When a re-init is due with attempts >= 6 and changing data was ever seen since
//   boot, board_system_reset() is called instead; never if no changing data was seen.
// These rules are implemented below as an independent model (check_schedule) fed by
// what the fakes observe, and compared with what the code did.
//
// One scenario per process:  test_acquisition --list  |  test_acquisition <name>
#include "../../src/imu_acquisition.cpp"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "check.h"
#include "lsm6_sim.h"
#include "sim.h"

// ---------------------------------------------------------------- fake board.h
const BoardPins kBoard = {"fake-board", 11, 12, 13};
static Lsm6Sim *g_sensor = nullptr;
static long g_power_calls = 0;
static uint64_t g_power_at = UINT64_MAX;
static long g_kicks = 0;
static uint64_t g_last_kick = 0, g_max_kick_gap = 0;
static bool g_reset_called = false;
static uint64_t g_reset_at = 0;
static ImuStatus g_status_at_reset;

// One record per loop iteration (board_watchdog_kick is the last call of each pass).
struct Kick { uint64_t t, wake; bool ok; uint32_t rec, total; };
static std::vector<Kick> g_klog;
static bool g_log_kicks = true;

void board_imu_power_on(void)
{
    g_power_calls++;
    g_power_at = sim::now_us;
    g_sensor->powered = true;
    g_sensor->power_on_reset();
    rtos::ThisThread::sleep_for(std::chrono::milliseconds(20));
}
void board_imu_power_set(bool) {}
void board_console_init(void) {}
size_t board_console_write(const char *, size_t len) { return len; }
bool board_console_detects_connection(void) { return true; }
void board_watchdog_start(uint32_t) {}
void board_watchdog_kick(void)
{
    if (g_kicks > 0 && sim::now_us - g_last_kick > g_max_kick_gap) g_max_kick_gap = sim::now_us - g_last_kick;
    g_last_kick = sim::now_us;
    g_kicks++;
    if (g_log_kicks) g_klog.push_back({sim::now_us, sim::last_wake_us, s_status.sensor_ok, s_status.recoveries, s_ring.total});
}
void board_system_reset(void)
{
    // Never returns on hardware: record it and end the simulated run here.
    g_reset_called = true;
    g_reset_at = sim::now_us;
    g_status_at_reset = s_status;
    if (sim::mutex_depth > 0) sim::violation("board_system_reset with the mutex held");
    throw sim::Stop();
}
const char *board_reset_cause(void) { return "power-on"; }

// ---------------------------------------------------------------- helpers
static const uint64_t MS = 1000, S = 1000000;
static const uint32_t P = imu::kPeriodUs;
static const uint32_t kResetAttempts = 6;   // spec: escalate when attempts >= 6

static uint64_t mix(uint64_t z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// Default sensor output: unique pseudo-random values, a few clipped ones.
static void default_gen(uint64_t k, uint32_t epoch, uint64_t t_us, int16_t g[3], int16_t a[3], bool *gda)
{
    (void)k; (void)epoch;
    uint64_t h = mix(t_us);
    for (int i = 0; i < 3; i++) {
        g[i] = (int16_t)((int)((h >> (10 * i)) & 0x3FF) - 512);
        a[i] = (int16_t)((int)((h >> (30 + 10 * i)) & 0x3FF) - 512 + (i == 2 ? 2048 : 0));
    }
    uint64_t n = t_us / 19231;
    if (n % 50 == 7) a[2] = 32767;
    if (n % 77 == 5) g[0] = -32768;
    *gda = true;
}

static bool sat(const int16_t g[3], const int16_t a[3])
{
    for (int i = 0; i < 3; i++)
        if (g[i] == 32767 || g[i] == -32768 || a[i] == 32767 || a[i] == -32768) return true;
    return false;
}

static uint64_t ref_missed(uint32_t a, uint32_t b)
{
    uint64_t dt_us = (uint64_t)(uint32_t)(b - a) * 1000u;
    uint64_t q = (2 * dt_us + P) / (2 * (uint64_t)P);
    return q > 1 ? q - 1 : 0;
}

static uint32_t ref_rate(const std::vector<ImuSample> &v)
{
    size_t n = v.size() < imu::kRingLen ? v.size() : imu::kRingLen;
    if (n < 2) return 0;
    uint32_t span = v.back().t_ms - v[v.size() - n].t_ms;
    if (span == 0) return 0;
    return (uint32_t)(((uint64_t)(n - 1) * 2000000u + span) / (2u * (uint64_t)span));
}

static uint32_t expected_t(uint64_t at_us)
{
    return (uint32_t)(((at_us - sim::timer_start_us) + sim::timer_offset_us) / 1000u);
}

static uint64_t backoff_ms(uint32_t n)   // wait after n attempts (n >= 1): 200, 1000, 5000...
{
    return n == 1 ? 200 : n == 2 ? 1000 : 5000;
}

struct Collector : sim::EventSource {
    std::vector<ImuSample> got;
    uint32_t cursor = 0;
    long skips = 0;
    uint64_t period = 200 * MS, next = 200 * MS;
    bool enabled = true;
    void poll()
    {
        for (;;) {
            ImuSample buf[64];
            uint32_t first = cursor;
            uint32_t n = imu_copy_from(cursor, buf, 64, &first);
            if (first != cursor) skips++;
            for (uint32_t i = 0; i < n; i++) got.push_back(buf[i]);
            cursor = first + n;
            if (n < 64) break;
        }
    }
    uint64_t next_event_us() override { return enabled ? next : UINT64_MAX; }
    void run_event() override { next += period; poll(); }
};

struct World {
    Lsm6Sim sensor;
    sim::Script script;
    Collector col;
};
static World *W = nullptr;
static uint64_t g_thread_start = 0;
static bool g_start_ok = false;

static void setup(uint64_t end_us)
{
    sim::reset_all();
    W = new World();
    g_sensor = &W->sensor;
    W->sensor.powered = false;   // board_imu_power_on() switches it on
    W->sensor.gen = default_gen;
    sim::i2c_dev = &W->sensor;
    sim::add_source(&W->sensor);
    sim::add_source(&W->script);
    sim::add_source(&W->col);
    sim::end_us = end_us;
    sim::now_us = 0;
}

static bool start()
{
    g_start_ok = imu_start();
    g_thread_start = sim::now_us;
    return g_start_ok;
}

static bool same6(const ImuSample &a, const ImuSample &b)
{
    for (int i = 0; i < 3; i++) if (a.acc[i] != b.acc[i] || a.gyro[i] != b.gyro[i]) return false;
    return true;
}

// ---------------------------------------------------------------- the recovery model
struct Sched {
    int attempts = 0, detections = 0;
    long bad = 0;
    std::string msgs;
    uint32_t final_A = 0;
    bool worked = false;
};

static Sched check_schedule(const std::string &ctx, bool expect_reset)
{
    Sched r;
    const uint64_t tol = (imu::kPollTimeoutMs + 2) * MS + 200;   // loop granularity + ms rounding
    uint32_t A = g_start_ok ? 0 : 1;
    bool prev_valid = false;
    ImuSample prev{};
    bool due_set = !g_start_ok;
    uint64_t due = g_thread_start + (g_start_ok ? 0 : backoff_ms(1) * MS);
    bool prev_ok = g_start_ok;
    uint32_t prev_rec = 0, prev_total = 0;
    auto fail = [&](const std::string &m) { if (r.bad < 5) r.msgs += " " + m + ";"; r.bad++; };
    auto ms = [](uint64_t us) { return std::to_string(us / 1000); };
    for (const Kick &k : g_klog) {
        for (uint32_t idx = prev_total; idx < k.total && idx < W->col.got.size(); idx++) {
            const ImuSample &s = W->col.got[idx];
            if (prev_valid && !same6(prev, s)) { A = 0; r.worked = true; }
            prev = s;
            prev_valid = true;
        }
        const bool attempted = k.rec > prev_rec;
        const bool detected = prev_ok && (!k.ok || attempted);
        if (detected) {
            r.detections++;
            due = k.wake + (A == 0 ? 0 : backoff_ms(A) * MS);
            due_set = true;
        }
        if (attempted) {
            r.attempts++;
            if (k.rec != prev_rec + 1) fail("two re-initialisations in one pass at " + ms(k.wake));
            if (A >= kResetAttempts && r.worked)
                fail("re-initialisation at " + ms(k.wake) + " ms with attempts=" + std::to_string(A) +
                     " after changing data: board_system_reset() expected instead");
            if (!due_set) fail("re-initialisation at " + ms(k.wake) + " ms with no fault pending");
            else if (k.wake + MS < due || k.wake > due + tol)
                fail("re-initialisation at " + ms(k.wake) + " ms, expected at " + ms(due) + " ms (attempts=" +
                     std::to_string(A) + ")");
            A++;
            prev_valid = false;
            if (!k.ok) { due = k.t + backoff_ms(A) * MS; due_set = true; }
            else due_set = false;
        } else if (due_set && !k.ok && k.wake > due + tol) {
            if (!(A >= kResetAttempts && r.worked))
                fail("no re-initialisation by " + ms(due + tol) + " ms (due " + ms(due) + " ms, attempts=" + std::to_string(A) + ")");
            due_set = false;
        }
        prev_ok = k.ok;
        prev_rec = k.rec;
        prev_total = k.total;
    }
    const bool reset_due = A >= kResetAttempts && r.worked;
    if (g_reset_called) {
        if (!reset_due) fail("board_system_reset() at " + ms(g_reset_at) + " ms with attempts=" + std::to_string(A) +
                             (r.worked ? "" : " and no changing data ever seen"));
        else if (g_reset_at + MS < due || g_reset_at > due + tol)
            fail("board_system_reset() at " + ms(g_reset_at) + " ms, expected at " + ms(due) + " ms");
    } else if (reset_due && sim::now_us > due + tol) {
        fail("attempts=" + std::to_string(A) + " after changing data, due at " + ms(due) + " ms, but board_system_reset() was never called");
    }
    r.final_A = A;
    std::printf("  [%s] model: %d detections, %d re-initialisations, attempts now %u, changing data seen=%d, reset=%s\n",
                ctx.c_str(), r.detections, r.attempts, A, r.worked,
                g_reset_called ? (std::to_string(g_reset_at / 1000) + " ms").c_str() : "no");
    CHECK_MSG(r.bad == 0, ctx + ": recovery schedule differs from the spec in " + std::to_string(r.bad) + " place(s):" + r.msgs);
    CHECK_EQ_MSG(g_reset_called, expect_reset, ctx + ": board_system_reset() called");
    return r;
}

static void common_end_checks()
{
    for (auto &v : sim::violations) std::printf("  violation: %s\n", v.c_str());
    CHECK_MSG(sim::violations.empty(), "ISR / mutex / blocking discipline violated");
    CHECK_EQ(sim::mutex_depth, 0);
    CHECK_EQ(W->col.skips, 0L);
    CHECK_EQ(W->sensor.protocol_errors, 0L);
    CHECK_MSG(g_max_kick_gap <= 2000 * MS, "watchdog not kicked for " + std::to_string(g_max_kick_gap / 1000) + " ms");
}

static std::vector<const Produced *> delivered(uint64_t from = 0, uint64_t to = UINT64_MAX)
{
    std::vector<const Produced *> v;
    for (const Produced &p : W->sensor.produced)
        if (p.pulse_delivered && p.t_us >= from && p.t_us < to) v.push_back(&p);
    return v;
}

static bool same_values(const ImuSample &s, const Produced &p)
{
    for (int i = 0; i < 3; i++) if (s.acc[i] != p.acc[i] || s.gyro[i] != p.gyro[i]) return false;
    return true;
}

static uint64_t sum_ref_missed(const std::vector<ImuSample> &v)
{
    uint64_t m = 0;
    for (size_t i = 1; i < v.size(); i++) m += ref_missed(v[i - 1].t_ms, v[i].t_ms);
    return m;
}

// Failed reads during normal acquisition: NACKed register-address phases of a STATUS
// or burst read that happened outside every re-initialisation pass.
static long runtime_read_failures()
{
    // Re-initialisation passes: [wake, end] of the iterations whose recoveries went up.
    std::vector<std::pair<uint64_t, uint64_t>> passes;
    uint32_t prev_rec = 0;
    for (const Kick &k : g_klog) {
        if (k.rec > prev_rec) passes.push_back({k.wake, k.t});
        prev_rec = k.rec;
    }
    long n = 0;
    size_t pi = 0;
    bool inside = false;
    for (const Txn &t : W->sensor.log) {
        if (t.t_us <= g_thread_start) continue;   // imu_start()'s own setup
        while (pi < passes.size() && t.t_us > passes[pi].second) { pi++; inside = false; }
        // A pass starts with the WHO_AM_I probe; reads before it in the same instant are runtime reads.
        if (pi < passes.size() && t.t_us >= passes[pi].first && t.is_write && t.data.size() == 1 && t.data[0] == R::WHO_AM_I)
            inside = true;
        if (inside) continue;
        if (!t.is_write || t.acked || t.data.size() != 1 || !t.repeated) continue;
        // Normal-acquisition reads: the status read (since 2026-12-07 a 4-byte read from
        // WAKE_UP_SRC 0x1B that ends with STATUS_REG), the 12-byte data burst, and the
        // once-a-second FUNC_SRC1 (0x53) and step counter (0x4B) reads (docs/SENSOR_NATIVE.md).
        if (t.data[0] == R::STATUS_REG || t.data[0] == R::OUTX_L_G || t.data[0] == 0x1B ||
            t.data[0] == 0x53 || t.data[0] == 0x4B) n++;
    }
    return n;
}

// ================================================================ scenarios
// The IMU's built-in functions (docs/SENSOR_NATIVE.md): the firmware turns them on and counts
// their flags, which are NOT latched (nothing is routed to a pin; ST AN5130 sections 5, 6.3):
// each is up for as long as its event lasts, and one event must count once.
static void sc_builtin()
{
    SECTION("built-in functions: free-fall, impact, orientation, tilt, steps counted once each");
    setup(12 * S);
    const uint64_t sample = 1000000 / 52, tilt_pulse = 1000000 / 26;
    W->script.at(3 * S + 500, [] { W->sensor.raise_flag(0x1B, 0x20, 200000); });   // a 20 cm drop: up ~0.2 s, ~10 samples
    W->script.at(4 * S + 500, [=] { W->sensor.raise_flag(0x1B, 0x08, 2 * sample); });   // impact: 2 samples over the threshold
    W->script.at(5 * S + 500, [=] { W->sensor.raise_flag(0x1B, 0x08, 2 * sample); });   // a second impact
    W->script.at(6 * S + 500, [=] { W->sensor.regs[0x1D] = 0x02; W->sensor.raise_flag(0x1D, 0x40, sample); });   // 6D to XH, one sample
    W->script.at(7 * S + 500, [=] { W->sensor.raise_flag(0x53, 0x20, tilt_pulse); });   // tilt: 1/26 s, between two once-a-second reads
    W->script.at(9 * S + 300000, [=] { W->sensor.raise_flag(0x53, 0x20, tilt_pulse); });   // a second tilt
    W->script.at(8 * S + 500, [] { W->sensor.regs[0x4B] = 0x34; W->sensor.regs[0x4C] = 0x12; });   // 0x1234 steps
    CHECK(start());
    CHECK_EQ((int)W->sensor.regs[0x16], 0x40);   // gyro high-pass filter on, 16 mHz
    CHECK_EQ((int)W->sensor.regs[0x58], 0x80);   // functions on; no latch (it needs a pin)
    CHECK_EQ((int)W->sensor.regs[0x5E] | W->sensor.regs[0x5F], 0);   // nothing routed to a pin
    CHECK_EQ((int)W->sensor.regs[0x5B], 6);      // wake-up: slope 1.5 g = a 3 g change between samples
    CHECK_EQ((int)W->sensor.regs[0x19], 0x1C);   // embedded functions: pedometer, tilt
    CHECK_EQ((int)W->sensor.regs[R::INT1_CTRL], 0x01);   // INT1 still data-ready only
    CHECK(sim::run_thread(0));
    W->col.poll();
    const ImuStatus st = imu_get_status();
    CHECK_EQ(st.free_falls, 1u);
    CHECK_EQ(st.impacts, 2u);
    CHECK_EQ(st.orientation_changes, 1u);
    CHECK_EQ((int)st.orientation, 0x02);
    CHECK_EQ(st.tilts, 2u);
    CHECK_EQ(st.steps, 0x1234u);
    CHECK_EQ(st.i2c_errors, 0u);
    // the samples themselves are untouched: every one delivered once, none missed
    auto del = delivered();
    CHECK(del.size() > 500);
    CHECK_EQ(W->col.got.size(), del.size());
    CHECK_EQ(st.samples_missed, 0u);
    common_end_checks();
}

// The wearer's flip gesture (lib/imu_core/src/flip_gesture.h), counted by the acquisition
// thread from the 6D position in D6D_SRC (read with every sample) and the sample's gyro:
// still in face up / face down, turning in between (on its side half-way).
static void sc_gesture()
{
    SECTION("flip gesture: counted once, from the 6D position and the gyro of every sample");
    setup(14 * S);
    W->sensor.gen = [](uint64_t k, uint32_t e, uint64_t t, int16_t g[3], int16_t a[3], bool *gda) {
        default_gen(k, e, t, g, a, gda);
        // 0-3 s face up and still; then holds of 0.6 s and turns of 0.6 s: up, down, up,
        // down, up; then face up and still to the end (stillness alone never counts)
        const double x = (double)t / 1e6;
        uint8_t pos = 0x20;
        bool turning = false;
        if (x >= 3.6 && x < 3.6 + 4 * 1.2) {
            const double u = std::fmod(x - 3.6, 1.2);
            const int step = (int)((x - 3.6) / 1.2);
            turning = u < 0.6;
            const uint8_t from = step % 2 == 0 ? 0x20 : 0x10, to = step % 2 == 0 ? 0x10 : 0x20;
            pos = turning ? (u < 0.3 ? from : 0x04) : to;
        }
        W->sensor.regs[0x1D] = (uint8_t)((W->sensor.regs[0x1D] & 0xC0) | pos);
        // still: a few counts of noise (default_gen's full-scale spike every 77 samples would
        // rightly break a hold: a jolt is not "held still")
        for (int i = 0; i < 3; i++) g[i] = (int16_t)((int)((k * 7 + (uint64_t)i * 3) % 11) - 5);
        if (turning) g[0] = (int16_t)(300.0 / 0.070);                         // 300 dps
        a[0] = 0; a[1] = 0; a[2] = (int16_t)(pos == 0x10 ? -2048 : 2048);
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    const ImuStatus st = imu_get_status();
    CHECK_EQ(st.gestures, 1u);
    CHECK_EQ(st.i2c_errors, 0u);
    auto del = delivered();
    CHECK_EQ(W->col.got.size(), del.size());
    CHECK_EQ(st.samples_missed, 0u);
    common_end_checks();
}

static void sc_normal()
{
    SECTION("normal stream (latched data-ready)");
    setup(30 * S);
    static std::vector<std::pair<uint32_t, uint32_t>> now_checks;
    now_checks.clear();
    W->script.every(1 * S + 333, 3 * S, 29 * S, [] { now_checks.push_back({imu_now_ms(), expected_t(sim::now_us)}); });
    CHECK(start());
    CHECK_EQ(g_power_calls, 1L);
    CHECK_MSG(sim::i2c_constructed_at >= g_power_at, "I2C bus created before the IMU was powered");
    CHECK_EQ((int)W->sensor.regs[R::DRDY_PULSE_CFG_G], 0x00);   // latched
    CHECK_EQ((int)W->sensor.regs[R::INT1_CTRL], 0x01);
    CHECK_EQ(sim::threads.size(), (size_t)1);
    CHECK(!sim::thread_prios.empty() && sim::thread_prios[0] == osPriorityHigh);
    CHECK_EQ(imu_now_ms(), expected_t(sim::now_us));
    CHECK(sim::run_thread(0));
    W->col.poll();
    const auto &got = W->col.got;
    auto del = delivered();
    CHECK(del.size() > 1400);
    CHECK_EQ(got.size(), del.size());
    long val_bad = 0, t_bad = 0, reads_bad = 0;
    for (size_t i = 0; i < got.size() && i < del.size(); i++) {
        if (!same_values(got[i], *del[i])) val_bad++;
        if (got[i].t_ms != expected_t(del[i]->t_us + sim::wake_latency_us)) t_bad++;
    }
    for (auto *p : del) if (p->full_reads != 1) reads_bad++;
    CHECK_EQ(val_bad, 0L);
    CHECK_EQ(t_bad, 0L);
    CHECK_EQ(reads_bad, 0L);
    long sat_n = 0;
    for (auto *p : del) sat_n += sat(p->gyro, p->acc);
    ImuStatus st = imu_get_status();
    CHECK(st.sensor_ok);
    CHECK_EQ(st.samples_total, (uint32_t)got.size());
    CHECK_EQ(st.samples_missed, 0u);
    CHECK_EQ(st.samples_saturated, (uint32_t)sat_n);
    CHECK_EQ(st.samples_polled, 0u);
    CHECK_EQ(st.i2c_errors, 0u);
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ(st.recoveries, 0u);
    CHECK_EQ(st.frozen_events, 0u);
    CHECK_EQ(st.spurious_wakeups, 0u);
    CHECK_EQ(st.gyro_late, 0u);
    CHECK_EQ(st.int1_pulses, (uint32_t)del.size());
    CHECK(!got.empty() && st.last_sample_ms == got.back().t_ms);
    CHECK_EQ(st.rate_millihz, ref_rate(got));
    CHECK_MSG(std::abs((long)st.rate_millihz - 52000L * (long)imu::kOdrHz / 52) <= 260, "rate " + std::to_string(st.rate_millihz));
    long now_bad = 0;
    for (auto &c : now_checks) if (c.first != c.second) now_bad++;
    CHECK(now_checks.size() >= 9);
    CHECK_EQ(now_bad, 0L);   // imu_now_ms(): ms since imu_start(), same clock as t_ms
    std::vector<ImuSample> win(imu::kWindowLen + 5);
    CHECK_EQ(imu_get_latest(win.data(), imu::kWindowLen), imu::kWindowLen);
    CHECK_MSG(g_max_kick_gap <= imu::kPollTimeoutMs * MS + 100, "kick gap " + std::to_string(g_max_kick_gap));
    check_schedule("normal", false);
    common_end_checks();
}

static void sc_int1_dead()
{
    SECTION("INT1 dead: polling fallback");
    const uint64_t T1 = 5 * S, T2 = 15 * S;
    setup(25 * S);
    static std::vector<ImuStatus> snaps;
    snaps.clear();
    W->script.at(T1, [] { W->sensor.int1_line_ok = false; });
    W->script.at(T2, [] { W->sensor.int1_line_ok = true; });
    W->script.every(T1 + 500 * MS, 1 * S, T2, [] { snaps.push_back(imu_get_status()); });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    auto &got = W->col.got;
    ImuStatus st = imu_get_status();
    long not_ok = 0;
    for (auto &s : snaps) not_ok += !s.sensor_ok;
    CHECK_EQ(not_ok, 0L);           // data keeps flowing: no fault
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ(st.recoveries, 0u);
    CHECK_EQ(st.spurious_wakeups, 0u);
    CHECK_EQ(st.i2c_errors, 0u);
    long in_window = 0;
    for (auto &s : got) if (s.t_ms > expected_t(T1 + 30 * MS) && s.t_ms < expected_t(T2)) in_window++;
    CHECK_MSG((long)st.samples_polled >= in_window && (long)st.samples_polled <= in_window + 2,
              "samples_polled " + std::to_string(st.samples_polled) + " vs samples stored while INT1 was dead " + std::to_string(in_window));
    CHECK_MSG(in_window > 300, "stored only " + std::to_string(in_window) + " samples in 10 s without interrupts");
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(got));
    long produced_in = 0;
    for (auto &p : W->sensor.produced) if (p.t_us > T1 + 30 * MS && p.t_us < T2) produced_in++;
    if (produced_in - in_window > 10)
        chk::note("INT1 dead for 10 s: sensor produced " + std::to_string(produced_in) + " samples, " +
                  std::to_string(in_window) + " stored (poll every " + std::to_string(imu::kPollTimeoutMs) +
                  " ms), samples_missed rose by only " + std::to_string(st.samples_missed) +
                  ": the timestamp estimate cannot see these losses");
    check_schedule("int1_dead", false);
    common_end_checks();
}

static void sc_edge_drop()
{
    SECTION("missed rising edges (latched line stays high) -> polled");
    setup(20 * S);
    static long dropped_after_attach = 0;
    dropped_after_attach = 0;
    W->sensor.drop_edge = [](uint64_t k, uint64_t) {
        bool d = (k % 7 == 3);
        if (d && sim::int1_cb) dropped_after_attach++;
        return d;
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    auto &got = W->col.got;
    ImuStatus st = imu_get_status();
    // Every sample produced after the thread started is stored exactly once.
    std::vector<const Produced *> want;
    for (auto &p : W->sensor.produced) if (p.t_us > g_thread_start && p.epoch == W->sensor.epoch) want.push_back(&p);
    CHECK_EQ(got.size(), want.size());
    long val_bad = 0;
    for (size_t i = 0; i < got.size() && i < want.size(); i++) if (!same_values(got[i], *want[i])) val_bad++;
    CHECK_EQ(val_bad, 0L);
    CHECK(dropped_after_attach > 100);
    CHECK_EQ((long)st.samples_polled, dropped_after_attach);
    CHECK_EQ(st.samples_missed, 0u);
    CHECK_EQ(st.spurious_wakeups, 0u);
    CHECK_EQ(st.stalls, 0u);
    long twice = 0;
    for (auto *p : want) if (p->full_reads != 1) twice++;
    CHECK_EQ(twice, 0L);
    check_schedule("edge_drop", false);
    common_end_checks();
}

static void sc_first_edge_lost()
{
    SECTION("first rising edge after attach lost (line already high)");
    setup(10 * S);
    static bool dropped = false;
    dropped = false;
    W->sensor.drop_edge = [](uint64_t, uint64_t) {
        if (!dropped && sim::int1_cb) { dropped = true; return true; }
        return false;
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK(dropped);
    CHECK(st.samples_polled >= 1);
    CHECK(st.samples_total > 400);
    CHECK_EQ(st.stalls, 0u);
    CHECK(st.sensor_ok);
    check_schedule("first_edge_lost", false);
    common_end_checks();
}

static void sc_short_pause()
{
    SECTION("sensor pauses 50 ms: timeouts without data are not counted");
    setup(10 * S);
    W->sensor.hang = [](uint64_t t) { return t >= 5 * S && t < 5 * S + 50 * MS; };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK(W->sensor.hung_ticks >= 2);
    CHECK_EQ(st.spurious_wakeups, 0u);
    CHECK_EQ(st.samples_polled, 0u);
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ(st.recoveries, 0u);
    CHECK_EQ((long)st.samples_missed, W->sensor.hung_ticks);
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(W->col.got));
    check_schedule("short_pause", false);
    common_end_checks();
}

static void sc_spurious()
{
    SECTION("spurious wake-ups and late gyro");
    setup(12 * S);
    static long extra_fired = 0, late_gyro = 0;
    extra_fired = 0; late_gyro = 0;
    W->sensor.gen = [](uint64_t k, uint32_t e, uint64_t t, int16_t g[3], int16_t a[3], bool *gda) {
        default_gen(k, e, t, g, a, gda);
        if (k % 13 == 4) { *gda = false; if (sim::int1_cb) late_gyro++; }
        if (k % 10 == 3)
            W->script.at(t + 7 * MS, [] { if (sim::int1_cb) extra_fired++; sim::fire_int1(); });
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    auto &got = W->col.got;
    ImuStatus st = imu_get_status();
    auto del = delivered();
    CHECK(extra_fired > 50);
    CHECK_EQ((long)st.spurious_wakeups, extra_fired);
    CHECK_EQ((long)st.gyro_late, late_gyro);
    CHECK_EQ(st.samples_polled, 0u);
    CHECK_EQ(got.size(), del.size());
    long val_bad = 0;
    for (size_t i = 0; i < got.size() && i < del.size(); i++) if (!same_values(got[i], *del[i])) val_bad++;
    CHECK_EQ(val_bad, 0L);
    CHECK_EQ(st.samples_missed, 0u);
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ((long)st.int1_pulses, (long)del.size() + extra_fired);
    check_schedule("spurious", false);
    common_end_checks();
}

static void sc_late_thread()
{
    SECTION("thread woken late (samples overwritten in the sensor)");
    setup(20 * S);
    static int spikes_left = 0;
    static std::vector<uint64_t> spike_at;
    spikes_left = 0; spike_at.clear();
    for (uint64_t t : {5 * S, 10 * S, 15 * S}) W->script.at(t, [] { spikes_left = 1; });
    sim::extra_latency = []() -> uint64_t {
        if (spikes_left > 0) { spikes_left--; spike_at.push_back(sim::now_us); return 60 * MS; }
        return 0;
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    long lost = 0, dup = 0;
    for (auto &p : W->sensor.produced) {
        if (p.t_us > g_thread_start && p.full_reads == 0) lost++;
        if (p.full_reads > 1) dup++;
    }
    CHECK_EQ(spike_at.size(), (size_t)3);
    CHECK(lost >= 6);
    CHECK_MSG(std::labs((long)st.samples_missed - lost) <= 3, "missed " + std::to_string(st.samples_missed) + " vs lost " + std::to_string(lost));
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(W->col.got));
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ(dup, 0L);
    check_schedule("late_thread", false);
    common_end_checks();
}

// ---- faults and recovery ----------------------------------------------------------
static bool g_bus_down = false;
static void bus_fault_hook() { W->sensor.nack_if = [](const Txn &) { return g_bus_down; }; }

static void sc_i2c_outage()
{
    SECTION("I2C outage 3..12 s then recovery");
    setup(23 * S);
    g_bus_down = false;
    bus_fault_hook();
    W->script.at(3 * S, [] { g_bus_down = true; });
    W->script.at(12 * S, [] { g_bus_down = false; });
    static std::vector<ImuStatus> snaps;
    snaps.clear();
    for (uint64_t t : {3400 * MS, 8 * S, 11900 * MS}) W->script.at(t, [] { snaps.push_back(imu_get_status()); });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    for (auto &s : snaps) CHECK(!s.sensor_ok);
    CHECK(st.sensor_ok);
    CHECK_EQ((long)st.i2c_errors, runtime_read_failures());   // spec 5: only normal-acquisition reads
    CHECK(st.i2c_errors >= 1);
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(W->col.got));
    CHECK(!W->col.got.empty() && W->col.got.back().t_ms >= expected_t(22 * S));
    Sched r = check_schedule("i2c_outage", false);
    CHECK_EQ((uint32_t)r.attempts, st.recoveries);
    CHECK(r.attempts >= 5);
    common_end_checks();
}

static void sc_i2c_fast_fail()
{
    SECTION("5 consecutive read failures (fast wake-ups) before any stall");
    setup(8 * S);
    g_bus_down = false;
    bus_fault_hook();
    W->script.at(3 * S, [] { g_bus_down = true; });
    for (uint64_t t = 3 * S + 1500; t < 3 * S + 60 * MS; t += 4 * MS) W->script.at(t, [] { sim::fire_int1(); });
    W->script.at(3 * S + 300 * MS, [] { g_bus_down = false; });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK_EQ(st.stalls, 0u);            // detected by the I2C rule, not as a stall
    CHECK_EQ(st.i2c_errors, imu::kMaxConsecutiveI2cErrors);
    CHECK(st.recoveries >= 1);
    CHECK(st.sensor_ok);
    check_schedule("i2c_fast_fail", false);
    common_end_checks();
}

static void sc_two_outages()
{
    SECTION("two outages: changing data in between resets the attempt count");
    setup(14 * S);
    g_bus_down = false;
    bus_fault_hook();
    W->script.at(3 * S, [] { g_bus_down = true; });
    W->script.at(3500 * MS, [] { g_bus_down = false; });
    W->script.at(8 * S, [] { g_bus_down = true; });
    W->script.at(8500 * MS, [] { g_bus_down = false; });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK(st.sensor_ok);
    Sched r = check_schedule("two_outages", false);
    CHECK(r.detections >= 2);
    common_end_checks();
}

static void sc_i2c_outage_forever()
{
    SECTION("bus dead for good after the sensor worked -> chip reset");
    setup(45 * S);
    g_bus_down = false;
    bus_fault_hook();
    W->script.at(3 * S, [] { g_bus_down = true; });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    std::printf("  reset at %llu ms, recoveries before it %u\n", (unsigned long long)(g_reset_at / 1000), g_status_at_reset.recoveries);
    CHECK(g_reset_called);
    CHECK_EQ(g_status_at_reset.recoveries, kResetAttempts);
    check_schedule("i2c_outage_forever", true);
    common_end_checks();
}

static void sc_sensor_hang()
{
    SECTION("sensor stops producing data (I2C fine) -> stalls, setups 'succeed', then chip reset");
    setup(60 * S);
    W->sensor.hang = [](uint64_t t) { return t >= 4 * S; };
    static uint32_t first_stall_t = 0;
    first_stall_t = 0;
    sim::on_block = [] { if (first_stall_t == 0 && s_status.stalls >= 1) first_stall_t = expected_t(sim::last_wake_us); };
    CHECK(start());
    CHECK(sim::run_thread(0));
    sim::on_block = nullptr;
    W->col.poll();
    // Stall = no stored sample for 100 ms.
    uint32_t last_sample = W->col.got.empty() ? 0 : W->col.got.back().t_ms;
    CHECK_MSG(first_stall_t >= last_sample + imu::kStallTimeoutMs && first_stall_t <= last_sample + imu::kStallTimeoutMs + imu::kPollTimeoutMs + 1,
              "stall detected " + std::to_string((long)first_stall_t - (long)last_sample) + " ms after the last sample");
    CHECK(g_reset_called);
    check_schedule("sensor_hang", true);
    common_end_checks();
}

static void sc_frozen()
{
    SECTION("frozen data 2..12 s");
    setup(16 * S);
    W->sensor.gen = [](uint64_t k, uint32_t e, uint64_t t, int16_t g[3], int16_t a[3], bool *gda) {
        default_gen(k, e, t, g, a, gda);
        if (t >= 2 * S && t < 12 * S) { g[0] = 3; g[1] = -4; g[2] = 5; a[0] = 10; a[1] = -20; a[2] = 2050; }
    };
    static uint32_t total_at_first_frozen = 0;
    total_at_first_frozen = 0;
    sim::on_block = [] { if (total_at_first_frozen == 0 && s_status.frozen_events >= 1) total_at_first_frozen = s_ring.total; };
    CHECK(start());
    CHECK(sim::run_thread(0));
    sim::on_block = nullptr;
    W->col.poll();
    auto &got = W->col.got;
    ImuStatus st = imu_get_status();
    size_t j = 0;
    while (j < got.size() && !(got[j].acc[2] == 2050 && got[j].gyro[0] == 3)) j++;
    CHECK(j < got.size());
    CHECK_EQ(total_at_first_frozen, (uint32_t)(j + imu::kFrozenRunLen + 1));
    CHECK(st.recoveries >= 1);
    CHECK(st.sensor_ok);
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(got));
    check_schedule("frozen", false);
    common_end_checks();
}

static void sc_frozen_forever()
{
    SECTION("frozen for good after the sensor worked -> chip reset");
    setup(70 * S);
    W->sensor.gen = [](uint64_t k, uint32_t e, uint64_t t, int16_t g[3], int16_t a[3], bool *gda) {
        default_gen(k, e, t, g, a, gda);
        if (t >= 2 * S) { g[0] = 3; g[1] = -4; g[2] = 5; a[0] = 10; a[1] = -20; a[2] = 2050; }
    };
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    std::printf("  frozen_events=%u recoveries=%u reset at %llu ms\n", s_status.frozen_events, s_status.recoveries,
                (unsigned long long)(g_reset_at / 1000));
    CHECK(g_reset_called);
    check_schedule("frozen_forever", true);
    common_end_checks();
}

static void sc_boot_no_sensor()
{
    SECTION("no sensor at boot, appears at 20 s");
    setup(26 * S);
    W->sensor.addr7 = -1;
    W->script.at(20 * S, [] { W->sensor.addr7 = 0x6A; });
    CHECK(!start());
    ImuStatus s0 = imu_get_status();
    CHECK(!s0.sensor_ok);
    CHECK_EQ((int)s0.who_am_i, 0);
    CHECK_EQ(sim::threads.size(), (size_t)1);
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK(st.sensor_ok);
    CHECK(W->col.got.size() > 50);
    CHECK_EQ(st.samples_missed, 0u);
    CHECK_EQ(st.i2c_errors, 0u);   // probe failures during re-initialisation are not counted
    check_schedule("boot_no_sensor", false);
    common_end_checks();
}

static void sc_boot_no_sensor_forever()
{
    SECTION("sensor never answers: retry every 5 s, never reset");
    setup(150 * S);
    W->sensor.addr7 = -1;
    CHECK(!start());
    CHECK(sim::run_thread(0));
    ImuStatus st = imu_get_status();
    // imu_start (attempt 1) at ~0.02 s, then +0.2, +1.0, +5 s...: 2 + (150 - 1.2) / 5 = ~31 more.
    std::printf("  recoveries in 150 s: %u\n", st.recoveries);
    CHECK(st.recoveries >= 30 && st.recoveries <= 33);
    CHECK(!g_reset_called);
    CHECK_EQ(st.i2c_errors, 0u);
    check_schedule("boot_no_sensor_forever", false);
    common_end_checks();
}

static void sc_clock_wrap()
{
    SECTION("millisecond clock wraps during a normal stream");
    setup(20 * S);
    sim::timer_offset_us = (uint64_t)(0x100000000ull - 5000) * 1000u;
    static ImuStatus snap;
    static uint32_t now_at_8s = 0;
    W->script.at(9 * S, [] { snap = imu_get_status(); });
    W->script.at(8 * S, [] { now_at_8s = imu_now_ms(); });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    auto &got = W->col.got;
    ImuStatus st = imu_get_status();
    bool wrapped = false;
    long bad_dt = 0;
    for (size_t i = 1; i < got.size(); i++) {
        uint32_t d = got[i].t_ms - got[i - 1].t_ms;
        if (d < 18 || d > 21) bad_dt++;
        if (got[i].t_ms < got[i - 1].t_ms) wrapped = true;
    }
    CHECK(wrapped);
    CHECK_EQ(bad_dt, 0L);
    CHECK_EQ(now_at_8s, expected_t(8 * S));
    CHECK_EQ(st.samples_missed, 0u);
    CHECK_EQ(st.stalls, 0u);
    CHECK_EQ(st.samples_polled, 0u);
    CHECK(st.sensor_ok);
    CHECK_MSG(std::abs((long)snap.rate_millihz - 52000L) <= 260, "rate across the wrap " + std::to_string(snap.rate_millihz));
    check_schedule("clock_wrap", false);
    common_end_checks();
}

static void sc_clock_wrap_fault()
{
    SECTION("I2C outage across the millisecond clock wrap");
    setup(16 * S);
    sim::timer_offset_us = (uint64_t)(0x100000000ull - 4000) * 1000u;
    g_bus_down = false;
    bus_fault_hook();
    W->script.at(3900 * MS, [] { g_bus_down = true; });
    W->script.at(6 * S, [] { g_bus_down = false; });
    CHECK(start());
    CHECK(sim::run_thread(0));
    W->col.poll();
    ImuStatus st = imu_get_status();
    CHECK(st.sensor_ok);
    CHECK_EQ((uint64_t)st.samples_missed, sum_ref_missed(W->col.got));
    check_schedule("clock_wrap_fault", false);
    common_end_checks();
}

// 2^31 ms (24.86 days) of fault-free running, then a 3 s I2C outage.
static void sc_long_uptime()
{
    SECTION("fault after 24.9 days of uptime");
    const uint64_t T_FAULT = (1ull << 31) * MS + 60 * S;
    setup(T_FAULT + 30 * S);
    W->sensor.record = false;
    W->col.enabled = false;
    g_log_kicks = false;
    g_bus_down = false;
    bus_fault_hook();
    static ImuStatus before, during;
    W->script.at(T_FAULT - 1 * S, [] { before = imu_get_status(); });
    W->script.at(T_FAULT, [] { g_bus_down = true; });
    W->script.at(T_FAULT + 2 * S, [] { during = imu_get_status(); });
    W->script.at(T_FAULT + 3 * S, [] { g_bus_down = false; });
    CHECK(start());
    CHECK(sim::run_thread(0));
    ImuStatus st = imu_get_status();
    std::printf("  before fault: ok=%d total=%u; 2 s into outage: ok=%d recoveries=%u; 27 s after: ok=%d recoveries=%u\n",
                before.sensor_ok, before.samples_total, during.sensor_ok, during.recoveries, st.sensor_ok, st.recoveries);
    CHECK(before.sensor_ok);
    CHECK_EQ(before.samples_missed, 0u);
    CHECK(!during.sensor_ok);
    CHECK_MSG(during.recoveries >= 1, "no re-initialisation attempt within 2 s of the fault");
    CHECK_MSG(st.sensor_ok, "sensor still not recovered 27 s after the bus came back");
    CHECK(!g_reset_called);
    CHECK_MSG(g_max_kick_gap <= 2000 * MS, "watchdog gap");
}

struct Scenario { const char *name; void (*fn)(); };
static const Scenario kScenarios[] = {
    {"normal", sc_normal},
    {"builtin", sc_builtin},
    {"gesture", sc_gesture},
    {"int1_dead", sc_int1_dead},
    {"edge_drop", sc_edge_drop},
    {"first_edge_lost", sc_first_edge_lost},
    {"short_pause", sc_short_pause},
    {"spurious", sc_spurious},
    {"late_thread", sc_late_thread},
    {"i2c_outage", sc_i2c_outage},
    {"i2c_fast_fail", sc_i2c_fast_fail},
    {"two_outages", sc_two_outages},
    {"i2c_outage_forever", sc_i2c_outage_forever},
    {"sensor_hang", sc_sensor_hang},
    {"frozen", sc_frozen},
    {"frozen_forever", sc_frozen_forever},
    {"boot_no_sensor", sc_boot_no_sensor},
    {"boot_no_sensor_forever", sc_boot_no_sensor_forever},
    {"clock_wrap", sc_clock_wrap},
    {"clock_wrap_fault", sc_clock_wrap_fault},
    {"long_uptime", sc_long_uptime},
};

int main(int argc, char **argv)
{
    if (argc < 2 || std::string(argv[1]) == "--list") {
        for (auto &s : kScenarios) std::printf("%s\n", s.name);
        return 0;
    }
    for (auto &s : kScenarios) {
        if (argv[1] == std::string(s.name)) {
            s.fn();
            return chk::report((std::string("acquisition/") + s.name).c_str());
        }
    }
    std::printf("unknown scenario %s\n", argv[1]);
    return 2;
}
