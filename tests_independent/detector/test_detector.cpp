// test_detector.cpp - independent unit tests for src/motion_detector.cpp (Task B).
//
// Expectations come from include/motion_detector.h, docs/PART_B.md and README.md
// ("What Task B does"): a 4 s window (imu::kWindowLen samples) read once per second;
// enough samples / no gaps / no clipping / fresh data, else valid = false; nullptr during
// a sensor fault; integer score 0..100; Monitoring -> Candidate -> Alert -> Cooldown;
// candidate threshold 70 (README); a high match must persist before alerting; newEvent
// only on entry to Alert; cooldown ends only when its timer has elapsed AND motion
// subsided. The timer lengths and the reset threshold are not documented anywhere but the
// code; they are tested as constants and listed in the report. Revised detector
// (2026-12-05, docs/INTEGRATION.md): Candidate must persist 3 s, Alert lasts 2 s, Cooldown
// ends after the score has stayed valid and <= 35 for 10 s; clipped samples keep a window
// usable; a newest sample up to 250 ms after nowMs counts as fresh.
#include "check.h"
#include "gen.h"
#include "imu_config.h"
#include "motion_detector.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>

using synapsense::Detector;
using synapsense::Result;
using synapsense::State;
typedef std::vector<ImuSample> Win;
static const unsigned N = imu::kWindowLen;

static std::string sname(State s)
{
    switch (s) {
        case State::Monitoring: return "M";
        case State::Candidate: return "C";
        case State::Alert: return "A";
        case State::Cooldown: return "Co";
    }
    return "?";
}

// n samples of motion m at `rate`, newest sample stamped t_last (uint32 arithmetic).
static Win make_window(const gen::Motion &m, uint32_t t_last, unsigned n = N, uint32_t seed = 1,
                       double rate = 52.64, double jitter = 0.9)
{
    gen::Opts o;
    o.rate_hz = rate;
    o.seed = seed;
    o.jitter_ms = jitter;
    o.t0_ms = 0;
    Win w = gen::make(m, (n + 0.5) / rate, o);
    w.resize(n);
    const uint32_t delta = t_last - w.back().t_ms;
    for (auto &s : w) s.t_ms += delta;
    return w;
}
static Win retime(Win w, uint32_t t_last)
{
    const uint32_t delta = t_last - w.back().t_ms;
    for (auto &s : w) s.t_ms += delta;
    return w;
}
static gen::Motion shake(double f, double acc_g, double gyro_dps)
{
    const double w = 2 * gen::kPi * f;
    gen::Shake s{f, acc_g, gyro_dps, gyro_dps / gen::kRadToDeg / w};
    return [s](double t) { return gen::shake_at(s, t, -1.0, 1e9); };
}
static Result probe(const Win &w, uint32_t now)
{
    Detector d;
    return d.update(w.data(), (unsigned)w.size(), now);
}

