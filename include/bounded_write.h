// bounded_write.h - write through a non-blocking send, giving up after stall_ms without
// progress: Serial.write() has no timeout (USBCDC::send) and would hang on a stalled USB link.
#pragma once
#include <stddef.h>
#include <stdint.h>

// try_send(buf, len) -> bytes taken now (0 if busy); wait() sleeps ~1 ms; now_ms() -> ms clock.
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
