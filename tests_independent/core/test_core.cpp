// test_core.cpp - independent tests for lib/imu_core (pure C++14).
//
// Expected values come from the header contracts and hand calculation; the
// randomized tests compare against reference models written here from the specs.
// Compiled once per supported ODR (-D IMU_ODR_HZ=26/52/104/208).
#include <cmath>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "check.h"
#include "imu_config.h"
#include "imu_format.h"
#include "imu_sample.h"
#include "imu_status.h"
#include "lsm6_regs.h"
#include "sample_checks.h"
#include "sample_ring.h"

// ---------------------------------------------------------------- helpers
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 1) {}
    uint64_t next() {  // splitmix64
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    uint32_t u32() { return (uint32_t)next(); }
    uint32_t below(uint32_t n) { return n ? (uint32_t)(next() % n) : 0; }
    int16_t i16() { return (int16_t)(uint16_t)next(); }
};

static ImuSample mk(uint32_t t, int ax, int ay, int az, int gx, int gy, int gz)
{
    ImuSample s;
    s.t_ms = t;
    s.acc[0] = (int16_t)ax; s.acc[1] = (int16_t)ay; s.acc[2] = (int16_t)az;
    s.gyro[0] = (int16_t)gx; s.gyro[1] = (int16_t)gy; s.gyro[2] = (int16_t)gz;
    return s;
}

static bool same_sample(const ImuSample &a, const ImuSample &b)
{
    return a.t_ms == b.t_ms && a.acc[0] == b.acc[0] && a.acc[1] == b.acc[1] && a.acc[2] == b.acc[2] &&
           a.gyro[0] == b.gyro[0] && a.gyro[1] == b.gyro[1] && a.gyro[2] == b.gyro[2];
}

static ImuSample random_sample(Rng &r)
{
    ImuSample s;
    s.t_ms = r.u32();
    for (int i = 0; i < 3; i++) { s.acc[i] = r.i16(); s.gyro[i] = r.i16(); }
    // Bias towards the extremes now and then.
    if (r.below(8) == 0) s.acc[r.below(3)] = (r.below(2) ? INT16_MIN : INT16_MAX);
    if (r.below(8) == 0) s.gyro[r.below(3)] = (r.below(2) ? INT16_MIN : INT16_MAX);
    return s;
}

// Reference: "rounded to the nearest whole number of periods; one period means nothing is
// missing" -> max(0, round(dt_us / period) - 1), ties rounded up. Exact integer maths.
static uint64_t ref_missed(uint32_t prev, uint32_t t, uint32_t per_us, bool *tie)
{
    uint64_t dt_us = (uint64_t)(uint32_t)(t - prev) * 1000u;   // modulo-2^32 elapsed ms
    *tie = (2u * dt_us) % (2u * per_us) == per_us;              // dt is exactly k + 1/2 periods
    uint64_t q = (2u * dt_us + per_us) / (2u * (uint64_t)per_us);
    return q > 1 ? q - 1 : 0;
}

// Reference: rate = (n-1) intervals / span seconds, in milli-Hz, rounded to nearest.
// Exact with unsigned __int128 so nothing can overflow.
static unsigned __int128 ref_rate_exact(uint32_t n, uint32_t first, uint32_t last, bool *tie)
{
    uint64_t span = (uint32_t)(last - first);
    unsigned __int128 num = (unsigned __int128)(n - 1u) * 1000000u;
    *tie = ((2 * num) % (2 * (unsigned __int128)span)) == span;
    return (2 * num + span) / (2 * (unsigned __int128)span);
}

static std::string csv_ref(const ImuSample &s)
{
    return std::to_string(s.t_ms) + "," + std::to_string(s.acc[0]) + "," + std::to_string(s.acc[1]) +
           "," + std::to_string(s.acc[2]) + "," + std::to_string(s.gyro[0]) + "," +
           std::to_string(s.gyro[1]) + "," + std::to_string(s.gyro[2]) + "\n";
}

// 0.488 mg per count, rounded to nearest (no exact ties exist: counts*488 is never
// 500 mod 1000). Reference via exact integer arithmetic on micro-g.
static long ref_mg(int counts)
{
    long ug = (long)counts * 488;
    long a = ug < 0 ? -ug : ug;
    long q = (a + 500) / 1000;
    return ug < 0 ? -q : q;
}

static std::string teleplot_ref(const ImuSample &s)
{
    std::string o;
    const char *an[3] = {"ax_mg", "ay_mg", "az_mg"};
    const char *gn[3] = {"gx_mdps", "gy_mdps", "gz_mdps"};
    for (int i = 0; i < 3; i++) o += std::string(">") + an[i] + ":" + std::to_string(ref_mg(s.acc[i])) + "\n";
    for (int i = 0; i < 3; i++) o += std::string(">") + gn[i] + ":" + std::to_string((long)s.gyro[i] * 70) + "\n";
    return o;
}

// Runs one formatter at a given capacity in an exactly-sized heap buffer (so ASan
// catches any write past cap), plus a guard byte check on a padded copy.
template <typename F>
static void check_buffer_edges(const char *what, const std::string &expected, F fmt)
{
    const size_t len = expected.size();
    std::string ctx = what;
    // exact fit: cap = len + 1
    {
        std::vector<char> b(len + 1, 'Z');
        int n = fmt(b.data(), b.size());
        CHECK_EQ_MSG(n, (int)len, ctx + " exact fit");
        CHECK_EQ_MSG(std::string(b.data()), expected, ctx + " exact fit");
    }
    // roomy buffer, guard bytes beyond the string must stay untouched? (only up to NUL)
    {
        std::vector<char> b(len + 64, 'Z');
        int n = fmt(b.data(), b.size());
        CHECK_EQ_MSG(n, (int)len, ctx + " roomy");
        CHECK_EQ_MSG(std::string(b.data()), expected, ctx + " roomy");
    }
    // one byte short: cap = len (no room for the NUL)
    {
        std::vector<char> b(len + 8, 'Z');
        int n = fmt(b.data(), len);
        CHECK_EQ_MSG(n, -1, ctx + " one byte short");
        CHECK_EQ_MSG((int)b[0], 0, ctx + " one byte short: buf must hold an empty string");
        bool guard_ok = true;
        for (size_t i = len; i < b.size(); i++) if (b[i] != 'Z') guard_ok = false;
        CHECK_MSG(guard_ok, ctx + " one byte short: wrote past cap");
    }
    // cap = 1: only the NUL fits
    {
        std::vector<char> b(4, 'Z');
        int n = fmt(b.data(), 1);
        CHECK_EQ_MSG(n, -1, ctx + " cap 1");
        CHECK_EQ_MSG((int)b[0], 0, ctx + " cap 1");
        CHECK_MSG(b[1] == 'Z' && b[2] == 'Z', ctx + " cap 1: wrote past cap");
    }
    // cap = 0: must not write anything, returns -1
    {
        char guard[4] = {'Z', 'Z', 'Z', 'Z'};
        int n = fmt(guard, 0);
        CHECK_EQ_MSG(n, -1, ctx + " cap 0");
        CHECK_MSG(guard[0] == 'Z' && guard[1] == 'Z', ctx + " cap 0: wrote into a zero-size buffer");
    }
    // exact-size heap allocation of len bytes (one short) -> ASan would flag overflow
    {
        char *b = new char[len];
        int n = fmt(b, len);
        CHECK_EQ_MSG(n, -1, ctx + " heap one short");
        delete[] b;
    }
}