// ---------------------------------------------------------------- validity
static void test_validity()
{
    const uint32_t T = 100000;
    const Win rest = make_window(gen::still, T - 5);

    SECTION("validity: a clean rest window is valid and scores low");
    {
        Result r = probe(rest, T);
        CHECK(r.valid);
        CHECK(r.score <= 10);
        CHECK(!r.newEvent);
        CHECK(r.state == State::Monitoring);
    }

    SECTION("validity: nullptr (sensor fault)");
    {
        Detector d;
        Result r = d.update(nullptr, N, T);
        CHECK(!r.valid);
        CHECK(!r.newEvent);
        CHECK(r.state == State::Monitoring);
        CHECK(r.score <= 100);
        Result r0 = d.update(nullptr, 0, T + 1000);
        CHECK(!r0.valid);
    }

    SECTION("validity: window length must be exactly imu::kWindowLen");
    {
        const Win longw = make_window(gen::still, T - 5, imu::kRingLen);
        for (unsigned c : {0u, 1u, 2u, N / 2, N - 1}) {
            Result r = probe(rest, T);   // reference
            (void)r;
            Detector d;
            Result rc = d.update(rest.data() + (N - c), c, T);
            CHECK_MSG(!rc.valid, "count " + std::to_string(c));
        }
        for (unsigned c : {N + 1, N + 50, imu::kRingLen}) {
            Detector d;
            Result rc = d.update(longw.data() + (imu::kRingLen - c), c, T);
            CHECK_MSG(!rc.valid, "count " + std::to_string(c));
        }
        Detector d;
        CHECK(d.update(longw.data() + (imu::kRingLen - N), N, T).valid);
    }

    SECTION("validity: freshness of the newest sample");
    {
        for (uint32_t age : {0u, 1u, 5u, 19u, 40u, 100u}) {
            Result r = probe(retime(rest, T - age), T);
            CHECK_MSG(r.valid, "age " + std::to_string(age) + " ms must count as fresh");
        }
        for (uint32_t age : {1000u, 1500u, 4000u, 60000u, 2147483648u}) {
            Result r = probe(retime(rest, T - age), T);
            CHECK_MSG(!r.valid, "age " + std::to_string(age) + " ms must count as stale");
        }
        uint32_t max_ok = 0;
        for (uint32_t age = 0; age <= 2000; age++)
            if (probe(retime(rest, T - age), T).valid) max_ok = age;
        chk::note("freshness limit found: newest sample up to " + std::to_string(max_ok) + " ms old is accepted");
        // A sample newer than nowMs happens when nowMs is read before the copy and the
        // acquisition thread stores a sample in between. Revised detector (2026-12-05):
        // such a window counts as fresh, up to 250 ms "ahead"; far ahead is stale.
        for (uint32_t ahead : {1u, 2u, 5u, 100u, 250u}) {
            Result r = probe(retime(rest, T + ahead), T);
            CHECK_MSG(r.valid, "newest sample " + std::to_string(ahead) + " ms after nowMs must count as fresh");
        }
        for (uint32_t ahead : {251u, 1000u, 60000u}) {
            Result r = probe(retime(rest, T + ahead), T);
            CHECK_MSG(!r.valid, "newest sample " + std::to_string(ahead) + " ms after nowMs must count as stale");
        }
    }

    SECTION("validity: lost samples (gaps) at start, middle and end");
    {
        for (unsigned missing : {1u, 2u, 10u}) {
            for (unsigned pos : {1u, N / 2, N - 1}) {
                Win big = make_window(gen::still, T - 5, N + missing);
                big.erase(big.begin() + pos, big.begin() + pos + missing);
                Result r = probe(big, T);
                CHECK_MSG(!r.valid, "missing " + std::to_string(missing) + " at " + std::to_string(pos));
            }
        }
        // 26 Hz spacing (every other sample lost throughout)
        Win half = make_window(gen::still, T - 5, N, 1, 26.0);
        CHECK(!probe(half, T).valid);
    }

    SECTION("validity: timing wobble that Task A documents as normal is accepted");
    {
        // ideal 52.64 Hz grid, no jitter; then one sample read late by the fallback check
        // (interval up to ~1.4 periods, next one correspondingly short) and fast-poll
        // spacing 0.6-1.4 periods (imu_config.h).
        Win base = make_window(gen::still, T - 5, N, 1, 52.64, 0.0);
        for (int late : {3, 5, 7}) {
            Win w = base;
            w[N / 2].t_ms += late;
            CHECK_MSG(probe(w, T).valid, "one sample " + std::to_string(late) + " ms late");
        }
        Win fp = base;
        for (unsigned i = 1; i < N; i++) fp[i].t_ms = fp[0].t_ms + (uint32_t)(i * 19) + ((i % 2) ? 7u : 0u);   // 26/12 ms
        fp = retime(fp, T - 5);
        CHECK(probe(fp, T).valid);
        // 52 Hz exactly and 51 Hz / 54 Hz clocks (sensor clock tolerance)
        for (double rate : {51.0, 52.0, 52.64, 54.0}) {
            Win w = make_window(gen::still, T - 5, N, 3, rate);
            CHECK_MSG(probe(w, T).valid, "rate " + std::to_string(rate));
        }
        // two periods between samples = one lost sample
        Win two = base;
        for (unsigned i = N / 2; i < N; i++) two[i].t_ms += 19;
        two = retime(two, T - 5);
        CHECK(!probe(two, T).valid);
    }

    SECTION("validity: duplicate and out-of-order timestamps");
    {
        for (unsigned pos : {1u, N / 2, N - 1}) {
            Win w = rest;
            w[pos].t_ms = w[pos - 1].t_ms;
            CHECK_MSG(!probe(w, T).valid, "duplicate timestamp at " + std::to_string(pos));
            Win d = rest;
            d[pos] = d[pos - 1];   // duplicated sample (values and time)
            CHECK_MSG(!probe(d, T).valid, "duplicated sample at " + std::to_string(pos));
        }
        Win sw = rest;
        std::swap(sw[50].t_ms, sw[51].t_ms);
        CHECK(!probe(sw, T).valid);
        Win back = rest;
        back[N - 1].t_ms = back[N - 2].t_ms - 3;
        CHECK(!probe(back, T).valid);
    }

    SECTION("validity: clipping on any axis at any position keeps the window usable");
    {
        // Revised detector (2026-12-05): clipped samples only make strong motion look a
        // little weaker; they must not turn the window into a data-quality failure.
        long bad = 0;
        for (int axis = 0; axis < 6; axis++) {
            for (int16_t v : {(int16_t)32767, (int16_t)-32768}) {
                for (unsigned pos : {0u, N / 2, N - 1}) {
                    Win w = rest;
                    if (axis < 3) w[pos].acc[axis] = v; else w[pos].gyro[axis - 3] = v;
                    if (!probe(w, T).valid) bad++;
                }
            }
        }
        CHECK_EQ(bad, 0L);
        // violent shaking that clips on every cycle still scores as a strong match
        Win clipped = make_window(shake(4.0, 20.0, 2500.0), T - 5);
        long n_clipped = 0;
        for (auto &x : clipped) {
            for (int a = 0; a < 3; a++) {
                if (x.acc[a] == 32767 || x.acc[a] == -32768 || x.gyro[a] == 32767 || x.gyro[a] == -32768) { n_clipped++; break; }
            }
        }
        Result r = probe(clipped, T);
        CHECK_MSG(n_clipped > 0, "the generator must actually clip");
        CHECK(r.valid);
        CHECK_MSG(r.score >= 70, "score " + std::to_string(r.score));
    }
}

