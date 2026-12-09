// features.h - motion features of one detector window (project description 4.2-4.3). The
// firmware, host tests, replay tool and training share this code, so their numbers match.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

namespace synapsense {

// The gyro offset is removed by the IMU's own high-pass filter (CTRL7_G, 16 mHz), not here.

struct WindowFeatures {
    bool ok = false;
    float hz = 0;                  // measured from the timestamps
    // RMS around the window mean (removes gravity and gyro offset); _1s: the newest second
    float acc_rms = 0;             // g
    float gyro_rms = 0;            // deg/s
    float acc_rms_1s = 0;
    float gyro_rms_1s = 0;
    float acc_p2p = 0;             // g, the largest (max - min) of the three axes
    float gyro_p2p = 0;            // deg/s, the same
    float acc_var[3] = {0, 0, 0};  // g^2 per axis
    // Autocorrelation peak (0..1) and its frequency (Hz, 0 if none): of the acceleration summed
    // over the axes at 1.5-6 Hz, and of its magnitude at 0.75-6 Hz (direction-independent)
    float rhythm = 0;
    float f_dom = 0;
    float rhythm_mag = 0;
    float f_mag = 0;
    // Jerk timing: magnitude peaks >= 40% of the 95th percentile and >= 0.05 g, 0.12 s apart
    unsigned onsets = 0;
    float onset_rate = 0;          // Hz: 1 / mean gap (needs 4 or more peaks)
    float onset_regularity = 0;    // 0..1: 1 - spread of the gaps around their trend / mean gap
    float onset_slope = 0;         // relative change of the gaps per gap (+: slowing)
    // Jerk: derivative of the acceleration, g/s
    float jerk_rms = 0;
    float jerk_peak = 0;
    float axis_share = 0;          // largest eigenvalue / trace of the acc covariance
    float axis_dir[3] = {0, 0, 0}; // its unit eigenvector, largest entry > 0
    float acc_gyro_coupling = 0;   // acc vs gyro envelope correlation (0.25 s), -1..1
    float gravity[3] = {0, 0, 0};  // unit vector, newest second
    float acc_mag_mean = 0;        // g, newest second; about 1 at rest
    bool still = false;            // newest second: ||a| - 1 g| < 0.05 g, |gyro| < 8 dps (or calibrated)
    unsigned clipped = 0;          // samples at the +/-32767 rails
};

// Features of n samples (oldest first, 2 s to imu::kRingLen); returns out->ok. Not re-entrant.
bool compute_features(const ImuSample *s, unsigned n, WindowFeatures *out);
// Stillness reference and gyro limit (defaults 1 g, 8 deg/s); set from the features thread.
void features_set_stillness(float ref_g, float gyro_dps);
void features_stillness(float *ref_g, float *gyro_dps);

}  // namespace synapsense