// ---------------------------------------------------------------- imu_config
static void test_config()
{
    SECTION("imu_config");
    const uint32_t odr = IMU_ODR_HZ;
    CHECK_EQ(imu::kOdrHz, odr);
    // Period: 1e6/odr rounded to the nearest microsecond (52 Hz -> 19231 us).
    const uint32_t per = (uint32_t)std::lround(1e6 / (double)odr);
    CHECK_EQ(imu::kPeriodUs, per);
    if (odr == 52) CHECK_EQ(imu::kPeriodUs, 19231u);
    if (odr == 26) CHECK_EQ(imu::kPeriodUs, 38462u);
    if (odr == 104) CHECK_EQ(imu::kPeriodUs, 9615u);
    // Only 26, 52 and 104 Hz are allowed (spec update; 208 is a compile error).
    CHECK(odr == 26 || odr == 52 || odr == 104);
    // Poll timeout = ceil(1.2 x period in ms): 47 / 24 / 12 ms.
    CHECK_EQ(imu::kPollTimeoutMs, (uint32_t)std::ceil(1.2 * 1000.0 / (double)odr - 1e-9));
    if (odr == 26) CHECK_EQ(imu::kPollTimeoutMs, 47u);
    if (odr == 52) CHECK_EQ(imu::kPollTimeoutMs, 24u);
    if (odr == 104) CHECK_EQ(imu::kPollTimeoutMs, 12u);
    // Must be later than the next sample but under 1.5 periods (else a polled sample
    // would look like a gap).
    CHECK(imu::kPollTimeoutMs * 1000u > imu::kPeriodUs);
    CHECK(imu::kPollTimeoutMs * 2000u < 3u * imu::kPeriodUs);
    // Ring = last 10 s, window = 4 s, hop 1 s.
    CHECK_EQ(imu::kRingSeconds, 10u);
    CHECK_EQ(imu::kRingLen, odr * 10u);
    CHECK_EQ(imu::kWindowLen, odr * 4u);
    CHECK_EQ(imu::kHopSeconds, 1u);
    if (odr == 52) { CHECK_EQ(imu::kRingLen, 520u); CHECK_EQ(imu::kWindowLen, 208u); }
    // Ranges: +/-16 g, +/-2000 dps (field codes from ST: 16g = 1, 2000dps = 6).
    CHECK_EQ(imu::kFsXl, (uint8_t)1);
    CHECK_EQ(imu::kFsG, (uint8_t)6);
    CHECK_EQ(imu::kFsXl, (uint8_t)LSM6_FS_XL_16G);
    CHECK_EQ(imu::kFsG, (uint8_t)LSM6_FS_G_2000DPS);
    // Sensitivities (ST driver: 0.488 mg/LSB at 16 g, 70 mdps/LSB at 2000 dps).
    CHECK_EQ(imu::kAccMicroGPerLsb, 488u);
    CHECK_EQ(imu::kGyroMilliDpsPerLsb, 70u);
    CHECK(std::fabs(imu::kAccGPerLsb - 0.000488) < 1e-9);
    CHECK(std::fabs(imu::kGyroDpsPerLsb - 0.070) < 1e-7);
    CHECK(std::fabs(imu::kAccGPerLsb * 1e6 - imu::kAccMicroGPerLsb) < 1e-3);
    CHECK(std::fabs(imu::kGyroDpsPerLsb * 1e3 - imu::kGyroMilliDpsPerLsb) < 1e-3);
    // Full scale covered by int16: 32767 counts reach >= 16 g and >= 2000 dps.
    CHECK(32767.0 * 0.488e-3 >= 15.99);
    CHECK(32767.0 * 70e-3 >= 2000.0);
    // Fault detection.
    CHECK_EQ(imu::kStallTimeoutMs, 100u);
    CHECK(imu::kStallTimeoutMs * 1000u >= 2u * imu::kPeriodUs);
    CHECK_EQ(imu::kFrozenSeconds, 3u);
    CHECK_EQ(imu::kFrozenRunLen, odr * 3u);
    CHECK_EQ(imu::kMaxConsecutiveI2cErrors, 5u);
    CHECK_EQ(sizeof(imu::kRecoveryBackoffMs) / sizeof(imu::kRecoveryBackoffMs[0]), (size_t)3);
    CHECK_EQ(imu::kRecoveryBackoffMs[0], 200u);
    CHECK_EQ(imu::kRecoveryBackoffMs[1], 1000u);
    CHECK_EQ(imu::kRecoveryBackoffMs[2], 5000u);
    CHECK(imu::kPowerUpMs >= 15u);   // ST's example waits 15 ms after power-up
    CHECK(imu::kWindowLen <= imu::kRingLen);
}

// ---------------------------------------------------------------- lsm6_regs (values; ST cross-check is in regs/)
static void test_regs()
{
    SECTION("lsm6_regs");
    // Hand-computed: CTRL1_XL = ODR[7:4] | FS_XL[3:2]; CTRL2_G = ODR[7:4] | FS_G[3:1].
    static_assert(lsm6_ctrl1_xl(3, 1) == 0x34, "constexpr");
    static_assert(lsm6_ctrl2_g(3, 6) == 0x3C, "constexpr");
    CHECK_EQ(lsm6_ctrl1_xl(LSM6_ODR_52HZ, LSM6_FS_XL_16G), (uint8_t)0x34);
    CHECK_EQ(lsm6_ctrl2_g(LSM6_ODR_52HZ, LSM6_FS_G_2000DPS), (uint8_t)0x3C);
    for (uint8_t o = 0; o < 16; o++) {
        for (uint8_t f = 0; f < 4; f++) {
            CHECK_EQ(lsm6_ctrl1_xl(o, f), (uint8_t)((o << 4) | (f << 2)));
            CHECK_EQ(lsm6_ctrl1_xl(o, f) & 0x03, 0);   // bits [1:0] stay 0
        }
        const uint8_t fsg[5] = {0, 1, 2, 4, 6};
        for (uint8_t f : fsg) {
            CHECK_EQ(lsm6_ctrl2_g(o, f), (uint8_t)((o << 4) | (f << 1)));
            CHECK_EQ(lsm6_ctrl2_g(o, f) & 0x01, 0);    // bit 0 must stay 0
        }
    }
    // lsm6_odr_code: exactly 26/52/104/208 map, everything else is 0.
    long nonzero = 0;
    for (uint32_t hz = 0; hz <= 20000; hz++) {
        uint8_t c = lsm6_odr_code(hz);
        if (c != 0) nonzero++;
        if (hz == 26) CHECK_EQ(c, (uint8_t)2);
        else if (hz == 52) CHECK_EQ(c, (uint8_t)3);
        else if (hz == 104) CHECK_EQ(c, (uint8_t)4);
        else if (hz == 208) CHECK_EQ(c, (uint8_t)5);
        else if (c != 0) CHECK_EQ_MSG(c, (uint8_t)0, "hz=" + std::to_string(hz));
    }
    CHECK_EQ(nonzero, 4L);
    CHECK_EQ(lsm6_odr_code(0xFFFFFFFFu), (uint8_t)0);
    CHECK_EQ(lsm6_odr_code(53), (uint8_t)0);
    CHECK_EQ(lsm6_odr_code(12), (uint8_t)0);     // 12.5 Hz cannot be requested in whole Hz
    CHECK_EQ(lsm6_odr_code(416), (uint8_t)0);
    CHECK_EQ(LSM6_BURST_LEN, 12);
    // Latched data-ready: DRDY_PULSE_CFG_G = 0x00 (drdy_pulsed bit 7 cleared).
    CHECK_EQ(LSM6_DRDY_LATCHED, 0x00);
    CHECK_EQ(LSM6_DRDY_LATCHED & 0x80, 0);
    CHECK_EQ(lsm6_odr_code(208), (uint8_t)5);   // still mapped, even though 208 Hz builds are refused
    CHECK_EQ(LSM6_OUTX_L_G + LSM6_BURST_LEN - 1, 0x2D);
}

