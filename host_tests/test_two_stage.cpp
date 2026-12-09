// test_two_stage.cpp - the two-stage alert (two_stage.h), the flip gesture (flip_gesture.h) and
// the live values (live_values.h): alone, on scripted results, and as the board runs the chain.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <functional>
#include <random>
#include <string>
#include <vector>

#include "battery.h"
#include "flip_gesture.h"
#include "gesture_recording.h"
#include "imu_config.h"
#include "live_values.h"
#include "motion_detector.h"
#include "hil_motion.h"
#include "two_stage.h"

using synapsense::Result;
using synapsense::State;
using synapsense::StageOut;
using synapsense::TwoStage;
using synapsense::TwoStageConfig;

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const double PI = 3.14159265358979;

static int16_t q(double v, double per)
{
    long c = lround(v / per);
    if (c > 32767) c = 32767;
    if (c < -32768) c = -32768;
    return static_cast<int16_t>(c);
}

// Feed `ms` of samples in one 6D position with a constant gyro; returns the completions.
static int feed(FlipGesture &g, uint32_t &t, uint32_t ms, uint8_t d6d, double dps)
{
    int done = 0;
    const int16_t w[3] = {q(dps, imu::kGyroDpsPerLsb), 0, 0};
    for (uint32_t end = t + ms; t < end; t += 19) done += flip_gesture_update(&g, t, d6d, w) ? 1 : 0;
    return done;
}
// A gesture from hand-made positions: holds of hold_ms, turns of turn_ms via a side position.
static int gesture(FlipGesture &g, uint32_t &t, unsigned holds, uint32_t hold_ms, uint32_t turn_ms, uint8_t first,
                   double hold_dps = 3.0)
{
    int done = 0;
    uint8_t face = first;
    for (unsigned i = 0; i < holds; i++) {
        done += feed(g, t, hold_ms, face, hold_dps);
        if (i + 1 == holds) break;
        done += feed(g, t, turn_ms / 2, face, 300);
        done += feed(g, t, turn_ms - turn_ms / 2, 0x04, 300);   // YL: on its side, mid-turn
        face = face == imu::kSixdZh ? imu::kSixdZl : imu::kSixdZh;
    }
    return done;
}

struct Sample { double t; double a[3]; double w[3]; };
using Motion = std::function<void(double t, double *a, double *w)>;

// 6D emulation (AN5130 5.4.1): one axis over thr, the others under, for two samples.
struct SixD {
    double thr;
    uint8_t pos = 0, cand = 0;
    int run = 0;
    explicit SixD(double threshold) : thr(threshold) {}
    uint8_t update(const double a[3])
    {
        static const uint8_t hi[3] = {0x02, 0x08, 0x20}, lo[3] = {0x01, 0x04, 0x10};
        int over = -1, n = 0;
        for (int i = 0; i < 3; i++) {
            if (fabs(a[i]) > thr) { over = i; n++; }
        }
        const uint8_t c = n == 1 ? (a[over] > 0 ? hi[over] : lo[over]) : 0;
        run = (c != 0 && c == cand) ? run + 1 : (c != 0 ? 1 : 0);
        cand = c;
        if (c != 0 && run >= 2) pos = c;
        return pos;
    }
};

// The gesture motion: turns about the forearm (X) from face up, holds with a little tremor.
static Motion flip_motion(double t0, unsigned holds, double hold_s, double turn_s, unsigned seed)
{
    auto rng = std::make_shared<std::mt19937>(seed);
    return [=](double t, double *a, double *w) {
        std::normal_distribution<double> n(0, 1);
        double u = t - t0, theta = 0, rate = 0;
        if (u < 0) return;
        for (unsigned i = 0; i < holds; i++) {
            if (u < hold_s) break;
            u -= hold_s;
            if (i + 1 == holds) { u = 0; break; }
            if (u < turn_s) {
                theta += PI * (1 - cos(PI * u / turn_s)) / 2;
                rate = (PI * PI / (2 * turn_s)) * sin(PI * u / turn_s) * 180 / PI;
                u = -1;
                break;
            }
            u -= turn_s;
            theta += PI;
        }
        const double sign = fmod(floor(theta / PI + 1e-9), 2.0) == 0 ? 1 : -1;
        (void)sign;
        a[0] = 0.01 * n(*rng);
        a[1] = -sin(theta) + 0.01 * n(*rng);
        a[2] = cos(theta) + 0.01 * n(*rng);
        w[0] = rate + 4 * n(*rng);
        w[1] = 3 * n(*rng);
        w[2] = 3 * n(*rng);
    };
}

