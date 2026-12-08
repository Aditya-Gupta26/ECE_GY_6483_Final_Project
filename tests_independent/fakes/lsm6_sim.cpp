// lsm6_sim.cpp - see lsm6_sim.h
#include "lsm6_sim.h"

#include <cstring>

static const uint32_t kOdrTable[16] = {0, 12, 26, 52, 104, 208, 416, 833, 1660, 3330, 6660, 0, 0, 0, 0, 0};

Lsm6Sim::Lsm6Sim()
{
    std::memset(out_, 0, sizeof out_);
    set_regs_default();
}

void Lsm6Sim::set_regs_default()
{
    std::memset(regs, 0, sizeof regs);
    regs[R::WHO_AM_I] = who;
    regs[R::CTRL3_C] = 0x04;   // IF_INC = 1 after boot / reset
    odr_hz_ = 0;
    next_tick_ = UINT64_MAX;
    flags_.clear();
}

// Latched only with LIR (TAP_CFG 0x58 bit 0) and the events routed to a pin (MD1_CFG 0x5E,
// MD2_CFG 0x5F).
bool Lsm6Sim::flags_latched() const
{
    return (regs[0x58] & 0x01) && (regs[0x5E] | regs[0x5F]) != 0;
}

void Lsm6Sim::raise_flag(uint8_t reg, uint8_t mask, uint64_t duration_us)
{
    regs[reg] |= mask;
    flags_.push_back({reg, mask, sim::now_us + duration_us});
}

void Lsm6Sim::expire_flags()
{
    if (flags_latched()) return;
    for (size_t i = 0; i < flags_.size();) {
        if (flags_[i].until_us <= sim::now_us) {
            regs[flags_[i].reg] &= (uint8_t)~flags_[i].mask;
            flags_.erase(flags_.begin() + (long)i);
        } else {
            i++;
        }
    }
    // a flag still up from another, longer event stays up
    for (const Flag &f : flags_) regs[f.reg] |= f.mask;
}

void Lsm6Sim::power_on_reset()
{
    set_regs_default();
    reset_started_us = UINT64_MAX;
    ptr_ = 0;
    pending_repeated_ = false;
}

uint64_t Lsm6Sim::period_num() const { return odr_hz_; }

void Lsm6Sim::update_reset()
{
    if (reset_started_us == UINT64_MAX) return;
    if (reset_duration_us != UINT64_MAX && sim::now_us >= reset_started_us + reset_duration_us) {
        regs[R::CTRL3_C] &= (uint8_t)~0x01;
        reset_started_us = UINT64_MAX;
    }
}

void Lsm6Sim::restart_odr()
{
    // The accelerometer ODR drives data-ready (INT1 routes the accel flag). The 12.5 Hz
    // code is modelled as 12.5 Hz exactly via the period computation below.
    uint8_t code = regs[R::CTRL1_XL] >> 4;
    odr_hz_ = kOdrTable[code];
    if (odr_hz_ == 0) { next_tick_ = UINT64_MAX; return; }
    odr_t0_ = sim::now_us;
    next_k_ = 1;
    uint64_t num = (code == 1) ? 2000000ull : 1000000ull;   // 12.5 Hz -> 80 ms
    uint64_t den = (code == 1) ? 25ull : odr_hz_;
    next_tick_ = odr_t0_ + (next_k_ * num + den - 1) / den;
}

void Lsm6Sim::write_reg(uint8_t reg, uint8_t v)
{
    if (stuck_regs.count(reg)) return;
    switch (reg) {
        case R::WHO_AM_I:
        case R::STATUS_REG:
            return;   // read-only
        default:
            break;
    }
    if (reg >= R::OUTX_L_G && reg <= R::OUTZ_H_XL) return;   // read-only outputs
    if (reg == R::CTRL3_C && (v & 0x01)) {
        // Software reset: every user register back to its default, outputs stop.
        set_regs_default();
        regs[R::CTRL3_C] = 0x04 | 0x01;   // SW_RESET reads back as 1 until done
        reset_started_us = sim::now_us;
        epoch++;
        have_sample_ = false;
        return;
    }
    uint8_t old = regs[reg];
    regs[reg] = v;
    if (reg == R::CTRL1_XL && (old >> 4) != (v >> 4)) restart_odr();
}

