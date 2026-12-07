// test_bounded_write.cpp - include/bounded_write.h, the XIAO USB console's write loop,
// against a fake USB endpoint and a fake millisecond clock.
//
// What it must do: send everything while the computer takes data, however slowly; never
// wait more than stall_ms without progress (the board's watchdog is 2 s, and a stopped
// USB link used to hang every printing thread, 2026-12-06); report what was sent.
#include "bounded_write.h"
#include "check.h"

#include <cstring>
#include <string>
#include <vector>

namespace {
uint32_t clock_ms = 0;
long waits = 0;

// A USB endpoint: takes up to `chunk` bytes per call when ready; `busy_ms` lists, per
// accepted chunk, how long it stays busy afterwards (missing entries: 0).
struct Usb {
    size_t chunk = 64;
    std::vector<uint32_t> busy_ms;
    size_t taken_chunks = 0;
    uint32_t busy_until = 0;
    long stop_after = -1;          // stop taking data after this many bytes (-1: never)
    std::string received;
    long calls = 0;

    size_t try_send(const uint8_t *b, size_t n)
    {
        calls++;
        if ((int32_t)(clock_ms - busy_until) < 0) return 0;
        if (stop_after >= 0 && (long)received.size() >= stop_after) return 0;
        size_t take = n < chunk ? n : chunk;
        if (stop_after >= 0 && (long)(received.size() + take) > stop_after) take = (size_t)stop_after - received.size();
        received.append(reinterpret_cast<const char *>(b), take);
        const uint32_t busy = taken_chunks < busy_ms.size() ? busy_ms[taken_chunks] : 0;
        taken_chunks++;
        busy_until = clock_ms + busy;
        return take;
    }
};

size_t run(Usb &usb, const std::string &data, uint32_t stall_ms = 20)
{
    waits = 0;
    return bounded_write(
        reinterpret_cast<const uint8_t *>(data.data()), data.size(), stall_ms,
        [&](const uint8_t *b, size_t n) { return usb.try_send(b, n); },
        [] { clock_ms += 1; waits++; },
        [] { return clock_ms; });
}

std::string text(size_t n)
{
    std::string s;
    for (size_t i = 0; i < n; i++) s += (char)('a' + i % 26);
    return s;
}
}  // namespace

int main()
{
    SECTION("a computer that keeps up: everything sent, no waiting");
    {
        clock_ms = 1000;
        Usb usb;
        const std::string d = text(700);
        CHECK_EQ(run(usb, d), d.size());
        CHECK(usb.received == d);
        CHECK_EQ(waits, 0L);
    }
    SECTION("a slow computer (busy 1-19 ms after each packet): everything sent");
    {
        clock_ms = 5000;
        Usb usb;
        usb.busy_ms = {1, 19, 5, 19, 19, 2, 19, 7, 19, 19, 19, 1};
        const std::string d = text(700);   // 11 packets of 64 bytes
        CHECK_EQ(run(usb, d), d.size());
        CHECK(usb.received == d);
    }
    SECTION("a computer that stops reading: gives up after 20 ms, nothing more waited");
    {
        clock_ms = 9000;
        Usb usb;
        usb.stop_after = 0;
        const uint32_t t0 = clock_ms;
        CHECK_EQ(run(usb, text(100)), (size_t)0);
        CHECK(clock_ms - t0 >= 20 && clock_ms - t0 <= 21);
    }
    SECTION("stops mid-buffer: returns the bytes it really sent");
    {
        clock_ms = 12000;
        Usb usb;
        usb.stop_after = 130;
        const std::string d = text(300);
        CHECK_EQ(run(usb, d), (size_t)130);
        CHECK(usb.received == d.substr(0, 130));
        CHECK(clock_ms - 12000 <= 21);
    }
    SECTION("one pause longer than the limit (25 ms): gives up there");
    {
        clock_ms = 15000;
        Usb usb;
        usb.busy_ms = {0, 25};
        CHECK_EQ(run(usb, text(300)), (size_t)128);
    }
    SECTION("the limit counts from the last progress, not from the start");
    {
        clock_ms = 20000;
        Usb usb;
        usb.busy_ms = std::vector<uint32_t>(20, 15);   // 15 ms after every packet
        const std::string d = text(64 * 20);            // ~300 ms in total
        CHECK_EQ(run(usb, d), d.size());
        CHECK(clock_ms - 20000 >= 250);
    }
    SECTION("the clock wrapping around (49.7 days): still stops on time");
    {
        clock_ms = 0xFFFFFFF0u;
        Usb usb;
        usb.stop_after = 0;
        CHECK_EQ(run(usb, text(10)), (size_t)0);
        CHECK_EQ(waits, 20L);
    }
    SECTION("nothing to write: returns at once");
    {
        clock_ms = 30000;
        Usb usb;
        CHECK_EQ(run(usb, std::string()), (size_t)0);
        CHECK_EQ(usb.calls, 0L);
    }
    return chk::report("bounded_write");
}
