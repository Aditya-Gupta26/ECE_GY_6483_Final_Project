// recorder.h - low-priority thread that streams every IMU sample as CSV or Teleplot, so a slow
// reader stalls only the recorder, never acquisition (Recitation 7).
#pragma once

// reset_cause and imu_ok go into each recording's header. False if the thread did not start.
bool recorder_start(const char *reset_cause, bool imu_ok);
