// imu_acquisition.cpp - reads the IMU on each data-ready interrupt into a 10 s ring buffer.
// ISR (Lecture 9, Recitation 6) -> semaphore -> thread (Recitation 7) -> ring under a mutex (Lecture 11).
// INT1 is latched, not pulsed: Mbed's nRF52 InterruptIn can miss a short pulse.
#include <new>
#include "mbed.h"
#include "board.h"
#include "flip_gesture.h"
#include "imu_acquisition.h"
#include "lsm6.h"
#include "sample_checks.h"
#include "sample_ring.h"

// Binary: extra wake-ups don't stack up, as the sensor holds only its newest sample.
static rtos::Semaphore s_sample_ready(0, 1);

// Written only by the ISR; an aligned 32-bit read is atomic (Lecture 1-2, Recitation 2).
static volatile uint32_t s_int1_pulses = 0;

static void int1_isr(void)
{
    s_int1_pulses = s_int1_pulses + 1u;
    s_sample_ready.release();   // never waits, so it is allowed inside an ISR
}

// Guarded by s_lock.
static rtos::Mutex s_lock;                    // priority inheritance built in (Lecture 11)
static ImuSample   s_ring_mem[imu::kRingLen];
static SampleRing  s_ring;
static ImuStatus   s_status;

// Owned by the acquisition thread.
static mbed::LowPowerTimer s_clock;   // keeps time in sleep (Recitation 5)
static FrozenDetector      s_frozen;
static FlipGesture         s_gesture;

// Created once the IMU is powered; placement new, no heap.
alignas(mbed::InterruptIn) static unsigned char s_int1_mem[sizeof(mbed::InterruptIn)];
static mbed::InterruptIn *s_int1 = nullptr;

MBED_ALIGN(8) static unsigned char s_thread_stack[4096];
static rtos::Thread s_thread(osPriorityHigh, sizeof(s_thread_stack), s_thread_stack, "imu_acq");

static uint32_t now_ms(void)
{
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               s_clock.elapsed_time()).count();
}

// Probe, configure, settle and clear stale data (Recitation 6); for start-up and recovery.
static bool sensor_setup(void)
{
    uint8_t who = 0;
    bool ok = lsm6_probe(&who) && lsm6_configure(imu::kOdrHz);
    if (ok) {
        rtos::ThisThread::sleep_for(std::chrono::milliseconds(imu::kSettleMs));
        uint8_t st = 0;
        uint8_t raw[LSM6_BURST_LEN];
        ok = lsm6_read_reg(LSM6_STATUS_REG, &st) &&
             lsm6_read_burst(LSM6_OUTX_L_G, raw, LSM6_BURST_LEN);
    }
    s_lock.lock();
    s_status.sensor_ok = ok;
    s_status.who_am_i = who;
    s_status.i2c_addr7 = lsm6_addr7();
    s_lock.unlock();
    // Drop a wake-up left over from setup.
    s_sample_ready.try_acquire();
    return ok;
}

static void bump(uint32_t *counter)
{
    s_lock.lock();
    (*counter)++;
    s_lock.unlock();
}

// Built-in function flags aren't latched without an interrupt pin (AN5130 5, 6.3), so they
// are read every sample and counted on the rising edge; tilt lasts only 1/26 s.
enum : uint8_t { kFlagFreeFall = 1u << 0, kFlagImpact = 1u << 1, kFlagOrient = 1u << 2, kFlagTilt = 1u << 3 };

// Newest non-zero D6D_SRC position, kept when a read shows none.
static uint8_t s_orient_now = 0;

static uint8_t count_builtin_events(uint8_t wake_up_src, uint8_t d6d_src, uint8_t func_src1, uint8_t before)
{
    const uint8_t position = static_cast<uint8_t>(d6d_src & LSM6_D6D_SRC_ORIENT_MASK);
    const bool moved = position != 0 && position != s_orient_now;
    if (position != 0) s_orient_now = position;
    uint8_t up = 0;
    if (wake_up_src & LSM6_WAKE_UP_SRC_FF_IA) up |= kFlagFreeFall;
    if (wake_up_src & LSM6_WAKE_UP_SRC_WU_IA) up |= kFlagImpact;
    if (d6d_src & LSM6_D6D_SRC_D6D_IA) up |= kFlagOrient;
    if (func_src1 & LSM6_FUNC_SRC1_TILT_IA) up |= kFlagTilt;
    const uint8_t rose = static_cast<uint8_t>(up & ~before);
    if (rose != 0 || moved) {
        s_lock.lock();
        if (rose & kFlagFreeFall) s_status.free_falls++;
        if (rose & kFlagImpact) s_status.impacts++;
        if (rose & kFlagOrient) s_status.orientation_changes++;
        if (rose & kFlagTilt) s_status.tilts++;
        s_status.orientation = s_orient_now;
        s_lock.unlock();
    }
    return up;
}

