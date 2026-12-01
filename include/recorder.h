// recorder.h - streams every IMU sample over the serial console, for B's recordings
// (CSV) or for live plots (Teleplot), chosen by SYNAPSENSE_RECORDER_FORMAT.
//
// Runs as a low-priority thread: if the computer reads slowly, only the recorder
// waits; acquisition (high priority) never does (Recitation 7).
#pragma once

// reset_cause and imu_ok go into the header line of each recording.
// Returns false if the thread could not be started.
bool recorder_start(const char *reset_cause, bool imu_ok);
