// Host unit tests for lib/imu_core (Lecture 12: unit testing, the first test level).
//
// Runs on a laptop with no board attached. Build and run with host_tests/run_tests.sh.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include <deque>
#include <random>
#include <vector>

#include "imu_config.h"
#include "imu_format.h"
#include "imu_sample.h"
#include "imu_status.h"
#include "lsm6_regs.h"
#include "sample_checks.h"
#include "sample_ring.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_failures++;                                                        \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        g_checks++;                                                              \
        long long va_ = (long long)(a), vb_ = (long long)(b);                    \
        if (va_ != vb_) {                                                        \
            g_failures++;                                                        \
            printf("  FAIL %s:%d: %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, \
                   #a, #b, va_, vb_);                                            \
        }                                                                        \
    } while (0)

#define CHECK_STR(a, b)                                                          \
    do {                                                                         \
        g_checks++;                                                              \
        if (strcmp((a), (b)) != 0) {                                             \
            g_failures++;                                                        \
            printf("  FAIL %s:%d:\n    got:      \"%s\"\n    expected: \"%s\"\n",  \
                   __FILE__, __LINE__, (a), (b));                                \
        }                                                                        \
    } while (0)

static ImuSample make_sample(uint32_t t, int16_t ax, int16_t ay, int16_t az,
                             int16_t gx, int16_t gy, int16_t gz)
{
    ImuSample s;
    s.t_ms = t;
    s.acc[0] = ax; s.acc[1] = ay; s.acc[2] = az;
    s.gyro[0] = gx; s.gyro[1] = gy; s.gyro[2] = gz;
    return s;
}

// A sample whose t_ms carries a label, so ordering can be checked after copies.
static ImuSample labelled(uint32_t label)
{
    return make_sample(label, (int16_t)(label & 0x7FFF), 0, 0, 0, 0, 0);
}

// ---------------------------------------------------------------------------------
static void test_register_config()
{
    printf("register configuration\n");
    // Same checks as the static_asserts, at run time, plus the ODR mapping.
    CHECK_EQ(lsm6_ctrl1_xl(LSM6_ODR_52HZ, LSM6_FS_XL_16G), 0x34);
    CHECK_EQ(lsm6_ctrl2_g(LSM6_ODR_52HZ, LSM6_FS_G_2000DPS), 0x3C);
    CHECK_EQ(lsm6_ctrl1_xl(LSM6_ODR_104HZ, LSM6_FS_XL_16G), 0x44);
    CHECK_EQ(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_2000DPS), 0x4C);
    CHECK_EQ(lsm6_odr_code(26), 2);
    CHECK_EQ(lsm6_odr_code(52), 3);
    CHECK_EQ(lsm6_odr_code(104), 4);
    CHECK_EQ(lsm6_odr_code(208), 5);
    CHECK_EQ(lsm6_odr_code(50), 0);
    CHECK_EQ(lsm6_odr_code(0), 0);
    // CTRL2_G bit 0 must never be set; CTRL1_XL bits [1:0] stay 0 (default filters).
    for (int odr = 0; odr <= 5; odr++) {
        for (int fs : {0, 1, 2, 4, 6}) CHECK_EQ(lsm6_ctrl2_g((uint8_t)odr, (uint8_t)fs) & 0x01, 0);
        for (int fs = 0; fs <= 3; fs++) CHECK_EQ(lsm6_ctrl1_xl((uint8_t)odr, (uint8_t)fs) & 0x03, 0);
    }
    // Derived configuration.
    CHECK_EQ(imu::kOdrHz, 52);
    CHECK_EQ(imu::kPeriodUs, 19231);
    CHECK_EQ(imu::kRingLen, 520);
    CHECK_EQ(imu::kWindowLen, 208);
    CHECK_EQ(imu::kFrozenRunLen, 156);
    // Fallback poll timeout: between 1 and 1.5 periods (24 ms = 1.25 periods at 52 Hz)
    CHECK_EQ(imu::kPollTimeoutMs, 24);
    CHECK(imu::kPollTimeoutMs * 1000u > imu::kPeriodUs);
    CHECK(imu::kPollTimeoutMs * 2000u < 3u * imu::kPeriodUs);
    // A polled sample is late by up to 1.25 periods: that must not count as "missed",
    // and the following on-time sample (0.75 periods later) neither.
    CHECK_EQ(imu_missed_between(1000, 1000 + imu::kPollTimeoutMs, imu::kPeriodUs), 0);
    CHECK_EQ(imu_missed_between(1000 + imu::kPollTimeoutMs, 1000 + 2 * 19, imu::kPeriodUs), 0);
    CHECK_EQ(LSM6_DRDY_LATCHED, 0x00);
    CHECK_EQ(imu::kRecoveryBackoffSteps, 3);
    // Fast polling when interrupts seem dead: 7 ms at 52 Hz (0.36 periods). Every read
    // spacing it can produce, from (period - 7 ms) to (period + 7 ms + 1 ms of
    // processing), must count as zero missed samples.
    CHECK_EQ(imu::kFastPollMs, 7);
    const uint32_t P_ms_lo = imu::kPeriodUs / 1000u;          // 19
    for (uint32_t dt = P_ms_lo - imu::kFastPollMs; dt <= P_ms_lo + 1u + imu::kFastPollMs + 1u; dt++) {
        CHECK_EQ(imu_missed_between(5000, 5000 + dt, imu::kPeriodUs), 0);
    }
}

static void test_decode()
{
    printf("decode 12-byte burst\n");
    // gyro: 1, -1, 0x1234 ; accel: 128 (low byte 0x80!), -128, -32768
    const uint8_t raw[12] = {
        0x01, 0x00,  0xFF, 0xFF,  0x34, 0x12,   // gyro X, Y, Z
        0x80, 0x00,  0x80, 0xFF,  0x00, 0x80,   // accel X, Y, Z
    };
    ImuSample s;
    imu_decode_burst(raw, 4242u, &s);
    CHECK_EQ(s.t_ms, 4242);
    CHECK_EQ(s.gyro[0], 1);
    CHECK_EQ(s.gyro[1], -1);
    CHECK_EQ(s.gyro[2], 0x1234);
    CHECK_EQ(s.acc[0], 128);      // low byte >= 0x80 must not be sign-extended
    CHECK_EQ(s.acc[1], -128);
    CHECK_EQ(s.acc[2], -32768);

    const uint8_t raw2[12] = {0xFF, 0x7F, 0, 0, 0, 0, 0xFF, 0x7F, 0x00, 0x00, 0x01, 0x80};
    imu_decode_burst(raw2, 0u, &s);
    CHECK_EQ(s.gyro[0], 32767);
    CHECK_EQ(s.acc[0], 32767);
    CHECK_EQ(s.acc[1], 0);
    CHECK_EQ(s.acc[2], -32767);

    // Exhaustive round trip for one axis: every 16-bit value decodes to itself.
    int mismatches = 0;
    for (int32_t v = -32768; v <= 32767; v++) {
        uint16_t u = (uint16_t)(int16_t)v;
        uint8_t r[12] = {0};
        r[6] = (uint8_t)(u & 0xFF);
        r[7] = (uint8_t)(u >> 8);
        imu_decode_burst(r, 0u, &s);
        if (s.acc[0] != (int16_t)v) mismatches++;
    }
    CHECK_EQ(mismatches, 0);
}

static void test_saturation_and_same()
{
    printf("saturation / identical values\n");
    ImuSample s = make_sample(0, 100, -100, 2049, 5, -5, 0);
    CHECK(!imu_is_saturated(&s));
    for (int axis = 0; axis < 6; axis++) {
        for (int16_t lim : {(int16_t)INT16_MAX, (int16_t)INT16_MIN}) {
            ImuSample t = s;
            if (axis < 3) t.acc[axis] = lim; else t.gyro[axis - 3] = lim;
            CHECK(imu_is_saturated(&t));
        }
    }
    ImuSample near = make_sample(0, 32766, -32767, 0, 32766, -32767, 0);
    CHECK(!imu_is_saturated(&near));

    ImuSample a = make_sample(1, 1, 2, 3, 4, 5, 6);
    ImuSample b = make_sample(999, 1, 2, 3, 4, 5, 6);   // timestamp differs: still "same"
    CHECK(imu_same_values(&a, &b));
    for (int axis = 0; axis < 6; axis++) {
        ImuSample c = b;
        if (axis < 3) c.acc[axis]++; else c.gyro[axis - 3]++;
        CHECK(!imu_same_values(&a, &c));
    }
}

static void test_ring_basic()
{
    printf("ring buffer: basic cases\n");
    ImuSample mem[8];
    ImuSample out[16];
    SampleRing r;
    ring_init(&r, mem, 8);
    uint32_t first = 0;

    // Empty
    CHECK_EQ(ring_copy_latest(&r, out, 4), 0);
    CHECK_EQ(ring_copy_from(&r, 0, out, 4, &first), 0);
    ImuSample o, n;
    CHECK(!ring_oldest_newest(&r, &o, &n));

    // Partial fill: 3 samples
    for (uint32_t i = 0; i < 3; i++) { ImuSample s = labelled(i); ring_push(&r, &s); }
    CHECK_EQ(r.count, 3);
    CHECK_EQ(r.total, 3);
    CHECK_EQ(ring_copy_latest(&r, out, 5), 3);           // asks for more than stored
    CHECK_EQ(out[0].t_ms, 0); CHECK_EQ(out[1].t_ms, 1); CHECK_EQ(out[2].t_ms, 2);
    CHECK_EQ(ring_copy_latest(&r, out, 2), 2);
    CHECK_EQ(out[0].t_ms, 1); CHECK_EQ(out[1].t_ms, 2);
    CHECK_EQ(ring_copy_latest(&r, out, 0), 0);
    CHECK(ring_oldest_newest(&r, &o, &n));
    CHECK_EQ(o.t_ms, 0); CHECK_EQ(n.t_ms, 2);

    // Overfill: 11 samples in 8 slots -> holds 3..10, oldest at head
    for (uint32_t i = 3; i < 11; i++) { ImuSample s = labelled(i); ring_push(&r, &s); }
    CHECK_EQ(r.count, 8);
    CHECK_EQ(r.total, 11);
    CHECK_EQ(r.head, 3);
    CHECK_EQ(ring_copy_latest(&r, out, 8), 8);
    for (uint32_t i = 0; i < 8; i++) CHECK_EQ(out[i].t_ms, 3 + i);
    CHECK_EQ(ring_copy_latest(&r, out, 4), 4);           // window across the wrap point
    for (uint32_t i = 0; i < 4; i++) CHECK_EQ(out[i].t_ms, 7 + i);
    CHECK(ring_oldest_newest(&r, &o, &n));
    CHECK_EQ(o.t_ms, 3); CHECK_EQ(n.t_ms, 10);

    // copy_from: a stored index
    CHECK_EQ(ring_copy_from(&r, 5, out, 16, &first), 6);
    CHECK_EQ(first, 5);
    for (uint32_t i = 0; i < 6; i++) CHECK_EQ(out[i].t_ms, 5 + i);
    // copy_from: limited by max
    CHECK_EQ(ring_copy_from(&r, 5, out, 2, &first), 2);
    CHECK_EQ(out[0].t_ms, 5); CHECK_EQ(out[1].t_ms, 6);
    // copy_from: too old -> starts at the oldest stored (3), caller sees the skip
    CHECK_EQ(ring_copy_from(&r, 0, out, 16, &first), 8);
    CHECK_EQ(first, 3);
    CHECK_EQ(out[0].t_ms, 3); CHECK_EQ(out[7].t_ms, 10);
    // copy_from: caught up and "future" indices -> nothing
    CHECK_EQ(ring_copy_from(&r, 11, out, 16, &first), 0);
    CHECK_EQ(first, 11);
    CHECK_EQ(ring_copy_from(&r, 500, out, 16, &first), 0);
    // copy_from: the newest only
    CHECK_EQ(ring_copy_from(&r, 10, out, 16, &first), 1);
    CHECK_EQ(out[0].t_ms, 10);

    // Capacity 1 still works
    ImuSample one[1];
    SampleRing r1;
    ring_init(&r1, one, 1);
    for (uint32_t i = 0; i < 5; i++) { ImuSample s = labelled(i); ring_push(&r1, &s); }
    CHECK_EQ(ring_copy_latest(&r1, out, 3), 1);
    CHECK_EQ(out[0].t_ms, 4);
    CHECK_EQ(ring_copy_from(&r1, 2, out, 3, &first), 1);
    CHECK_EQ(first, 4);
}

static void test_ring_wraparound_of_counter()
{
    printf("ring buffer: global index wrapping past 2^32\n");
    ImuSample mem[8];
    ImuSample out[16];
    SampleRing r;
    ring_init(&r, mem, 8);
    const uint32_t start = 0xFFFFFFF6u;   // pretend ~2.6 years of samples already happened
    r.total = start;
    for (uint32_t i = 0; i < 20; i++) { ImuSample s = labelled(start + i); ring_push(&r, &s); }
    CHECK_EQ(r.total, (uint32_t)(start + 20u));   // wrapped to 0x0000000A
    CHECK_EQ(r.total, 0x0Au);
    uint32_t first = 0;
    // Oldest stored is start + 12 = 0x00000002; ask from before the wrap -> skip to it
    CHECK_EQ(ring_copy_from(&r, 0xFFFFFFFEu, out, 16, &first), 8);
    CHECK_EQ(first, 0x02u);
    CHECK_EQ(out[0].t_ms, 0x02u);
    CHECK_EQ(out[7].t_ms, 0x09u);
    // A stored index just after the wrap
    CHECK_EQ(ring_copy_from(&r, 0x05u, out, 16, &first), 5);
    CHECK_EQ(first, 0x05u);
    CHECK_EQ(out[0].t_ms, 0x05u);
    // Caught up
    CHECK_EQ(ring_copy_from(&r, 0x0Au, out, 16, &first), 0);
}

static void test_ring_randomized()
{
    printf("ring buffer: 100000 random operations vs a reference model\n");
    std::mt19937 rng(12345);
    int errors = 0;
    for (int round = 0; round < 40; round++) {
        const uint32_t cap = 1 + (uint32_t)(rng() % 17);
        std::vector<ImuSample> mem(cap);
        SampleRing r;
        ring_init(&r, mem.data(), cap);
        std::deque<uint32_t> model;     // labels currently stored, oldest first
        uint32_t next_label = 0;
        std::vector<ImuSample> out(64);
        for (int op = 0; op < 2500; op++) {
            uint32_t kind = (uint32_t)(rng() % 3);
            if (kind == 0) {
                ImuSample s = labelled(next_label);
                ring_push(&r, &s);
                model.push_back(next_label++);
                if (model.size() > cap) model.pop_front();
            } else if (kind == 1) {
                uint32_t want = (uint32_t)(rng() % 20);
                uint32_t got = ring_copy_latest(&r, out.data(), want);
                uint32_t expect = want < model.size() ? want : (uint32_t)model.size();
                if (got != expect) errors++;
                for (uint32_t i = 0; i < got && i < expect; i++) {
                    if (out[i].t_ms != model[model.size() - expect + i]) errors++;
                }
            } else {
                uint32_t first = (uint32_t)(rng() % (next_label + 5));
                uint32_t max = (uint32_t)(rng() % 20);
                uint32_t actual = 0;
                uint32_t got = ring_copy_from(&r, first, out.data(), max, &actual);
                uint32_t oldest = model.empty() ? next_label : model.front();
                uint32_t exp_first = first < oldest ? oldest : first;
                uint32_t avail = exp_first < next_label ? next_label - exp_first : 0;
                uint32_t expect = avail < max ? avail : max;
                if (got != expect) errors++;
                if (expect > 0 && actual != exp_first) errors++;
                for (uint32_t i = 0; i < got && i < expect; i++) {
                    if (out[i].t_ms != exp_first + i) errors++;
                }
            }
            // Invariants
            if (r.count != (r.total < cap ? r.total : cap)) errors++;
            if (r.head != r.total % cap) errors++;
        }
    }
    CHECK_EQ(errors, 0);
}

static void test_missed_between()
{
    printf("gap counting (missed samples)\n");
    const uint32_t P = imu::kPeriodUs;   // 19231 us at 52 Hz
    CHECK_EQ(imu_missed_between(1000, 1019, P), 0);   // normal
    CHECK_EQ(imu_missed_between(1000, 1020, P), 0);   // normal
    CHECK_EQ(imu_missed_between(1000, 1028, P), 0);   // 1.46 periods: jitter, not a loss
    CHECK_EQ(imu_missed_between(1000, 1029, P), 1);   // 1.51 periods: one lost
    CHECK_EQ(imu_missed_between(1000, 1038, P), 1);   // two periods: one lost
    CHECK_EQ(imu_missed_between(1000, 1039, P), 1);
    CHECK_EQ(imu_missed_between(1000, 1000 + 192, P), 9);   // ten periods
    CHECK_EQ(imu_missed_between(1000, 1009, P), 0);   // early (after a late one): not negative
    CHECK_EQ(imu_missed_between(1000, 1000, P), 0);
    CHECK_EQ(imu_missed_between(0xFFFFFFF0u, 0x00000003u, P), 0);   // clock wrap: dt = 19
    CHECK_EQ(imu_missed_between(0xFFFFFFF0u, 0x00000016u, P), 1);   // clock wrap: dt = 38
    CHECK_EQ(imu_missed_between(0, 1000, 0), 0);      // guard against a zero period
    // 104 Hz period
    CHECK_EQ(imu_missed_between(0, 10, 9615), 0);
    CHECK_EQ(imu_missed_between(0, 19, 9615), 1);
    // Huge gap does not overflow
    CHECK_EQ(imu_missed_between(0, 0xFFFFFFFFu, P), 223335618);   // checked in Python
}

static void test_rate()
{
    printf("measured sample rate\n");
    CHECK_EQ(imu_rate_millihz(521, 0, 10000), 52000);
    CHECK_EQ(imu_rate_millihz(2, 100, 119), 52632);
    CHECK_EQ(imu_rate_millihz(1, 0, 10000), 0);
    CHECK_EQ(imu_rate_millihz(0, 0, 0), 0);
    CHECK_EQ(imu_rate_millihz(10, 500, 500), 0);
    CHECK_EQ(imu_rate_millihz(521, 0xFFFFFF00u, 0xFFFFFF00u + 10000u), 52000);  // wrap
    CHECK_EQ(imu_rate_millihz(1041, 0, 10000), 104000);
    // Out of range (found by the independent tests): can't be computed -> 0
    CHECK_EQ(imu_rate_millihz(5000, 0, 1), 0);
    CHECK_EQ(imu_rate_millihz(0xFFFFFFFFu, 0, 1), 0);
    CHECK_EQ(imu_rate_millihz(4295, 0, 1), 4294000000u);   // largest that still fits
}

static void test_frozen()
{
    printf("frozen-sensor detector\n");
    FrozenDetector f;
    frozen_init(&f);
    ImuSample same = make_sample(0, 1, 2, 3, 4, 5, 6);
    ImuSample other = make_sample(0, 1, 2, 3, 4, 5, 7);
    const uint32_t L = 5;
    // 1 first sample + 4 repeats: not yet
    for (int i = 0; i < 5; i++) CHECK(!frozen_update(&f, &same, L));
    CHECK(frozen_update(&f, &same, L));       // 5th repeat: fires
    for (int i = 0; i < 10; i++) CHECK(!frozen_update(&f, &same, L));   // only once
    CHECK(!frozen_update(&f, &other, L));     // change resets
    for (int i = 0; i < 4; i++) CHECK(!frozen_update(&f, &other, L));
    CHECK(frozen_update(&f, &other, L));      // a new frozen run fires again
    // Noise-like data never fires
    frozen_init(&f);
    int fired = 0;
    for (int i = 0; i < 1000; i++) {
        ImuSample s = make_sample((uint32_t)i, (int16_t)(i % 3), 0, 2049, 0, 0, 0);
        if (frozen_update(&f, &s, imu::kFrozenRunLen)) fired++;
    }
    CHECK_EQ(fired, 0);
}

static void test_format()
{
    printf("text formatting\n");
    char buf[512];
    ImuSample s = make_sample(123456, 12, -40, 2049, -3, 0, 7);
    CHECK_EQ(imu_format_csv(buf, sizeof buf, &s), 26);
    CHECK_STR(buf, "123456,12,-40,2049,-3,0,7\n");

    // Worst-case line fits the recorder's 64-byte line buffer
    ImuSample w = make_sample(0xFFFFFFFFu, INT16_MIN, INT16_MIN, INT16_MIN,
                              INT16_MIN, INT16_MIN, INT16_MIN);
    int n = imu_format_csv(buf, sizeof buf, &w);
    CHECK_STR(buf, "4294967295,-32768,-32768,-32768,-32768,-32768,-32768\n");
    CHECK(n > 0 && n < 64);

    // Truncation: -1 and an empty string, never a partial line
    char tiny[10];
    CHECK_EQ(imu_format_csv(tiny, sizeof tiny, &s), -1);
    CHECK_EQ(tiny[0], '\0');
    CHECK_EQ(imu_format_csv(buf, 26, &s), -1);   // needs 27 bytes with the NUL
    CHECK_EQ(imu_format_csv(buf, 27, &s), 26);

    // Unit conversions used by Teleplot
    CHECK_EQ(imu_acc_counts_to_mg(2049), 1000);      // 999.912 mg -> 1000
    CHECK_EQ(imu_acc_counts_to_mg(-2049), -1000);
    CHECK_EQ(imu_acc_counts_to_mg(1), 0);            // 0.488 -> 0
    CHECK_EQ(imu_acc_counts_to_mg(2), 1);            // 0.976 -> 1
    CHECK_EQ(imu_acc_counts_to_mg(INT16_MAX), 15990);    // 15990.296 mg (checked in Python)
    CHECK_EQ(imu_acc_counts_to_mg(INT16_MIN), -15991);
    CHECK_EQ(imu_gyro_counts_to_mdps(1), 70);
    CHECK_EQ(imu_gyro_counts_to_mdps(INT16_MIN), -2293760);

    n = imu_format_teleplot(buf, sizeof buf, &s);
    CHECK_STR(buf, ">ax_mg:6\n>ay_mg:-20\n>az_mg:1000\n>gx_mdps:-210\n>gy_mdps:0\n>gz_mdps:490\n");
    n = imu_format_teleplot(buf, sizeof buf, &w);
    CHECK(n > 0 && n < 128);                          // recorder's Teleplot buffer is 128

    n = imu_format_header(buf, sizeof buf, "xiao-nrf52840-sense", 52, "power-on", true);
    CHECK_STR(buf,
              "# synapsense-imu-csv v1\n"
              "# board=xiao-nrf52840-sense odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70"
              " reset_cause=power-on imu_ok=1\n"
              "# columns=t_ms,ax,ay,az,gx,gy,gz\n");
    CHECK(n > 0 && n < 256);                          // recorder's header buffer is 256

    ImuStatus st;
    memset(&st, 0, sizeof st);
    st.sensor_ok = true;
    st.i2c_addr7 = 0x6A;
    st.who_am_i = 0x6A;
    st.samples_total = 5200;
    st.rate_millihz = 52000;
    st.impacts = 3;
    st.orientation = 0x20;          // ZH: face up
    st.orientation_changes = 7;
    st.steps = 1234;
    n = imu_format_status(buf, sizeof buf, 100000, &st, 0);
    CHECK_STR(buf,
              "# status t_ms=100000 ok=1 addr=0x6a who=0x6a total=5200 missed=0"
              " saturated=0 polled=0 i2c_errors=0 stalls=0 recoveries=0 frozen=0 spurious=0"
              " gyro_late=0 int1_pulses=0 rate_mhz=52000 recorder_skipped=0 free_falls=0"
              " impacts=3 orient=0x20 orient_changes=7 tilts=0 steps=1234 gestures=0\n");
    // Worst case (448 bytes with the built-in function and gesture counters) fits the recorder's
    // 512-byte status buffer
    memset(&st, 0xFF, sizeof st);
    st.sensor_ok = true;
    n = imu_format_status(buf, sizeof buf, 0xFFFFFFFFu, &st, 0xFFFFFFFFu);
    CHECK(n > 0 && n < 512);
}

static void test_mark_and_line_reader()
{
    printf("serial marks and line reader\n");
    char buf[96];
    CHECK_EQ(imu_format_mark(buf, sizeof buf, 1234567, "brushing_start"), 40);
    CHECK_STR(buf, "# mark t_ms=1234567 text=brushing_start\n");
    imu_format_mark(buf, sizeof buf, 5, "  walk, fast!");      // leading spaces dropped, comma -> _
    CHECK_STR(buf, "# mark t_ms=5 text=walk__fast_\n");
    imu_format_mark(buf, sizeof buf, 5, "");
    CHECK_STR(buf, "# mark t_ms=5 text=-\n");
    imu_format_mark(buf, sizeof buf, 5, nullptr);
    CHECK_STR(buf, "# mark t_ms=5 text=-\n");
    imu_format_mark(buf, sizeof buf, 4294967295u, "0123456789012345678901234567890123456789XYZ");
    CHECK_STR(buf, "# mark t_ms=4294967295 text=0123456789012345678901234567890123456789\n");
    CHECK(strchr(buf, ',') == nullptr);
    char tiny[20];
    CHECK_EQ(imu_format_mark(tiny, sizeof tiny, 1, "x"), -1);

    ImuLineReader r{};
    const char *line = nullptr;
    int got = 0;
    for (char c : std::string("Mstart\r\n\nMend\n")) {
        if (r.push(c, &line)) {
            got++;
            if (got == 1) CHECK_STR(line, "Mstart");
            if (got == 2) CHECK_STR(line, "Mend");
        }
    }
    CHECK_EQ(got, 2);                                    // "\r\n" and the empty line: no extra lines
    std::string longline(100, 'a');
    longline += '\n';
    got = 0;
    for (char c : longline) {
        if (r.push(c, &line)) {
            got++;
            CHECK_EQ(strlen(line), sizeof(r.buf) - 1);   // cut to fit, still NUL-terminated
        }
    }
    CHECK_EQ(got, 1);
}

int main()
{
    test_register_config();
    test_decode();
    test_saturation_and_same();
    test_ring_basic();
    test_ring_wraparound_of_counter();
    test_ring_randomized();
    test_missed_between();
    test_rate();
    test_frozen();
    test_format();
    test_mark_and_line_reader();
    printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
