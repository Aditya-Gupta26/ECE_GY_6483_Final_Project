# Evaluating the detector

Every change to the detector is measured the same way: replay recordings through the real
detector code and count detections, latency and false alarms. This is step zero of
`docs/ROADMAP.md` (section 3).

```sh
python3 tools/run_eval.py                    # run and compare with the baseline (also in verify.sh)
python3 tools/run_eval.py --verbose          # one line per file
python3 tools/run_eval.py --update-baseline  # accept the current results as the new baseline
```

## The pieces

| Piece | What it does |
|---|---|
| `tools/replay/replay_detector.cpp` | Replays a recording through `src/motion_detector.cpp` exactly as `loop()` runs it: a wake-up every 10 ms, the detector once at least 1000 ms have passed, the newest 208 samples, the clock read after the copy. With a label file it scores the run. `--compare-board` compares the replay with the detector output stored in the recording |
| `tools/synth_eval.py` | Generates the synthetic set (fixed seeds): 24 seizure sequences and 3 files of each of 19 everyday activities, each with a label file |
| `data/eval/recordings.csv` | The real recordings in the evaluation, with their label files in `data/recordings/` |
| `data/eval/baseline.json` | The accepted result for every file. `run_eval.py` fails on any regression against it |

**Labels.** `<recording>.labels.csv` lines are `start_ms,end_ms,label`.
- A label containing `seizure` is a positive: the whole sequence, including any stillness
  afterwards.
- `clonic_start` marks when the jerking starts; latency is measured from it.
- A label starting with `check` (our hand-shake tests) is neither a positive nor a negative:
  alerts inside it are reported separately.
- Everything else is negative time.

**Regression rules.** The run fails if:
- a detected seizure is no longer detected;
- a latency grows by more than 1 s;
- a file gains a false alarm.

## How well the replay matches the board

On `data/recordings/2026-12-06_phone_shake_tests.csv` (877 detector outputs stored by the
board), the replay gives:
- the same 3 alerts;
- the same state in 98.7–99.3% of seconds;
- a score within 5 points in 97.5–98.3%.

What the replay doesn't know is exactly when the board ran each check, and that is enough to
move one alert by 3 s. Recordings made with the next firmware will carry the run time in
every status line (`"t"`), and `--times-from-board` then replays those exact times.

## Synthetic data is not clinical data

The seizure sequences follow the ranges in `reports/Strengthening tonic clonic detection.md`:

| Part | Range |
|---|---|
| Tonic phase | 4–60 s, absent in about a quarter |
| Clonic phase | 15–90 s, jerk rate falling from 3.5–6 Hz to 0.7–2 Hz with exponentially growing gaps |
| Amplitude | 0.3–3 g RMS |
| Ending | Cut short in about a third; stillness afterwards in about nine in ten |

They test whether the logic follows the published pattern. They say nothing about how often
the device detects a real seizure.

## Level 1 baseline (2026-12-07)

| Set | Result |
|---|---|
| Synthetic seizure sequences | 6 of 24 detected, latency 4–7 s from the start of jerking |
| Synthetic negatives | False alarms in scrubbing dishes (3 of 3 files), steady hand shake (3 of 3), hair brushing (2 of 3), stirring (1 of 3). None in gentle, normal or vigorous brushing, clapping, shaking water off, walking, running, typing, wrist drops, rest, eating, hammering, cycling, a car ride or sleep |
| Real recordings | 0 false alarms in about 1.1 h of desk recordings; 3 alerts in the 3 hand-shake check episodes |

**What the baseline shows about the Level 1 detector:**
1. **Weak sequences are missed.** No sequence below about 0.9 g RMS was detected, because
   the intensity scale treats it as weak. Lowering the scale would let brushing through:
   vigorous brushing is in the same range.
2. **Jerks that vary in direction are missed.**
   - The rhythm measure correlates the raw axes, so it only recognises jerks that repeat in
     the same direction.
   - With a direction spread of about 0.25 or more (around 15°), not even 2 g sequences were
     detected.
   - How much real clonic jerks vary in direction is not published. The synthetic set covers
     0.05–0.3.
3. **Strong but fast-slowing sequences are missed.** The score reaches 70–73 and falls within
   3 s while the jerks are still strong. The rhythm measure assumes one steady rate across
   the 4 s window, so it marks down jerking whose rate is changing: exactly the slowing that
   real clonic jerking shows.

