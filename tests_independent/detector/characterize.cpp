// characterize.cpp - characterise the Task B detector with independently generated
// signals, and replay data/synthetic/*.csv, through the firmware's own flow (newest
// 208 samples copied once per 1000 ms of imu time, update(window, count, now)).
//
//   characterize <csv files...>
//
// Prints tables. The few checks that can fail come from documented claims:
//   * PART_B.md: the supplied synthetic files give one event for the seizure file and
//     zero for rest / walking / brushing / clapping (checked at every phase of the 1 s
//     detection grid, since the firmware's grid phase relative to the motion is arbitrary);
//   * brief section 5: an isolated impact must not alert;
//   * README: one event per sustained episode; sustained rhythmic shaking is detected.
// Everything else is reported as characterisation (RISK / NOTE in the summary).
#include "check.h"
#include "gen.h"
#include "imu_config.h"
#include "motion_detector.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using synapsense::Detector;
using synapsense::State;
static const unsigned N = imu::kWindowLen;

struct Outcome {
    int events = 0;
    double first_event_s = -1;   // relative to the motion onset
    unsigned max_score = 0;
    int cand_ticks = 0;
    int ticks = 0;
    int invalid_ticks = 0;
    std::vector<double> event_times_s;
};

// Simulate `seconds` of motion m (onset at onset_s) sampled at `rate`; the detection
// grid is offset from the stream start by phase_ms.
static Outcome simulate(const gen::Motion &m, double seconds, double onset_s, uint32_t phase_ms, uint32_t seed,
                        double rate = 52.64)
{
    gen::Opts o;
    o.rate_hz = rate;
    o.seed = seed;
    o.t0_ms = 1000 + phase_ms;
    std::vector<ImuSample> s = gen::make(m, seconds, o);
    Detector d;
    const uint32_t first_tick = 2000;
    const uint32_t n_ticks = (uint32_t)(seconds) + 1;
    auto ticks = gen::replay(d, s, first_tick, 1000, n_ticks, N);
    Outcome out;
    const double onset_ms = o.t0_ms + onset_s * 1000.0;
    for (auto &t : ticks) {
        out.ticks++;
        if (!t.r.valid) { out.invalid_ticks++; continue; }
        out.max_score = std::max(out.max_score, t.r.score);
        if (t.r.state == State::Candidate) out.cand_ticks++;
        if (t.r.newEvent) {
            out.events++;
            const double rel = (t.now - onset_ms) / 1000.0;
            out.event_times_s.push_back(rel);
            if (out.first_event_s < 0) out.first_event_s = rel;
        }
    }
    return out;
}

// ---------------------------------------------------------------- CSV replay
struct Csv {
    std::vector<ImuSample> s;
    double clonic_from = -1, clonic_to = -1;   // from "# labels=" (seizure file)
};
static bool read_csv(const char *path, Csv &c)
{
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        if (line[0] == '#') {
            size_t p = line.find("clonic:");
            if (p != std::string::npos) std::sscanf(line.c_str() + p, "clonic:%lf-%lfs", &c.clonic_from, &c.clonic_to);
            continue;
        }
        long v[7];
        if (std::sscanf(line.c_str(), "%ld,%ld,%ld,%ld,%ld,%ld,%ld", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) != 7) continue;
        ImuSample s;
        s.t_ms = (uint32_t)v[0];
        for (int k = 0; k < 3; k++) { s.acc[k] = (int16_t)v[1 + k]; s.gyro[k] = (int16_t)v[4 + k]; }
        c.s.push_back(s);
    }
    return !c.s.empty();
}

