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
  alerts inside it, or up to 40 s after it, are reported separately. The 40 s exist because
  Level 2's safety net can alert once the wrist has lain still for 20 s after the motion.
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
move one alert by 3 s. Since the Level 2 firmware every status line carries the run time
(`"t"`), and `--times-from-board` replays those exact times. **On the board (2026-12-07 and -08):**

| Recording | Board decisions compared | Same state | Same alert | Largest score difference |
|---|---|---|---|---|
| 150 s at rest (`xiao_integrated_rec`) | 149 | 100% | 100% | 0 |
| The self-test (`xiao_hil`), replayed with `--hil` (the same injected motion) | 85 | 100% | 100% | 1 |
| **On the wrist** (2026-12-08): palm turns, forearm raises, knocks, stepping on the spot, typing (`2026-12-08_wrist_native_functions_1`) | 149 | 100% | 100% | 0 |
| **On the wrist**: palm turns, watch-check raises, taps, rest (`..._2`) | 100 | 100% | 100% | 0 |

The board and the replay agree decision by decision, including the self-test's alert at
31.2 s by the model. (The host test predicts 28 s for the same motion: it runs the detector
at other moments relative to the motion. The board's own run times give 31.2 s on the host
too.)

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
| **Seizure-window model** | Logistic regression over 21 features (`seizure_model.h`), trained on the synthetic set by `ablations/export_model.py`. On the board it matches scikit-learn to within 1.4e-6 | 8 of the last 10 runs with probability ≥ 0.5 (path 1) |
| **Safety net** | The Level 1 score: 16 of the last 20 runs ≥ 70 means strong, sustained rhythm | Then it **waits for what a convulsive seizure does next** (below): slowing jerks (path 2), 5 minutes of rhythm (path 3) or stillness afterwards (path 4) |

Behaviour around those rules:
- A Candidate gives up after 5 runs with no hit of either kind (unless the net is waiting).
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

### Sequence evidence for the safety net (ROADMAP L2-3)

Before this, **every** remaining false alarm came from the safety net, which alerted as soon as
16 of 20 runs were strong: hand shakes, hair brushing, scrubbing, jogging, dribbling,
clapping. The model raised none of its own (one was hidden behind a safety-net alert). The
net now waits for the sequence of a convulsive seizure (research report:
`reports/Strengthening tonic clonic detection.md`):