// ---------------------------------------------------------------- imu_sample
static int ref_le16(uint8_t lo, uint8_t hi)
{
    int v = hi * 256 + lo;
    return v >= 32768 ? v - 65536 : v;
}

static void test_sample()
{
    SECTION("imu_sample");
    CHECK_EQ(sizeof(ImuSample), (size_t)16);

    // Hand-built burst: gyro X,Y,Z then accel X,Y,Z, low byte first.
    const uint8_t raw[12] = {0x01, 0x00, 0xFF, 0xFF, 0x00, 0x80, 0xFF, 0x7F, 0x34, 0x12, 0x80, 0x00};
    ImuSample s;
    std::memset(&s, 0xA5, sizeof s);
    imu_decode_burst(raw, 0xDEADBEEFu, &s);
    CHECK_EQ(s.t_ms, 0xDEADBEEFu);
    CHECK_EQ(s.gyro[0], (int16_t)1);
    CHECK_EQ(s.gyro[1], (int16_t)-1);
    CHECK_EQ(s.gyro[2], (int16_t)-32768);
    CHECK_EQ(s.acc[0], (int16_t)32767);
    CHECK_EQ(s.acc[1], (int16_t)0x1234);
    CHECK_EQ(s.acc[2], (int16_t)128);

    // Exhaustive: every 16-bit value in every one of the 6 positions.
    long bad = 0;
    for (int pos = 0; pos < 6; pos++) {
        for (int v = 0; v < 65536; v++) {
            uint8_t b[12];
            for (int i = 0; i < 12; i++) b[i] = (uint8_t)(0x11 * (i + 1));
            b[2 * pos] = (uint8_t)(v & 0xFF);
            b[2 * pos + 1] = (uint8_t)(v >> 8);
            ImuSample o;
            imu_decode_burst(b, (uint32_t)v, &o);
            int16_t fields[6] = {o.gyro[0], o.gyro[1], o.gyro[2], o.acc[0], o.acc[1], o.acc[2]};
            for (int f = 0; f < 6; f++) {
                if (fields[f] != ref_le16(b[2 * f], b[2 * f + 1])) bad++;
            }
            if (o.t_ms != (uint32_t)v) bad++;
        }
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "exhaustive decode mismatches: " + std::to_string(bad));

    // Randomized decode.
    Rng r(42);
    bad = 0;
    for (int it = 0; it < 200000; it++) {
        uint8_t b[12];
        for (int i = 0; i < 12; i++) b[i] = (uint8_t)r.next();
        uint32_t t = r.u32();
        ImuSample o;
        imu_decode_burst(b, t, &o);
        for (int i = 0; i < 3; i++) {
            if (o.gyro[i] != ref_le16(b[2 * i], b[2 * i + 1])) bad++;
            if (o.acc[i] != ref_le16(b[6 + 2 * i], b[7 + 2 * i])) bad++;
        }
        if (o.t_ms != t) bad++;
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "random decode mismatches: " + std::to_string(bad));

    // Saturation: true iff some axis is exactly +32767 or -32768.
    ImuSample z = mk(0, 0, 0, 0, 0, 0, 0);
    CHECK(!imu_is_saturated(&z));
    for (int axis = 0; axis < 6; axis++) {
        for (int v = -32768; v <= 32767; v++) {
            ImuSample q = mk(7, 1, -1, 2, -2, 3, -3);
            if (axis < 3) q.acc[axis] = (int16_t)v; else q.gyro[axis - 3] = (int16_t)v;
            bool expect = (v == 32767 || v == -32768);
            if (imu_is_saturated(&q) != expect) {
                CHECK_EQ_MSG(imu_is_saturated(&q), expect, "axis " + std::to_string(axis) + " v=" + std::to_string(v));
            }
        }
    }
    chk::checks()++;   // the exhaustive loop above
    ImuSample all_near = mk(0, 32766, -32767, 32766, -32767, 32766, -32767);
    CHECK(!imu_is_saturated(&all_near));

    // same_values: timestamps ignored, any single axis difference matters.
    ImuSample a = mk(100, 1, 2, 3, 4, 5, 6), b = mk(999, 1, 2, 3, 4, 5, 6);
    CHECK(imu_same_values(&a, &b));
    CHECK(imu_same_values(&a, &a));
    for (int axis = 0; axis < 6; axis++) {
        ImuSample c = a;
        if (axis < 3) c.acc[axis]++; else c.gyro[axis - 3]++;
        CHECK_MSG(!imu_same_values(&a, &c), "axis " + std::to_string(axis));
        CHECK_MSG(!imu_same_values(&c, &a), "axis " + std::to_string(axis));
    }
    ImuSample ext1 = mk(0, -32768, 32767, 0, -32768, 32767, 0), ext2 = ext1;
    ext2.t_ms = 0xFFFFFFFFu;
    CHECK(imu_same_values(&ext1, &ext2));
    // acc vs gyro must not be confused: swap acc and gyro.
    ImuSample sw = mk(0, 4, 5, 6, 1, 2, 3);
    CHECK(!imu_same_values(&a, &sw));
}

