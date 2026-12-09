// imu_format.h - recorder text output: CSV for recordings, Teleplot for live plots. Integers
// only (no float printf on the XIAO core); non-data lines start with '#'. Each function returns
// the length written, or -1 with an empty buf if it did not fit in cap.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "imu_sample.h"
#include "imu_status.h"

#define IMU_CSV_COLUMNS "t_ms,ax,ay,az,gx,gy,gz"

// One CSV line in raw counts.
int imu_format_csv(char *buf, size_t cap, const ImuSample *s);

// Recitation 6's Teleplot lines, one per axis: milli-g and milli-dps.
int imu_format_teleplot(char *buf, size_t cap, const ImuSample *s);

// The three header lines of a recording: format, board and scales, columns.
int imu_format_header(char *buf, size_t cap, const char *board, uint32_t odr_hz,
                      const char *reset_cause, bool imu_ok);

int imu_format_status(char *buf, size_t cap, uint32_t now_ms, const ImuStatus *st,
                      uint32_t recorder_skipped);

// "# mark t_ms=<t> text=<text>" for a label typed during a recording ("M<text>"); the text is
// cut to IMU_MARK_TEXT_MAX and any character but [A-Za-z0-9_.:-] becomes '_'.
#define IMU_MARK_TEXT_MAX 40
int imu_format_mark(char *buf, size_t cap, uint32_t t_ms, const char *text);

// Non-blocking line reader: push() one character at a time; true with *line when a line ends.
struct ImuLineReader {
    char buf[48];
    size_t len;
    bool push(char c, const char **line);
};

// Rounded to the nearest milli-g.
int32_t imu_acc_counts_to_mg(int16_t counts);
int32_t imu_gyro_counts_to_mdps(int16_t counts);