static void replay_files(int argc, char **argv)
{
    std::printf("\n### Replay of data/synthetic (10 phases of the 1 s detection grid; also re-timed to 52.64 Hz)\n\n");
    std::printf("| file | events per phase (0,100..900 ms) | event times (s from file start) | max score | events @52.64 Hz |\n|---|---|---|---|---|\n");
    for (int i = 1; i < argc; i++) {
        Csv c;
        SECTION(std::string("replay ") + argv[i]);
        CHECK_MSG(read_csv(argv[i], c), argv[i]);
        if (c.s.empty()) continue;
        const std::string name = std::strrchr(argv[i], '/') ? std::strrchr(argv[i], '/') + 1 : argv[i];
        const bool seizure = name.find("seizure") != std::string::npos;
        const uint32_t t0 = c.s[0].t_ms;
        const uint32_t span = c.s.back().t_ms - t0;
        std::string per_phase, times;
        unsigned maxs = 0;
        int bad_phases = 0;
        for (uint32_t ph = 0; ph < 1000; ph += 100) {
            Detector d;
            auto ticks = gen::replay(d, c.s, t0 + ph, 1000, span / 1000 + 2, N);
            int ev = 0;
            for (auto &t : ticks) {
                if (t.r.valid) maxs = std::max(maxs, t.r.score);
                if (t.r.newEvent) {
                    ev++;
                    const double ts = (t.now - t0) / 1000.0;
                    if (ph == 0 || ph == 500) { char b[32]; std::snprintf(b, sizeof b, "%s%.0f", times.empty() ? "" : ",", ts); times += b; }
                    if (seizure && c.clonic_from >= 0)
                        CHECK_MSG(ts >= c.clonic_from && ts <= c.clonic_to + 4.0,
                                  "seizure event at " + std::to_string(ts) + " s outside the clonic phase");
                }
            }
            per_phase += (per_phase.empty() ? "" : ",") + std::to_string(ev);
            if (ev != (seizure ? 1 : 0)) bad_phases++;
        }
        CHECK_EQ_MSG(bad_phases, 0, name + " expected " + (seizure ? "1 event" : "0 events") + " at every phase: " + per_phase);
        // the same samples on the real board's 52.64 Hz clock
        std::vector<ImuSample> fast = c.s;
        for (size_t k = 0; k < fast.size(); k++) fast[k].t_ms = t0 + (uint32_t)((fast[k].t_ms - t0) * (52.0 / 52.64));
        Detector d2;
        int ev2 = 0;
        for (auto &t : gen::replay(d2, fast, t0, 1000, span / 1000 + 2, N)) ev2 += t.r.newEvent;
        std::printf("| %s | %s | %s | %u | %d |\n", name.c_str(), per_phase.c_str(), times.c_str(), maxs, ev2);
    }
}

// ---------------------------------------------------------------- tables
static gen::Motion shaking(const gen::Shake &s, double on, double off)
{
    return [s, on, off](double t) { return gen::shake_at(s, t, on, off); };
}

static void freq_amp_table(bool matched)
{
    const double fs[] = {0.5, 1, 1.5, 2, 2.5, 3, 4, 5, 6, 8, 10, 12};
    const double as[] = {0.1, 0.25, 0.5, 0.75, 1, 1.5, 2, 3, 4, 6};
    std::printf("\n### Sustained shaking, 30 s (%s): seconds from onset to alert (median of 3 grid phases); "
                "'-' = no alert; k/3 = alerts at k phases; [max score]\n\n",
                matched ? "rotation matched to acceleration, r_eff 0.135 m, <= 60 deg, <= 1800 dps"
                        : "pure translation, no rotation");
    std::printf("| f \\ A (g) |");
    for (double a : as) std::printf(" %g |", a);
    std::printf("\n|---|");
    for (size_t i = 0; i < sizeof as / sizeof as[0]; i++) std::printf("---|");
    std::printf("\n");
    for (double f : fs) {
        std::printf("| %g Hz |", f);
        for (double a : as) {
            gen::Shake s = matched ? gen::matched_shake(f, a) : gen::translation_shake(f, a);
            std::vector<double> t;
            unsigned maxs = 0;
            int multi = 0;
            for (uint32_t ph : {0u, 333u, 667u}) {
                Outcome o = simulate(shaking(s, 6.0, 36.0), 50.0, 6.0, ph, 3 + ph);
                maxs = std::max(maxs, o.max_score);
                if (o.events > 0) t.push_back(o.first_event_s);
                if (o.events > 1) multi++;
            }
            std::sort(t.begin(), t.end());
            char cell[48];
            if (t.size() == 3) std::snprintf(cell, sizeof cell, "%.1f", t[1]);
            else if (t.empty()) std::snprintf(cell, sizeof cell, "-");
            else std::snprintf(cell, sizeof cell, "%zu/3", t.size());
            std::printf(" %s%s [%u] |", cell, multi ? "!" : "", maxs);
            if (matched && f >= 3 && f <= 5 && a >= 2 && a <= 4) {
                SECTION("sustained vigorous rhythmic shaking is detected once");
                CHECK_MSG(t.size() == 3 && multi == 0, "f=" + std::to_string(f) + " A=" + std::to_string(a));
            }
        }
        std::printf("\n");
    }
    std::printf("('!' = more than one event during one 30 s episode)\n");
}