// Clonic-like jerking; rotate != 0 also turns the wrist on each jerk (hardest for the gesture).
static Motion jerking(double t0, double t1, double peak, unsigned seed, double rotate)
{
    auto times = std::make_shared<std::vector<double>>();
    auto dirs = std::make_shared<std::vector<std::vector<double>>>();
    auto angles = std::make_shared<std::vector<double>>();
    std::mt19937 rng(seed);
    std::normal_distribution<double> n01(0, 1);
    double x = t0, gap = 0.2, angle = 0;
    while (x < t1) {
        times->push_back(x);
        std::vector<double> d = {1 + 0.25 * n01(rng), 0.25 * n01(rng), 0.25 * n01(rng)};
        const double nn = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (auto &c : d) c /= nn;
        dirs->push_back(d);
        angle += rotate * n01(rng);
        angles->push_back(angle);
        x += gap;
        gap *= 1.02;
    }
    return [=](double t, double *a, double *w) {
        if (t < t0) return;
        double theta = 0;
        for (size_t k = 0; k < times->size() && (*times)[k] <= t; k++) theta = (*angles)[k];
        if (rotate != 0) {
            a[0] = 0;
            a[1] = -sin(theta);
            a[2] = cos(theta);
        }
        for (size_t k = 0; k < times->size(); k++) {
            const double u = (t - (*times)[k]) / 0.12;
            if (u >= 0 && u < 1) {
                const double p = peak * sin(2 * PI * u) * exp(-2 * u);
                for (size_t j = 0; j < 3; j++) a[j] += p * (*dirs)[k][j];
                w[0] += 400 * p / peak * cos(2 * PI * u);
            }
        }
    };
}

// Steady strong shaking (brushing-like for the Level 1 score; not a seizure for the model).
static Motion shaking(double t0, double t1, double hz, double g)
{
    return [=](double t, double *a, double *w) {
        if (t < t0 || t >= t1) return;
        a[0] += g * sin(2 * PI * hz * t);
        a[1] += 0.3 * g * sin(2 * PI * hz * t + 1);
        w[2] += 250 * cos(2 * PI * hz * t);
    };
}

struct Chain {
    std::vector<double> prompts, cancels, alerts, gestures;
    std::vector<bool> afterCancel;
    std::vector<unsigned> scores;   // each alert's score
};

// The board's chain on `seconds` of motion (gravity +Z unless the motion sets it).
static Chain chain(double seconds, const std::vector<Motion> &parts, double sixd_thr,
                   TwoStageConfig cfg = TwoStageConfig())   // default: model alerts go out at once
{
    const size_t n = static_cast<size_t>(seconds * 52);
    std::vector<ImuSample> s(n);
    FlipGesture g;
    flip_gesture_reset(&g);
    SixD sixd(sixd_thr);
    synapsense::DetectorL2 det;
    TwoStage stage(cfg);
    Chain c;
    for (size_t i = 0; i < n; i++) {
        const double t = static_cast<double>(i) / 52.0;
        double a[3] = {0, 0, 1}, w[3] = {0, 0, 0};
        for (auto &p : parts) p(t, a, w);
        s[i].t_ms = 100000u + static_cast<uint32_t>(static_cast<double>(i) * 1000.0 / 52.0);
        for (size_t k = 0; k < 3; k++) {
            s[i].acc[k] = q(a[k], imu::kAccGPerLsb);
            s[i].gyro[k] = q(w[k], imu::kGyroDpsPerLsb);
        }
        double aq[3];
        for (size_t k = 0; k < 3; k++) aq[k] = s[i].acc[k] * static_cast<double>(imu::kAccGPerLsb);
        const uint8_t pos = sixd.update(aq);
        if (flip_gesture_update(&g, s[i].t_ms, pos, s[i].gyro)) {
            c.gestures.push_back(t);
            stage.onGesture(s[i].t_ms);
        }
        stage.setGestureProgress(flip_gesture_progress(&g), s[i].t_ms);
        if (i + 1 >= imu::kWindowLen && (i + 1 - imu::kWindowLen) % 52 == 0) {
            const Result r = det.update(&s[i + 1 - imu::kWindowLen], imu::kWindowLen, s[i].t_ms);
            const StageOut o = stage.onRun(r, det.lastHit(), det.probability(), det.alertPath(), s[i].t_ms);
            if (o.prompt) c.prompts.push_back(t);
            if (o.cancelled) c.cancels.push_back(t);
            if (o.alert) { c.alerts.push_back(t); c.afterCancel.push_back(o.afterCancel); c.scores.push_back(o.score); }
        }
    }
    return c;
}

static Result res(State s, unsigned score, bool newEvent = false, bool valid = true)
{
    return Result{newEvent, s, score, valid};
}
// Every alert asks first; the prompt after 3 hits in a row.
static TwoStageConfig askEveryAlert()
{
    TwoStageConfig c;
    c.modelAlertsDirect = false;
    return c;
}

