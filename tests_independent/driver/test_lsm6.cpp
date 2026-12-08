// test_lsm6.cpp - src/lsm6.cpp on the host, against a simulated LSM6 register file.
//
// Expected register values are derived from ST's drivers (see regs/check_regs.py):
// CTRL3_C = BDU|IF_INC = 0x44, CTRL1_XL(52 Hz, 16 g) = 0x34, CTRL2_G(52 Hz, 2000 dps)
// = 0x3C, DRDY_PULSE_CFG_G = 0x00 (LATCHED, spec update), INT1_CTRL = 0x01 (accel data-ready).
#include <cstring>
#include <string>

#include "check.h"
#include "lsm6.h"
#include "lsm6_sim.h"
#include "sim.h"

static Lsm6Sim *g_dev = nullptr;

static Lsm6Sim &fresh(int addr7 = 0x6A, uint8_t who = 0x6A)
{
    sim::reset_all();
    delete g_dev;
    g_dev = new Lsm6Sim();
    g_dev->addr7 = addr7;
    g_dev->who = who;
    g_dev->power_on_reset();
    sim::i2c_dev = g_dev;
    sim::add_source(g_dev);
    sim::now_us = 1000000;   // arbitrary start
    return *g_dev;
}

// Index of the first logged txn matching pred at or after `from`, or -1.
template <typename P>
static long find_txn(const Lsm6Sim &d, size_t from, P pred)
{
    for (size_t i = from; i < d.log.size(); i++) if (pred(d.log[i])) return (long)i;
    return -1;
}

static bool is_reg_write(const Txn &t, uint8_t reg) { return t.is_write && t.data.size() >= 2 && t.data[0] == reg; }

