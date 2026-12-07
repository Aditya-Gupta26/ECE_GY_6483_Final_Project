// bounded_write.h - write a buffer through a non-blocking "send what fits" function,
// giving up when the receiver stops taking data. Used by the XIAO's USB console
// (board_xiao.cpp); header-only so the host tests can drive it with fakes.
//
// Why: the core's Serial.write() waits until the computer has taken every byte, with
// no timeout (USBCDC::send). If the USB link stops mid-transfer, every thread that
// prints stops with it - including loop(), so the watchdog resets the board.
#pragma once
#include <stddef.h>
#include <stdint.h>

// try_send(buf, len) -> bytes accepted now (0 if busy); wait() sleeps ~1 ms;
// now_ms() -> a millisecond clock. Stops after stall_ms without any progress.
// Returns the bytes accepted (< len if it gave up).
template <typename TrySend, typename Wait, typename NowMs>
size_t bounded_write(const uint8_t *buf, size_t len, uint32_t stall_ms,
                     TrySend try_send, Wait wait, NowMs now_ms)
{
    size_t sent = 0;
    uint32_t last_progress = now_ms();
    while (sent < len) {
        const size_t n = try_send(buf + sent, len - sent);
        if (n > 0) {
            sent += n;
            last_progress = now_ms();
            continue;
        }
        if (static_cast<uint32_t>(now_ms() - last_progress) >= stall_ms) break;
        wait();
    }
    return sent;
}