**What Level 2 needs** (L2-3): a rhythm measure that doesn't depend on direction and copes
with a changing rate. For example, time the jerks from the acceleration magnitude and look at
how their intervals evolve, instead of one autocorrelation peak.

**A generator lesson.** The first version of the synthetic set made every jerk, and every
brushing stroke within one tooth surface, perfectly one-axis. A decision tree trained on it
learned "axis share = 1.000 means seizure", which is a property of the generator, not of
seizures. Jerks now vary in direction, with a sideways part, and strokes are elliptical.
Any model trained on synthetic data must be checked for shortcuts like this.

## Level 2 detector (2026-12-07)

`synapsense::DetectorL2` in `src/motion_detector.cpp`. The firmware's default on the
`Level2` branch is `SYNAPSENSE_DETECTOR_LEVEL=2`; Level 1 remains available and is still
fully tested. Every second it computes the window features (`lib/imu_core/src/features.h`)
and two pieces of evidence:

| Evidence | What it is | Alert rule |
|---|---|---|
| **Seizure-window model** | Logistic regression over 21 features (`seizure_model.h`), trained on the synthetic set by `ablations/export_model.py`. On the board it matches scikit-learn to within 1.4e-6 | 8 of the last 10 runs with probability ≥ 0.5 |
| **Safety net** | The Level 1 score | 16 of the last 20 runs ≥ 70. Strong, sustained rhythm alerts even if the model has never seen anything like it |

Behaviour around those rules:
- A Candidate gives up after 5 runs with no hit of either kind.
- One alert per episode. It re-arms after 10 s with no hits and a Level 1 score of 35 or less.
- The reported score is the larger of 100 × the probability and the Level 1 score.

**Why this design** (the ablations in `ablations/results/`):
- **Rhythm alone could not fix the old score.** A better rhythm measure helped, but the
  multiplicative score caps weak jerking below 70 (`rhythm_ablation.md`).
- **Longer confirmation alone lost seizures** with the old score, while it cut real false
  alarms by three quarters (`persistence_ablation.md`).
- **On real activity the simplest model was best.** Logistic regression with the new
  direction-independent and jerk-timing features raised 1 false alarm in 44 h. More flexible
  models learned the generator and did worse before those features existed
  (`real_false_alarms_wisdm.md`).

**Results**, from `python3 tools/run_eval.py --level 1|2`, the exact firmware code:

| | Level 1 | Level 2 |
|---|---|---|
| Synthetic seizure sequences | 6 of 24 | **24 of 24**, latency median 7.6 s, max 9.1 s |
| Synthetic activities, false alarms | 9 | 6 (hand shake 3, hair brushing 2, scrubbing 1) |
| **Real activity (WISDM, 45 h), false alarms** | 25 (0.55/h) | **6 (0.13/h)**: jogging 3, dribbling 2, clapping 1 |
| Team recordings, false alarms | 0 | 0 |
| Hand-shake check episodes, alerts | 3 of 3 | 1 of 3 |

**Host tests** (`host_tests/test_detector_l2.cpp`, 17 checks):
- **Seizure-like jerking:** one alert, 8 s after the jerking starts, from the model.
- **Steady strong shaking:** one alert at 16 s, from the safety net.
- **A 6 s burst:** no alert.
- **A pause within an episode:** still one alert.
- **Two episodes:** two alerts.
- **Faults:** never an alert.
- **The new self-test motion:** an alert at 28 s.

Disabling either path on purpose fails the tests.

**Read with care:**
- **Every seizure here is synthetic.** The model has never seen a real one.
- **The safety net is the backstop.** Sustained strong rhythm alerts within about 20 s
  whatever the model says. It's also where most remaining false alarms come from (steady
  shaking, jogging), by design.
- **The model leans on how peaky the motion is and on slower jerk rates.** Both are features
  of real clonic jerking, and also of how the generator draws a jerk.
- **What would test it for real:** real recordings of seizures, which need a clinical partner.

**The self-test changed.** `xiao_hil` now injects 30 s of seizure-like jerking (20–50 s,
`lib/imu_core/src/hil_motion.h`) instead of 15 s of a 3 Hz sine. On the host it gives one
alert at 28 s. It has not yet run on the board.