// ---------------------------------------------------------------- sample_checks
static void test_missed()
{
    SECTION("imu_missed_between");
    const uint32_t P52 = 19231;
    // Hand-worked at 52 Hz (period 19.231 ms; 1.5 periods = 28.85 ms, 2.5 = 48.08 ms).
    CHECK_EQ(imu_missed_between(1000, 1000, P52), 0u);   // same timestamp
    CHECK_EQ(imu_missed_between(1000, 1009, P52), 0u);   // 0.47 period -> rounds to 0
    CHECK_EQ(imu_missed_between(1000, 1010, P52), 0u);   // 0.52 period -> 1 -> none missing
    CHECK_EQ(imu_missed_between(1000, 1019, P52), 0u);
    CHECK_EQ(imu_missed_between(1000, 1020, P52), 0u);
    CHECK_EQ(imu_missed_between(1000, 1028, P52), 0u);   // 1.456 periods
    CHECK_EQ(imu_missed_between(1000, 1029, P52), 1u);   // 1.508 periods -> 2 -> one missing
    CHECK_EQ(imu_missed_between(1000, 1038, P52), 1u);
    CHECK_EQ(imu_missed_between(1000, 1048, P52), 1u);   // 2.496
    CHECK_EQ(imu_missed_between(1000, 1049, P52), 2u);   // 2.548
    CHECK_EQ(imu_missed_between(0, 10000, P52), 519u);   // 520.0 periods
    // Wobble tolerance: any gap within +/- half a period of one period -> 0 missing.
    for (uint32_t dt = 10; dt <= 28; dt++) CHECK_EQ_MSG(imu_missed_between(5, 5 + dt, P52), 0u, "dt=" + std::to_string(dt));
    // Wrap-around of the millisecond clock.
    CHECK_EQ(imu_missed_between(0xFFFFFFF0u, 0x00000003u, P52), 0u);   // 19 ms across the wrap
    CHECK_EQ(imu_missed_between(0xFFFFFFFFu, 38u, P52), 1u);           // 39 ms across the wrap
    CHECK_EQ(imu_missed_between(0xFFFFFFFFu, 0u, P52), 0u);            // 1 ms
    CHECK_EQ(imu_missed_between(0xFFFFFC18u, 0x00002328u, P52), 519u); // 10000 ms across the wrap
    // Largest possible gap does not overflow: 4294967295 ms.
    {
        bool tie;
        uint64_t e = ref_missed(0, 0xFFFFFFFFu, P52, &tie);
        CHECK_EQ((uint64_t)imu_missed_between(0, 0xFFFFFFFFu, P52), e);
        CHECK_EQ(e, 223335618ull);   // round(223335619.31) - 1, by hand
    }
    // Other periods.
    CHECK_EQ(imu_missed_between(0, 77, 38462), 1u);   // 26 Hz: 2.002 periods
    CHECK_EQ(imu_missed_between(0, 57, 38462), 0u);   // 1.482
    CHECK_EQ(imu_missed_between(0, 58, 38462), 1u);   // 1.508
    CHECK_EQ(imu_missed_between(0, 14, 9615), 0u);    // 104 Hz: 1.456
    CHECK_EQ(imu_missed_between(0, 15, 9615), 1u);    // 1.56
    CHECK_EQ(imu_missed_between(0, 1, 1), 999u);      // 1 us period: 1000 periods in 1 ms

    // Randomized against the reference (ties excluded: the spec does not define them).
    Rng r(7);
    long bad = 0, n = 0;
    const uint32_t periods[] = {4808, 9615, 19231, 38462};
    for (int it = 0; it < 400000; it++) {
        uint32_t per;
        switch (r.below(3)) {
            case 0: per = periods[r.below(4)]; break;
            case 1: per = 1 + r.below(2000000); break;
            default: per = 1 + r.u32() % 0xFFFFFFFFu; break;
        }
        uint32_t prev = r.u32();
        uint32_t dt;
        switch (r.below(4)) {
            case 0: dt = r.below(200); break;
            case 1: dt = r.below(100000); break;
            case 2: dt = 0xFFFFFFFFu - r.below(1000); break;
            default: dt = r.u32(); break;
        }
        if (r.below(4) == 0) prev = 0xFFFFFFFFu - r.below(300);   // straddle the wrap
        uint32_t t = prev + dt;
        bool tie;
        uint64_t e = ref_missed(prev, t, per, &tie);
        if (e > 0xFFFFFFFFull) continue;   // count not representable (periods < 1 ms only): out of scope
        uint32_t got = imu_missed_between(prev, t, per);
        n++;
        if (tie) {
            uint64_t alt = e > 0 ? e - 1 : 0;   // rounding the tie down
            if (got != e && got != alt) bad++;
        } else if (got != e) {
            if (bad < 5) std::printf("  missed(%u,%u,%u) = %u, expected %llu\n", prev, t, per, got, (unsigned long long)e);
            bad++;
        }
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "random missed_between mismatches: " + std::to_string(bad) + "/" + std::to_string(n));
}

static void test_rate()
{
    SECTION("imu_rate_millihz");
    CHECK_EQ(imu_rate_millihz(521, 0, 10000), 52000u);          // the header's own example
    CHECK_EQ(imu_rate_millihz(521, 123, 10123), 52000u);
    CHECK_EQ(imu_rate_millihz(0, 0, 10000), 0u);
    CHECK_EQ(imu_rate_millihz(1, 0, 10000), 0u);
    CHECK_EQ(imu_rate_millihz(2, 500, 500), 0u);               // zero span
    CHECK_EQ(imu_rate_millihz(520, 77, 77), 0u);
    CHECK_EQ(imu_rate_millihz(2, 0, 19), 52632u);               // 1e6/19 = 52631.58
    CHECK_EQ(imu_rate_millihz(2, 0, 20), 50000u);
    CHECK_EQ(imu_rate_millihz(3, 0, 3), 666667u);               // 2e6/3 = 666666.67
    CHECK_EQ(imu_rate_millihz(1041, 0, 10000), 104000u);
    // Wrap-around of the clock between first and last.
    CHECK_EQ(imu_rate_millihz(521, 0xFFFFF000u, 0xFFFFF000u + 10000u), 52000u);
    CHECK_EQ(imu_rate_millihz(521, 0xFFFFFFFFu, 9999u), 52000u);
    // Largest n the firmware can pass (ring of 208 Hz * 10 s) at a 1 ms span.
    CHECK_EQ(imu_rate_millihz(2080, 0, 1), 2079000000u);

    Rng r(11);
    long bad = 0;
    for (int it = 0; it < 300000; it++) {
        uint32_t n = 2 + r.below(r.below(2) ? 3000 : 100000);
        uint32_t first = r.u32();
        uint32_t span = 1 + (r.below(2) ? r.below(20000) : r.u32() % 0xFFFFFFFFu);
        uint32_t last = first + span;
        bool tie;
        unsigned __int128 e = ref_rate_exact(n, first, last, &tie);
        uint32_t got = imu_rate_millihz(n, first, last);
        // Spec update: 0 when the result would exceed UINT32_MAX.
        bool ok = (e > 0xFFFFFFFFu) ? got == 0u : ((got == (uint32_t)e) || (tie && got == (uint32_t)e - 1));
        if (!ok) {
            if (bad < 5) std::printf("  rate(%u,%u,%u) = %u, expected %llu\n", n, first, last, got, (unsigned long long)e);
            bad++;
        }
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "random rate mismatches: " + std::to_string(bad));

    // Spec: 0 when the result would exceed UINT32_MAX; boundary on both sides.
    CHECK_EQ(imu_rate_millihz(5000, 0, 1), 0u);               // 4,999,000,000 mHz
    CHECK_EQ(imu_rate_millihz(4295, 0, 1), 4294000000u);      // fits
    CHECK_EQ(imu_rate_millihz(4296, 0, 1), 0u);               // 4,295,000,000 > UINT32_MAX
    CHECK_EQ(imu_rate_millihz(0xFFFFFFFFu, 0, 1), 0u);
    CHECK_EQ(imu_rate_millihz(0xFFFFFFFFu, 0, 0xFFFFFFFFu), 1000000u);   // (2^32-2)e6/(2^32-1) = 999999.9998
}

