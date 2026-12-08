// lsm6_sim.h - simulated LSM6DS3TR-C / LSM6DSL behind the fake mbed::I2C.
//
// Register semantics are written from ST's datasheets / drivers, independently of
// lib/imu_core/src/lsm6_regs.h:
//   0x0B DRDY_PULSE_CFG_G  bit7 drdy_pulsed
//   0x0D INT1_CTRL         bit0 int1_drdy_xl, bit1 int1_drdy_g
//   0x0F WHO_AM_I          0x6A (read-only)
//   0x10 CTRL1_XL          ODR_XL[7:4] FS_XL[3:2]
//   0x11 CTRL2_G           ODR_G[7:4]  FS_G[3:1]
//   0x12 CTRL3_C           bit0 SW_RESET (self-clearing), bit2 IF_INC (default 1), bit6 BDU
//   0x1E STATUS_REG        bit0 XLDA, bit1 GDA (read-only; cleared by reading the outputs)
//   0x22..0x27 gyro X,Y,Z (L,H); 0x28..0x2D accel X,Y,Z (L,H)
// ODR codes: 1=12.5 2=26 3=52 4=104 5=208 Hz.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <vector>

#include "sim.h"

namespace R {
enum : uint8_t {
    DRDY_PULSE_CFG_G = 0x0B, INT1_CTRL = 0x0D, WHO_AM_I = 0x0F, CTRL1_XL = 0x10, CTRL2_G = 0x11,
    CTRL3_C = 0x12, STATUS_REG = 0x1E, OUTX_L_G = 0x22, OUTX_L_XL = 0x28, OUTZ_H_XL = 0x2D
};
}

struct Txn {
    uint64_t t_us;
    bool is_write;
    int addr7;
    uint8_t reg;                 // register pointer at the start of the transaction
    std::vector<uint8_t> data;   // bytes written (write: including the register byte) or returned (read)
    bool repeated;
    bool acked;
};

struct Produced {
    uint64_t k;          // tick number since the ODR was (re)started
    uint64_t t_us;       // tick time
    int16_t gyro[3];
    int16_t acc[3];
    bool gda;            // gyro data flagged ready on this tick
    bool pulse_delivered;
    int full_reads;      // 12-byte burst reads that returned exactly this sample
    uint32_t epoch;      // configuration epoch (increments at every software reset)
};

class Lsm6Sim : public sim::I2cDevice, public sim::EventSource {
public:
    // ---- configuration ------------------------------------------------------------
    int addr7 = 0x6A;                    // address the chip answers on; -1 = absent
    uint8_t who = 0x6A;
    bool powered = true;
    uint64_t reset_duration_us = 50;     // SW_RESET self-clears after this; UINT64_MAX = never
    bool nack_during_reset = false;
    std::function<bool(const Txn &)> nack_if;    // fault injection, evaluated per transaction
    std::set<uint8_t> stuck_regs;        // writes to these registers are ignored (read-back mismatch)
    bool int1_line_ok = true;            // false: pulses never reach the MCU
    std::function<bool(uint64_t k, uint64_t t_us)> drop_edge;   // true: this rising edge is missed by the MCU
    std::function<bool(uint64_t t_us)> hang;                     // true: sensor produces no new data at this tick
    std::map<uint8_t, uint8_t> forced_read;                      // register reads return this value (stuck bits)
    bool record = true;                  // false: keep no logs (long runs)
    // Sample generator: k = tick number, epoch = configuration epoch.
    std::function<void(uint64_t k, uint32_t epoch, uint64_t t_us, int16_t gyro[3], int16_t acc[3], bool *gda)> gen;

    // ---- observable state -----------------------------------------------------------
    uint8_t regs[128];
    std::vector<Txn> log;
    std::vector<Produced> produced;
    std::vector<uint64_t> extra_pulses;  // times of spurious INT1 pulses (no new data); sorted
    size_t next_extra = 0;
    long ticks = 0, pulses = 0, reads_of_stale = 0, dropped_edges = 0, hung_ticks = 0;
    uint32_t epoch = 0;
    uint64_t reset_started_us = UINT64_MAX;
    long protocol_errors = 0;            // read without a preceding repeated-start write, etc.
    long transactions = 0, nacks = 0;
    Produced last{};                     // newest sample (also when record == false)

    Lsm6Sim();
    void power_on_reset();
    uint64_t period_num() const;         // ODR in Hz (0 = off)
    // A built-in function's event: sets `mask` in `reg` now. ST AN5130 (sections 5 and 6.3):
    // with TAP_CFG LIR = 1 AND the event routed to an interrupt pin (MD1_CFG / MD2_CFG), the
    // flag stays up until its register is read; otherwise "the latch feature does not take
    // effect" and the flag is up for `duration_us` (the length of the fall or jolt, one
    // sample for 6D, 1/26 s for tilt), whatever is read.
    void raise_flag(uint8_t reg, uint8_t mask, uint64_t duration_us);

    // sim::I2cDevice
    int write(int addr8, const char *data, int len, bool repeated) override;
    int read(int addr8, char *data, int len, bool repeated) override;
    // sim::EventSource
    uint64_t next_event_us() override;
    void run_event() override;

private:
    uint8_t ptr_ = 0;
    bool pending_repeated_ = false;
    int pending_addr7_ = -1;
    uint32_t odr_hz_ = 0;
    uint64_t odr_t0_ = 0;
    uint64_t next_k_ = 1;
    uint64_t next_tick_ = UINT64_MAX;
    uint8_t out_[12];
    bool have_sample_ = false;
    struct Flag { uint8_t reg, mask; uint64_t until_us; };
    std::vector<Flag> flags_;
    bool flags_latched() const;
    void expire_flags();
    void update_reset();
    void set_regs_default();
    void write_reg(uint8_t reg, uint8_t v);
    uint8_t read_reg(uint8_t reg);
    void restart_odr();
    bool acks(const Txn &t);
    void tick();
};
