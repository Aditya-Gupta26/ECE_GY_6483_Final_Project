// features.h - motion features of one detector window (docs/ROADMAP.md L2-1, L2-2).
//
// The project description (section 4.2-4.3) asks to "remove sensor bias, apply suitable
// filtering, calculate acceleration magnitude and angular-rate magnitude" and to compute
// "signal energy, peak-to-peak amplitude, variance, dominant frequency, periodicity, jerk,
// axis relationships, and duration". This file computes all of them, except duration
// (which needs the history of windows, see the episode tracker), from one window of raw
// samples. The same code runs in the firmware, in the host tests, in the replay tool and
// in the ablation / ML tools, so what is trained and measured is what the board computes.
//
// Pure C++14 with float maths (the nRF52840 has a hardware FPU), no Mbed, no heap.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

namespace synapsense {

// The gyroscope's zero-rate offset is removed by the IMU itself: its built-in high-pass
// filter (CTRL7_G, 16 mHz) is on (docs/SENSOR_NATIVE.md), so there is no software bias
// estimate here. Recordings made before 2026-12-07 still carry the offset (a few deg/s,
// well under the 8 deg/s stillness limit).

struct WindowFeatures {
    bool ok = false;               // false: too few samples or a broken window
    float hz = 0;                  // sample rate measured from the timestamps
    // Energy (around the window's mean, which removes gravity and the gyro offset)
    float acc_rms = 0;             // g, all three axes
    float gyro_rms = 0;            // deg/s
    float acc_rms_1s = 0;          // the newest second
    float gyro_rms_1s = 0;
    // Peak-to-peak: the largest (max - min) over the three axes
    float acc_p2p = 0;             // g
    float gyro_p2p = 0;            // deg/s
    float acc_var[3] = {0, 0, 0};  // g^2 per axis
    // Periodicity and dominant frequency, from the acceleration autocorrelation summed over
    // the three axes (independent of how the watch is rotated), lags 1/6..2/3 s (1.5-6 Hz).
    float rhythm = 0;              // highest normalised autocorrelation PEAK in that range, 0..1
    float f_dom = 0;               // Hz of that peak, refined by parabolic interpolation; 0 if none
    // Direction-independent rhythm (Level 2, docs/EVALUATION.md): the same questions asked of
    // the acceleration MAGNITUDE around the window mean, which does not care which way each
    // jerk points, over a wider range of 0.75-6 Hz (the slow end of a clonic phase).
    float rhythm_mag = 0;          // highest autocorrelation peak of the magnitude, 0..1
    float f_mag = 0;               // Hz of that peak (interpolated); 0 if none
    // Jerk timing: peaks of the magnitude (at least 40% of its 95th percentile and 0.05 g,
    // at least 0.12 s apart), their gaps, and how regular the gaps are after a straight-line
    // trend is removed (so steady slowing still counts as regular).
    unsigned onsets = 0;           // peaks found
    float onset_rate = 0;          // Hz: 1 / mean gap (needs 4 or more peaks)
    float onset_regularity = 0;    // 1 - spread of the gaps around the trend / mean gap, 0..1
    float onset_slope = 0;         // trend of the gaps, relative change per gap (+: slowing)
    // Jerk: the derivative of the acceleration (g/s)
    float jerk_rms = 0;
    float jerk_peak = 0;
    // Axis relationships
    float axis_share = 0;          // largest eigenvalue / trace of the acceleration covariance
    float axis_dir[3] = {0, 0, 0}; // its unit eigenvector, sign chosen so the largest entry > 0
    float acc_gyro_coupling = 0;   // correlation of the acc and gyro envelopes (0.25 s), -1..1
    // Orientation and stillness
    float gravity[3] = {0, 0, 0};  // unit vector: mean acceleration of the newest second
    float acc_mag_mean = 0;        // mean |acc| of the newest second (g); about 1 at rest
    bool still = false;            // newest second: | |a| - 1 g | < 0.05 g and |gyro| < 8 dps
                                   // (1 g and 8 dps: or the wearer's calibration)
    unsigned clipped = 0;          // samples at the +/-32767 rails
};

// Computes the features of the n samples in s (oldest first). Returns out->ok. Needs at
// least 2 seconds of samples for the rhythm range to fit.
bool compute_features(const ImuSample *s, unsigned n, WindowFeatures *out);
// The stillness check's reference and gyro limit (defaults 1 g and 8 deg/s, what the model was
// trained with); set from the wearer's calibration (rest_calibration.h). Not thread-safe: set
// it from the thread that computes the features.
void features_set_stillness(float ref_g, float gyro_dps);
void features_stillness(float *ref_g, float *gyro_dps);
// (n may be at most imu::kRingLen, the 10 s ring. Not re-entrant: one caller at a time.)

}  // namespace synapsense
