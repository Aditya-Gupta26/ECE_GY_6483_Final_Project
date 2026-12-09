// seizure_model.h - the Level 2 seizure-window model: logistic regression over 21 window
// features (training/export_model.py). Trained on synthetic seizures only, hence the safety net.
#pragma once
#include "features.h"

namespace synapsense {

// The model's inputs, derived as in training/train.py derive().
void seizure_model_inputs(const WindowFeatures &f, float x[21]);

// Probability (0..1) that the window is clonic jerking. 0 if the features are not ok.
float seizure_probability(const WindowFeatures &f);

}  // namespace synapsense