static void read_pedometer(void)
{
    uint8_t steps[2] = {0, 0};
    const bool ok = lsm6_read_burst(LSM6_STEP_COUNTER_L, steps, 2);
    s_lock.lock();
    if (!ok) s_status.i2c_errors++;
    else s_status.steps = static_cast<uint32_t>(steps[0] | (steps[1] << 8));
    s_lock.unlock();
}

// Delay before the next re-initialisation after `failed` (>= 1) failures in a row.
static uint32_t backoff_after(uint32_t failed)
{
    uint32_t i = failed - 1u;
    if (i >= imu::kRecoveryBackoffSteps) i = imu::kRecoveryBackoffSteps - 1u;
    return imu::kRecoveryBackoffMs[i];
}

static void acquisition_task(void)
{
    s_lock.lock();
    bool sensor_ok = s_status.sensor_ok;
    s_lock.unlock();

    bool     have_last = false;
    uint32_t last_t = 0;
    uint32_t last_progress = now_ms();
    uint32_t consecutive_i2c_errors = 0;

    // attempts: re-initialisations since the sensor last gave changing data (imu_start() is the
    // first). sensor_worked: changing data seen since boot.
    uint32_t attempts = sensor_ok ? 0u : 1u;
    uint32_t next_attempt = sensor_ok ? 0u : now_ms() + backoff_after(1);
    bool     sensor_worked = false;
    uint32_t polled_in_a_row = 0;   // samples stored by the fallback since the last interrupt
    uint8_t  flags_up = 0;

    while (true) {
        // Wait up to ~1.2 periods for the ISR, then poll anyway (~0.4 if interrupts keep missing).
        const uint32_t wait_ms = polled_in_a_row >= imu::kFastPollAfterPolled
                                     ? imu::kFastPollMs : imu::kPollTimeoutMs;
        bool woke = s_sample_ready.try_acquire_for(rtos::Kernel::Clock::duration_u32(wait_ms));
        uint32_t t = now_ms();

        if (sensor_ok) {
            uint8_t st = 0;
            uint8_t raw[LSM6_BURST_LEN];
            // One 4-byte burst gets the function flags and STATUS_REG; tilt needs a second read.
            uint8_t src[LSM6_SRC_BURST_LEN];
            const bool src_ok = lsm6_read_burst(LSM6_WAKE_UP_SRC, src, LSM6_SRC_BURST_LEN);
            if (src_ok) {
                st = src[LSM6_SRC_BURST_LEN - 1];
                uint8_t func = 0;
                if (!lsm6_read_reg(LSM6_FUNC_SRC1, &func)) {
                    bump(&s_status.i2c_errors);
                    func = (flags_up & kFlagTilt) ? LSM6_FUNC_SRC1_TILT_IA : 0;   // unchanged: no false edge
                }
                flags_up = count_builtin_events(src[0], src[2], func, flags_up);
            }
            if (!src_ok) {
                consecutive_i2c_errors++;
                bump(&s_status.i2c_errors);
            } else if ((st & LSM6_STATUS_XLDA) == 0) {
                // No new sample: odd after an interrupt (counted), normal after a timeout.
                if (woke) bump(&s_status.spurious_wakeups);
            } else if (!lsm6_read_burst(LSM6_OUTX_L_G, raw, LSM6_BURST_LEN)) {
                consecutive_i2c_errors++;
                bump(&s_status.i2c_errors);
            } else {
                consecutive_i2c_errors = 0;
                ImuSample s;
                imu_decode_burst(raw, t, &s);
                uint32_t missed = have_last ? imu_missed_between(last_t, t, imu::kPeriodUs) : 0u;
                // Only changing values count as real data; a frozen sensor repeats itself.
                bool changed = s_frozen.has_last && !imu_same_values(&s_frozen.last, &s);
                bool frozen = frozen_update(&s_frozen, &s, imu::kFrozenRunLen);

                s_lock.lock();
                ring_push(&s_ring, &s);
                s_status.samples_total++;
                s_status.samples_missed += missed;
                if (!woke) s_status.samples_polled++;
                if (imu_is_saturated(&s)) s_status.samples_saturated++;
                if ((st & LSM6_STATUS_GDA) == 0) s_status.gyro_late++;
                if (frozen) s_status.frozen_events++;
                s_status.last_sample_ms = t;
                const bool once_a_second = (s_status.samples_total % imu::kOdrHz) == 0;
                s_lock.unlock();
                if (once_a_second) read_pedometer();
                const bool gesture_done = flip_gesture_update(&s_gesture, t, s_orient_now, s.gyro);
                const uint8_t progress = flip_gesture_progress(&s_gesture);
                if (gesture_done || progress != s_status.gesture_progress) {
                    s_lock.lock();
                    if (gesture_done) s_status.gestures++;
                    s_status.gesture_progress = progress;
                    s_lock.unlock();
                }

                have_last = true;
                last_t = t;
                last_progress = t;
                polled_in_a_row = woke ? 0u : polled_in_a_row + 1u;
                if (changed) {
                    attempts = 0;
                    sensor_worked = true;
                }
                if (frozen) sensor_ok = false;
            }
        }

        // Fault checks (Lecture 12).
        if (sensor_ok && (uint32_t)(t - last_progress) >= imu::kStallTimeoutMs) {
            sensor_ok = false;
            bump(&s_status.stalls);
        }
        if (sensor_ok && consecutive_i2c_errors >= imu::kMaxConsecutiveI2cErrors) {
            sensor_ok = false;
        }
        if (!sensor_ok && s_status.sensor_ok) {
            // Only this thread writes sensor_ok, so reading it unlocked is safe.
            s_lock.lock();
            s_status.sensor_ok = false;
            s_lock.unlock();
            next_attempt = t + (attempts == 0 ? 0u : backoff_after(attempts));
        }

        if (!sensor_ok && (int32_t)(t - next_attempt) >= 0) {
            if (attempts >= imu::kResetAfterFailedRecoveries && sensor_worked) {
                // I2C alone didn't bring it back: a reset power-cycles the IMU cleanly.
                board_system_reset();
            }
            bump(&s_status.recoveries);
            attempts++;
            sensor_ok = sensor_setup();
            consecutive_i2c_errors = 0;
            polled_in_a_row = 0;
            frozen_init(&s_frozen);
            uint32_t now = now_ms();
            last_progress = now;
            if (!sensor_ok) next_attempt = now + backoff_after(attempts);
            // have_last stays true, so samples lost in the outage count as missed.
        }

        // Reached at least every kPollTimeoutMs (plus ~300 ms during a re-initialisation).
        board_watchdog_kick();
    }
}