// Fine sweep of the slow end, where clonic jerking ends up (brief: rhythmic jerking
// that slows). Displacement amplitude A*g/w^2 shows which cells are physically plausible.
static void low_freq_table()
{
    std::printf("\n### Slow shaking, fine sweep (matched rotation, 30 s): onset-to-alert s or '-' [max score]\n\n");
    const double as[] = {0.25, 0.5, 1, 1.5, 2, 3};
    std::printf("| f | displacement at 1 g |");
    for (double a : as) std::printf(" %g g |", a);
    std::printf("\n|---|---|");
    for (size_t i = 0; i < sizeof as / sizeof as[0]; i++) std::printf("---|");
    std::printf("\n");
    for (int k = 6; k <= 20; k++) {
        const double f = k / 10.0;
        const double w = 2 * gen::kPi * f;
        std::printf("| %.1f Hz | %.0f cm |", f, 100.0 * gen::kG / (w * w));
        for (double a : as) {
            std::vector<double> t;
            unsigned maxs = 0;
            for (uint32_t ph : {0u, 333u, 667u}) {
                Outcome o = simulate(shaking(gen::matched_shake(f, a), 6.0, 36.0), 50.0, 6.0, ph, 3 + ph);
                maxs = std::max(maxs, o.max_score);
                if (o.events > 0) t.push_back(o.first_event_s);
            }
            std::sort(t.begin(), t.end());
            if (t.size() == 3) std::printf(" %.1f [%u] |", t[1], maxs);
            else if (t.empty()) std::printf(" - [%u] |", maxs);
            else std::printf(" %zu/3 [%u] |", t.size(), maxs);
        }
        std::printf("\n");
    }
}

static void duration_table()
{
    std::printf("\n### Burst duration needed to alert (matched rotation; alerts out of 10 grid phases)\n\n");
    const double ds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0};
    std::printf("| f, A |");
    for (double d : ds) std::printf(" %gs |", d);
    std::printf("\n|---|");
    for (size_t i = 0; i < sizeof ds / sizeof ds[0]; i++) std::printf("---|");
    std::printf("\n");
    for (double f : {2.5, 4.0, 6.0}) {
        for (double a : {1.0, 2.0, 3.0, 5.0}) {
            std::printf("| %g Hz, %g g |", f, a);
            for (double dur : ds) {
                int hits = 0;
                for (uint32_t ph = 0; ph < 1000; ph += 100) {
                    Outcome o = simulate(shaking(gen::matched_shake(f, a), 6.0, 6.0 + dur), 25.0, 6.0, ph, 17 + ph);
                    hits += o.events > 0;
                }
                std::printf(" %d/10 |", hits);
            }
            std::printf("\n");
        }
    }
}

// ---- everyday activities and seizure-like motion
static double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

struct Activity {
    const char *name;
    double seconds;
    double onset;
    gen::Motion m;
    int must_not_alert;   // 1 = documented requirement (brief: isolated impacts / rest)
};

static gen::Motion arm_swing(double f, double deg, double lin_g, double step_g)
{
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        const double w = 2 * gen::kPi * f;
        const double th = deg / gen::kRadToDeg * std::sin(w * t);
        gen::gravity_rolled(th, fr.acc);
        fr.gyro[1] = deg * w * std::cos(w * t);
        fr.acc[0] += lin_g * std::sin(w * t + gen::kPi / 2);
        const double step = std::pow(std::max(0.0, std::sin(2 * w * t)), 3);
        fr.acc[2] += step_g * step;
        fr.acc[1] += 0.05 * std::sin(2 * w * t);
        return fr;
    };
}

static gen::Motion strokes(double f, double lin_g, double deg, double on_s, double off_s, double start, double end)
{
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        double env = 0;
        if (t >= start && t < end) {
            const double c = std::fmod(t - start, on_s + off_s);
            env = c > on_s ? 0.0 : clamp01(c / 0.2) * clamp01((on_s - c) / 0.2);
        }
        const double w = 2 * gen::kPi * f;
        const double th = env * deg / gen::kRadToDeg * std::sin(w * t);
        gen::gravity_rolled(th, fr.acc);
        fr.gyro[1] = env * deg * w * std::cos(w * t);
        fr.acc[0] += env * lin_g * std::sin(w * t + 0.3);
        fr.acc[1] += env * 0.25 * lin_g * std::sin(w * t + 1.1);
        return fr;
    };
}

