// seizure_model.h - the Level 2 seizure-window model (docs/ROADMAP.md L2-4, L3-2).
//
// A logistic regression over 21 features of one window (features.h), trained offline on the
// synthetic dataset and exported by ablations/export_model.py into seizure_model_params.h.
// It gives the probability that the window is clonic jerking. On 44 h of real everyday
// activity (WISDM 2019) it raised 1 false alarm with an 8-of-10 confirmation; it has only
// ever seen SYNTHETIC seizures, which is why the detector keeps a rule-based safety net.
#pragma once
#include "features.h"

namespace synapsense {

// The model's input vector, derived from the window features exactly as
// ablations/train.py derive() does (logs of the energies, the jerk ratio, ...).
void seizure_model_inputs(const WindowFeatures &f, float x[21]);

// Probability (0..1) that the window is clonic jerking. 0 if the features are not ok.
float seizure_probability(const WindowFeatures &f);

}  // namespace synapsense