// ---------------------------------------------------------------- score
static void test_score()
{
    const uint32_t T = 500000;
    SECTION("score: archetypal sustained rhythmic shaking is a strong match");
    const Win high = make_window(shake(4.0, 3.0, 400.0), T - 5);
    Result rh = probe(high, T);
    CHECK(rh.valid);
    CHECK(rh.score >= 70);
    CHECK(rh.score <= 100);
    chk::note("4 Hz, 3 g, 400 dps sustained: score " + std::to_string(rh.score));

    SECTION("score: no motion scores (near) zero");
    Win flat = make_window(gen::still, T - 5, N, 1, 52.64);
    for (auto &s : flat) { s.acc[0] = 20; s.acc[1] = -16; s.acc[2] = 2049; s.gyro[0] = 9; s.gyro[1] = -26; s.gyro[2] = 33; }
    Result rf = probe(flat, T);
    CHECK(rf.valid);   // frozen output is Task A's business (frozen_events); not a quality fault here
    CHECK(rf.score <= 10);

    SECTION("score: always an integer 0..100, deterministic, independent of state and time origin");
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> U(0, 1);
    long out_of_range = 0, nondet = 0, shift_diff = 0, invalid = 0;
    Detector busy;   // a detector in some other state, fed the same windows
    for (int k = 0; k < 2500; k++) {
        const int kind = k % 5;
        gen::Motion m;
        if (kind == 0) m = shake(0.1 + 25 * U(rng), 15 * U(rng), 1900 * U(rng));
        else if (kind == 1) {
            const double a = 14 * U(rng), g = 1900 * U(rng);
            const uint32_t sd = (uint32_t)k;
            m = [a, g, sd](double t) {   // deterministic pseudo-noise
                gen::Frame f{{0, 0, 1}, {0, 0, 0}};
                const double u = std::sin(1e3 * t * (1 + sd % 13)) * std::cos(37.0 * t + sd);
                f.acc[0] = a * u; f.acc[1] = a * std::sin(91.0 * t + sd); f.gyro[2] = g * u;
                return f;
            };
        } else if (kind == 2) {   // square wave
            const double f0 = 0.5 + 10 * U(rng), a = 8 * U(rng), g = 1500 * U(rng);
            m = [f0, a, g](double t) {
                gen::Frame f{{0, 0, 1}, {0, 0, 0}};
                const double sq = std::sin(2 * gen::kPi * f0 * t) >= 0 ? 1 : -1;
                f.acc[0] = a * sq; f.gyro[1] = g * sq;
                return f;
            };
        } else if (kind == 3) {   // impulses
            const double a = 15 * U(rng), every = 0.1 + 2 * U(rng);
            m = [a, every](double t) {
                gen::Frame f{{0, 0, 1}, {0, 0, 0}};
                f.acc[1] = gen::impact(std::fmod(t, every), a);
                return f;
            };
        } else {   // slow drift / posture changes
            const double a = 1.0 * U(rng), f0 = 0.05 + 0.5 * U(rng);
            m = [a, f0](double t) {
                gen::Frame f{{0, 0, 0}, {0, 0, 0}};
                const double th = a * std::sin(2 * gen::kPi * f0 * t) * 1.5;
                gen::gravity_rolled(th, f.acc);
                f.gyro[1] = a * 1.5 * 2 * gen::kPi * f0 * std::cos(2 * gen::kPi * f0 * t) * gen::kRadToDeg;
                return f;
            };
        }
        Win w = make_window(m, T - 5, N, (uint32_t)k + 11);
        // keep it valid: pull clipped values one count inside
        for (auto &s : w) for (int a = 0; a < 3; a++) {
            if (s.acc[a] == 32767) s.acc[a] = 32766;
            if (s.acc[a] == -32768) s.acc[a] = -32767;
            if (s.gyro[a] == 32767) s.gyro[a] = 32766;
            if (s.gyro[a] == -32768) s.gyro[a] = -32767;
        }
        Result r1 = probe(w, T);
        if (!r1.valid) invalid++;
        if (r1.score > 100) out_of_range++;
        Result r2 = probe(w, T);
        const uint32_t tb = T + 1000u * (uint32_t)(k + 1);
        Win wb = retime(w, tb - 5);
        Result r3 = busy.update(wb.data(), N, tb);   // state-dependent? must not be
        if (r2.score != r1.score || r3.score != r1.score) nondet++;
        Win ws = retime(w, 4294967295u - 1000u);   // window straddles the uint32 wrap
        Result r4 = probe(ws, 4294967295u - 995u);
        Win ws2 = retime(w, 1500u);
        Result r5 = probe(ws2, 1505u);
        if (r4.score != r1.score || r5.score != r1.score || !r4.valid || !r5.valid) shift_diff++;
    }
    CHECK_EQ(out_of_range, 0L);
    CHECK_EQ(invalid, 0L);
    CHECK_EQ(nondet, 0L);
    CHECK_EQ(shift_diff, 0L);

    SECTION("score: full-scale input");
    Win fs = make_window(gen::still, T - 5);
    for (unsigned i = 0; i < N; i++) {
        const int16_t v = (i % 2) ? 32766 : -32766;
        for (int a = 0; a < 3; a++) { fs[i].acc[a] = v; fs[i].gyro[a] = (int16_t)-v; }
    }
    Result rfs = probe(fs, T);
    CHECK(rfs.valid);
    CHECK(rfs.score <= 100);
}

