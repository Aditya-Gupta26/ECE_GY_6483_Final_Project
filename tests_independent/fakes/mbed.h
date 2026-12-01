// mbed.h (host fake) - the subset of the Mbed OS 6 API used by src/lsm6.cpp,
// src/imu_acquisition.cpp and src/recorder.cpp, backed by a single-threaded
// discrete-event simulator (sim.h). Signatures follow Mbed OS 6.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>

#define MBED_ALIGN(N) __attribute__((aligned(N)))

typedef int PinName;
enum PinMode { PullNone = 0, PullUp = 1, PullDown = 2, OpenDrain = 3 };

typedef enum { osOK = 0, osError = -1, osErrorTimeout = -2, osErrorResource = -3 } osStatus;
typedef enum {
    osPriorityIdle = 1, osPriorityLow = 8, osPriorityBelowNormal = 16, osPriorityNormal = 24,
    osPriorityAboveNormal = 32, osPriorityHigh = 40, osPriorityRealtime = 48
} osPriority;

namespace mbed {

template <typename F> class Callback;
template <> class Callback<void()> {
public:
    Callback() = default;
    Callback(void (*f)()) : fn_(f) {}
    void operator()() const { fn_(); }
    explicit operator bool() const { return fn_ != nullptr; }
    void (*fn_)() = nullptr;
};
inline Callback<void()> callback(void (*f)()) { return Callback<void()>(f); }

class I2C {
public:
    I2C(PinName sda, PinName scl);
    void frequency(int hz);
    int read(int address, char *data, int length, bool repeated = false);
    int write(int address, const char *data, int length, bool repeated = false);
    int sda_, scl_;
};

class InterruptIn {
public:
    InterruptIn(PinName pin, PinMode mode);
    void rise(Callback<void()> func);
    void fall(Callback<void()> func);
    PinName pin_;
};

class LowPowerTimer {
public:
    void start();
    void stop();
    void reset();
    std::chrono::microseconds elapsed_time() const;
private:
    bool running_ = false;
    uint64_t start_us_ = 0;
};

}  // namespace mbed

namespace rtos {
namespace Kernel {
struct Clock {
    using rep = int64_t;
    using period = std::milli;
    using duration = std::chrono::duration<rep, period>;
    using time_point = std::chrono::time_point<Clock, duration>;
    static constexpr bool is_steady = true;
    static time_point now();
    using duration_u32 = std::chrono::duration<uint32_t, period>;
};
}  // namespace Kernel

namespace ThisThread {
void sleep_for(Kernel::Clock::duration_u32 rel_time);
}

class Semaphore {
public:
    explicit Semaphore(int32_t count = 0) : count_(count), max_(0xFFFF) {}
    Semaphore(int32_t count, uint16_t max_count) : count_(count), max_(max_count) {}
    void acquire();
    bool try_acquire();
    bool try_acquire_for(Kernel::Clock::duration_u32 rel_time);
    osStatus release();
    bool wait_for(Kernel::Clock::duration_u32 rel_time);
    int32_t count_;
    uint16_t max_;
};

class Mutex {
public:
    Mutex() = default;
    void lock();
    bool trylock();
    void unlock();
    int depth_ = 0;
};

class Thread {
public:
    Thread(osPriority priority = osPriorityNormal, uint32_t stack_size = 4096,
           unsigned char *stack_mem = nullptr, const char *name = nullptr);
    osStatus start(mbed::Callback<void()> task);
    osPriority priority_;
    uint32_t stack_size_;
    const char *name_;
};

}  // namespace rtos