static bool ref_frozen_step(int &run, bool &has, ImuSample &last, const ImuSample &s, uint32_t L)
{
    bool fire = false;
    if (has && imu_same_values(&last, &s)) {   // imu_same_values is tested above
        run++;
        fire = ((uint32_t)run == L);           // the sample where L repeats are reached
    } else {
        run = 0;
    }
    last = s;
    has = true;
    return fire;
}

static void test_frozen()
{
    SECTION("frozen_detector");
    const uint32_t L = imu::kFrozenRunLen;
    FrozenDetector f;
    frozen_init(&f);
    ImuSample c = mk(0, 10, 20, 30, 40, 50, 60);
    // Sample 0 starts the run; samples 1..L are repeats; fires exactly on repeat L.
    int fired_at = -1, fires = 0;
    for (uint32_t i = 0; i < 3 * L; i++) {
        c.t_ms = i * 19;   // timestamps change, values do not
        if (frozen_update(&f, &c, L)) { fires++; if (fired_at < 0) fired_at = (int)i; }
    }
    CHECK_EQ(fires, 1);
    CHECK_EQ(fired_at, (int)L);
    // A change resets, then another full run fires again.
    ImuSample d = c; d.gyro[2]++;
    CHECK(!frozen_update(&f, &d, L));
    fires = 0; fired_at = -1;
    for (uint32_t i = 1; i <= L + 5; i++) {
        if (frozen_update(&f, &d, L)) { fires++; if (fired_at < 0) fired_at = (int)i; }
    }
    CHECK_EQ(fires, 1);
    CHECK_EQ(fired_at, (int)L);
    // L-1 repeats then a change: no fire.
    frozen_init(&f);
    ImuSample e = mk(0, 1, 1, 1, 1, 1, 1);
    bool any = false;
    for (uint32_t i = 0; i < L; i++) any |= frozen_update(&f, &e, L);   // 1 + (L-1) repeats
    CHECK(!any);
    e.acc[0] = 2;
    CHECK(!frozen_update(&f, &e, L));
    // frozen_init forgets the previous sample.
    frozen_init(&f);
    CHECK(!f.has_last);
    CHECK(!frozen_update(&f, &e, 1));   // first sample can't be a repeat
    CHECK(frozen_update(&f, &e, 1));    // first repeat with run_len 1
    CHECK(!frozen_update(&f, &e, 1));   // only once
    // Each single-axis change resets the run.
    for (int axis = 0; axis < 6; axis++) {
        frozen_init(&f);
        ImuSample g = mk(0, 5, 5, 5, 5, 5, 5);
        for (int i = 0; i < 3; i++) frozen_update(&f, &g, 4);   // run = 2
        ImuSample h = g;
        if (axis < 3) h.acc[axis] = -5; else h.gyro[axis - 3] = -5;
        frozen_update(&f, &h, 4);                                // reset
        CHECK_EQ_MSG(f.run, 0u, "axis " + std::to_string(axis));
        frozen_update(&f, &g, 4);                                // reset again (back to g)
        bool fired = false;
        for (int i = 0; i < 3; i++) fired |= frozen_update(&f, &g, 4);
        CHECK_MSG(!fired, "axis " + std::to_string(axis) + ": fired before 4 repeats");
        CHECK_MSG(frozen_update(&f, &g, 4), "axis " + std::to_string(axis) + ": did not fire at 4 repeats");
    }
    // Randomized against the reference model (small alphabet so runs happen).
    Rng r(3);
    long bad = 0;
    for (int trial = 0; trial < 400; trial++) {
        uint32_t Lr = 1 + r.below(8);
        FrozenDetector fd;
        frozen_init(&fd);
        int run = 0; bool has = false; ImuSample last = mk(0, 0, 0, 0, 0, 0, 0);
        ImuSample cur = mk(0, 0, 0, 0, 0, 0, 0);
        for (int i = 0; i < 2000; i++) {
            if (r.below(5) == 0) {   // change one axis
                int ax = (int)r.below(6);
                int v = (int)r.below(3) - 1;
                if (ax < 3) cur.acc[ax] = (int16_t)v; else cur.gyro[ax - 3] = (int16_t)v;
            }
            cur.t_ms = r.u32();
            bool e = ref_frozen_step(run, has, last, cur, Lr);
            bool g = frozen_update(&fd, &cur, Lr);
            if (e != g) bad++;
        }
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "random frozen mismatches: " + std::to_string(bad));
}

// ---------------------------------------------------------------- sample_ring
struct RefRing {
    uint32_t cap;
    uint32_t total;                 // modulo 2^32
    std::deque<ImuSample> stored;   // newest at the back, at most cap
    void push(const ImuSample &s) { stored.push_back(s); if (stored.size() > cap) stored.pop_front(); total++; }
    uint32_t count() const { return (uint32_t)stored.size(); }
};