// ---------------------------------------------------------------- state machine
enum Kind { K_WIN, K_NULL, K_STALE };
struct Step {
    Kind kind;
    const Win *w;
    uint32_t dt;
};
struct Driver {
    Detector d;
    uint32_t now;
    State prev = State::Monitoring;
    long invariant_fail = 0;
    explicit Driver(uint32_t t0) : now(t0) {}
    Result step(Kind k, const Win *w, uint32_t dt)
    {
        now += dt;
        Result r;
        if (k == K_NULL) r = d.update(nullptr, N, now);
        else {
            Win x = retime(*w, k == K_STALE ? now - 5000 : now - 5);
            r = d.update(x.data(), N, now);
        }
        // newEvent exactly on entry to Alert
        const bool entry = (r.state == State::Alert && prev != State::Alert);
        if (r.newEvent != entry) invariant_fail++;
        if (r.score > 100) invariant_fail++;
        prev = r.state;
        return r;
    }
};

// Reference model built only from the documented / tested constants.
struct Model {
    State s = State::Monitoring;
    uint32_t since = 0;
    bool quiet = false;
    uint32_t quiet_since = 0;
    bool step(bool valid, unsigned score, uint32_t now)
    {
        const uint32_t el = now - since;
        State n = s;
        if (s == State::Monitoring) { if (valid && score >= 70) n = State::Candidate; }
        else if (s == State::Candidate) { if (!valid || score < 70) n = State::Monitoring; else if (el >= 3000) n = State::Alert; }
        else if (s == State::Alert) { if (el >= 2000) n = State::Cooldown; }
        else {
            if (valid && score <= 35) {
                if (!quiet) { quiet = true; quiet_since = now; }
                else if (now - quiet_since >= 10000) n = State::Monitoring;
            } else {
                quiet = false;
            }
        }
        const bool ev = (n == State::Alert && s != State::Alert);
        if (n != s) { since = now; quiet = false; }
        s = n;
        return ev;
    }
};

