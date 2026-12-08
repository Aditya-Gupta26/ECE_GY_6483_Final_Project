# Ablations and ML experiments

Large synthetic datasets, classifiers trained on them, and ablations: what happens when one
group of features is removed. This is the work behind docs/ROADMAP.md L3-2 (machine-learning
classification), started early on request.

```sh
python3 ablations/build_dataset.py                    # 1000 training + 100 test occurrences of each kind
.venv/bin/python ablations/train_sklearn.py           # models, ablations, unseen activities
.venv/bin/python -I ablations/import_wisdm.py         # convert the WISDM 2019 recordings (real data)
.venv/bin/python -I ablations/eval_external.py        # false alarms on the real recordings
python3 ablations/train.py                            # the same without numpy (small models only)
# -> ablations/results/<dataset tag>/*.md
.venv/bin/python ablations/export_model.py            # the chosen model -> C (seizure_model_params.h)
python3 ablations/explore_persistence.py              # how long to confirm (results/persistence_ablation.md)
python3 ablations/explore_rhythm.py                   # which rhythm measure (results/rhythm_ablation.md)
python3 ablations/explore_sequence.py                 # the safety net's sequence evidence (DetectorL2 paths 2-4;
                                                      #   docs/EVALUATION.md "Sequence evidence")
```

`.venv` is a project-only Python 3.13 environment with numpy and scikit-learn
(`/opt/homebrew/bin/python3.13 -m venv .venv && .venv/bin/python -m pip install numpy scikit-learn`;
Homebrew's Python 3.14 cannot run pip on this Mac because its `pyexpat` is broken).
The public datasets are in `ablations/external/` (not committed): WISDM 2019 (UCI 507,
CC BY 4.0), the UCI wrist-accelerometer ADL dataset (UCI 283) and UEA "Epilepsy".

Generated data lives in `ablations/cache/`, which is not committed. Everything is
deterministic (fixed seeds), so the same commands rebuild the same data.

## What is in the dataset

- **The kinds.** Seizure sequences, plus 19 everyday activities, from `tools/synth_eval.py`:
  brushing (three levels), hand shake, clapping, shaking water off, walking, running, hair
  brushing, typing, wrist drops, rest, scrubbing, stirring, eating, hammering, cycling, car
  ride and sleep.
- **Randomisation.** Every occurrence gets its own seed, a random watch angle on the wrist (a
  3-D rotation of both sensors) and random sensor offsets.
- **The rows.** Each occurrence is replayed through the real detector code
  (`replay_detector --features`). Every row is one detector run: the features from
  `lib/imu_core/src/features.cpp` exactly as the board computes them, plus the Level 1
  detector's state and score.

## How models are judged

- **Window level:** AUC.
- **Event level, on held-out occurrences.** This is what matters.
  - The model's probability goes through a persistence rule like a detector's (8 of the last
    10 runs).
  - The threshold is the lowest that keeps false alarms at or below 0.5 per hour on the test
    activities.
  - It reports seizures detected, latency, and false alarms by activity, next to the Level 1
    detector on the same occurrences.
- **Ablations:** each feature group removed in turn.
- **Unseen activities:** train without one activity, then count false alarms on it. This
  tests how the model copes with activities nobody recorded.

## Read the results with care

- **Synthetic positives.** A model trained here learns the generator's picture of a seizure
  (the published ranges in `reports/Strengthening tonic clonic detection.md`), not real
  seizures.
- **Generator shortcuts.** The first dataset taught a decision tree "perfectly one-axis
  motion means seizure", purely an artefact of the generator (now fixed, see
  docs/EVALUATION.md).
- **What the results are good for:** comparing features and models with each other, and
  finding which everyday activities are hard. They are not a sensitivity figure.
- **Better negatives.** Public recordings of real activities (WISDM, UCI-ADL wrist) would
  make the negatives real. They are not downloaded yet.

## Results so far (dataset cc741c00bb, 2026-12-07)

**Synthetic test** (2,000 held-out occurrences, `results/cc741c00bb/report_sklearn.md`):

| Detector | Seizures detected | False alarms per hour |
|---|---|---|
| Level 1 | 42 of 100 | 4.55 |
| Every scikit-learn model | about 100 of 100 | about 0 |

Removing any single feature group changes almost nothing. **That is too good to trust:** the
synthetic task is too easy. A model trained without one activity false-alarms on it (54 of
100 vigorous-brushing occurrences), so it rejects only what it has seen.

**Real recordings** (WISDM, 44 h, 907 recordings, no seizures,
`results/cc741c00bb/real_false_alarms_wisdm.md`):

| Detector | False alarms per hour | Where they came from |
|---|---|---|
| Level 1 | 0.57 | clapping, dribbling, jogging, brushing teeth |
| Logistic regression | **0.07** | |
| Neural network | 0.25 | |
| Gradient boosting | 0.39 | clapping |
| Random forest | 1.16 | almost all clapping |

**Lesson:** the more flexible the model, the more it learned the generator, and the worse it
did on real activity it had never seen. The simplest model did best. Small, explainable
models that can run on the board (ROADMAP L3-2) are the right direction. How any of these
would do on real seizures is unknown.