static gen::Motion claps(double rate_hz, double g_lo, double g_hi, double deg, double start, double end, uint32_t seed)
{
    std::vector<std::pair<double, double>> times;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> U(0, 1);
    for (double t = start; t < end; t += (1.0 / rate_hz) * (0.9 + 0.2 * U(rng))) times.push_back({t, g_lo + (g_hi - g_lo) * U(rng)});
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        double env = (t >= start && t < end) ? 1.0 : 0.0;
        const double w = 2 * gen::kPi * rate_hz;
        gen::gravity_rolled(env * deg / gen::kRadToDeg * std::sin(w * t), fr.acc);
        fr.gyro[1] = env * deg * w * std::cos(w * t);
        for (auto &c : times) {
            const double dt = t - c.first;
            if (dt >= 0 && dt < 0.12) {
                fr.acc[1] += gen::impact(dt, c.second);
                fr.gyro[0] += 25.0 * c.second * std::exp(-dt / 0.02);
            }
        }
        return fr;
    };
}

static gen::Motion typing(uint32_t seed)
{
    std::vector<double> taps;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> U(0, 1);
    for (double t = 0.5; t < 120; t += 0.12 + 0.2 * U(rng)) taps.push_back(t);
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        const double th = (1.5 * std::sin(2 * gen::kPi * 0.3 * t) + 0.7 * std::sin(2 * gen::kPi * 1.7 * t)) / gen::kRadToDeg;
        gen::gravity_rolled(th, fr.acc);
        fr.gyro[1] = 1.5 * 2 * gen::kPi * 0.3 * std::cos(2 * gen::kPi * 0.3 * t) + 0.7 * 2 * gen::kPi * 1.7 * std::cos(2 * gen::kPi * 1.7 * t);
        auto it = std::upper_bound(taps.begin(), taps.end(), t);
        if (it != taps.begin()) {
            const double dt = t - *(it - 1);
            fr.acc[2] += gen::impact(dt, 0.08, 0.01, 30.0);
            fr.gyro[0] += 4.0 * std::exp(-dt / 0.02);
        }
        return fr;
    };
}

static gen::Motion impacts_at(std::vector<double> at, double peak_g, double jolt_dps)
{
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        gen::gravity_rolled(0.0, fr.acc);
        for (double a : at) {
            const double dt = t - a;
            if (dt >= 0 && dt < 0.15) {
                fr.acc[2] += gen::impact(dt, peak_g);
                fr.acc[0] += gen::impact(dt, 0.4 * peak_g, 0.015, 14.0);
                fr.gyro[1] += jolt_dps * std::exp(-dt / 0.03) * std::cos(2 * gen::kPi * 8 * dt);
            }
        }
        return fr;
    };
}

static gen::Motion bursts(double f, double a, double on_s, double off_s, double start, double end)
{
    gen::Shake s = gen::matched_shake(f, a);
    return [=](double t) {
        if (t < start || t >= end) return gen::shake_at(s, t, 1e9, 1e9);
        const double c = std::fmod(t - start, on_s + off_s);
        const double t_on = t - c;
        return gen::shake_at(s, t, t_on, t_on + on_s);
    };
}

// Tonic-clonic-like: tonic stiffening with a fine 9 Hz tremor, then clonic jerks whose
// rate falls f0 -> f1 and amplitude a0 -> a1 (g), with matched rotation.
static gen::Motion tonic_clonic(double t_tonic, double t_clonic, double t_end, double f0, double f1, double a0, double a1)
{
    return [=](double t) {
        gen::Frame fr{{0, 0, 0}, {0, 0, 0}};
        if (t < t_tonic || t >= t_end) { gen::gravity_rolled(0.0, fr.acc); return fr; }
        if (t < t_clonic) {
            const double hold = 0.6 * clamp01((t - t_tonic) / 2.0);
            gen::gravity_rolled(hold + 0.02 * std::sin(2 * gen::kPi * 9 * t), fr.acc);
            fr.gyro[1] = 0.02 * 2 * gen::kPi * 9 * std::cos(2 * gen::kPi * 9 * t) * gen::kRadToDeg;
            fr.acc[0] += 0.12 * std::sin(2 * gen::kPi * 9 * t);
            return fr;
        }
        const double dur = t_end - t_clonic, tau = t - t_clonic;
        const double f = f0 + (f1 - f0) * tau / dur;
        const double ph = 2 * gen::kPi * (f0 * tau + (f1 - f0) * tau * tau / (2 * dur));
        const double a = a0 + (a1 - a0) * tau / dur;
        gen::Shake s = gen::matched_shake(f, a);
        const double w = 2 * gen::kPi * f;
        gen::gravity_rolled(0.6 + s.theta_rad * std::sin(ph), fr.acc);
        const double jerk = std::pow(std::sin(ph), 3) + 0.3 * std::sin(2 * ph);
        fr.acc[0] += -a * jerk;
        fr.acc[1] += 0.3 * a * std::sin(ph + 0.5);
        fr.gyro[1] = s.theta_rad * w * std::cos(ph) * gen::kRadToDeg;
        return fr;
    };
}

