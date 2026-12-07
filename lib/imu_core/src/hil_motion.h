// hil_motion.h - the synthetic motion of the hardware self-test (env xiao_hil) for the
// Level 2 detector: 30 s of seizure-like jerking from 20 s to 50 s of IMU time - short jerks
// whose gaps grow by 2% per jerk (about 5 Hz slowing to 1.5 Hz), each in a slightly different
// direction, 3 g peak, the wrist rotating on every jerk. It replaces the samples of the
// detector's window copy only (the recording stays the real, still IMU). A steady sine (the
// Level 1 self-test) is, rightly, not a seizure for the Level 2 model, and 15 s is too short
// for its safety net. host_tests/test_detector_l2.cpp checks the detector alerts on it.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

void hil_motion_inject(ImuSample *w, uint32_t n);
