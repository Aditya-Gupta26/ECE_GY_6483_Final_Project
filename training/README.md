# Training

How the seizure model in the firmware was trained, and how to train it again. The model is
a logistic regression over 21 features of a 4-second window. It is exported as C to
`lib/imu_core/src/seizure_model_params.h`, and the board computes it exactly as
scikit-learn does (to within 1.4e-6).

## Setup

The scripts need Python 3 with numpy and scikit-learn (tested with Python 3.13):

```sh
python3 -m venv .venv
.venv/bin/python -m pip install numpy scikit-learn
```

## Training the model

Build the dataset. It is written to `training/cache/`, which is not committed. The seeds are fixed, so the same command always builds the same data.

```sh
python3 training/build_dataset.py
```

Compare the models. The report goes to `training/results/<dataset>/report_sklearn.md`.

```sh
.venv/bin/python training/train_sklearn.py
```

Export the chosen model to C, then run the checks, which compare the C model with
scikit-learn on 200 windows:

```sh
.venv/bin/python training/export_model.py
sh verify.sh
```

`train.py` holds the definitions the other scripts share (features, targets, how a model is
scored as a detector). It also runs on its own without numpy, for small models.

## The dataset

Each occurrence is a synthetic recording from `tools/synth_eval.py`: a seizure sequence or
one of 19 everyday activities (brushing teeth at three strengths, hand shaking, clapping,
shaking water off, walking, running, hair brushing, typing, wrist drops, rest, scrubbing,
stirring, eating, hammering, cycling, a car ride and sleep). Every occurrence has its own
seed, a random angle of the watch on the wrist and random sensor offsets.

Each occurrence is replayed through the firmware's own detector code
(`tools/replay/replay_detector.cpp --features`), so every row holds the features exactly as
the board computes them. The model in the firmware was trained on dataset `49772ff311`:
551,203 windows, 7,350 of them clonic jerking. Because so few windows are seizures, the
classes are weighted to balance.

## How models are judged

What counts is how a model behaves as a detector, not how it scores single windows. On
held-out occurrences, a model's probability goes through the same rule as on the board (an
alert when 8 of the last 10 runs are 0.5 or more), and we count seizures detected, the delay,
and false alarms for each activity.

The synthetic test set is too easy: every model detects all 100 test seizures with no false
alarms. So the models are also run on 45 hours of real everyday activity from other people's
smartwatches (WISDM 2019, below). Nobody in it had a seizure, so every alert is a false
alarm.

| Detector | False alarms in 45 h of real activity |
|---|---|
| Rule-based score alone | 25 (clapping, dribbling, jogging, brushing teeth) |
| Logistic regression (in the firmware) | 1 (jogging) |
| Random forest | 0 |
| Gradient boosting | 0 |
| Neural network | 2 (clapping) |

On an earlier version of the features, the more flexible models did clearly worse on real
activity (random forest 1.16 false alarms per hour against 0.07 for logistic regression),
because they had learned the synthetic generator. With the current features they are close.
We kept logistic regression: it is small, every weight can be read, and it was the most
reliable when the features were weaker.

## Read the results with care

A model trained here learns the generator's picture of a seizure, not real seizures. It
can also learn the generator's shortcuts: an early version of the generator made every jerk
perfectly one-axis, and a decision tree learned that this meant seizure. So these numbers
are good for comparing features and models and for finding which activities are hard. They
are not a sensitivity figure. How the model does on real seizures is unknown.

## Real everyday activity (WISDM 2019)

WISDM 2019 (UCI dataset 507, CC BY 4.0, Weiss, Fordham University) has 51 people doing 18
activities for about 3 minutes each with a smartwatch on the dominant wrist. Download it
from the UCI Machine Learning Repository and unpack it so that
`training/external/wisdm2019/wisdm-dataset/raw/watch/` exists. Then convert it and count the
false alarms:

```sh
.venv/bin/python -I training/import_wisdm.py
.venv/bin/python -I training/eval_external.py
```

Once converted, `tools/run_eval.py` also replays the detector on these recordings. They were
sampled at 20 Hz, so the fast detail in a jerk is weaker than the board would measure.

The 907 recordings add up to 45.3 hours, which is what `tools/run_eval.py` reports.
`eval_external.py` reports 44.1 hours because it counts from each recording's first full
4-second window, about 5 seconds in. The false alarms are the same either way, since
nothing can alert before the first window.

## The safety net's rules

```sh
python3 training/safety_net.py
```

This is the study behind the rule-based safety net's sequence evidence (the jerks slowing
down, stillness afterwards, or 5 minutes of rhythm). It replays
every recording through the firmware code and runs the same rules in Python. With `--check`,
which `verify.sh` runs, it only checks that the firmware and the Python give the same alerts.
`--write-vectors` regenerates the C++ test vectors in `host_tests/rate_trend_vectors.h`.
