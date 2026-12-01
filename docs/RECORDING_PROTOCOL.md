# Recording protocol: real data for B

Goal: labelled recordings of everyday movements and simulated seizures, so B can tune
the detector on real data. (The files in `data/synthetic/` are illustrative only.)

Do this after bring-up tests 1–5 have passed ([BRINGUP_TEST_PLAN.md](BRINGUP_TEST_PLAN.md)).

## Setup

1. Upload the 104 Hz build: `pio run -e xiao_rec104 -t upload`.
   104 Hz keeps more detail; B can test 52 Hz later by filtering and keeping every
   other sample (you can go down from 104 to 52, never up).
2. Fix the XIAO to the wrist (tape or a velcro strap until the enclosure exists).
   Always the same wrist and the same orientation; take a photo and note both in
   `data/recordings/NOTES.md`.
3. USB cable to the laptop, with enough slack not to pull on the arm.

## Making one recording

```sh
pio device monitor -e xiao_rec104 > data/recordings/20261201_AG_walking_01.csv
#   keep still 5 s -> do the activity -> keep still 5 s -> Ctrl+C
python3 tools/check_recording.py data/recordings/20261201_AG_walking_01.csv
```

- File name: `YYYYMMDD_<initials>_<activity>_<take>.csv`.
- Add a line to `data/recordings/NOTES.md`: file, person, wrist, activity, anything unusual.
- The checker must say `RESULT: PASS`. If it reports missed samples or a wrong rate,
  keep the file but tell A. Lines printed by the monitor itself are ignored.
- Size: about 220 KB per minute at 104 Hz.

## What to record

| # | Activity | Length | Takes |
|---|---|---|---|
| 1 | Sitting, arm resting on a table | 2 min | 2 |
| 2 | Lying still | 2 min | 1 |
| 3 | Walking | 2 min | 2 |
| 4 | Jogging on the spot | 1 min | 2 |
| 5 | Brushing teeth (real or mimed) | 1 min | 3 |
| 6 | Typing / using a phone | 2 min | 1 |
| 7 | Clapping | 30 s | 2 |
| 8 | Vigorous hand waving | 30 s | 2 |
| 9 | Dropping the wrist onto a soft surface, 10 times | 30 s | 1 |
| 10 | **Simulated tonic-clonic seizure** (below) | ~90 s | 5 |

Activities 3–9 are the false-alarm sources named in the project brief.

### Simulated seizure (activity 10)

Safety first: do it sitting or lying on a bed or mat, keep the arm clear of hard
objects, and stop if anything hurts.

1. 10 s still.
2. ~10 s "tonic": stiffen the arm and hold it tense (a fine tremor is fine).
3. 30–60 s "clonic": rhythmic jerks, fast at first (about 4–5 per second) and slowing
   to 1–2 per second, getting weaker.
4. 20 s lying still.

Write the approximate phase times in `NOTES.md`. Vary intensity between takes.

## Known limits

- The USB cable changes how the arm moves. Once the enclosure, battery and BLE work,
  repeat the key recordings untethered.
- A person imitating a seizure is not a seizure. These recordings test the mechanics
  of detection and false-alarm rejection, not clinical accuracy.
