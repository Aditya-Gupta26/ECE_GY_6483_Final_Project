// imu_format.h - text output for the recorder (CSV for B, Teleplot for live plots).
//
// Integers only: floating-point printf is switched off on the XIAO's core, and raw
// counts are lossless anyway. Every non-data line starts with '#', so a recording
// loads with e.g. pandas.read_csv(path, comment='#', header=None).
//
// All functions write a NUL-terminated string into buf and return its length, or -1
// if it did not fit in `cap` bytes (buf then holds an empty string).
//
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "imu_sample.h"
#include "imu_status.h"

#define IMU_CSV_COLUMNS "t_ms,ax,ay,az,gx,gy,gz"

// "t_ms,ax,ay,az,gx,gy,gz\n" with raw counts, e.g. "123456,12,-40,2049,-3,0,7\n".
int imu_format_csv(char *buf, size_t cap, const ImuSample *s);

// Recitation 6's Teleplot format, one ">name:value\n" line per axis:
// accelerometer in milli-g (rounded), gyroscope in milli-dps (exact).
int imu_format_teleplot(char *buf, size_t cap, const ImuSample *s);

// The three header lines at the top of every recording:
//   # synapsense-imu-csv v1
//   # board=... odr_hz=... acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=... imu_ok=...
//   # columns=t_ms,ax,ay,az,gx,gy,gz
int imu_format_header(char *buf, size_t cap, const char *board, uint32_t odr_hz,
                      const char *reset_cause, bool imu_ok);

// One "# status ..." line with every health counter.
int imu_format_status(char *buf, size_t cap, uint32_t now_ms, const ImuStatus *st,
                      uint32_t recorder_skipped);

// "# mark t_ms=<t> text=<text>\n": a label typed in the serial monitor during a recording
// (serial command "M<text>"), so activities can be labelled afterwards
// (docs/ROADMAP.md section 3.1). The text is cleaned: at most IMU_MARK_TEXT_MAX
// characters, anything other than letters, digits and _ . : - becomes '_', and an empty
// text becomes "-". The line never contains a comma, so it can't break the CSV.
#define IMU_MARK_TEXT_MAX 40
int imu_format_mark(char *buf, size_t cap, uint32_t t_ms, const char *text);

// Collects serial characters into lines without blocking: push() one character at a
// time; it returns true when a line is complete ('\n' or '\r') and points *line at it.
// Lines longer than the buffer are cut to fit; empty lines are skipped.
struct ImuLineReader {
    char buf[48];
    size_t len;
    bool push(char c, const char **line);
};

// Accelerometer counts -> milli-g, rounded to nearest (0.488 mg per count).
int32_t imu_acc_counts_to_mg(int16_t counts);
// Gyroscope counts -> milli-dps, exact (70 mdps per count).
int32_t imu_gyro_counts_to_mdps(int16_t counts);
