// hil_motion.h - synthetic seizure-like jerking for the hardware self-test (env xiao_hil):
// 20-50 s of IMU time, 3 g jerks slowing from ~5 Hz to 1.5 Hz. Only the detector's window
// copy is changed; the recording stays real.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

void hil_motion_inject(ImuSample *w, uint32_t n);

// The same jerks starting at start_ms (the serial demo command D).
void hil_motion_inject_from(ImuSample *w, uint32_t n, uint32_t start_ms);

// 30 s of steady strong shaking from start_ms (demo command B): the backup rule catches it,
// the model does not. The real samples after it decide whether the wrist is lying still.
void hil_shaking_inject(ImuSample *w, uint32_t n, uint32_t start_ms);
