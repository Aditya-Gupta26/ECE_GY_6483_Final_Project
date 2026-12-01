// sim.cpp - implementation of the fake Mbed API on top of the event simulator.
#include "sim.h"

#include <algorithm>
#include <cstdio>

namespace sim {

uint64_t now_us = 0;
uint64_t end_us = UINT64_MAX;
uint64_t timer_offset_us = 0;
uint64_t timer_start_us = 0;
int64_t kernel_offset_ms = 0;
uint64_t wake_latency_us = 50;
uint64_t last_wake_us = 0;
std::function<uint64_t()> extra_latency;
std::function<void()> on_block;

bool in_isr = false;
mbed::Callback<void()> int1_cb;
int int1_pin = -1;
int int1_mode = -1;
long isr_calls = 0;

I2cDevice *i2c_dev = nullptr;
int i2c_constructed = 0;
int i2c_freq = 0;
int i2c_sda = -1, i2c_scl = -1;
uint64_t i2c_constructed_at = 0;

int mutex_depth = 0;
long mutex_max_depth = 0;
std::vector<std::string> violations;

std::vector<mbed::Callback<void()>> threads;
std::vector<osPriority> thread_prios;
osStatus thread_start_result = osOK;

static std::vector<EventSource *> s_sources;

void violation(const std::string &msg)
{
    if (violations.size() < 50) violations.push_back(msg);
}

void add_source(EventSource *s) { s_sources.push_back(s); }
void clear_sources() { s_sources.clear(); }

uint64_t next_event_us()
{
    uint64_t best = UINT64_MAX;
    for (EventSource *s : s_sources) best = std::min(best, s->next_event_us());
    return best;
}

void advance_to(uint64_t t)
{
    for (;;) {
        EventSource *src = nullptr;
        uint64_t best = UINT64_MAX;
        for (EventSource *s : s_sources) {
            uint64_t e = s->next_event_us();
            if (e < best) { best = e; src = s; }
        }
        if (src == nullptr || best > t) break;
        if (best > now_us) now_us = best;
        src->run_event();
    }
    if (t > now_us) now_us = t;
}

void Script::at(uint64_t t, std::function<void()> fn)
{
    Item it{t, fn};
    auto pos = std::upper_bound(items.begin() + (long)next, items.end(), t,
                                [](uint64_t v, const Item &x) { return v < x.t; });
    items.insert(pos, it);
}

void Script::every(uint64_t start, uint64_t period, uint64_t until, std::function<void()> fn)
{
    for (uint64_t t = start; t <= until; t += period) at(t, fn);
}

uint64_t Script::next_event_us() { return next < items.size() ? items[next].t : UINT64_MAX; }

void Script::run_event()
{
    std::function<void()> fn = items[next].fn;
    next++;
    fn();
}

void fire_int1()
{
    if (!int1_cb) return;   // interrupt not attached yet: the pulse is lost
    in_isr = true;
    isr_calls++;
    int1_cb();
    in_isr = false;
}

bool run_thread(size_t idx)
{
    try {
        threads.at(idx)();
    } catch (const Stop &) {
        return true;
    }
    return false;
}

void reset_all()
{
    now_us = 0; end_us = UINT64_MAX; timer_offset_us = 0; timer_start_us = 0; kernel_offset_ms = 0;
    wake_latency_us = 50; last_wake_us = 0; extra_latency = nullptr; on_block = nullptr;
    in_isr = false; int1_cb = mbed::Callback<void()>(); int1_pin = -1; int1_mode = -1; isr_calls = 0;
    i2c_dev = nullptr; mutex_depth = 0; mutex_max_depth = 0; violations.clear();
    threads.clear(); thread_prios.clear(); thread_start_result = osOK;
    s_sources.clear();
}

static void blocking_point(const char *what)
{
    if (in_isr) violation(std::string(what) + " called from the ISR");
    if (mutex_depth > 0) violation(std::string(what) + " called while holding the mutex");
    if (on_block) on_block();
}

}  // namespace sim

