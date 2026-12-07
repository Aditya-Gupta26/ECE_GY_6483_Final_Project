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
| Synthetic seizure sequences | 9 of 24 detected, latency 4.1–7.2 s from the start of jerking |
| Synthetic negatives | False alarms in scrubbing dishes (3 of 3 files), steady hand shake (3 of 3), hair brushing (2 of 3), vigorous brushing (1 of 3), stirring (1 of 3). None in gentle or normal brushing, clapping, shaking water off, walking, running, typing, wrist drops, rest, eating, hammering, cycling, a car ride or sleep |
| Real recordings | 0 false alarms in about 1.1 h of desk recordings; 3 alerts in the 3 hand-shake check episodes |

**What the baseline shows:**
1. **Weak sequences are missed.** Every sequence below about 0.8 g RMS was missed, because
   the intensity scale treats them as weak. Lowering the scale would let brushing through:
   vigorous brushing is in the same range.
2. **Strong but fast-slowing sequences are missed** (seizures 007 and 011, about 2 g). The
   score reaches 70–73 and then falls within 3 s, while the jerks are still strong. The
   rhythm measure assumes one steady rate across the 4 s window, so it marks down jerking
   whose rate is changing, which is exactly the slowing that real clonic jerking shows. The
   Level 2 rhythm and sequence work (L2-3) has to fix this.