| Path | Evidence | Rule |
|---|---|---|
| 2 | **The jerks slow down** (clonic slowing; healthy people could not fake it, Conradsen 2013) | Over the last 20 runs the jerk rate falls steadily (Kendall's tau ≤ −0.6) and by at least 15% (Theil-Sen fit), and the rhythm frequency `f_dom` falls too. A run's jerk rate counts only within 25% of its `f_dom` |
| 3 | **The rhythm goes on** | 5 minutes after the net started waiting (the emergency threshold), with no break over 30 s |
| 4 | **Stillness afterwards** (immobility after about 9 in 10 convulsive seizures) | The wrist becomes still within 30 s of the last strong run and stays still for 20 s |

The net gives up 30 s after the last strong run unless the wrist is lying still. Rest *before*
an episode was measured and dropped: the hand-shake tests start from a desk as often as
seizures start from rest (`explore_sequence.py`).

**How the rule was found** (`python3 ablations/explore_sequence.py`, about 4 minutes). It replays
every recording through the firmware code, runs the same state machine in Python, and:
- **Firmware vs Python:** identical alert times and paths on all 993 recordings, model on and
  model off (`--check`, in `verify.sh`, does this on the synthetic set and the team's
  recordings).
- **Which frequency to watch.** Five signals at the same thresholds:

  | Signal | Slowing seen in clonic phases | Safety-net false alarms (model off) |
  |---|---|---|
  | Jerk onset rate | 24/24, median 12.1 s after the jerking starts | 2 |
  | `f_dom` | 24/24, 5.3 s (too early to be slowing: it reacts to the start of jerking) | 2 |
  | `f_mag` | 24/24, 15.4 s | 1 |
  | Onset rate within 25% of `f_dom` | 24/24, 12.5 s | 0 |
  | ... and `f_dom` falling (**chosen**) | 24/24, 12.5 s | 0 |

  Why both checks: on smooth shaking the onset counter sees two jerk peaks per cycle below
  about 4.5 Hz and gradually one above, so a cadence **speeding up** reads as a jerk rate
  halving. Without the checks a smooth 3.5→5.5 Hz shake alerted as "slowing" (host test).
- **Thresholds** (tau ≤ −0.6, change ≤ 0.85) were fixed before the sweep; with the checks every
  setting from −0.4 to −0.7 and 0.80 to 0.90 gives 0 safety-net false alarms.
- **Stillness window.** In the synthetic seizures that reach the net, stillness starts 18–80 s
  after the last strong run, because the last clonic jerks are too slow for the Level 1 score
  (below 1.5 Hz). A first version that required stillness within 5 s of it would have missed
  all of them; the host tests caught that. 30 s was chosen: 45 or 60 s detected nothing more
  and added false alarms on the joined recordings below.
- **Vigorous activity then rest** (the risk for path 4): each WISDM subject's jogging,
  dribbling, clapping, kicking, catch, brushing, folding, walking and stairs joined to the same
  subject's sitting or standing (898 recordings, 89 h).

**Results** (`run_eval.py --level 2`, `explore_sequence.py`; the exact firmware code):

| | Level 1 | Level 2 before | **Level 2 with the sequence gate** |
|---|---|---|---|
| Synthetic seizure sequences | 6 of 24 | 24 of 24, latency median 7.6 s, max 9.1 s | **24 of 24, the same latency** (all by the model) |
| Synthetic activities, false alarms | 9 | 6 (hand shake 3, hair brushing 2, scrubbing 1) | **0** |
| **Real activity (WISDM, 45 h), false alarms** | 25 (0.55/h) | 6 (0.13/h): jogging 3, dribbling 2, clapping 1 | **1 (0.02/h)**: jogging, from the model |
| Vigorous activity then rest (WISDM joined, 89 h) | | 13 | **3**: the same jogging twice (model), clapping then sitting (stillness) |
| Team recordings, false alarms (since 2026-12-08 including four short ones on the wrist, 6 min) | 0 | 0 | 0 |
| Hand-shake check episodes, alerts | 3 of 3 | 1 of 3 | 1 of 3 (21 s after the shake, once the board lay still on the desk) |
| Model off: the safety net alone | | 2 of 24 seizures, 12 false alarms | 2 of 24 seizures (by slowing), **0 false alarms** |

**Host tests** (`host_tests/test_detector_l2.cpp`, 39 checks):
- **Seizure-like jerking:** one alert, 8 s after the jerking starts, from the model.
- **A 6 s burst:** no alert. **A pause within an episode:** one alert. **Two episodes:** two.
- **Steady strong shaking, then still:** one alert 21 s after it stops (path 4).
- **The same shaking, then everyday arm movement:** no alert; the net gives up.
- **6 minutes of it:** one alert 316 s in (path 3).
- **Smooth shaking speeding up 3.5→5.5 Hz:** no alert (it is not slowing).
- **Model off, strong jerks that slow into a slow tail, then still:** one alert (path 4),
  with stillness starting 16 s after the last strong run.
- **The trend functions:** unit cases, and the same tau, change and decisions as the Python on
  220 real histories (largest differences 3e-8 and 1.1e-6).
- **Faults:** never an alert. **The self-test motion:** an alert at 28 s (31.2 s at the
  board's run times).

Breaking the rule on purpose (no `f_dom` check, no 25% agreement, giving up while the wrist
lies still, stillness not reset by strong rhythm, alerting as soon as the net is reached)
fails the host tests or the firmware-vs-Python check, every one.

**Read with care:**
- **Every seizure here is synthetic.** The model has never seen a real one.
- **For clonic jerking, the model is the detector.** Short jerks rarely reach a Level 1 score of
  70, so the safety net alone catches 2 of the 24 synthetic seizures, before and after this
  change. The net is the backstop for strong, sustained rhythm the model doesn't recognise.
- **Path 3 was not testable on real data:** WISDM recordings last 3 minutes. One subject's
  jogging kept the net waiting for 133 s; a long run like it would alert at 5 minutes. The
  planned LED prompt (ROADMAP L2-8) is the answer: the wearer cancels it.
- **Path 4's risk is a vigorous activity followed by sitting completely still** (1 in 89 h of
  joined recordings).
- **The model leans on how peaky the motion is and on slower jerk rates.** Both are features
  of real clonic jerking, and also of how the generator draws a jerk.
- **What would test it for real:** real recordings of seizures, which need a clinical partner.

**The self-test changed.** `xiao_hil` injects 30 s of seizure-like jerking (20–50 s,
`lib/imu_core/src/hil_motion.h`) instead of 15 s of a 3 Hz sine. **On the board
(2026-12-07):** one alert at 31.2 s by the model, the LED blinking for 6 s, the event kept
for a phone; the IMU power cut at 60 s gave invalid windows and no alert, and the sensor was
back by 66 s (140 samples counted as missed). The replay with `--hil` reproduces all 85
decisions.

## Two-stage alert (2026-12-08)

The detector's model alerts go to the phone at once; its safety-net (rule-based) alerts
only if the wearer does not answer on the watch (`include/two_stage.h`, docs/ROADMAP.md
L2-8; team decision 2026-12-08, after the first version asked for every alert). The evaluation above scores the detector's
own alerts, which are unchanged; what the wearer sees is measured here
(`host_tests/test_two_stage.cpp`, 174 checks: the gesture on its own, the two-stage rules
on scripted detector results, and the whole chain on synthetic motion: samples at 52 Hz,
the 6D position emulated from the accelerometer at three thresholds (0.5, 0.71 and
0.87 g, since the chip's exact rule is not published), the gesture fed every sample, the
Level 2 detector every second).

| Case | Result |
|---|---|
| Synthetic seizure jerking | the model's alert 8.0 s after the jerking starts, no question (with the roadmap's design, every alert asking: prompt 3.0 s and alert 18.0 s after the start) |
| 30 s of strong shaking, then rest (the safety net's case) | the net decides 21 s after the shaking stops and asks; nobody answering: the alert 15 s later; the gesture 1 s after the blue LED starts: cancelled 8 s after the prompt, no alert |
| The gesture motion itself | completed once; the detector's score stays under 35, so it is accepted |
| Jerking that also turns the wrist randomly (20 seeds × 3 thresholds) | prompted in 60 of 60 runs; **no gesture seen and no cancel, ever** (no alert in 24 runs: this invented motion is harder for the model; an observation, not a sensitivity figure) |
| Jerking, then lying still | never cancelled; one alert |
| Gesture rules | four holds, 0.3 s holds, 50 °/s "holds", 12 s sequences and 2 minutes lying still never count; a 35 °/s hand tremor, 2 s holds (8.9 s in all), a pause or a wobble in one position are fine; looking at the LED first, still or not, costs nothing |
| A gesture under way when the window closes | finishes within 10 s more: cancelled; one that stalls: the alert when it stalls; one begun after the window, a single turn (an arm rolling over), or a half-made gesture left from before the question: no extra time; a half-made gesture expires 10 s after it began |
| A slow flip sequence recorded on the wrist (`2026-12-08_wrist_gesture_attempt`, 2 s holds, 9 s, ending 1 s after the window) | accepted at every 6D threshold (rejected by the first limits: 6 s, 30 °/s, no extra time) |

**On the board (2026-12-08, `xiao_integrated_rec`, serial `P` test prompts):** with no
answer, the test event came 15.2 and 15.4 s after the prompt and the LED went red; the Mac
received `P,1` … `T,2` and `P,3` … `T,4` over Bluetooth, and about 4.9 live lines a second
(flags 27 = prompt showing and alert held, during the window). With the gesture
(`2026-12-08_wrist_gesture_accepted`): recognised 9.8 s into the window, `C,1`, green, no
test event; `gestures=1` in the status line.

**Not yet measured:** that the gesture never fires in everyday recordings or acted
seizures (ROADMAP L2-8 "Done when"), and how reliably other wearers make it.

## First-wear calibration (2026-12-08)

The calibration (`lib/imu_core/src/rest_calibration.h`) changes only the stillness check
(the model's `still` input and the safety net's "lying still afterwards" path); the
evaluation above runs with the defaults (1 g, 8 °/s), so its numbers do not change.

| Case | Result |
|---|---|
| Stillness check on a resting wrist, default (wrist recordings of 2026-12-08) | held in 20 of 43, 6 of 8 and 9 of 13 seconds: the board reads 1.02-1.025 g at rest (1.020 g on the desk too) and the tremor passes 8 °/s |
| The same with the calibration measured from 15 s of that recording | 1.024 g, tremor 95th percentile 8.25 °/s, limit 12.4 °/s: still in 28 of 43 seconds (the others had real hand movement, up to 47 °/s); 1.025 g, limit 13.1 °/s: 12 of 13 |
| Synthetic resting wrist, 1.024 g and 4 °/s tremor | still in 0% of seconds before, 100% after; jerking never still, calibrated or not |
| Refusals | a 60 °/s sample (moved), a reading outside 0.95-1.05 g, fewer than 600 samples: nothing changes |
| Stored record | round trip; erased flash, a flipped bit, another version and out-of-bounds values are refused (defaults used) |

(`host_tests/test_calibration.cpp`, 34 checks; the command flow through `src/main_xiao.cpp`
in `tests_independent/glue`, `calibration`.) **On the board (2026-12-08):** started from the
dashboard; the board reported the bootloader at `0xF4000` (the page `0xED000` is below it),
measured 1.013 g at rest and kept the 8.0 °/s limit (a steady arm), saved it (4 samples
missed during the flash write) and reported "stored values in use" afterwards.

**Gesture with the dashboard open (2026-12-08):** a quick answer with holds of 0.48-0.49 s
was not counted (the rule needs 0.5 s) and the test prompt ended in the test event; with
holds of about a second, the gesture was recognised 12.9 s into the window and `C,3` reached
the dashboard. The user instructions now say "about a second".

**Backup-rule simulation on the wrist (2026-12-08):** 17 seconds of strong smooth shaking
(backup score ≥ 70), then rest: the net started waiting, stillness lasted 20 s, the net
decided at 1778.5 s and the watch asked (`P,3`); unanswered, `E,3` followed. The model never
fired. An acted seizure with sharp slowing jerks, in contrast, gave an alert within about
15 s of the jerking, too fast for the net, so from the model (its log fell between two
recordings).