// Healthy configure: verify values, ordering against ST's start-up sequence, and read-back.
static void test_configure_ok(uint32_t odr_hz, uint8_t odr_code)
{
    SECTION(("configure ok " + std::to_string(odr_hz) + " Hz").c_str());
    Lsm6Sim &d = fresh();
    // Dirty registers left from a previous session (recovery case).
    d.regs[R::CTRL1_XL] = 0x80; d.regs[R::CTRL2_G] = 0x80; d.regs[R::INT1_CTRL] = 0xFF;
    d.regs[R::DRDY_PULSE_CFG_G] = 0x80; d.regs[R::CTRL3_C] = 0x04 | 0x40;
    uint8_t who = 0;
    CHECK(lsm6_probe(&who));
    size_t mark = d.log.size();
    CHECK(lsm6_configure(odr_hz));
    const uint8_t c1 = (uint8_t)((odr_code << 4) | (1 << 2));   // FS 16 g = code 1 at [3:2]
    const uint8_t c2 = (uint8_t)((odr_code << 4) | (6 << 1));   // FS 2000 dps = code 6 at [3:1]
    CHECK_EQ((int)d.regs[R::CTRL1_XL], (int)c1);
    CHECK_EQ((int)d.regs[R::CTRL2_G], (int)c2);
    CHECK_EQ((int)d.regs[R::CTRL3_C], 0x44);
    CHECK_EQ((int)d.regs[R::DRDY_PULSE_CFG_G], 0x00);
    CHECK_EQ((int)d.regs[R::INT1_CTRL], 0x01);
    if (odr_hz == 52) { CHECK_EQ((int)c1, 0x34); CHECK_EQ((int)c2, 0x3C); }
    // Built-in functions (docs/SENSOR_NATIVE.md), values written out from the datasheet,
    // independently of lsm6_regs.h: CTRL7_G HP_EN_G (bit 6) + HPM_G 00 = 16 mHz;
    // TAP_CFG INTERRUPTS_ENABLE (bit 7), no LIR (its latch needs a pin; AN5130 section 5);
    // TAP_THS_6D SIXD_THS 60 deg = 10b at [6:5]; WAKE_UP_THS compares the slope
    // (a(t) - a(t-1)) / 2 (AN5130 section 3.7.1), so a 3 g change = 1.5 g = 6 x (16 g / 64);
    // FREE_FALL FF_DUR 6 at [7:3] + FF_THS 312 mg = 011b; CTRL10_C FUNC_EN (2) + TILT_EN (3)
    // + PEDO_EN (4). INT1 still data-ready only; nothing routed to a pin (MD1_CFG, MD2_CFG).
    CHECK_EQ((int)d.regs[0x16], 0x40);
    CHECK_EQ((int)d.regs[0x58], 0x80);
    CHECK_EQ((int)d.regs[0x59], 0x40);
    CHECK_EQ((int)d.regs[0x5B], 6);
    CHECK_EQ((int)d.regs[0x5E], 0x00);
    CHECK_EQ((int)d.regs[0x5F], 0x00);
    CHECK_EQ((int)d.regs[0x5C], 0x00);
    CHECK_EQ((int)d.regs[0x5D], 0x33);
    CHECK_EQ((int)d.regs[0x19], 0x1C);
    // Every transaction went to the probed address; writes end with STOP (repeated = false).
    long bad_addr = 0, write_no_stop = 0;
    for (size_t i = mark; i < d.log.size(); i++) {
        if (d.log[i].addr7 != 0x6A) bad_addr++;
        if (d.log[i].is_write && d.log[i].data.size() >= 2 && d.log[i].repeated) write_no_stop++;
    }
    CHECK_EQ(bad_addr, 0L);
    CHECK_EQ(write_no_stop, 0L);
    CHECK_EQ(d.protocol_errors, 0L);
    // ST start-up: software reset first, wait until SW_RESET reads 0, then configure.
    long rst = find_txn(d, mark, [](const Txn &t) { return is_reg_write(t, R::CTRL3_C) && (t.data[1] & 0x01); });
    CHECK(rst >= 0);
    long cleared = -1;
    for (size_t i = (size_t)(rst < 0 ? 0 : rst); rst >= 0 && i < d.log.size(); i++) {
        const Txn &t = d.log[i];
        if (!t.is_write && t.acked && t.reg == R::CTRL3_C && t.data.size() == 1 && (t.data[0] & 0x01) == 0) { cleared = (long)i; break; }
    }
    CHECK(cleared > rst);
    const uint8_t final_val[4] = {c1, c2, 0x00, 0x01};
    const uint8_t regs4[4] = {R::CTRL1_XL, R::CTRL2_G, R::DRDY_PULSE_CFG_G, R::INT1_CTRL};
    for (int ri = 0; ri < 4; ri++) {
        const uint8_t reg = regs4[ri];
        // an explicit write of the final value must come after the reset completed
        // (for DRDY_PULSE_CFG_G the spec requires writing 0x00 even though it is the default)
        long w = -1;
        for (size_t i = (size_t)(cleared < 0 ? (long)d.log.size() : cleared); i < d.log.size(); i++)
            if (is_reg_write(d.log[i], reg) && d.log[i].data[1] == final_val[ri]) w = (long)i;
        CHECK_MSG(w > cleared, "register 0x" + std::to_string(reg) + " configured before the reset finished");
        // read back after the final write
        long rb = find_txn(d, (size_t)(w < 0 ? 0 : w) + 1, [reg](const Txn &t) { return !t.is_write && t.reg == reg && t.acked; });
        CHECK_MSG(w >= 0 && rb > w, "register 0x" + std::to_string(reg) + " not read back");
    }
    long w3 = -1;
    for (size_t i = mark; i < d.log.size(); i++) if (is_reg_write(d.log[i], R::CTRL3_C) && d.log[i].data[1] == 0x44) w3 = (long)i;
    CHECK(w3 > cleared);
    CHECK(find_txn(d, (size_t)(w3 < 0 ? 0 : w3) + 1, [](const Txn &t) { return !t.is_write && t.reg == R::CTRL3_C; }) > w3);
    // Wait budget is bounded: configure() returns within ~100 ms of simulated time.
    CHECK(d.log.back().t_us - d.log[mark].t_us < 100000);
}