// ---------------------------------------------------------------- mbed::
namespace mbed {

I2C::I2C(PinName sda, PinName scl) : sda_(sda), scl_(scl)
{
    sim::i2c_constructed++;
    sim::i2c_sda = sda;
    sim::i2c_scl = scl;
    sim::i2c_constructed_at = sim::now_us;
}

void I2C::frequency(int hz) { sim::i2c_freq = hz; }

int I2C::read(int address, char *data, int length, bool repeated)
{
    if (sim::in_isr) sim::violation("I2C read in ISR");
    if (sim::mutex_depth > 0) sim::violation("I2C read while holding the mutex");
    if (sim::i2c_dev == nullptr) return -1;
    return sim::i2c_dev->read(address, data, length, repeated);
}

int I2C::write(int address, const char *data, int length, bool repeated)
{
    if (sim::in_isr) sim::violation("I2C write in ISR");
    if (sim::mutex_depth > 0) sim::violation("I2C write while holding the mutex");
    if (sim::i2c_dev == nullptr) return -1;
    return sim::i2c_dev->write(address, data, length, repeated);
}

InterruptIn::InterruptIn(PinName pin, PinMode mode) : pin_(pin)
{
    sim::int1_pin = pin;
    sim::int1_mode = mode;
}

void InterruptIn::rise(Callback<void()> func) { sim::int1_cb = func; }
void InterruptIn::fall(Callback<void()>) {}

void LowPowerTimer::start()
{
    if (!running_) {
        running_ = true;
        start_us_ = sim::now_us;
        sim::timer_start_us = sim::now_us;
    }
}
void LowPowerTimer::stop() { running_ = false; }
void LowPowerTimer::reset() { start_us_ = sim::now_us; }

std::chrono::microseconds LowPowerTimer::elapsed_time() const
{
    if (!running_) return std::chrono::microseconds(0);
    return std::chrono::microseconds((int64_t)(sim::now_us - start_us_ + sim::timer_offset_us));
}

}  // namespace mbed

// ---------------------------------------------------------------- rtos::
namespace rtos {

Kernel::Clock::time_point Kernel::Clock::now()
{
    return time_point(duration((int64_t)(sim::now_us / 1000) + sim::kernel_offset_ms));
}

void ThisThread::sleep_for(Kernel::Clock::duration_u32 rel_time)
{
    sim::blocking_point("sleep_for");
    uint64_t target = sim::now_us + (uint64_t)rel_time.count() * 1000u;
    if (target > sim::end_us) {
        sim::advance_to(sim::end_us);
        throw sim::Stop();
    }
    sim::advance_to(target);
}

void Semaphore::acquire()
{
    while (!try_acquire_for(Kernel::Clock::duration_u32(1000))) {}
}

bool Semaphore::try_acquire()
{
    if (count_ > 0) { count_--; return true; }
    return false;
}

bool Semaphore::try_acquire_for(Kernel::Clock::duration_u32 rel_time)
{
    bool r = wait_for(rel_time);
    sim::last_wake_us = sim::now_us;
    return r;
}

bool Semaphore::wait_for(Kernel::Clock::duration_u32 rel_time)
{
    sim::blocking_point("Semaphore::try_acquire_for");
    if (count_ > 0) { count_--; return true; }
    const uint64_t deadline = sim::now_us + (uint64_t)rel_time.count() * 1000u;
    for (;;) {
        uint64_t e = sim::next_event_us();
        uint64_t stop_at = e < deadline ? e : deadline;
        if (stop_at > sim::end_us) {
            sim::advance_to(sim::end_us);
            throw sim::Stop();
        }
        if (e <= deadline) {
            sim::advance_to(e);   // runs the events due at e (may release this semaphore)
            if (count_ > 0) {
                uint64_t lat = sim::wake_latency_us + (sim::extra_latency ? sim::extra_latency() : 0);
                if (sim::now_us + lat > sim::end_us) {
                    sim::advance_to(sim::end_us);
                    throw sim::Stop();
                }
                sim::advance_to(sim::now_us + lat);
                count_--;
                return true;
            }
            continue;
        }
        sim::advance_to(deadline);
        if (count_ > 0) { count_--; return true; }
        return false;
    }
}

osStatus Semaphore::release()
{
    if (count_ < (int32_t)max_) { count_++; return osOK; }
    return osErrorResource;
}

void Mutex::lock()
{
    if (sim::in_isr) sim::violation("Mutex::lock in ISR");
    depth_++;
    sim::mutex_depth++;
    if (sim::mutex_depth > sim::mutex_max_depth) sim::mutex_max_depth = sim::mutex_depth;
}

bool Mutex::trylock() { lock(); return true; }

void Mutex::unlock()
{
    if (depth_ <= 0) sim::violation("Mutex::unlock without lock");
    depth_--;
    sim::mutex_depth--;
}

Thread::Thread(osPriority priority, uint32_t stack_size, unsigned char *, const char *name)
    : priority_(priority), stack_size_(stack_size), name_(name) {}

osStatus Thread::start(mbed::Callback<void()> task)
{
    if (sim::thread_start_result == osOK) {
        sim::threads.push_back(task);
        sim::thread_prios.push_back(priority_);
    }
    return sim::thread_start_result;
}

}  // namespace rtos
