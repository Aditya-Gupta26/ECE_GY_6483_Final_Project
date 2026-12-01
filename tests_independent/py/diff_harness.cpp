// diff_harness.cpp - exposes lib/imu_core functions to the Python differential tests.
// Reads one command per line on stdin, answers on stdout:
//   M prev t per                 -> imu_missed_between
//   R n first last               -> imu_rate_millihz
//   C t ax ay az gx gy gz        -> imu_format_csv (line as produced, ends with \n)
//   H board odr cause ok         -> imu_format_header, then a line "END"
//   S now ok addr who total missed sat polled i2c stalls rec frozen spur glate pulses rate skipped
//                                -> imu_format_status
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "imu_format.h"
#include "sample_checks.h"

int main()
{
    char line[1024];
    char out[1024];
    while (std::fgets(line, sizeof line, stdin)) {
        char cmd = line[0];
        if (cmd == 'M') {
            unsigned long a, b, p;
            if (std::sscanf(line + 1, "%lu %lu %lu", &a, &b, &p) != 3) return 2;
            std::printf("%lu\n", (unsigned long)imu_missed_between((uint32_t)a, (uint32_t)b, (uint32_t)p));
        } else if (cmd == 'R') {
            unsigned long n, a, b;
            if (std::sscanf(line + 1, "%lu %lu %lu", &n, &a, &b) != 3) return 2;
            std::printf("%lu\n", (unsigned long)imu_rate_millihz((uint32_t)n, (uint32_t)a, (uint32_t)b));
        } else if (cmd == 'C') {
            unsigned long t;
            int v[6];
            if (std::sscanf(line + 1, "%lu %d %d %d %d %d %d", &t, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 7) return 2;
            ImuSample s;
            s.t_ms = (uint32_t)t;
            for (int i = 0; i < 3; i++) { s.acc[i] = (int16_t)v[i]; s.gyro[i] = (int16_t)v[3 + i]; }
            int n = imu_format_csv(out, sizeof out, &s);
            if (n < 0) return 3;
            std::fputs(out, stdout);
        } else if (cmd == 'H') {
            char board[256], cause[256];
            unsigned long odr;
            int ok;
            if (std::sscanf(line + 1, "%255s %lu %255s %d", board, &odr, cause, &ok) != 4) return 2;
            int n = imu_format_header(out, sizeof out, board, (uint32_t)odr, cause, ok != 0);
            if (n < 0) return 3;
            std::fputs(out, stdout);
            std::printf("END\n");
        } else if (cmd == 'S') {
            unsigned long f[17];
            int got = std::sscanf(line + 1, "%lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu",
                                  &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[16], &f[7], &f[8], &f[9], &f[10],
                                  &f[11], &f[12], &f[13], &f[14], &f[15]);
            if (got != 17) return 2;
            ImuStatus st;
            std::memset(&st, 0, sizeof st);
            st.sensor_ok = f[1] != 0; st.i2c_addr7 = (uint8_t)f[2]; st.who_am_i = (uint8_t)f[3];
            st.samples_total = (uint32_t)f[4]; st.samples_missed = (uint32_t)f[5]; st.samples_saturated = (uint32_t)f[6];
            st.i2c_errors = (uint32_t)f[7]; st.stalls = (uint32_t)f[8]; st.recoveries = (uint32_t)f[9];
            st.frozen_events = (uint32_t)f[10]; st.spurious_wakeups = (uint32_t)f[11]; st.gyro_late = (uint32_t)f[12];
            st.int1_pulses = (uint32_t)f[13]; st.rate_millihz = (uint32_t)f[14];
            st.samples_polled = (uint32_t)f[16];
            int n = imu_format_status(out, sizeof out, (uint32_t)f[0], &st, (uint32_t)f[15]);
            if (n < 0) return 3;
            std::fputs(out, stdout);
        } else {
            return 2;
        }
    }
    return 0;
}