static void check_ring_against_ref(const SampleRing &r, const RefRing &ref, Rng &rng, long &bad, const std::string &ctx)
{
    if (r.count != ref.count() || r.total != ref.total) { bad++; return; }
    // copy_latest
    uint32_t n = rng.below(ref.cap + 6);
    std::vector<ImuSample> dst(n + 2);
    for (auto &x : dst) x = mk(0xCAFEu, 7, 7, 7, 7, 7, 7);
    uint32_t got = ring_copy_latest(&r, dst.data(), n);
    uint32_t exp_n = n < ref.count() ? n : ref.count();
    if (got != exp_n) { bad++; if (bad < 5) std::printf("  copy_latest n=%u got %u exp %u (%s)\n", n, got, exp_n, ctx.c_str()); return; }
    for (uint32_t i = 0; i < got; i++) if (!same_sample(dst[i], ref.stored[ref.count() - got + i])) bad++;
    for (uint32_t i = got; i < dst.size(); i++) if (dst[i].t_ms != 0xCAFEu) bad++;   // untouched
    // copy_from
    uint32_t oldest = ref.total - ref.count();
    uint32_t first;
    switch (rng.below(4)) {
        case 0: first = oldest + rng.below(ref.count() + 1); break;          // inside / next
        case 1: first = oldest - 1 - rng.below(ref.cap * 2 + 1); break;     // too old
        case 2: first = ref.total + rng.below(5); break;                    // future
        default: first = ref.total - rng.below(ref.cap + 10); break;
    }
    uint32_t mx = rng.below(ref.cap + 6);
    std::vector<ImuSample> d2(mx + 2);
    for (auto &x : d2) x = mk(0xBEEFu, 9, 9, 9, 9, 9, 9);
    uint32_t actual = 0x12345678u;
    uint32_t got2 = ring_copy_from(&r, first, d2.data(), mx, &actual);
    // Reference semantics from the header (wrap-safe: "next sample or later" means
    // first - total is in [0, 2^31) modulo 2^32).
    uint32_t exp_actual, exp_got;
    bool not_yet = (uint32_t)(first - ref.total) < 0x80000000u;
    if (not_yet) {
        exp_actual = first; exp_got = 0;
    } else {
        uint32_t behind = ref.total - first;
        exp_actual = behind > ref.count() ? oldest : first;
        uint32_t avail = ref.total - exp_actual;
        exp_got = avail < mx ? avail : mx;
    }
    if (got2 != exp_got || actual != exp_actual) {
        bad++;
        if (bad < 5) std::printf("  copy_from first=%u max=%u got %u/%u exp %u/%u total=%u count=%u (%s)\n",
                                 first, mx, got2, actual, exp_got, exp_actual, ref.total, ref.count(), ctx.c_str());
        return;
    }
    for (uint32_t i = 0; i < got2; i++) {
        uint32_t idx = (exp_actual - oldest) + i;
        if (!same_sample(d2[i], ref.stored[idx])) bad++;
    }
    for (uint32_t i = got2; i < d2.size(); i++) if (d2[i].t_ms != 0xBEEFu) bad++;
    // oldest/newest
    ImuSample o, nw;
    bool ok = ring_oldest_newest(&r, &o, &nw);
    if (ok != (ref.count() > 0)) bad++;
    if (ok && (!same_sample(o, ref.stored.front()) || !same_sample(nw, ref.stored.back()))) bad++;
}

static void test_ring()
{
    SECTION("sample_ring");
    // Empty ring.
    ImuSample mem[8];
    SampleRing r;
    ring_init(&r, mem, 8);
    CHECK_EQ(r.count, 0u);
    CHECK_EQ(r.total, 0u);
    ImuSample o, n;
    CHECK(!ring_oldest_newest(&r, &o, &n));
    ImuSample dst[10];
    CHECK_EQ(ring_copy_latest(&r, dst, 5), 0u);
    uint32_t af = 99;
    CHECK_EQ(ring_copy_from(&r, 0, dst, 5, &af), 0u);
    CHECK_EQ(af, 0u);

    // Fill to exactly capacity, then one more (overwrites the oldest).
    for (uint32_t i = 0; i < 8; i++) { ImuSample s = mk(i, (int)i, 0, 0, 0, 0, 0); ring_push(&r, &s); }
    CHECK_EQ(r.count, 8u);
    CHECK(ring_oldest_newest(&r, &o, &n));
    CHECK_EQ(o.t_ms, 0u);
    CHECK_EQ(n.t_ms, 7u);
    ImuSample s8 = mk(8, 8, 0, 0, 0, 0, 0);
    ring_push(&r, &s8);
    CHECK_EQ(r.count, 8u);
    CHECK_EQ(r.total, 9u);
    CHECK(ring_oldest_newest(&r, &o, &n));
    CHECK_EQ(o.t_ms, 1u);
    CHECK_EQ(n.t_ms, 8u);
    CHECK_EQ(ring_copy_latest(&r, dst, 10), 8u);
    for (uint32_t i = 0; i < 8; i++) CHECK_EQ(dst[i].t_ms, i + 1);
    CHECK_EQ(ring_copy_latest(&r, dst, 3), 3u);
    CHECK_EQ(dst[0].t_ms, 6u);
    CHECK_EQ(dst[2].t_ms, 8u);
    CHECK_EQ(ring_copy_latest(&r, dst, 0), 0u);
    // copy_from: index 0 was overwritten -> starts at 1, one skipped.
    CHECK_EQ(ring_copy_from(&r, 0, dst, 10, &af), 8u);
    CHECK_EQ(af, 1u);
    CHECK_EQ(dst[0].t_ms, 1u);
    CHECK_EQ(ring_copy_from(&r, 5, dst, 2, &af), 2u);
    CHECK_EQ(af, 5u);
    CHECK_EQ(dst[0].t_ms, 5u);
    CHECK_EQ(dst[1].t_ms, 6u);
    CHECK_EQ(ring_copy_from(&r, 8, dst, 10, &af), 1u);   // the newest only
    CHECK_EQ(dst[0].t_ms, 8u);
    CHECK_EQ(ring_copy_from(&r, 9, dst, 10, &af), 0u);   // next sample: nothing yet
    CHECK_EQ(af, 9u);
    CHECK_EQ(ring_copy_from(&r, 1000, dst, 10, &af), 0u);   // far future
    CHECK_EQ(ring_copy_from(&r, 3, dst, 0, &af), 0u);       // max 0

    // Capacity 1.
    ImuSample one[1];
    SampleRing r1;
    ring_init(&r1, one, 1);
    for (uint32_t i = 0; i < 5; i++) { ImuSample s = mk(100 + i, 0, 0, 0, 0, 0, 0); ring_push(&r1, &s); }
    CHECK_EQ(r1.count, 1u);
    CHECK_EQ(ring_copy_latest(&r1, dst, 4), 1u);
    CHECK_EQ(dst[0].t_ms, 104u);
    CHECK_EQ(ring_copy_from(&r1, 0, dst, 4, &af), 1u);
    CHECK_EQ(af, 4u);
    CHECK_EQ(dst[0].t_ms, 104u);

    // Randomized against the reference model, several capacities.
    Rng rng(99);
    long bad = 0;
    for (int trial = 0; trial < 300; trial++) {
        uint32_t cap = 1 + rng.below(40);
        std::vector<ImuSample> storage(cap);
        SampleRing rr;
        ring_init(&rr, storage.data(), cap);
        RefRing ref{cap, 0, {}};
        uint32_t ops = 50 + rng.below(400);
        for (uint32_t k = 0; k < ops; k++) {
            if (rng.below(3) != 0) {
                ImuSample s = random_sample(rng);
                s.t_ms = ref.total;   // unique
                ring_push(&rr, &s);
                ref.push(s);
            }
            check_ring_against_ref(rr, ref, rng, bad, "trial " + std::to_string(trial));
        }
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "random ring mismatches: " + std::to_string(bad));

    // Wrap-around of the 32-bit global index. A full ring with total near 2^32 is a
    // reachable state (after 2^32 - few pushes), built here by setting total once.
    bad = 0;
    for (uint32_t cap : {1u, 7u, 520u}) {
        std::vector<ImuSample> storage(cap);
        SampleRing rr;
        ring_init(&rr, storage.data(), cap);
        RefRing ref{cap, 0, {}};
        rr.total = 0xFFFFFFFFu - 3u * cap;
        ref.total = rr.total;
        for (uint32_t k = 0; k < 6 * cap + 20; k++) {
            ImuSample s = random_sample(rng);
            s.t_ms = k;
            ring_push(&rr, &s);
            ref.push(s);
            if (ref.count() == cap) check_ring_against_ref(rr, ref, rng, bad, "wrap cap " + std::to_string(cap));
        }
        CHECK(rr.total < 0x1000u);   // it did wrap
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "ring wrap mismatches: " + std::to_string(bad));

    // A recorder-style reader that polls with max 16 sees every sample exactly once,
    // across the index wrap, as long as it keeps up; when it falls behind, the
    // skipped count (actual_first - first) accounts for exactly the lost ones.
    {
        const uint32_t cap = 52;
        std::vector<ImuSample> storage(cap);
        SampleRing rr;
        ring_init(&rr, storage.data(), cap);
        rr.total = 0xFFFFFF00u;
        uint32_t base = rr.total;
        uint32_t cursor = rr.total;
        uint64_t printed = 0, skipped = 0, pushed = 0;
        uint32_t expect_next = 0;   // sequence number (t_ms) the reader should see next
        long order_bad = 0;
        for (int step = 0; step < 3000; step++) {
            uint32_t burst = (step % 500 == 499) ? 200 : rng.below(5);   // occasional overrun
            for (uint32_t b = 0; b < burst; b++) {
                ImuSample s = mk((uint32_t)pushed, 0, 0, 0, 0, 0, 0);
                ring_push(&rr, &s);
                pushed++;
            }
            ImuSample buf[16];
            uint32_t first = cursor;
            uint32_t got = ring_copy_from(&rr, cursor, buf, 16, &first);
            if (first != cursor) { skipped += (uint32_t)(first - cursor); expect_next += (uint32_t)(first - cursor); }
            for (uint32_t i = 0; i < got; i++) {
                if (buf[i].t_ms != expect_next) order_bad++;
                expect_next++;
            }
            printed += got;
            cursor = first + got;
        }
        // drain
        for (;;) {
            ImuSample buf[16];
            uint32_t first = cursor;
            uint32_t got = ring_copy_from(&rr, cursor, buf, 16, &first);
            if (first != cursor) { skipped += (uint32_t)(first - cursor); expect_next += (uint32_t)(first - cursor); }
            for (uint32_t i = 0; i < got; i++) { if (buf[i].t_ms != expect_next) order_bad++; expect_next++; }
            printed += got;
            cursor = first + got;
            if (got == 0) break;
        }
        CHECK_EQ(order_bad, 0L);
        CHECK_EQ(printed + skipped, pushed);
        CHECK(skipped > 0);
        CHECK_EQ(cursor, (uint32_t)(base + pushed));
    }
}

