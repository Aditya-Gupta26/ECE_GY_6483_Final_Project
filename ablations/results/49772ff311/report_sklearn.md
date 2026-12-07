# ML results (scikit-learn), dataset 49772ff311

Synthetic, randomised data (ablations/build_dataset.py). **Not clinical data**: these numbers compare features and models with each other.

Training: 551203 windows (7350 clonic). Test: 2000 held-out occurrences. Event rule: alert when the probability is at or above the threshold in 8 of the last 10 detector runs; the threshold is the lowest that keeps false alarms at or below 0.5/h on the test activities.

## Level 1 detector on the same test occurrences

42/100 detected (42%), latency median 5 s (90%: 6 s), 286 false alarms in 62.9 h (4.55/h)

False alarms by activity: brushing_vigorous 7, hair_brushing 68, hammering 3, hand_shake 100, scrubbing 60, stirring 48

## Models with every feature

| Model | Window AUC | Threshold | Event result | False alarms by activity |
|---|---|---|---|---|
| logistic regression | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) | none |
| decision tree (depth 4) | 0.999 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) | none |
| random forest (100 trees, depth 12) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) | none |
| gradient boosting (histogram) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) | none |
| neural network (MLP 32-16) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) | none |

## Ablations (gradient boosting): each feature group removed

| Removed | Window AUC | Event result |
|---|---|---|
| nothing | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| energy | 1.000 | 100/100 detected (100%), latency median 9 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| amplitude | 0.998 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| rhythm | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| jerk | 0.999 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| axis | 0.999 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| coupling | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| posture | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| magnitude_rhythm | 0.999 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| timing | 0.999 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| only energy (everything else removed) | 0.994 | 100/100 detected (100%), latency median 11 s (90%: 22 s), 31 false alarms in 62.9 h (0.49/h) |
| only amplitude (everything else removed) | 0.958 | 35/100 detected (35%), latency median 7 s (90%: 12 s), 22 false alarms in 62.9 h (0.35/h) |
| only rhythm (everything else removed) | 0.913 | 28/100 detected (28%), latency median 42 s (90%: 58 s), 7 false alarms in 62.9 h (0.11/h) |
| only jerk (everything else removed) | 0.984 | 75/100 detected (75%), latency median 9 s (90%: 33 s), 13 false alarms in 62.9 h (0.21/h) |
| only axis (everything else removed) | 0.898 | 0/100 detected (0%), latency median nan s (90%: nan s), 3 false alarms in 62.9 h (0.05/h) |
| only coupling (everything else removed) | 0.897 | 85/100 detected (85%), latency median 34 s (90%: 49 s), 30 false alarms in 62.9 h (0.48/h) |
| only posture (everything else removed) | 0.833 | 23/100 detected (23%), latency median 8 s (90%: 15 s), 13 false alarms in 62.9 h (0.21/h) |
| only magnitude_rhythm (everything else removed) | 0.975 | 76/100 detected (76%), latency median 17 s (90%: 28 s), 26 false alarms in 62.9 h (0.41/h) |
| only timing (everything else removed) | 0.999 | 100/100 detected (100%), latency median 9 s (90%: 10 s), 0 false alarms in 62.9 h (0.00/h) |

## Unseen activities (gradient boosting trained without one activity)

| Left out of training | False alarms on it | Overall event result |
|---|---|---|
| brushing_vigorous | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| scrubbing | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| hand_shake | 4 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 4 false alarms in 62.9 h (0.06/h) |
| hair_brushing | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| stirring | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| clapping | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| running | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |

Run time 55 s.