static void activities()
{
    std::vector<Activity> acts = {
        {"rest (still)", 60, 0, gen::still, 1},
        {"walking, 0.9 Hz swing +/-25 deg, 0.35 g steps", 60, 0, arm_swing(0.9, 25, 0.25, 0.35), 0},
        {"brisk walking, 1.0 Hz +/-35 deg, 0.6 g steps", 60, 0, arm_swing(1.0, 35, 0.4, 0.6), 0},
        {"jogging, 1.3 Hz +/-25 deg, 0.4 g swing, 0.8 g steps", 60, 0, arm_swing(1.3, 25, 0.4, 0.8), 0},
        {"running, 1.4 Hz +/-30 deg, 0.5 g swing, 1.0 g steps", 60, 0, arm_swing(1.4, 30, 0.5, 1.0), 0},
        {"running, 1.4 Hz +/-45 deg, 1.0 g swing, 1.5 g steps", 60, 0, arm_swing(1.4, 45, 1.0, 1.5), 0},
        {"running, 1.4 Hz -/+45 deg (opposite phase), 1.0 g, 1.5 g", 60, 0, arm_swing(1.4, -45, 1.0, 1.5), 0},
        {"brushing teeth, continuous 4.5 Hz, 0.9 g, +/-8 deg", 60, 2, strokes(4.5, 0.9, 8, 1e9, 0, 2, 62), 0},
        {"brushing teeth, continuous 4.5 Hz, 0.9 g, -/+8 deg (opposite phase)", 60, 2, strokes(4.5, 0.9, -8, 1e9, 0, 2, 62), 0},
        {"brushing teeth, continuous 4.5 Hz, 1.2 g, +/-8 deg", 60, 2, strokes(4.5, 1.2, 8, 1e9, 0, 2, 62), 0},
        {"brushing teeth, vigorous 5 Hz, 1.5 g, +/-12 deg", 60, 2, strokes(5.0, 1.5, 12, 1e9, 0, 2, 62), 0},
        {"brushing teeth, 4 s on / 1.5 s off (as data/synthetic)", 60, 2, strokes(4.5, 0.9, 8, 4.0, 1.5, 2, 62), 0},
        {"brushing teeth, 6 s on / 1 s off", 60, 2, strokes(4.5, 0.9, 8, 6.0, 1.0, 2, 62), 0},
        {"brushing teeth, 1.2 g, 4 s on / 1.5 s off", 60, 2, strokes(4.5, 1.2, 8, 4.0, 1.5, 2, 62), 0},
        {"clapping 2 Hz, 6-10 g impacts, +/-15 deg", 30, 2, claps(2.0, 6, 10, 15, 2, 32, 5), 0},
        {"applause 4 Hz for 8 s, 3-5 g, +/-10 deg", 20, 4, claps(4.0, 3, 5, 10, 4, 12, 6), 0},
        {"typing-like small motion (taps 0.08 g, +/-2 deg)", 60, 0, typing(9), 0},
        {"single impact: 8 g slap + 300 dps jolt", 30, 10, impacts_at({10.0}, 8, 300), 1},
        {"single hard impact: 14 g + 900 dps jolt", 30, 10, impacts_at({10.0}, 14, 900), 1},
        {"knocking: 3 knocks 0.25 s apart, 4 g", 30, 10, impacts_at({10.0, 10.25, 10.5}, 4, 150), 0},
        {"waving goodbye 2.5 Hz +/-30 deg, 3 s", 20, 6, strokes(2.5, 0.5, 30, 1e9, 0, 6, 9), 0},
        {"waving goodbye 2.5 Hz +/-30 deg, 6 s", 20, 6, strokes(2.5, 0.5, 30, 1e9, 0, 6, 12), 0},
        {"shaking water off hands 6 Hz, 4 g, 1.5 s", 20, 6, shaking(gen::matched_shake(6, 4), 6, 7.5), 0},
        {"whisking eggs 5 Hz, 2 g, +/-15 deg, 20 s", 30, 4, strokes(5.0, 2.0, 15, 1e9, 0, 4, 24), 0},
        {"stirring a pot 1.5 Hz, 0.5 g, +/-20 deg, 40 s", 50, 4, strokes(1.5, 0.5, 20, 1e9, 0, 4, 44), 0},
        {"hammering 2 Hz, 8 g impacts, +/-30 deg, 20 s", 30, 4, claps(2.0, 7, 9, 30, 4, 24, 8), 0},
        {"bursts 4 Hz 3 g: 0.5 s on / 0.5 s off, 30 s", 40, 4, bursts(4, 3, 0.5, 0.5, 4, 34), 0},
        {"bursts 4 Hz 3 g: 1 s on / 1 s off, 30 s", 40, 4, bursts(4, 3, 1.0, 1.0, 4, 34), 0},
        {"bursts 4 Hz 3 g: 1 s on / 2 s off, 30 s", 40, 4, bursts(4, 3, 1.0, 2.0, 4, 34), 0},
        {"bursts 4 Hz 3 g: 1 s on / 4 s off, 30 s", 40, 4, bursts(4, 3, 1.0, 4.0, 4, 34), 0},
        {"bursts 4 Hz 3 g: 2 s on / 2 s off, 30 s", 40, 4, bursts(4, 3, 2.0, 2.0, 4, 34), 0},
        {"bursts 4 Hz 3 g: 2 s on / 5 s off, 30 s", 40, 4, bursts(4, 3, 2.0, 5.0, 4, 34), 0},
        {"tonic 10 s + clonic 40 s (4->1 Hz, 4->1.5 g)", 70, 15, tonic_clonic(5, 15, 55, 4, 1, 4, 1.5), 0},
        {"tonic 10 s + clonic 40 s, weak (3->1 Hz, 1->0.4 g)", 70, 15, tonic_clonic(5, 15, 55, 3, 1, 1.0, 0.4), 0},
        {"clonic only, slow (2->0.7 Hz, 2->1 g), 40 s", 60, 5, tonic_clonic(5, 5, 45, 2, 0.7, 2, 1), 0},
        {"clonic only, steady 1.1 Hz, 1.5 g, 40 s", 60, 5, tonic_clonic(5, 5, 45, 1.1, 1.1, 1.5, 1.5), 0},
    };
    std::printf("\n### Everyday activities and seizure-like motion (10 grid phases each)\n\n");
    std::printf("| activity | alerts at phases | events (min-max) | first alert after onset (s, median) | max score | ticks in Candidate (avg) |\n|---|---|---|---|---|---|\n");
    for (auto &a : acts) {
        int hits = 0, emin = 1 << 30, emax = 0;
        unsigned maxs = 0;
        double cand = 0;
        std::vector<double> firsts;
        for (uint32_t ph = 0; ph < 1000; ph += 100) {
            Outcome o = simulate(a.m, a.seconds, a.onset, ph, 101 + ph);
            hits += o.events > 0;
            emin = std::min(emin, o.events);
            emax = std::max(emax, o.events);
            maxs = std::max(maxs, o.max_score);
            cand += o.cand_ticks / 10.0;
            if (o.first_event_s >= 0) firsts.push_back(o.first_event_s);
        }
        std::sort(firsts.begin(), firsts.end());
        char first[32] = "-";
        if (!firsts.empty()) std::snprintf(first, sizeof first, "%.1f", firsts[firsts.size() / 2]);
        std::printf("| %s | %d/10 | %d-%d | %s | %u | %.1f |\n", a.name, hits, emin, emax, first, maxs, cand);
        if (a.must_not_alert) {
            SECTION(std::string("must not alert: ") + a.name);
            CHECK_EQ(hits, 0);
        }
    }
}

int main(int argc, char **argv)
{
    replay_files(argc, argv);
    freq_amp_table(true);
    freq_amp_table(false);
    low_freq_table();
    duration_table();
    activities();
    return chk::report("detector characterisation");
}