static void test_probe()
{
    SECTION("probe");
    {
        Lsm6Sim &d = fresh(0x6A, 0x6A);
        uint8_t who = 0;
        CHECK(lsm6_probe(&who));
        CHECK_EQ((int)who, 0x6A);
        CHECK_EQ((int)lsm6_addr7(), 0x6A);
        CHECK(!d.log.empty());
        // First transaction: WHO_AM_I (0x0F) register address to 0x6A, repeated start, then a 1-byte read.
        CHECK_EQ(d.log[0].addr7, 0x6A);
        CHECK(d.log[0].is_write && d.log[0].data.size() == 1 && d.log[0].data[0] == 0x0F && d.log[0].repeated);
        CHECK(d.log.size() >= 2 && !d.log[1].is_write && d.log[1].data.size() == 1);
        CHECK_EQ(d.protocol_errors, 0L);
    }
    {
        Lsm6Sim &d = fresh(0x6B, 0x6A);   // SA0 high
        uint8_t who = 0;
        CHECK(lsm6_probe(&who));
        CHECK_EQ((int)who, 0x6A);
        CHECK_EQ((int)lsm6_addr7(), 0x6B);
        CHECK(d.log.size() >= 1 && d.log[0].addr7 == 0x6A);   // 0x6A tried first
        // And later register accesses go to 0x6B.
        CHECK(lsm6_write_reg(R::INT1_CTRL, 0x01));
        CHECK_EQ(d.log.back().addr7, 0x6B);
        CHECK_EQ((int)d.regs[R::INT1_CTRL], 0x01);
    }
    {
        Lsm6Sim &d = fresh(-1);   // nothing on the bus
        uint8_t who = 0x55;
        CHECK(!lsm6_probe(&who));
        CHECK_EQ((int)who, 0);
        bool tried_6a = false, tried_6b = false;
        for (auto &t : d.log) { tried_6a |= t.addr7 == 0x6A; tried_6b |= t.addr7 == 0x6B; }
        CHECK(tried_6a && tried_6b);
    }
    for (uint8_t bad : {(uint8_t)0x69, (uint8_t)0x6C, (uint8_t)0x00, (uint8_t)0xFF}) {
        fresh(0x6A, bad);
        uint8_t who = 0;
        CHECK_MSG(!lsm6_probe(&who), "who=" + std::to_string(bad));
        CHECK_EQ((int)who, (int)bad);
        fresh(0x6B, bad);
        who = 0;
        CHECK_MSG(!lsm6_probe(&who), "who=" + std::to_string(bad) + " at 0x6B");
        CHECK_EQ((int)who, (int)bad);
    }
    {
        // Present at 0x6A but the data phase fails: not an answer -> who = 0 (0x6B absent).
        Lsm6Sim &d = fresh(0x6A, 0x6A);
        d.nack_if = [](const Txn &t) { return !t.is_write; };
        uint8_t who = 0x77;
        CHECK(!lsm6_probe(&who));
        CHECK_EQ((int)who, 0);
    }
    {
        // Probe after a failed probe at 0x6B still works when the chip returns at 0x6A.
        fresh(-1);
        uint8_t who = 0;
        CHECK(!lsm6_probe(&who));
        Lsm6Sim &d = fresh(0x6A, 0x6A);
        (void)d;
        CHECK(lsm6_probe(&who));
        CHECK_EQ((int)lsm6_addr7(), 0x6A);
    }
}

static void test_reg_access()
{
    SECTION("read/write/burst");
    Lsm6Sim &d = fresh();
    uint8_t who = 0;
    CHECK(lsm6_probe(&who));
    d.log.clear();
    CHECK(lsm6_write_reg(R::INT1_CTRL, 0x03));
    CHECK_EQ(d.log.size(), (size_t)1);
    CHECK(d.log[0].is_write && d.log[0].data.size() == 2 && d.log[0].data[0] == R::INT1_CTRL && d.log[0].data[1] == 0x03);
    CHECK(!d.log[0].repeated);
    uint8_t v = 0;
    CHECK(lsm6_read_reg(R::INT1_CTRL, &v));
    CHECK_EQ((int)v, 0x03);
    CHECK(lsm6_read_reg(R::WHO_AM_I, &v));
    CHECK_EQ((int)v, 0x6A);
    // Burst: one register-address write with repeated start, then one 12-byte read.
    CHECK(lsm6_configure(52));
    sim::advance_to(sim::now_us + 25000);   // at least one sample produced
    CHECK(!d.produced.empty());
    d.log.clear();
    uint8_t raw[12];
    std::memset(raw, 0xEE, sizeof raw);
    CHECK(lsm6_read_burst(R::OUTX_L_G, raw, 12));
    CHECK_EQ(d.log.size(), (size_t)2);
    CHECK(d.log.size() == 2 && d.log[0].is_write && d.log[0].data.size() == 1 && d.log[0].data[0] == 0x22 && d.log[0].repeated);
    CHECK(d.log.size() == 2 && !d.log[1].is_write && d.log[1].data.size() == 12);
    const Produced &p = d.produced.back();
    bool same = true;
    for (int i = 0; i < 3; i++) {
        same &= (int16_t)(raw[2 * i] | (raw[2 * i + 1] << 8)) == p.gyro[i];
        same &= (int16_t)(raw[6 + 2 * i] | (raw[7 + 2 * i] << 8)) == p.acc[i];
    }
    CHECK(same);
    CHECK_EQ(d.protocol_errors, 0L);
    // NACK on the address phase: false and no read attempted.
    d.log.clear();
    d.nack_if = [](const Txn &t) { return t.is_write; };
    CHECK(!lsm6_read_burst(R::OUTX_L_G, raw, 12));
    long reads = 0;
    for (auto &t : d.log) reads += !t.is_write;
    CHECK_EQ(reads, 0L);
    CHECK(!lsm6_read_reg(R::WHO_AM_I, &v));
    CHECK(!lsm6_write_reg(R::INT1_CTRL, 0x01));
    // NACK on the data phase: false.
    d.nack_if = [](const Txn &t) { return !t.is_write; };
    CHECK(!lsm6_read_burst(R::OUTX_L_G, raw, 12));
    CHECK(!lsm6_read_reg(R::WHO_AM_I, &v));
    d.nack_if = nullptr;
    CHECK(lsm6_read_reg(R::WHO_AM_I, &v));
}