uint8_t Lsm6Sim::read_reg(uint8_t reg)
{
    if (reg == R::CTRL3_C) update_reset();
    uint8_t v;
    if (reg >= R::OUTX_L_G && reg <= R::OUTZ_H_XL) {
        v = out_[reg - R::OUTX_L_G];
        if (reg <= 0x27) regs[R::STATUS_REG] &= (uint8_t)~0x02;   // gyro output read: GDA cleared
        else regs[R::STATUS_REG] &= (uint8_t)~0x01;               // accel output read: XLDA cleared
    } else if (forced_read.count(reg)) {
        v = forced_read[reg];
    } else if (reg == R::WHO_AM_I) {
        v = who;
    } else {
        expire_flags();
        v = regs[reg & 0x7F];
        // The built-in functions' flags: cleared by this read only when latched (see
        // raise_flag): WAKE_UP_SRC (free-fall, wake-up), D6D_SRC (orientation change; the
        // position bits stay), FUNC_SRC1 (step, tilt).
        if (flags_latched()) {
            if (reg == 0x1B) regs[0x1B] = 0;
            if (reg == 0x1D) regs[0x1D] &= 0x3F;
            if (reg == 0x53) regs[0x53] = 0;
            if (reg == 0x1B || reg == 0x1D || reg == 0x53) {
                for (size_t i = 0; i < flags_.size();) {
                    if (flags_[i].reg == reg) flags_.erase(flags_.begin() + (long)i);
                    else i++;
                }
            }
        }
    }
    return v;
}

bool Lsm6Sim::acks(const Txn &t)
{
    update_reset();
    if (!powered || addr7 < 0 || t.addr7 != addr7) return false;
    if (nack_during_reset && reset_started_us != UINT64_MAX) return false;
    if (nack_if && nack_if(t)) return false;
    return true;
}

int Lsm6Sim::write(int addr8, const char *data, int len, bool repeated)
{
    Txn t;
    t.t_us = sim::now_us;
    t.is_write = true;
    t.addr7 = (addr8 >> 1) & 0x7F;
    t.reg = len > 0 ? (uint8_t)data[0] : ptr_;
    if (record || nack_if) t.data.assign((const uint8_t *)data, (const uint8_t *)data + len);
    t.repeated = repeated;
    if (pending_repeated_) protocol_errors++;   // previous repeated start never followed by a read
    t.acked = acks(t);
    transactions++;
    if (!t.acked) nacks++;
    if (record) log.push_back(t);
    pending_repeated_ = false;
    if (!t.acked) return 1;
    if (len >= 1) {
        ptr_ = (uint8_t)data[0];
        for (int i = 1; i < len; i++) {
            write_reg(ptr_, (uint8_t)data[i]);
            if (regs[R::CTRL3_C] & 0x04) ptr_++;
        }
    }
    pending_repeated_ = repeated;
    pending_addr7_ = t.addr7;
    return 0;
}