static void test_state_machine()
{
    const uint32_t T0 = 1000000;
    const Win high = make_window(shake(4.0, 3.0, 400.0), T0);
    const Win rest = make_window(gen::still, T0);

    SECTION("state: find windows scoring exactly 34/35/36/69/70/71");
    std::map<unsigned, Win> by_score;
    for (int i = 0; i <= 6000; i++) {
        const double a = 0.05 + i * 0.0004;
        Win w = make_window(shake(4.0, a, 130.0 * a), T0);
        Result r = probe(w, T0 + 5);
        if (r.valid && !by_score.count(r.score)) by_score[r.score] = w;
    }
    bool have = true;
    for (unsigned s : {34u, 35u, 36u, 69u, 70u, 71u}) {
        if (!by_score.count(s)) { chk::note("no window with score " + std::to_string(s)); have = false; }
    }
    CHECK(have);
    if (!have) return;
    const Win &w34 = by_score[34], &w35 = by_score[35], &w36 = by_score[36];
    const Win &w69 = by_score[69], &w70 = by_score[70], &w71 = by_score[71];
    (void)w34; (void)w71;

    SECTION("state: sustained high match at 1 Hz -> C C C A(new) A Co Co ...");
    {
        Driver D(T0);
        std::string got, want = "C C C A* A Co Co Co Co Co Co Co Co Co Co Co Co Co Co Co ";
        for (int k = 0; k < 20; k++) {
            Result r = D.step(K_WIN, &high, 1000);
            got += sname(r.state) + (r.newEvent ? "*" : "") + " ";
        }
        CHECK_EQ(got, want);
        // a 2-minute episode: still no second event
        long events = 0;
        for (int k = 0; k < 120; k++) events += D.step(K_WIN, &high, 1000).newEvent;
        CHECK_EQ(events, 0L);
        CHECK(D.prev == State::Cooldown);
        CHECK_EQ(D.invariant_fail, 0L);
    }

    SECTION("state: candidate threshold 70");
    {
        Driver D(T0);
        for (int k = 0; k < 5; k++) CHECK(D.step(K_WIN, &w69, 1000).state == State::Monitoring);
        CHECK(D.step(K_WIN, &w70, 1000).state == State::Candidate);
        CHECK(D.step(K_WIN, &w69, 1000).state == State::Monitoring);   // drop below 70 -> back
        CHECK(D.step(K_WIN, &w70, 1000).state == State::Candidate);
        CHECK(D.step(K_NULL, nullptr, 1000).state == State::Monitoring);   // fault -> back
        CHECK(D.step(K_WIN, &w70, 1000).state == State::Candidate);
        CHECK(D.step(K_STALE, &w70, 1000).state == State::Monitoring);   // stale -> back
        CHECK(D.step(K_WIN, &high, 1000).state == State::Candidate);
        CHECK(D.step(K_STALE, &high, 0).state == State::Monitoring);
        CHECK_EQ(D.invariant_fail, 0L);
    }

    SECTION("state: candidate must persist 3000 ms (score >= 70 at every update)");
    {
        Driver D(T0);
        CHECK(D.step(K_WIN, &w70, 1000).state == State::Candidate);
        Result r = D.step(K_WIN, &w70, 1000);
        CHECK(r.state == State::Candidate && !r.newEvent);
        r = D.step(K_WIN, &w70, 1000);
        CHECK(r.state == State::Candidate && !r.newEvent);
        r = D.step(K_WIN, &w70, 999);   // 2999 ms after entry
        CHECK(r.state == State::Candidate && !r.newEvent);
        r = D.step(K_WIN, &w70, 1);     // 3000 ms
        CHECK(r.state == State::Alert && r.newEvent);
        // irregular spacing: one late update is enough
        Driver E(T0);
        E.step(K_WIN, &high, 1000);
        r = E.step(K_WIN, &high, 3500);
        CHECK(r.state == State::Alert && r.newEvent);
        // a 69 in between restarts the count
        Driver F(T0);
        F.step(K_WIN, &high, 1000);
        F.step(K_WIN, &high, 1000);
        F.step(K_WIN, &high, 1000);
        CHECK(F.step(K_WIN, &w69, 500).state == State::Monitoring);
        CHECK(F.step(K_WIN, &high, 500).state == State::Candidate);
        CHECK(F.step(K_WIN, &high, 1000).state == State::Candidate);
        CHECK(F.step(K_WIN, &high, 1000).state == State::Candidate);
        CHECK(F.step(K_WIN, &high, 1000).newEvent);
        CHECK_EQ(D.invariant_fail + E.invariant_fail + F.invariant_fail, 0L);
    }

    SECTION("state: Alert lasts 2000 ms whatever the input; newEvent only once");
    {
        for (int variant = 0; variant < 4; variant++) {
            Driver D(T0);
            D.step(K_WIN, &high, 1000);
            D.step(K_WIN, &high, 1000);
            D.step(K_WIN, &high, 1000);
            Result r = D.step(K_WIN, &high, 1000);
            CHECK(r.newEvent);
            const Kind k = variant == 0 ? K_WIN : variant == 1 ? K_NULL : variant == 2 ? K_STALE : K_WIN;
            const Win *w = variant == 3 ? &rest : &high;
            r = D.step(k, w, 500);
            CHECK(r.state == State::Alert && !r.newEvent);
            r = D.step(k, w, 1499);    // 1999
            CHECK(r.state == State::Alert && !r.newEvent);
            r = D.step(k, w, 1);       // 2000
            CHECK_MSG(r.state == State::Cooldown && !r.newEvent, "variant " + std::to_string(variant));
            CHECK_EQ(D.invariant_fail, 0L);
        }
    }

    SECTION("state: Cooldown ends only after 10 s of continuous valid score <= 35");
    {
        auto to_cooldown = [&](Driver &D) {
            for (int k = 0; k < 6; k++) D.step(K_WIN, &high, 1000);
            CHECK(D.prev == State::Cooldown);
        };
        Driver D(T0);
        to_cooldown(D);
        CHECK(D.step(K_WIN, &rest, 1000).state == State::Cooldown);   // quiet starts here
        CHECK(D.step(K_WIN, &rest, 9999).state == State::Cooldown);   // 9999 ms quiet
        CHECK(D.step(K_WIN, &w35, 1).state == State::Monitoring);     // 10000 ms, 35 counts as quiet
        Driver E(T0);                                                 // a 36 restarts the quiet time
        to_cooldown(E);
        E.step(K_WIN, &rest, 1000);
        CHECK(E.step(K_WIN, &rest, 8000).state == State::Cooldown);
        CHECK(E.step(K_WIN, &w36, 1000).state == State::Cooldown);
        CHECK(E.step(K_WIN, &w34, 1000).state == State::Cooldown);    // quiet again from here
        CHECK(E.step(K_WIN, &rest, 9999).state == State::Cooldown);
        CHECK(E.step(K_WIN, &rest, 1).state == State::Monitoring);
        Driver F(T0);                                                 // invalid input restarts it too
        to_cooldown(F);
        F.step(K_WIN, &rest, 1000);
        F.step(K_WIN, &rest, 9000);
        CHECK(F.step(K_NULL, nullptr, 500).state == State::Cooldown);
        CHECK(F.step(K_STALE, &rest, 500).state == State::Cooldown);
        CHECK(F.step(K_WIN, &rest, 1000).state == State::Cooldown);
        CHECK(F.step(K_WIN, &rest, 10000).state == State::Monitoring);
        Driver G(T0);                                                 // between the thresholds: hysteresis
        to_cooldown(G);
        for (int k = 0; k < 60; k++) CHECK(G.step(K_WIN, k % 2 ? &w69 : &w36, 1000).state == State::Cooldown);
        // one episode with pauses: 2 s of shaking every 7 s for 2 minutes -> no second event
        long events = 0;
        for (int k = 0; k < 120; k++) events += G.step(K_WIN, (k % 7) < 2 ? &high : &rest, 1000).newEvent;
        CHECK_EQ(events, 0L);
        CHECK(G.prev == State::Cooldown);
        // after 10 s of quiet a new sustained episode gives a second event
        for (int k = 0; k < 11; k++) G.step(K_WIN, &rest, 1000);
        CHECK(G.prev == State::Monitoring);
        G.step(K_WIN, &high, 1000);
        G.step(K_WIN, &high, 1000);
        G.step(K_WIN, &high, 1000);
        CHECK(G.step(K_WIN, &high, 1000).newEvent);
        CHECK_EQ(D.invariant_fail + E.invariant_fail + F.invariant_fail + G.invariant_fail, 0L);
    }

    SECTION("state: invalid input in Monitoring stays Monitoring");
    {
        Driver D(T0);
        for (int k = 0; k < 10; k++) {
            Result r = D.step(k % 2 ? K_NULL : K_STALE, &high, 1000);
            CHECK(r.state == State::Monitoring && !r.valid && !r.newEvent);
        }
    }

    SECTION("state: stateName");
    CHECK_EQ(std::string(synapsense::stateName(State::Monitoring)), std::string("Monitoring"));
    CHECK_EQ(std::string(synapsense::stateName(State::Candidate)), std::string("Candidate"));
    CHECK_EQ(std::string(synapsense::stateName(State::Alert)), std::string("Alert"));
    CHECK_EQ(std::string(synapsense::stateName(State::Cooldown)), std::string("Cooldown"));

    // ------------------------------------------------------------ wrap-around
    SECTION("state: identical behaviour across the uint32 millisecond wrap");
    {
        std::vector<Step> script;
        auto add = [&](Kind k, const Win *w, uint32_t dt, int times) { for (int i = 0; i < times; i++) script.push_back({k, w, dt}); };
        add(K_WIN, &rest, 1000, 3);
        add(K_WIN, &high, 1000, 10);     // event 1
        add(K_WIN, &rest, 1000, 12);     // 10 s quiet: re-armed
        add(K_WIN, &w70, 700, 4);        // 2100 ms of candidate: too short
        add(K_NULL, nullptr, 1000, 2);
        add(K_WIN, &high, 1013, 9);      // event 2
        add(K_WIN, &w36, 1000, 5);
        add(K_WIN, &w35, 999, 12);       // 10.99 s quiet: re-armed
        add(K_WIN, &high, 1000, 6);      // event 3
        auto run = [&](uint32_t start) {
            Driver D(start);
            std::vector<Result> out;
            for (auto &s : script) out.push_back(D.step(s.kind, s.w, s.dt));
            CHECK_EQ(D.invariant_fail, 0L);
            return out;
        };
        const std::vector<Result> ref = run(T0);
        long events = 0;
        for (auto &r : ref) events += r.newEvent;
        CHECK_EQ(events, 3L);
        long mism = 0;
        uint32_t total = 0;
        for (auto &s : script) total += s.dt;
        for (uint32_t back = 0; back <= total + 6000; back += 137) {
            const uint32_t start = 0u - back;   // the wrap happens `back` ms into the run
            std::vector<Result> got = run(start);
            for (size_t i = 0; i < ref.size(); i++) {
                if (got[i].state != ref[i].state || got[i].newEvent != ref[i].newEvent ||
                    got[i].valid != ref[i].valid || got[i].score != ref[i].score) {
                    if (mism < 3) CHECK_MSG(false, "start " + std::to_string(start) + " step " + std::to_string(i));
                    mism++;
                }
            }
        }
        CHECK_EQ(mism, 0L);
    }

    // ------------------------------------------------------------ fuzz vs reference model
    SECTION("state: 30000 random steps against the reference model (incl. wrap)");
    {
        const Win *wins[] = {&high, &rest, &w69, &w70, &w71, &w34, &w35, &w36};
        std::mt19937 rng(2026);
        const uint32_t dts[] = {1, 500, 999, 1000, 1001, 1999, 2000, 2001, 2999, 3000, 3001, 9999, 10000, 10001};
        long mism = 0, alerts = 0, cooldown_exits = 0;
        for (int run = 0; run < 30; run++) {
            const uint32_t start = (run % 3 == 0) ? 0u - (uint32_t)(rng() % 60000) : (uint32_t)rng();
            Driver D(start);
            Model M;
            int phase = 0, phase_left = 0;   // 0 active, 1 quiet, 2 anything: so every state is reached
            for (int k = 0; k < 1000; k++) {
                if (phase_left-- <= 0) { phase = (int)(rng() % 3); phase_left = 1 + (int)(rng() % 20); }
                const int pick = (int)(rng() % 12);
                Kind kind = pick < 10 ? K_WIN : pick < 11 ? K_NULL : K_STALE;
                const Win *w = wins[rng() % 8];
                if (phase == 0 && pick < 8) w = (rng() % 2) ? &high : &w70;
                if (phase == 1 && pick < 11) { kind = K_WIN; w = (rng() % 3) ? &rest : ((rng() % 2) ? &w34 : &w35); }
                const uint32_t dt = (rng() % 3 == 0) ? dts[rng() % 14] : 1000u + (uint32_t)(rng() % 40);
                const State before = D.prev;
                Result r = D.step(kind, w, dt);
                alerts += r.newEvent;
                cooldown_exits += (before == State::Cooldown && r.state == State::Monitoring);
                const bool ev = M.step(r.valid, r.score, D.now);
                if (r.state != M.s || r.newEvent != ev) {
                    if (mism < 3) CHECK_MSG(false, "run " + std::to_string(run) + " step " + std::to_string(k) +
                                                       " got " + sname(r.state) + " model " + sname(M.s));
                    mism++;
                    M.s = r.state;   // resync
                }
                if (kind != K_WIN && r.valid) mism++;
            }
            CHECK_EQ(D.invariant_fail, 0L);
        }
        CHECK_EQ(mism, 0L);
        CHECK(alerts > 150 && cooldown_exits > 150);   // the fuzz really cycles through all states
        chk::note("fuzz: " + std::to_string(alerts) + " alerts, " + std::to_string(cooldown_exits) + " cooldown exits");
    }
}

int main()
{
    test_validity();
    test_score();
    test_state_machine();
    return chk::report("detector");
}