static void test_bus_init()
{
    SECTION("bus_init");
    // lsm6.cpp keeps its I2C object in static memory: this must run first in the process.
    sim::reset_all();
    sim::i2c_constructed = 0;
    lsm6_bus_init(17, 27);
    CHECK_EQ(sim::i2c_constructed, 1);
    CHECK_EQ(sim::i2c_sda, 17);
    CHECK_EQ(sim::i2c_scl, 27);
    CHECK_EQ(sim::i2c_freq, 400000);
    lsm6_bus_init(17, 27);   // second call is a no-op
    CHECK_EQ(sim::i2c_constructed, 1);
}

static void test_configure_failures()
{
    SECTION("configure unsupported odr");
    for (uint32_t hz : {0u, 1u, 12u, 13u, 50u, 100u, 416u, 1000u, 0xFFFFFFFFu}) {
        fresh();
        uint8_t who;
        lsm6_probe(&who);
        CHECK_MSG(!lsm6_configure(hz), "odr " + std::to_string(hz));
    }

    SECTION("configure reset never clears");
    {
        Lsm6Sim &d = fresh();
        d.reset_duration_us = UINT64_MAX;
        uint8_t who;
        CHECK(lsm6_probe(&who));
        uint64_t t0 = sim::now_us;
        size_t mark = d.log.size();
        CHECK(!lsm6_configure(52));
        uint64_t spent = sim::now_us - t0;
        CHECK_MSG(spent >= 2000 && spent <= 200000, "waited " + std::to_string(spent) + " us");
        long polls = 0;
        for (size_t i = mark; i < d.log.size(); i++) polls += (!d.log[i].is_write && d.log[i].reg == R::CTRL3_C);
        CHECK(polls >= 2 && polls <= 1000);
        // Nothing configured afterwards (the sensor stays in reset, not half-configured).
        CHECK_EQ((int)(d.regs[R::CTRL1_XL] >> 4), 0);
        CHECK_EQ((int)d.regs[R::INT1_CTRL], 0);
    }
    SECTION("configure reset slow but finishes");
    {
        Lsm6Sim &d = fresh();
        d.reset_duration_us = 5000;   // 5 ms, 100x the datasheet's typical time
        uint8_t who;
        CHECK(lsm6_probe(&who));
        CHECK(lsm6_configure(52));
        CHECK_EQ((int)d.regs[R::CTRL1_XL], 0x34);
    }
    SECTION("configure chip NACKs while resetting");
    {
        Lsm6Sim &d = fresh();
        d.reset_duration_us = 3000;
        d.nack_during_reset = true;
        uint8_t who;
        CHECK(lsm6_probe(&who));
        CHECK(lsm6_configure(52));
        CHECK_EQ((int)d.regs[R::CTRL1_XL], 0x34);
        CHECK_EQ((int)d.regs[R::INT1_CTRL], 0x01);
    }

    SECTION("configure read-back mismatch");
    // (DRDY_PULSE_CFG_G is covered below: its target 0x00 equals the reset default.)
    for (uint8_t reg : {R::CTRL3_C, R::CTRL1_XL, R::CTRL2_G, R::INT1_CTRL}) {
        Lsm6Sim &d = fresh();
        uint8_t who;
        lsm6_probe(&who);
        if (reg == R::CTRL3_C) {
            // CTRL3_C must still accept the reset: corrupt only the 0x44 write.
            d.nack_if = nullptr;
            d.stuck_regs.clear();
            // CTRL3_C must accept the reset; it gets stuck only for the later 0x44 write.
            d.nack_if = [&d](const Txn &t) {
                if (t.is_write && t.data.size() >= 2 && t.data[0] == R::CTRL3_C && !(t.data[1] & 0x01)) d.stuck_regs.insert(R::CTRL3_C);
                return false;
            };
        } else {
            d.stuck_regs.insert(reg);
        }
        CHECK_MSG(!lsm6_configure(52), "stuck register 0x" + std::to_string(reg));
    }
    // DRDY_PULSE_CFG_G = 0x00 is also its reset default, so "ignored write" cannot be seen.
    // A register that reads back pulsed mode (bit 7 stuck at 1) must be caught.
    {
        Lsm6Sim &d = fresh();
        uint8_t who;
        lsm6_probe(&who);
        d.forced_read[R::DRDY_PULSE_CFG_G] = 0x80;
        CHECK_MSG(!lsm6_configure(52), "DRDY_PULSE_CFG_G reads back 0x80 (pulsed) but configure succeeded");
        Lsm6Sim &d2 = fresh();
        lsm6_probe(&who);
        d2.forced_read[R::DRDY_PULSE_CFG_G] = 0x01;   // INT2_WRIST_TILT bit set
        CHECK_MSG(!lsm6_configure(52), "DRDY_PULSE_CFG_G reads back 0x01 but configure succeeded");
    }

    SECTION("configure NACK on each transaction");
    {
        // Count the transactions of a healthy configure.
        Lsm6Sim &d0 = fresh();
        uint8_t who;
        lsm6_probe(&who);
        size_t mark = d0.log.size();
        CHECK(lsm6_configure(52));
        std::vector<Txn> healthy(d0.log.begin() + (long)mark, d0.log.end());
        const size_t n = healthy.size();
        CHECK(n >= 12);   // 2 power-down + reset + >=1 poll(2) + 5 x (write + read(2))
        long false_ok = 0;
        for (size_t victim = 0; victim < n; victim++) {
            Lsm6Sim &d = fresh();
            lsm6_probe(&who);
            long counter = 0;
            const long target = (long)victim;
            d.nack_if = [&counter, target](const Txn &) { return counter++ == target; };
            bool ok = lsm6_configure(52);
            const Txn &v = healthy[victim];
            const bool is_reset_poll = !v.is_write || (v.data.size() == 1 && v.data[0] == R::CTRL3_C);
            const bool poll_phase = is_reset_poll && victim > 2 && victim < n - 15;
            if (ok) {
                // A true result is only acceptable when the final configuration is right
                // (e.g. a failed reset poll that was retried).
                bool regs_ok = d.regs[R::CTRL1_XL] == 0x34 && d.regs[R::CTRL2_G] == 0x3C &&
                               d.regs[R::CTRL3_C] == 0x44 && d.regs[R::DRDY_PULSE_CFG_G] == 0x00 &&
                               d.regs[R::INT1_CTRL] == 0x01;
                if (!regs_ok || !poll_phase) {
                    false_ok++;
                    std::printf("  NACK on txn %zu (%s reg 0x%02X) -> configure returned true\n", victim,
                                v.is_write ? "write" : "read", v.reg);
                }
            }
        }
        CHECK_EQ(false_ok, 0L);
    }
}

int main()
{
    test_bus_init();
    test_probe();
    test_reg_access();
    test_configure_ok(52, 3);
    test_configure_ok(26, 2);
    test_configure_ok(104, 4);
    test_configure_ok(208, 5);
    test_configure_failures();
    if (!sim::violations.empty()) {
        for (auto &v : sim::violations) std::printf("violation: %s\n", v.c_str());
    }
    CHECK(sim::violations.empty());
    delete g_dev;
    return chk::report("lsm6 driver");
}