int Lsm6Sim::read(int addr8, char *data, int len, bool repeated)
{
    Txn t;
    t.t_us = sim::now_us;
    t.is_write = false;
    t.addr7 = (addr8 >> 1) & 0x7F;
    t.reg = ptr_;
    t.repeated = repeated;
    if (!pending_repeated_ || pending_addr7_ != t.addr7) protocol_errors++;   // no register address sent
    pending_repeated_ = false;
    t.acked = acks(t);
    transactions++;
    if (!t.acked) nacks++;
    if (!t.acked) {
        if (record) log.push_back(t);
        return 1;
    }
    const uint8_t start = ptr_;
    for (int i = 0; i < len; i++) {
        data[i] = (char)read_reg(ptr_);
        if (regs[R::CTRL3_C] & 0x04) ptr_++;
    }
    if (start == R::OUTX_L_G && len == 12 && have_sample_) {
        if (record && !produced.empty()) produced.back().full_reads++;
        last.full_reads++;
    }
    if (record) {
        t.data.assign((const uint8_t *)data, (const uint8_t *)data + len);
        log.push_back(t);
    }
    return 0;
}

uint64_t Lsm6Sim::next_event_us()
{
    uint64_t e = next_tick_;
    if (next_extra < extra_pulses.size() && extra_pulses[next_extra] < e) e = extra_pulses[next_extra];
    return e;
}

void Lsm6Sim::run_event()
{
    if (next_extra < extra_pulses.size() && extra_pulses[next_extra] <= next_tick_ &&
        extra_pulses[next_extra] <= sim::now_us) {
        next_extra++;
        pulses++;
        if (int1_line_ok && powered) sim::fire_int1();
        return;
    }
    tick();
}

void Lsm6Sim::tick()
{
    update_reset();
    ticks++;
    if (hang && hang(sim::now_us)) {
        hung_ticks++;
        uint8_t code = regs[R::CTRL1_XL] >> 4;
        uint64_t num = (code == 1) ? 2000000ull : 1000000ull;
        uint64_t den = (code == 1) ? 25ull : odr_hz_;
        next_k_++;
        next_tick_ = odr_hz_ ? odr_t0_ + (next_k_ * num + den - 1) / den : UINT64_MAX;
        return;
    }
    Produced p{};
    p.k = next_k_;
    p.t_us = sim::now_us;
    p.epoch = epoch;
    p.gda = (regs[R::CTRL2_G] >> 4) != 0;
    if (gen) gen(p.k, epoch, p.t_us, p.gyro, p.acc, &p.gda);
    if ((regs[R::CTRL2_G] >> 4) == 0) p.gda = false;
    for (int i = 0; i < 3; i++) {
        out_[2 * i] = (uint8_t)((uint16_t)p.gyro[i] & 0xFF);
        out_[2 * i + 1] = (uint8_t)((uint16_t)p.gyro[i] >> 8);
        out_[6 + 2 * i] = (uint8_t)((uint16_t)p.acc[i] & 0xFF);
        out_[7 + 2 * i] = (uint8_t)((uint16_t)p.acc[i] >> 8);
    }
    have_sample_ = true;
    const bool xlda_was = (regs[R::STATUS_REG] & 0x01) != 0;
    regs[R::STATUS_REG] |= 0x01;
    if (p.gda) regs[R::STATUS_REG] |= 0x02;
    // INT1: accel data-ready, pulsed (every sample) or latched (only on a rising edge).
    if (regs[R::INT1_CTRL] & 0x01) {
        bool pulsed = (regs[R::DRDY_PULSE_CFG_G] & 0x80) != 0;
        if (pulsed || !xlda_was) {
            pulses++;
            bool lost = drop_edge && drop_edge(p.k, p.t_us);
            if (lost) dropped_edges++;
            p.pulse_delivered = int1_line_ok && powered && !lost && (bool)sim::int1_cb;
            if (int1_line_ok && powered && !lost) sim::fire_int1();
        }
    }
    last = p;
    if (record) produced.push_back(p);
    // schedule the next tick
    uint8_t code = regs[R::CTRL1_XL] >> 4;
    uint64_t num = (code == 1) ? 2000000ull : 1000000ull;
    uint64_t den = (code == 1) ? 25ull : odr_hz_;
    next_k_++;
    next_tick_ = odr_hz_ ? odr_t0_ + (next_k_ * num + den - 1) / den : UINT64_MAX;
}
