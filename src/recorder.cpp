// recorder.cpp - streams every IMU sample to the console as CSV (or Teleplot); other lines start with '#'.
// The header is rewritten on each (re)connect, or every 60 s on boards that can't detect one.
// All output goes through console_write(), so no other message lands mid-line.
#include <stdio.h>
#include <string.h>
#include "mbed.h"
#include "app_config.h"
#include "board.h"
#include "console.h"
#include "imu_acquisition.h"
#include "imu_format.h"
#include "recorder.h"

using namespace std::chrono_literals;

static const char *s_reset_cause = "unknown";
static bool        s_imu_ok = false;

MBED_ALIGN(8) static unsigned char s_stack[4096];
static rtos::Thread s_thread(osPriorityBelowNormal, sizeof(s_stack), s_stack, "recorder");

static const uint32_t kBatch = 16;
static const size_t   kLineMax = 128;             // longest line: Teleplot, 96 chars
static ImuSample      s_batch[kBatch];
static char           s_out[kBatch * kLineMax];
static char           s_line[kLineMax];
static char           s_text[512];                // header (< 256) or status line (worst case 448)

// False if nobody is listening (XIAO USB port closed).
static bool emit(const char *buf, int len)
{
    if (len <= 0) return true;
    return console_write(buf, (size_t)len);
}

static int format_header(void)
{
    return imu_format_header(s_text, sizeof s_text, kBoard.name, imu::kOdrHz,
                             s_reset_cause, s_imu_ok);
}

static void recorder_task(void)
{
    bool need_header = true;
    uint32_t cursor = 0;           // global index of the next sample to print
    uint32_t skipped_total = 0;
    const bool repeat_header = !board_console_detects_connection();
    auto next_status = rtos::Kernel::Clock::now();
    auto next_header = next_status + 60s;

    while (true) {
        rtos::ThisThread::sleep_for(50ms);
        auto now = rtos::Kernel::Clock::now();

        if (need_header) {
            if (!emit(s_text, format_header())) continue;
            need_header = false;
            cursor = imu_total_samples();
            next_status = now;
            next_header = now + 60s;
        } else if (repeat_header && now >= next_header) {
            if (!emit(s_text, format_header())) { need_header = true; continue; }
            next_header = now + 60s;
        }

        if (now >= next_status) {
            ImuStatus st = imu_get_status();
            // IMU clock, so t_ms stays right during a sensor outage.
            int n = imu_format_status(s_text, sizeof s_text, imu_now_ms(), &st, skipped_total);
            if (!emit(s_text, n)) { need_header = true; continue; }
            next_status = now + 5s;
        }

        uint32_t first = cursor;
        uint32_t got = imu_copy_from(cursor, s_batch, kBatch, &first);
        if (first != cursor) {                        // more than 10 s behind: samples lost
            uint32_t skipped = first - cursor;
            skipped_total += skipped;
            int n = snprintf(s_line, sizeof s_line, "# skipped=%lu\n", (unsigned long)skipped);
            if (!emit(s_line, n)) { need_header = true; continue; }
            cursor = first;
        }

        size_t used = 0;
        for (uint32_t i = 0; i < got; i++) {
#if SYNAPSENSE_RECORDER_FORMAT == 1
            int n = imu_format_teleplot(s_line, sizeof s_line, &s_batch[i]);
#else
            int n = imu_format_csv(s_line, sizeof s_line, &s_batch[i]);
#endif
            if (n <= 0) continue;                     // cannot happen with these sizes
            memcpy(s_out + used, s_line, (size_t)n);  // always fits: kBatch * kLineMax
            used += (size_t)n;
        }
        if (used > 0) {
            if (!emit(s_out, (int)used)) { need_header = true; continue; }
            cursor = first + got;
        }
    }
}

bool recorder_start(const char *reset_cause, bool imu_ok)
{
    s_reset_cause = reset_cause;
    s_imu_ok = imu_ok;
    return s_thread.start(mbed::callback(recorder_task)) == osOK;
}
