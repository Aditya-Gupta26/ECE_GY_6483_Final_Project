// imu_format.cpp - see imu_format.h
//
// Format strings avoid field widths, precision and floats so they behave the same
// under Mbed's minimal-printf (course board) and newlib (XIAO).
#include <stdio.h>
#include "imu_format.h"
#include "imu_config.h"

// snprintf returns the length it wanted to write; anything >= cap means truncated.
static int finish(char *buf, size_t cap, int n)
{
    if (n < 0 || (size_t)n >= cap) {
        if (cap > 0) buf[0] = '\0';
        return -1;
    }
    return n;
}

int32_t imu_acc_counts_to_mg(int16_t counts)
{
    int32_t micro_g = (int32_t)counts * (int32_t)imu::kAccMicroGPerLsb;
    return (micro_g >= 0 ? micro_g + 500 : micro_g - 500) / 1000;   // round half away from 0
}

int32_t imu_gyro_counts_to_mdps(int16_t counts)
{
    return (int32_t)counts * (int32_t)imu::kGyroMilliDpsPerLsb;
}

int imu_format_csv(char *buf, size_t cap, const ImuSample *s)
{
    int n = snprintf(buf, cap, "%lu,%d,%d,%d,%d,%d,%d\n",
                     (unsigned long)s->t_ms,
                     (int)s->acc[0], (int)s->acc[1], (int)s->acc[2],
                     (int)s->gyro[0], (int)s->gyro[1], (int)s->gyro[2]);
    return finish(buf, cap, n);
}

int imu_format_teleplot(char *buf, size_t cap, const ImuSample *s)
{
    int n = snprintf(buf, cap,
                     ">ax_mg:%ld\n>ay_mg:%ld\n>az_mg:%ld\n"
                     ">gx_mdps:%ld\n>gy_mdps:%ld\n>gz_mdps:%ld\n",
                     (long)imu_acc_counts_to_mg(s->acc[0]),
                     (long)imu_acc_counts_to_mg(s->acc[1]),
                     (long)imu_acc_counts_to_mg(s->acc[2]),
                     (long)imu_gyro_counts_to_mdps(s->gyro[0]),
                     (long)imu_gyro_counts_to_mdps(s->gyro[1]),
                     (long)imu_gyro_counts_to_mdps(s->gyro[2]));
    return finish(buf, cap, n);
}

int imu_format_header(char *buf, size_t cap, const char *board, uint32_t odr_hz,
                      const char *reset_cause, bool imu_ok)
{
    int n = snprintf(buf, cap,
                     "# synapsense-imu-csv v1\n"
                     "# board=%s odr_hz=%lu acc_ug_per_lsb=%lu gyro_mdps_per_lsb=%lu"
                     " reset_cause=%s imu_ok=%d\n"
                     "# columns=" IMU_CSV_COLUMNS "\n",
                     board, (unsigned long)odr_hz,
                     (unsigned long)imu::kAccMicroGPerLsb,
                     (unsigned long)imu::kGyroMilliDpsPerLsb,
                     reset_cause, imu_ok ? 1 : 0);
    return finish(buf, cap, n);
}

int imu_format_status(char *buf, size_t cap, uint32_t now_ms, const ImuStatus *st,
                      uint32_t recorder_skipped)
{
    int n = snprintf(buf, cap,
                     "# status t_ms=%lu ok=%d addr=0x%x who=0x%x total=%lu missed=%lu"
                     " saturated=%lu polled=%lu i2c_errors=%lu stalls=%lu recoveries=%lu frozen=%lu"
                     " spurious=%lu gyro_late=%lu int1_pulses=%lu rate_mhz=%lu"
                     " recorder_skipped=%lu free_falls=%lu impacts=%lu orient=0x%02x"
                     " orient_changes=%lu tilts=%lu steps=%lu gestures=%lu\n",
                     (unsigned long)now_ms, st->sensor_ok ? 1 : 0,
                     (unsigned)st->i2c_addr7, (unsigned)st->who_am_i,
                     (unsigned long)st->samples_total, (unsigned long)st->samples_missed,
                     (unsigned long)st->samples_saturated, (unsigned long)st->samples_polled,
                     (unsigned long)st->i2c_errors,
                     (unsigned long)st->stalls, (unsigned long)st->recoveries,
                     (unsigned long)st->frozen_events, (unsigned long)st->spurious_wakeups,
                     (unsigned long)st->gyro_late, (unsigned long)st->int1_pulses,
                     (unsigned long)st->rate_millihz, (unsigned long)recorder_skipped,
                     (unsigned long)st->free_falls, (unsigned long)st->impacts,
                     (unsigned)st->orientation, (unsigned long)st->orientation_changes,
                     (unsigned long)st->tilts, (unsigned long)st->steps, (unsigned long)st->gestures);
    return finish(buf, cap, n);
}

int imu_format_mark(char *buf, size_t cap, uint32_t t_ms, const char *text)
{
    char clean[IMU_MARK_TEXT_MAX + 1];
    size_t n = 0;
    if (text) {
        while (*text == ' ') text++;
        for (; *text && n < IMU_MARK_TEXT_MAX; text++) {
            const char c = *text;
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                            c == '_' || c == '.' || c == ':' || c == '-';
            clean[n++] = ok ? c : '_';
        }
    }
    if (n == 0) clean[n++] = '-';
    clean[n] = '\0';
    return finish(buf, cap, snprintf(buf, cap, "# mark t_ms=%lu text=%s\n", (unsigned long)t_ms, clean));
}

bool ImuLineReader::push(char c, const char **line)
{
    if (c == '\n' || c == '\r') {
        if (len == 0) return false;          // empty line, or the second half of "\r\n"
        buf[len] = '\0';
        len = 0;
        *line = buf;
        return true;
    }
    if (len < sizeof(buf) - 1) buf[len++] = c;   // longer lines are cut to fit
    return false;
}