bool imu_start(void)
{
    ring_init(&s_ring, s_ring_mem, imu::kRingLen);
    frozen_init(&s_frozen);
    s_clock.start();

    board_imu_power_on();
    lsm6_bus_init(kBoard.imu_sda, kBoard.imu_scl);    // after power-on (Seeed's order)
    s_int1 = new (s_int1_mem) mbed::InterruptIn(kBoard.imu_int1, PullDown);

    bool ok = sensor_setup();
    s_int1->rise(&int1_isr);   // rising edge (Recitation 6)
    osStatus started = s_thread.start(mbed::callback(acquisition_task));
    return ok && started == osOK;
}

uint32_t imu_now_ms(void)
{
    return now_ms();
}

uint32_t imu_get_latest(ImuSample *dst, uint32_t n)
{
    s_lock.lock();
    uint32_t got = ring_copy_latest(&s_ring, dst, n);
    s_lock.unlock();
    return got;
}

uint32_t imu_copy_from(uint32_t first_index, ImuSample *dst, uint32_t max,
                       uint32_t *actual_first)
{
    s_lock.lock();
    uint32_t got = ring_copy_from(&s_ring, first_index, dst, max, actual_first);
    s_lock.unlock();
    return got;
}

uint32_t imu_total_samples(void)
{
    s_lock.lock();
    uint32_t total = s_ring.total;
    s_lock.unlock();
    return total;
}

ImuStatus imu_get_status(void)
{
    s_lock.lock();
    ImuStatus copy = s_status;
    ImuSample oldest, newest;
    if (ring_oldest_newest(&s_ring, &oldest, &newest)) {
        copy.rate_millihz = imu_rate_millihz(s_ring.count, oldest.t_ms, newest.t_ms);
    }
    s_lock.unlock();
    copy.int1_pulses = s_int1_pulses;
    return copy;
}