// ---------------------------------------------------------------- imu_format
static void test_format()
{
    SECTION("imu_format.conversions");
    // Exhaustive conversions.
    long bad = 0;
    for (int c = -32768; c <= 32767; c++) {
        if (imu_acc_counts_to_mg((int16_t)c) != ref_mg(c)) bad++;
        if (imu_gyro_counts_to_mdps((int16_t)c) != (long)c * 70) bad++;
        // Also agree with ST's float conversion (lsb * 0.488f) rounded to nearest.
        float st = (float)c * 0.488f;
        if (std::lround(st) != ref_mg(c)) bad++;
    }
    chk::checks()++;
    if (bad) chk::fail_msg(__FILE__, __LINE__, "conversion mismatches: " + std::to_string(bad));
    CHECK_EQ(imu_acc_counts_to_mg(0), 0);
    CHECK_EQ(imu_acc_counts_to_mg(1), 0);         // 0.488
    CHECK_EQ(imu_acc_counts_to_mg(-1), 0);
    CHECK_EQ(imu_acc_counts_to_mg(2), 1);         // 0.976
    CHECK_EQ(imu_acc_counts_to_mg(-2), -1);
    CHECK_EQ(imu_acc_counts_to_mg(2049), 1000);   // 999.912
    CHECK_EQ(imu_acc_counts_to_mg(32767), 15990); // 15990.296
    CHECK_EQ(imu_acc_counts_to_mg(-32768), -15991);  // -15990.784
    CHECK_EQ(imu_gyro_counts_to_mdps(32767), 2293690);
    CHECK_EQ(imu_gyro_counts_to_mdps(-32768), -2293760);

    SECTION("imu_format_csv");
    {
        ImuSample s = mk(123456, 12, -40, 2049, -3, 0, 7);   // the header's example
        char b[128];
        int n = imu_format_csv(b, sizeof b, &s);
        CHECK_EQ(std::string(b), std::string("123456,12,-40,2049,-3,0,7\n"));
        CHECK_EQ(n, 26);
    }
    {
        ImuSample s = mk(0xFFFFFFFFu, -32768, -32768, -32768, -32768, -32768, -32768);
        std::string e = "4294967295,-32768,-32768,-32768,-32768,-32768,-32768\n";
        CHECK_EQ(e.size(), (size_t)53);
        check_buffer_edges("csv max", e, [&](char *b, size_t cap) { return imu_format_csv(b, cap, &s); });
        ImuSample z = mk(0, 0, 0, 0, 0, 0, 0);
        check_buffer_edges("csv zero", "0,0,0,0,0,0,0\n", [&](char *b, size_t cap) { return imu_format_csv(b, cap, &z); });
        ImuSample m = mk(4294967295u, 32767, -1, 1, 32767, -32768, 0);
        check_buffer_edges("csv mixed", "4294967295,32767,-1,1,32767,-32768,0\n",
                           [&](char *b, size_t cap) { return imu_format_csv(b, cap, &m); });
    }
    {
        Rng r(5);
        long bad2 = 0;
        for (int it = 0; it < 100000; it++) {
            ImuSample s = random_sample(r);
            char b[64];
            int n = imu_format_csv(b, sizeof b, &s);
            std::string e = csv_ref(s);
            if (n != (int)e.size() || e != b) bad2++;
        }
        chk::checks()++;
        if (bad2) chk::fail_msg(__FILE__, __LINE__, "random csv mismatches: " + std::to_string(bad2));
    }

    SECTION("imu_format_teleplot");
    {
        ImuSample s = mk(5, 1000, -1000, 2049, 1, -1, 0);
        std::string e = ">ax_mg:488\n>ay_mg:-488\n>az_mg:1000\n>gx_mdps:70\n>gy_mdps:-70\n>gz_mdps:0\n";
        check_buffer_edges("teleplot example", e, [&](char *b, size_t cap) { return imu_format_teleplot(b, cap, &s); });
        ImuSample mx = mk(0, -32768, -32768, -32768, -32768, -32768, -32768);
        std::string em = ">ax_mg:-15991\n>ay_mg:-15991\n>az_mg:-15991\n>gx_mdps:-2293760\n>gy_mdps:-2293760\n>gz_mdps:-2293760\n";
        CHECK_EQ(em.size(), (size_t)96);   // recorder.cpp claims the longest line is 96 chars
        check_buffer_edges("teleplot max", em, [&](char *b, size_t cap) { return imu_format_teleplot(b, cap, &mx); });
        Rng r(6);
        long bad2 = 0;
        for (int it = 0; it < 50000; it++) {
            ImuSample q = random_sample(r);
            char b[128];
            int n = imu_format_teleplot(b, sizeof b, &q);
            std::string e2 = teleplot_ref(q);
            if (n != (int)e2.size() || e2 != b) bad2++;
            if (n >= 128) bad2++;
        }
        chk::checks()++;
        if (bad2) chk::fail_msg(__FILE__, __LINE__, "random teleplot mismatches: " + std::to_string(bad2));
    }

    SECTION("imu_format_header");
    {
        std::string e = "# synapsense-imu-csv v1\n"
                        "# board=xiao-nrf52840-sense odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=power-on imu_ok=1\n"
                        "# columns=t_ms,ax,ay,az,gx,gy,gz\n";
        check_buffer_edges("header ok", e, [&](char *b, size_t cap) {
            return imu_format_header(b, cap, "xiao-nrf52840-sense", 52, "power-on", true); });
        std::string e0 = "# synapsense-imu-csv v1\n"
                         "# board=disco-l475vg-iot01a odr_hz=104 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=watchdog imu_ok=0\n"
                         "# columns=t_ms,ax,ay,az,gx,gy,gz\n";
        check_buffer_edges("header not ok", e0, [&](char *b, size_t cap) {
            return imu_format_header(b, cap, "disco-l475vg-iot01a", 104, "watchdog", false); });
        // recorder.cpp sizes its text buffer at 384 and says the header is < 256.
        char b[512];
        int n = imu_format_header(b, sizeof b, "disco-l475vg-iot01a", 4294967295u, "reset-pin", true);
        CHECK(n > 0 && n < 256);
        CHECK_EQ(std::string(IMU_CSV_COLUMNS), std::string("t_ms,ax,ay,az,gx,gy,gz"));
    }

    SECTION("imu_format_status");
    {
        ImuStatus st;
        std::memset(&st, 0, sizeof st);
        st.sensor_ok = true; st.i2c_addr7 = 0x6A; st.who_am_i = 0x6A;
        st.samples_total = 1001; st.samples_missed = 2; st.samples_saturated = 3; st.i2c_errors = 4;
        st.samples_polled = 12;
        st.stalls = 5; st.recoveries = 6; st.frozen_events = 7; st.spurious_wakeups = 8; st.gyro_late = 9;
        st.int1_pulses = 1010; st.rate_millihz = 52000; st.last_sample_ms = 77;
        char b[512];
        int n = imu_format_status(b, sizeof b, 123456, &st, 11);
        CHECK(n > 0);
        std::string line(b);
        CHECK(line.compare(0, 9, "# status ") == 0);
        CHECK(!line.empty() && line.back() == '\n');
        CHECK_EQ(line.find('\n'), line.size() - 1);   // exactly one line
        // Parse key=value pairs and compare with the struct (key names as read by
        // tools/check_recording.py and docs).
        std::vector<std::pair<std::string, std::string>> kv;
        size_t p = 9;
        while (p < line.size() - 1) {
            size_t sp = line.find(' ', p);
            if (sp == std::string::npos) sp = line.size() - 1;
            std::string tok = line.substr(p, sp - p);
            size_t eq = tok.find('=');
            if (eq != std::string::npos) kv.push_back({tok.substr(0, eq), tok.substr(eq + 1)});
            p = sp + 1;
        }
        auto get = [&](const char *k) -> std::string { for (auto &x : kv) if (x.first == k) return x.second; return "<missing>"; };
        CHECK_EQ(get("t_ms"), std::string("123456"));
        CHECK_EQ(get("ok"), std::string("1"));
        CHECK(get("addr") == "0x6a" || get("addr") == "0x6A");
        CHECK(get("who") == "0x6a" || get("who") == "0x6A");
        CHECK_EQ(get("total"), std::string("1001"));
        CHECK_EQ(get("missed"), std::string("2"));
        CHECK_EQ(get("saturated"), std::string("3"));
        CHECK_EQ(get("polled"), std::string("12"));
        // Order: "... missed=M saturated=S polled=P i2c_errors=..."
        size_t pm = line.find(" missed="), ps = line.find(" saturated="), pp = line.find(" polled="), pi = line.find(" i2c_errors=");
        CHECK(pm != std::string::npos && pm < ps && ps < pp && pp < pi);
        CHECK(line.find(" saturated=3 polled=12 i2c_errors=4 ") != std::string::npos);
        CHECK_EQ(get("i2c_errors"), std::string("4"));
        CHECK_EQ(get("stalls"), std::string("5"));
        CHECK_EQ(get("recoveries"), std::string("6"));
        CHECK_EQ(get("frozen"), std::string("7"));
        CHECK_EQ(get("spurious"), std::string("8"));
        CHECK_EQ(get("gyro_late"), std::string("9"));
        CHECK_EQ(get("int1_pulses"), std::string("1010"));
        CHECK_EQ(get("rate_mhz"), std::string("52000"));
        CHECK_EQ(get("recorder_skipped"), std::string("11"));
        check_buffer_edges("status", line, [&](char *bb, size_t cap) { return imu_format_status(bb, cap, 123456, &st, 11); });
        // sensor not ok, who = 0 (no answer)
        st.sensor_ok = false; st.who_am_i = 0;
        n = imu_format_status(b, sizeof b, 0, &st, 0);
        std::string l2(b);
        CHECK(l2.find(" ok=0 ") != std::string::npos);
        CHECK(l2.find(" who=0x0 ") != std::string::npos || l2.find(" who=0x00 ") != std::string::npos);
        // Worst case length must fit the recorder's buffer: 512 bytes since the built-in
        // function counters were added (worst case 428).
        std::memset(&st, 0xFF, sizeof st);
        st.sensor_ok = true;
        n = imu_format_status(b, sizeof b, 0xFFFFFFFFu, &st, 0xFFFFFFFFu);
        CHECK(n > 0 && n < 512);
    }
}

int main()
{
    std::printf("core tests at IMU_ODR_HZ=%d\n", IMU_ODR_HZ);
    test_config();
    test_regs();
    test_sample();
    test_missed();
    test_rate();
    test_frozen();
    test_ring();
    test_format();
    return chk::report("core");
}
