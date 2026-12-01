// sim.h - single-threaded discrete-event simulator behind the fake Mbed API.
//
// Time only moves inside blocking calls (Semaphore::try_acquire_for,
// ThisThread::sleep_for). While time moves, registered event sources (the
// simulated sensor, timed test actions) run in time order; the sensor fires the
// INT1 "ISR" callback. A thread loop is ended by throwing sim::Stop from a
// blocking call once the simulated time reaches sim::end_us.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "mbed.h"

namespace sim {

struct Stop {};

extern uint64_t now_us;            // simulated time
extern uint64_t end_us;            // a blocking call that would pass this time throws Stop
extern uint64_t timer_offset_us;   // added to LowPowerTimer::elapsed_time (uptime before t=0)
extern uint64_t timer_start_us;    // when the (last) LowPowerTimer was started
extern int64_t kernel_offset_ms;   // added to Kernel::Clock::now()
extern uint64_t wake_latency_us;   // delay between a release() and the waiting thread running
extern uint64_t last_wake_us;      // when the last Semaphore::try_acquire_for returned
extern std::function<uint64_t()> extra_latency;   // optional per-wake extra latency

struct EventSource {
    virtual ~EventSource() {}
    virtual uint64_t next_event_us() = 0;   // UINT64_MAX if none
    virtual void run_event() = 0;           // run the event due at next_event_us() (now_us is set)
};
void add_source(EventSource *s);
void clear_sources();
uint64_t next_event_us();
void advance_to(uint64_t t);

// Timed actions run as events (in "another thread" context, never inside the ISR).
struct Script : EventSource {
    struct Item { uint64_t t; std::function<void()> fn; };
    std::vector<Item> items;   // kept sorted by t
    size_t next = 0;
    void at(uint64_t t, std::function<void()> fn);
    void every(uint64_t start, uint64_t period, uint64_t until, std::function<void()> fn);
    uint64_t next_event_us() override;
    void run_event() override;
};

// Called at the start of every blocking call (before time moves).
extern std::function<void()> on_block;

// INT1 interrupt plumbing.
extern bool in_isr;
extern mbed::Callback<void()> int1_cb;
extern int int1_pin;
extern int int1_mode;
extern long isr_calls;
void fire_int1();

// I2C plumbing.
struct I2cDevice {
    virtual ~I2cDevice() {}
    virtual int write(int addr8, const char *data, int len, bool repeated) = 0;
    virtual int read(int addr8, char *data, int len, bool repeated) = 0;
};
extern I2cDevice *i2c_dev;
extern int i2c_constructed;
extern int i2c_freq;
extern int i2c_sda, i2c_scl;
extern uint64_t i2c_constructed_at;

// Mutex / context accounting.
extern int mutex_depth;
extern long mutex_max_depth;
void violation(const std::string &msg);
extern std::vector<std::string> violations;

// Threads.
extern std::vector<mbed::Callback<void()>> threads;
extern std::vector<osPriority> thread_prios;
extern osStatus thread_start_result;
bool run_thread(size_t idx);   // runs until Stop; returns true if it ended via Stop

void reset_all();

}  // namespace sim
