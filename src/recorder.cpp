// recorder.cpp - see recorder.h
//
// Output (all non-data lines start with '#'):
//   # synapsense-imu-csv v1
//   # board=... odr_hz=52 acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=... imu_ok=1
//   # columns=t_ms,ax,ay,az,gx,gy,gz
//   123456,12,-40,2049,-3,0,7          <- one line per sample, raw counts
//   # status t_ms=... ok=1 ... missed=0 saturated=0 ...   <- every 5 s
//   # skipped=N                        <- only if the recorder fell more than 10 s behind
//
// The header is written again whenever a computer (re)connects, and recording then
// starts from the newest sample. On boards that can't tell whether a computer is
// listening (course board), the header is also repeated every 60 s without skipping
// any samples, so a recording started at any time has one.
//
// All output goes through console_write(), the same lock other threads' debug
// messages use (console.h), so nothing can land in the middle of a CSV line.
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

// Buffers are static (not on the thread's stack) and sized so a whole batch always
// fits: the line limits are checked by the host unit tests.
static const uint32_t kBatch = 16;                // samples copied per pass
static const size_t   kLineMax = 128;             // longest line: Teleplot, 96 chars
static ImuSample      s_batch[kBatch];
static char           s_out[kBatch * kLineMax];
static char           s_line[kLineMax];
static char           s_text[512];                // header (< 256) or status line (worst case 428)

// Write all of buf. False if nobody is listening (XIAO USB port closed).
static bool emit(const char *buf, int len)
{
    if (len <= 0) return true;   // nothing to write
    return console_write(buf, (size_t)len);
}

static int format_header(void)
{
    return imu_format_header(s_text, sizeof s_text, kBoard.name, imu::kOdrHz,
                             s_reset_cause, s_imu_ok);
}

static void recorder_task(void)
{
    bool need_header = true;       // (re)connected: header, then start from the newest sample
    uint32_t cursor = 0;           // global index of the next sample to print
    uint32_t skipped_total = 0;    // samples lost because the recorder fell behind
    const bool repeat_header = !board_console_detects_connection();
    auto next_status = rtos::Kernel::Clock::now();
    auto next_header = next_status + 60s;

    while (true) {
        rtos::ThisThread::sleep_for(50ms);   // ~2.6 samples per pass at 52 Hz, 5.2 at 104 Hz
        auto now = rtos::Kernel::Clock::now();

        if (need_header) {
            if (!emit(s_text, format_header())) continue;   // not connected yet: try later
            need_header = false;
            cursor = imu_total_samples();             // start from the newest sample
            next_status = now;                        // and print a status line right away
            next_header = now + 60s;
        } else if (repeat_header && now >= next_header) {
            // Periodic reminder; the cursor stays where it is, so no sample is skipped.
            if (!emit(s_text, format_header())) { need_header = true; continue; }
            next_header = now + 60s;
        }

        if (now >= next_status) {
            ImuStatus st = imu_get_status();
            // t_ms is the current time (same clock as the samples), so status lines
            // printed during an outage still show when they were printed.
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
            if (!emit(s_out, (int)used)) { need_header = true; continue; }   // retry later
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
