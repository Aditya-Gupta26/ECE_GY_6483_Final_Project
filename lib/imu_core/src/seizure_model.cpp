// seizure_model.cpp - see seizure_model.h.
#include "seizure_model.h"

#include <math.h>

#include "seizure_model_params.h"

namespace synapsense {
namespace {
inline float lg(float v) { return logf(v + 1e-3f); }
}  // namespace

static_assert(model::kFeatures == 21, "seizure_model_inputs() fills 21 inputs");

void seizure_model_inputs(const WindowFeatures &f, float x[21])
{
    // order: ablations/train.py ALL (and model::kSeizureModelFeatures)
    x[0] = lg(f.acc_rms);
    x[1] = lg(f.gyro_rms);
    x[2] = lg(f.acc_rms_1s);
    x[3] = lg(f.gyro_rms_1s);
    x[4] = lg(f.acc_p2p);
    x[5] = lg(f.gyro_p2p);
    x[6] = f.rhythm;
    x[7] = f.f_dom;
    x[8] = lg(f.jerk_rms);
    x[9] = lg(f.jerk_peak);
    x[10] = f.jerk_peak / (f.jerk_rms + 1e-3f);
    x[11] = f.axis_share;
    x[12] = f.acc_gyro_coupling;
    x[13] = f.acc_mag_mean;
    x[14] = f.still ? 1.0f : 0.0f;
    x[15] = f.rhythm_mag;
    x[16] = f.f_mag;
    x[17] = f.onset_regularity;
    x[18] = f.onset_rate;
    x[19] = f.onset_slope;
    x[20] = static_cast<float>(f.onsets);
}

float seizure_probability(const WindowFeatures &f)
{
    if (!f.ok) return 0.0f;
    float x[21];
    seizure_model_inputs(f, x);
    float s = model::kBias;
    for (unsigned i = 0; i < model::kFeatures; i++) s += model::kWeight[i] * (x[i] - model::kMean[i]) / model::kScale[i];
    if (s > 30.0f) s = 30.0f;
    if (s < -30.0f) s = -30.0f;
    return 1.0f / (1.0f + expf(-s));
}

}  // namespace synapsense
