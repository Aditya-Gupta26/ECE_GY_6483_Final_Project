# Ablations and ML experiments

Large synthetic datasets, classifiers trained on them, and ablations: what happens when one
group of features is removed. This is the work behind docs/ROADMAP.md L3-2 (machine-learning
classification), started early on request.

```sh
python3 ablations/build_dataset.py              # 1000 training + 100 test occurrences of each kind
python3 ablations/train.py                      # models, ablations, unseen activities
# -> ablations/results/<dataset tag>/report.md and the trained models (JSON)
```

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