int main()
{
    // ============================================================ part 1: the gesture
    printf("gesture: down-up-down-up-down with 0.6 s holds, 0.6 s turns: one completion\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 600, 600, imu::kSixdZh) == 1);
    }
    printf("gesture: the mirror image (starting face down)\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 600, 600, imu::kSixdZl) == 1);
    }
    printf("gesture: looking at the LED for 5 s first costs nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(feed(g, t, 5000, imu::kSixdZh, 2) == 0);
        CHECK(feed(g, t, 300, imu::kSixdZh, 300) == 0);
        CHECK(feed(g, t, 300, 0x04, 300) == 0);
        CHECK(gesture(g, t, 4, 600, 600, imu::kSixdZl) == 1);
    }
    printf("gesture: four holds only (three turns): nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 4, 600, 600, imu::kSixdZh) == 0);
    }
    printf("gesture: holds of 0.3 s: nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 300, 600, imu::kSixdZh) == 0);
    }
    printf("gesture: too slow (2.5 s holds, 1 s turns: 12 s from the first turn): nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 2500, 1000, imu::kSixdZh) == 0);
    }
    printf("gesture: as made on the wrist (2 s holds, 0.6 s turns: 8.9 s of the 10 s): one\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 2000, 600, imu::kSixdZh) == 1);
    }
    printf("gesture: held with a hand tremor of 35 dps: one; not held still (50 dps): nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 600, 600, imu::kSixdZh, 35) == 1);
        FlipGesture h; flip_gesture_reset(&h); uint32_t u = 1000;
        CHECK(gesture(h, u, 5, 600, 600, imu::kSixdZh, 50) == 0);
    }
    printf("gesture: lying still face up for 2 minutes (after a seizure): nothing\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(feed(g, t, 120000, imu::kSixdZh, 1) == 0);
    }
    printf("gesture: twice in a row counts twice; a too-slow start then a good one counts once\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        CHECK(gesture(g, t, 5, 600, 600, imu::kSixdZh) == 1);
        CHECK(feed(g, t, 2000, imu::kSixdZh, 300) == 0);
        CHECK(gesture(g, t, 5, 600, 600, imu::kSixdZl) == 1);
        FlipGesture h; flip_gesture_reset(&h); uint32_t u = 1000;
        CHECK(gesture(h, u, 3, 3500, 1500, imu::kSixdZh) == 0);
        CHECK(gesture(h, u, 5, 600, 600, imu::kSixdZh) == 1);
    }
    printf("gesture: a hold broken by a wobble in the same position is not a turn\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        unsigned done = 0;
        uint8_t face = imu::kSixdZh;
        for (unsigned i = 0; i < 5; i++) {
            done += static_cast<unsigned>(feed(g, t, 600, face, 2));
            done += static_cast<unsigned>(feed(g, t, 100, face, 200));
            done += static_cast<unsigned>(feed(g, t, 600, face, 2));
            if (i == 4) break;
            done += static_cast<unsigned>(feed(g, t, 300, face, 300));
            face = face == imu::kSixdZh ? imu::kSixdZl : imu::kSixdZh;
        }
        CHECK(done == 1);
    }

    // ============================================================ part 2: two-stage rules
    printf("two-stage: no response: P after 3 hits, the alert held until the window ends\n");
    {
        TwoStage st(askEveryAlert());
        uint32_t t = 0;
        int prompt_at = -1, alert_at = -1;
        unsigned score = 0;
        for (int i = 0; i < 40; i++, t += 1000) {
            const bool ev = i == 8;
            const State s = i < 1 ? State::Monitoring : (i < 8 ? State::Candidate : State::Alert);
            const StageOut o = st.onRun(res(s, 90, ev), i >= 1, 0.9f, 1, t);
            if (o.prompt) prompt_at = i;
            if (o.alert) { alert_at = i; score = o.score; }
            if (i > 8 && alert_at < 0) CHECK(st.reportedState(State::Alert) == State::Candidate);
        }
        CHECK(prompt_at == 3);
        CHECK(alert_at == 3 + 15);        // the window: 15 s
        CHECK(score == 90);
    }
    printf("two-stage: a detector alert after the window: at once\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const bool ev = i == 25;
            const State s = i < 25 ? State::Candidate : State::Alert;
            const StageOut o = st.onRun(res(s, 80, ev), true, 0.9f, 2, static_cast<uint32_t>(i) * 1000u);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 25);
    }
    printf("two-stage: the gesture in the window, movement stopped: cancelled, no alert, ever\n");
    {
        TwoStage st(askEveryAlert());
        bool cancelled = false, alerted = false;
        for (int i = 0; i < 60; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 7) st.onGesture(t - 500);
            const bool ev = i == 9;
            const State s = i < 9 ? State::Candidate : (i < 14 ? State::Alert : State::Cooldown);
            const unsigned score = i >= 6 && i <= 8 ? 10 : 80;   // stopped to make the gesture
            const StageOut o = st.onRun(res(s, score, ev), score >= 70, 0.2f, 2, t);
            cancelled = cancelled || o.cancelled;
            alerted = alerted || o.alert;
            if (o.cancelled) CHECK(i == 7);
        }
        CHECK(cancelled);
        CHECK(!alerted);
        CHECK(st.reportedState(State::Cooldown) == State::Candidate);
    }
    printf("two-stage: a gesture while the movement goes on (score >= 35): not accepted\n");
    {
        TwoStage st(askEveryAlert());
        bool cancelled = false; int alert_at = -1;
        for (int i = 0; i < 30; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 6) st.onGesture(t - 100);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, 85, i == 8), true, 0.9f, 1, t);
            cancelled = cancelled || o.cancelled;
            if (o.alert) alert_at = i;
        }
        CHECK(!cancelled);
        CHECK(alert_at == 17);   // hits from run 0: prompt at run 2, window to 17 s
    }
    printf("two-stage: a gesture before the prompt or after the window: ignored\n");
    {
        TwoStage st(askEveryAlert());
        bool cancelled = false; int alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 1 || i == 18) st.onGesture(t);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, i == 1 || i >= 19 ? 5 : 85, i == 8),
                                        true, 0.9f, 1, t);
            cancelled = cancelled || o.cancelled;
            if (o.alert) alert_at = i;
        }
        CHECK(!cancelled);
        CHECK(alert_at == 17);
    }
    printf("two-stage: a gesture in the last 0.1 s of the window, judged as it closes: still counts\n");
    {
        TwoStage st(askEveryAlert());
        bool cancelled = false, alerted = false;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 17) st.onGesture(t - 100);   // the window closes at 17 s
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, i >= 17 ? 5 : 85, i == 8),
                                        i < 17, i < 17 ? 0.9f : 0.0f, 1, t);
            cancelled = cancelled || o.cancelled;
            alerted = alerted || o.alert;
        }
        CHECK(cancelled);
        CHECK(!alerted);
    }
    printf("two-stage: a gesture under way as the window closes finishes 5 s later: cancelled\n");
    {
        TwoStage st(askEveryAlert());
        bool cancelled = false, alerted = false;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i >= 15 && i <= 21) st.setGestureProgress(i == 15 ? 3u : 4u, t - 500);   // from 14.5 s (window to 17 s)
            if (i == 22) { st.onGesture(21500); st.setGestureProgress(0, 21500); }
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, i >= 14 ? 10 : 85, i == 8),
                                        i < 14, i < 14 ? 0.9f : 0.0f, 1, t);
            cancelled = cancelled || o.cancelled;
            alerted = alerted || o.alert;
            if (i >= 17 && i < 22) CHECK(st.promptActive(t));
        }
        CHECK(cancelled);
        CHECK(!alerted);
    }
    printf("two-stage: the gesture stalls after the window: the alert when it stalls\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i >= 15) st.setGestureProgress(i < 20 ? 3u : 1u, t - 500);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, 10, i == 8), i < 8, 0.9f, 1, t);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 20);
    }
    printf("two-stage: a gesture begun only after the window closed: no extra time\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i >= 18) st.setGestureProgress(3, t - 500);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, 10, i == 8), i < 8, 0.9f, 1, t);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 17);
    }
    printf("two-stage: a half-made gesture from before the question, or one turn only: no extra time\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        st.setGestureProgress(3, 500);   // left over from handling the watch before the episode
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            st.setGestureProgress(3, t - 500);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, 10, i == 8), i < 8, 0.9f, 1, t);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 17);
        TwoStage st2(askEveryAlert());
        alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i >= 15) st2.setGestureProgress(2, t - 500);   // one turn (an arm rolling over)
            const StageOut o = st2.onRun(res(i < 8 ? State::Candidate : State::Alert, 10, i == 8), i < 8, 0.9f, 1, t);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 17);
    }
    printf("gesture: a half-made gesture expires once it cannot finish in time\n");
    {
        FlipGesture g; flip_gesture_reset(&g); uint32_t t = 1000;
        gesture(g, t, 3, 600, 600, imu::kSixdZh);           // up, down, up: progress 3
        CHECK(flip_gesture_progress(&g) == 3);
        feed(g, t, 12000, imu::kSixdZh, 2);
        CHECK(flip_gesture_progress(&g) == 1);
    }
    printf("two-stage: the extra time has a limit (10 s): still under way at 27 s: the alert\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i >= 15) st.setGestureProgress(3, t - 500);
            const StageOut o = st.onRun(res(i < 8 ? State::Candidate : State::Alert, 10, i == 8), i < 8, 0.9f, 1, t);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 27);
    }
    printf("two-stage: postictal stillness (no gesture) never cancels\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 60; i++) {
            const bool ev = i == 25;   // path 4: stillness afterwards
            const State s = i < 25 ? State::Candidate : State::Alert;
            const StageOut o = st.onRun(res(s, i < 12 ? 90 : 0, ev), i < 12, i < 12 ? 0.3f : 0.0f, 4,
                                        static_cast<uint32_t>(i) * 1000u);
            CHECK(!o.cancelled);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 25);
    }
    printf("two-stage: after a cancel, the model says seizure in 18 of 20 runs: alert anyway\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1; bool after = false;
        for (int i = 0; i < 80; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 6) st.onGesture(t - 300);
            const bool calm = i >= 5 && i <= 7;
            const bool spreading = i >= 30;   // the seizure spreads 23 s after the cancel
            const float p = spreading && i % 10 != 3 ? 0.95f : 0.1f;
            const StageOut o = st.onRun(res(State::Candidate, calm ? 5 : (spreading ? 95 : 60)), !calm, p, 0, t);
            if (o.alert && alert_at < 0) { alert_at = i; after = o.afterCancel; }
        }
        CHECK(alert_at == 49);   // 20 runs from 30 (18 hits by then)
        CHECK(after);
    }
    printf("two-stage: after a cancel, brushing goes on (Level 1 high, model low): no alert\n");
    {
        TwoStage st(askEveryAlert());
        bool alerted = false;
        for (int i = 0; i < 120; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 6) st.onGesture(t - 300);
            const bool calm = i >= 5 && i <= 7;
            const StageOut o = st.onRun(res(i < 40 ? State::Candidate : State::Alert, calm ? 5 : 85, i == 40),
                                        !calm, 0.05f, 4, t);
            alerted = alerted || o.alert;
        }
        CHECK(!alerted);
    }
    printf("two-stage: Level 1 (no model): the re-alert uses score >= 70\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 60; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 6) st.onGesture(t - 300);
            const bool calm = i >= 5 && i <= 7;
            const StageOut o = st.onRun(res(State::Candidate, calm ? 5 : 90), !calm, -1.0f, 0, t);
            if (o.alert && alert_at < 0) alert_at = i;
        }
        CHECK(alert_at == 25);   // runs 6..25 since the cancel: 18 at 90 (6 and 7 were calm)
    }
    printf("two-stage (default): the model's alert at once; the safety net's asks, from when it decides\n");
    {
        TwoStage a, b;
        int at_a = -1, at_b = -1;
        for (int i = 0; i < 40; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            const State s = i < 8 ? State::Candidate : State::Alert;
            if (a.onRun(res(s, 90, i == 8), true, 0.9f, 1, t).alert) at_a = i;
            if (b.onRun(res(s, 90, i == 8), true, 0.2f, 2, t).alert) at_b = i;
        }
        CHECK(at_a == 8);
        CHECK(at_b == 8 + 15);
    }
    printf("two-stage: the sensor fails during the window: the held alert still goes out\n");
    {
        TwoStage st(askEveryAlert());
        int alert_at = -1;
        for (int i = 0; i < 30; i++) {
            const bool valid = i < 10;
            const StageOut o = st.onRun(res(valid ? (i < 8 ? State::Candidate : State::Alert) : State::Monitoring, 90,
                                            i == 8, valid), valid, 0.9f, 1, static_cast<uint32_t>(i) * 1000u);
            if (o.alert) alert_at = i;
        }
        CHECK(alert_at == 17);
    }
    printf("two-stage (default): a backup-rule alert answered with the gesture: no alert;\n"
           "  a model alert later in the same episode still goes out\n");
    {
        TwoStage st;
        bool cancelled = false; int alerts = 0, prompt_at = -1;
        for (int i = 0; i < 60; i++) {
            const uint32_t t = static_cast<uint32_t>(i) * 1000u;
            if (i == 33) st.onGesture(t - 300);
            const bool netEvent = i == 30;
            const State s = i < 30 ? State::Candidate : (i < 40 ? State::Alert : State::Cooldown);
            const StageOut o = st.onRun(res(s, i >= 31 && i <= 34 ? 10 : 80, netEvent), true, 0.2f, netEvent ? 4u : 0u, t);
            if (o.prompt) prompt_at = i;
            cancelled = cancelled || o.cancelled;
            alerts += o.alert ? 1 : 0;
        }
        CHECK(prompt_at == 30);
        CHECK(cancelled);
        CHECK(alerts == 0);
        TwoStage st2;
        int alert_at = -1; bool prompted = false;
        for (int i = 0; i < 20; i++) {
            const StageOut o = st2.onRun(res(i < 8 ? State::Candidate : State::Alert, 95, i == 8), true, 0.95f,
                                         i == 8 ? 1u : 0u, static_cast<uint32_t>(i) * 1000u);
            prompted = prompted || o.prompt;
            if (o.alert) alert_at = i;
        }
        CHECK(!prompted && alert_at == 8);
    }
    printf("two-stage: a new episode gets a new prompt; one prompt per episode\n");
    {
        TwoStage st(askEveryAlert());
        int prompts = 0;
        for (int i = 0; i < 40; i++) {
            const bool on = (i >= 1 && i <= 6) || (i >= 20 && i <= 26);
            const State s = on ? State::Candidate : (i == 7 || i == 27 ? State::Candidate : State::Monitoring);
            if (st.onRun(res(s, on ? 80 : 0), on, 0.1f, 0, static_cast<uint32_t>(i) * 1000u).prompt) prompts++;
        }
        CHECK(prompts == 2);
    }
    printf("two-stage: a stray hit (Candidate for 5 runs, never 3 hits in a row): no prompt\n");
    {
        TwoStage st(askEveryAlert());
        int prompts = 0;
        for (int i = 0; i < 20; i++) {
            const bool hit = i == 2 || i == 4;
            const State s = i >= 2 && i <= 8 ? State::Candidate : State::Monitoring;
            if (st.onRun(res(s, hit ? 75 : 20), hit, 0.1f, 0, static_cast<uint32_t>(i) * 1000u).prompt) prompts++;
        }
        CHECK(prompts == 0);
    }
    printf("two-stage: the test prompt: no response gives a test event; a gesture cancels it\n");
    {
        TwoStage st(askEveryAlert());
        st.startTestPrompt(0);
        int at = -1; bool test = false;
        for (int i = 1; i < 25; i++) {
            const StageOut o = st.onRun(res(State::Monitoring, 0), false, 0.0f, 0, static_cast<uint32_t>(i) * 1000u);
            if (o.alert) { at = i; test = o.test; }
        }
        CHECK(at == 15 && test);
        TwoStage st2(askEveryAlert());
        st2.startTestPrompt(0);
        bool cancelled = false, alerted = false;
        for (int i = 1; i < 25; i++) {
            if (i == 5) st2.onGesture(4000);   // made between the runs at 3.5 s and 4.5 s
            const StageOut o = st2.onRun(res(State::Monitoring, 0), false, 0.0f, 0, static_cast<uint32_t>(i) * 1000u - 500u);
            cancelled = cancelled || o.cancelled;
            alerted = alerted || o.alert;
        }
        CHECK(cancelled && !alerted);
    }

    // ============================================================ a recorded attempt
    printf("a slow flip sequence recorded on the wrist (2026-12-08), as the board runs it: accepted\n");
    for (double thr : {0.5, 0.707, 0.866}) {
        const size_t n = sizeof kRecSamples / sizeof kRecSamples[0];
        std::vector<ImuSample> s(n);
        for (size_t i = 0; i < n; i++) {
            s[i].t_ms = kRecSamples[i].t;
            for (size_t k = 0; k < 3; k++) { s[i].acc[k] = kRecSamples[i].a[k]; s[i].gyro[k] = kRecSamples[i].g[k]; }
        }
        FlipGesture g; flip_gesture_reset(&g);
        SixD sixd(thr);
        synapsense::DetectorL2 det;
        TwoStage st;
        bool started = false, cancelled = false, alerted = false;
        double done_at = 0;
        uint32_t next_run = 0;
        for (size_t i = 0; i < n; i++) {
            const uint32_t t = s[i].t_ms;
            if (!started && t >= kRecPromptMs) { st.startTestPrompt(kRecPromptMs); started = true; next_run = kRecPromptMs + 1000u; }
            double aq[3];
            for (size_t k = 0; k < 3; k++) aq[k] = s[i].acc[k] * static_cast<double>(imu::kAccGPerLsb);
            const bool done = flip_gesture_update(&g, t, sixd.update(aq), s[i].gyro);
            if (done) { st.onGesture(t); done_at = t / 1000.0; }
            st.setGestureProgress(flip_gesture_progress(&g), t);
            if (started && t >= next_run && i + 1 >= imu::kWindowLen) {
                next_run += 1000u;
                const Result r = det.update(&s[i + 1 - imu::kWindowLen], imu::kWindowLen, t);
                const StageOut o = st.onRun(r, det.lastHit(), det.probability(), det.alertPath(), t);
                cancelled = cancelled || o.cancelled;
                alerted = alerted || o.alert;
            }
        }
        if (thr == 0.5) printf("    gesture complete at %.2f s (prompt at %.2f s)\n", done_at, kRecPromptMs / 1000.0);
        CHECK(done_at > 137.0 && done_at < 139.0);
        CHECK(cancelled);
        CHECK(!alerted);
    }

    // ============================================================ part 3: the chain
    const double thresholds[3] = {0.5, 0.707, 0.866};
    printf("two-stage: the alert's score is the episode's highest; a test prompt's stays 0\n");
    {
        TwoStage st;
        uint32_t t = 1000;
        st.onRun(res(State::Candidate, 90), true, 0.0f, 0, t += 1000);
        st.onRun(res(State::Candidate, 40), false, 0.0f, 0, t += 1000);
        StageOut o = st.onRun(res(State::Alert, 0, true), false, 0.0f, 4, t += 1000);   // backup, at rest
        CHECK(o.prompt && !o.alert);
        bool alerted = false;
        for (int i = 0; i < 20 && !alerted; i++) {
            o = st.onRun(res(State::Cooldown, 0), false, 0.0f, 4, t += 1000);
            alerted = o.alert;
        }
        CHECK(alerted && !o.test && o.score == 90);

        TwoStage tp;
        t = 1000;
        tp.startTestPrompt(t);
        bool ended = false;
        for (int i = 0; i < 20 && !ended; i++) {
            o = tp.onRun(res(State::Candidate, 80), true, 0.0f, 0, t += 1000);
            ended = o.alert;
        }
        CHECK(ended && o.test && o.score == 0);
    }

    printf("demo commands: D = a model alert; B then an answer = green, no alert; B alone = asks, then alerts\n");
    for (int kind = 0; kind < 3; kind++) {   // 0: D, 1: B unanswered, 2: B answered
        const uint32_t n = 120 * 52, start = 105000u;
        std::vector<ImuSample> s(n);
        for (uint32_t i = 0; i < n; i++) {
            s[i].t_ms = 100000u + static_cast<uint32_t>(i * 1000.0 / 52.0);
            s[i].acc[0] = s[i].acc[1] = 0;
            s[i].acc[2] = static_cast<int16_t>(1.0 / imu::kAccGPerLsb);
            s[i].gyro[0] = s[i].gyro[1] = s[i].gyro[2] = 0;
        }
        synapsense::DetectorL2 det;
        TwoStage st;
        std::vector<ImuSample> w(imu::kWindowLen);
        int prompts = 0, alerts = 0, cancels = 0;
        unsigned path = 0, score = 0;
        for (uint32_t i = imu::kWindowLen; i < n; i += 52) {
            std::copy(s.begin() + (i - imu::kWindowLen), s.begin() + i, w.begin());
            const uint32_t now = s[i - 1].t_ms;
            if (kind == 0) hil_motion_inject_from(w.data(), imu::kWindowLen, start);
            else hil_shaking_inject(w.data(), imu::kWindowLen, start);
            const StageOut o = st.onRun(det.update(w.data(), imu::kWindowLen, now), det.lastHit(), det.probability(),
                                        det.alertPath(), now);
            if (o.prompt) { prompts++; if (kind == 2) st.onGesture(now + 500u); }
            if (o.alert) { alerts++; path = det.alertPath(); score = o.score; }
            if (o.cancelled) cancels++;
        }
        if (kind == 0) CHECK(prompts == 0 && alerts == 1 && path == 1 && score == 100);
        if (kind == 1) CHECK(prompts == 1 && alerts == 1 && cancels == 0 && score >= 70);
        if (kind == 2) CHECK(prompts == 1 && alerts == 0 && cancels == 1);
    }

    printf("chain: the gesture motion itself does not look like a seizure (score < 35 after it)\n");
    for (double thr : thresholds) {
        const Chain c = chain(40, {flip_motion(10, 5, 0.7, 0.7, 1)}, thr);
        CHECK(c.gestures.size() == 1);
        CHECK(c.prompts.empty() && c.alerts.empty());
    }
    printf("chain (default): seizure-like jerking: the model's alert at once, no question\n");
    for (double thr : thresholds) {
        const Chain c = chain(80, {jerking(10, 45, 3.0, 1, 0)}, thr);
        CHECK(c.prompts.empty());
        CHECK(c.alerts.size() == 1);
        if (c.alerts.size() == 1 && thr == 0.5) printf("    alert %.1f s after the jerking starts\n", c.alerts[0] - 10);
        if (c.alerts.size() == 1) CHECK(c.alerts[0] - 10 <= 12.0);
    }
    printf("chain (asking on every alert): seizure-like jerking, nobody responds: prompt, then the alert 15 s later\n");
    for (double thr : thresholds) {
        const Chain c = chain(80, {jerking(10, 45, 3.0, 1, 0)}, thr, askEveryAlert());
        CHECK(c.prompts.size() == 1);
        CHECK(c.alerts.size() == 1);
        CHECK(c.gestures.empty());
        if (c.prompts.size() == 1 && c.alerts.size() == 1) {
            CHECK(c.alerts[0] - c.prompts[0] >= 14.5 && c.alerts[0] - c.prompts[0] <= 15.5);
            if (thr == 0.5) printf("    prompt %.1f s and alert %.1f s after the jerking starts\n",
                                   c.prompts[0] - 10, c.alerts[0] - 10);
            CHECK(c.alerts[0] - 10 <= 30.0);   // the 30 s budget
        }
    }
    printf("chain: jerking that also turns the wrist (20 seeds, 3 thresholds): never cancelled\n");
    {
        int gestures = 0, cancels = 0, missed = 0, prompted = 0;
        for (unsigned seed = 1; seed <= 20; seed++) {
            for (double thr : thresholds) {
                const Chain c = chain(90, {jerking(10, 50, 3.0, seed, 0.6)}, thr, askEveryAlert());
                gestures += static_cast<int>(c.gestures.size());
                cancels += static_cast<int>(c.cancels.size());
                missed += c.alerts.empty() ? 1 : 0;
                prompted += c.prompts.empty() ? 0 : 1;
            }
        }
        printf("    prompted in %d of 60 runs; gestures seen %d, cancels %d; no alert in %d runs\n"
               "    (an observation about this invented motion, not a sensitivity figure)\n",
               prompted, gestures, cancels, missed);
        CHECK(prompted >= 30);   // enough prompts for the cancel guard to be exercised
        CHECK(gestures == 0);
        CHECK(cancels == 0);
    }
    printf("chain: jerking, then lying still: never cancelled, alert\n");
    for (double thr : thresholds) {
        const Chain c = chain(120, {jerking(10, 40, 3.0, 3, 0)}, thr);
        CHECK(c.cancels.empty());
        CHECK(c.alerts.size() == 1);
    }
    printf("chain (default): 30 s of strong shaking, then rest: the backup rule asks; the gesture cancels\n");
    for (double thr : thresholds) {
        const Chain c0 = chain(120, {shaking(10, 40, 4.3, 2.5)}, thr);   // nobody answers
        CHECK(c0.prompts.size() == 1 && c0.alerts.size() == 1);
        if (c0.prompts.size() != 1) continue;
        CHECK(c0.alerts.empty() || (c0.alerts[0] - c0.prompts[0] >= 14.5 && c0.alerts[0] - c0.prompts[0] <= 15.5));
        // decided at rest (score 0), so the alert reports the shaking's score
        CHECK(c0.scores.empty() || c0.scores[0] >= 70);
        if (thr == 0.5) printf("    backup rule decides %.1f s after the shaking stops; unanswered alert %.1f s later, score %u\n",
                               c0.prompts[0] - 40, c0.alerts.empty() ? -1.0 : c0.alerts[0] - c0.prompts[0],
                               c0.scores.empty() ? 0u : c0.scores[0]);
        // the same, with the gesture 1 s after the blue LED starts
        const Chain c = chain(120, {shaking(10, 40, 4.3, 2.5), flip_motion(c0.prompts[0] + 1, 5, 0.7, 0.7, 2)}, thr);
        CHECK(c.prompts.size() == 1);
        CHECK(c.gestures.size() == 1);
        CHECK(c.cancels.size() == 1);
        CHECK(c.alerts.empty());
        if (c.cancels.size() != 1) {
            printf("    thr %.3f: prompts", thr);
            for (double x : c.prompts) printf(" %.1f", x);
            printf("; gestures");
            for (double x : c.gestures) printf(" %.1f", x);
            printf("; cancels %zu, alerts %zu\n", c.cancels.size(), c.alerts.size());
        }
        if (c.prompts.size() == 1 && c.cancels.size() == 1 && thr == 0.5) {
            printf("    cancelled %.1f s after the prompt\n", c.cancels[0] - c.prompts[0]);
        }
    }

    // ============================================================ part 4: live values
    printf("live values: the five lines, at most 20 bytes, also at their largest\n");
    {
        live::Values v;
        v.state = 1; v.score = 87; v.prob_pct = 87; v.level1 = 74; v.flags = live::kLiveValid | live::kLivePrompt;
        v.acc_rms_g = 1.2345f; v.gyro_rms_dps = 321.4f; v.f_dom_hz = 4.26f; v.orientation = 0x20;
        v.sensor_ok = true; v.missed = 0; v.i2c_errors = 2; v.rate_millihz = 52632;
        v.free_falls = 1; v.impacts = 3; v.tilts = 18; v.steps = 8; v.gestures = 2; v.orientation_changes = 19;
        v.battery_mv = 3987; v.battery_percent = 77; v.charging = true;
        char l[live::kLines][live::kLineMax + 1];
        CHECK(live::format(v, l) == 6);
        CHECK(std::string(l[0]) == "D,1,87,87,74,9");
        CHECK(std::string(l[1]) == "M,1235,321,43,32");
        CHECK(std::string(l[2]) == "H,1,0,2,5263");
        CHECK(std::string(l[3]) == "U,1,3,18,8");
        CHECK(std::string(l[4]) == "G,2,19,0");
        CHECK(std::string(l[5]) == "B,3987,77,1");
        live::Values big;
        big.state = 99; big.score = 999; big.prob_pct = 500; big.level1 = 999; big.flags = 0xFFFF;
        big.acc_rms_g = 1e9f; big.gyro_rms_dps = 1e9f; big.f_dom_hz = 1e9f; big.orientation = 0xFF;
        big.sensor_ok = true; big.missed = big.i2c_errors = big.rate_millihz = 0xFFFFFFFFu;
        big.free_falls = big.impacts = big.tilts = big.steps = big.gestures = big.orientation_changes = 0xFFFFFFFFu;
        big.battery_mv = 0xFFFFFFFFu; big.battery_percent = 999; big.charging = true;
        CHECK(live::format(big, l) == 6);
        for (unsigned i = 0; i < live::kLines; i++) CHECK(strlen(l[i]) >= 3 && strlen(l[i]) <= 20);
        CHECK(std::string(l[0]) == "D,9,100,100,100,63");
        CHECK(std::string(l[1]) == "M,99999,9999,999,63");
        CHECK(std::string(l[2]) == "H,1,99999,99999,9999");
        CHECK(std::string(l[3]) == "U,999,999,9999,65535");
        CHECK(std::string(l[5]) == "B,9999,100,1");
        live::Values none;   // no model, NaN features
        none.acc_rms_g = NAN;
        CHECK(live::format(none, l) == 6);
        CHECK(std::string(l[0]) == "D,0,0,-1,0,0");
        CHECK(std::string(l[1]) == "M,0,0,0,0");
        CHECK(std::string(l[5]) == "B,0,0,0");
    }
    printf("battery: ADC to millivolts (1 MOhm / 510 kOhm, 2.4 V reference), millivolts to percent\n");
    {
        // 4.20 V at the battery is 1.4185 V at the pin: 2420 counts of 4095 at 2.4 V
        CHECK(battery::millivolts_from_adc(2420) >= 4195 && battery::millivolts_from_adc(2420) <= 4205);
        CHECK(battery::millivolts_from_adc(0) == 0);
        CHECK(battery::millivolts_from_adc(4095) == 7106);   // full scale: 2.4 V x 1510 / 510
        CHECK(battery::millivolts_from_adc(99999) == 7106);
        CHECK(battery::percent_from_millivolts(4250) == 100 && battery::percent_from_millivolts(4200) == 100);
        CHECK(battery::percent_from_millivolts(3300) == 0 && battery::percent_from_millivolts(2900) == 0);
        CHECK(battery::percent_from_millivolts(3800) == 50);
        CHECK(battery::percent_from_millivolts(3850) == 58);   // halfway between 50 and 65
        unsigned prev = 0;
        bool monotonic = true;
        for (uint32_t mv = 3000; mv <= 4300; mv += 5) {
            const unsigned pc = battery::percent_from_millivolts(mv);
            monotonic = monotonic && pc >= prev && pc <= 100;
            prev = pc;
        }
        CHECK(monotonic);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
