# ML results (scikit-learn), dataset cc741c00bb

Synthetic, randomised data (ablations/build_dataset.py). **Not clinical data**: these numbers compare features and models with each other.

Training: 551203 windows (7350 clonic). Test: 2000 held-out occurrences. Event rule: alert when the probability is at or above the threshold in 8 of the last 10 detector runs; the threshold is the lowest that keeps false alarms at or below 0.5/h on the test activities.

## Level 1 detector on the same test occurrences

42/100 detected (42%), latency median 5 s (90%: 6 s), 286 false alarms in 62.9 h (4.55/h)

False alarms by activity: brushing_vigorous 7, hair_brushing 68, hammering 3, hand_shake 100, scrubbing 60, stirring 48

## Models with every feature

| Model | Window AUC | Threshold | Event result | False alarms by activity |
|---|---|---|---|---|
| logistic regression | 1.000 | 0.5 | 100/100 detected (100%), latency median 7 s (90%: 8 s), 5 false alarms in 62.9 h (0.08/h) | brushing_vigorous 1, cycling 1, hammering 3 |
| decision tree (depth 4) | 0.984 | 0.98 | 0/100 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 62.9 h (0.00/h) | none |
| random forest (100 trees, depth 12) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) | none |
| gradient boosting (histogram) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) | none |
| neural network (MLP 32-16) | 1.000 | 0.5 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) | none |

## Ablations (gradient boosting): each feature group removed

| Removed | Window AUC | Event result |
|---|---|---|
| nothing | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| energy | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| amplitude | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| rhythm | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| jerk | 1.000 | 100/100 detected (100%), latency median 7 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| axis | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| coupling | 0.999 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| posture | 1.000 | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| only energy (everything else removed) | 0.994 | 98/100 detected (98%), latency median 13 s (90%: 23 s), 26 false alarms in 62.9 h (0.41/h) |
| only amplitude (everything else removed) | 0.958 | 35/100 detected (35%), latency median 7 s (90%: 12 s), 23 false alarms in 62.9 h (0.37/h) |
| only rhythm (everything else removed) | 0.912 | 27/100 detected (27%), latency median 41 s (90%: 54 s), 9 false alarms in 62.9 h (0.14/h) |
| only jerk (everything else removed) | 0.984 | 76/100 detected (76%), latency median 9 s (90%: 33 s), 16 false alarms in 62.9 h (0.25/h) |
| only axis (everything else removed) | 0.898 | 4/100 detected (4%), latency median 11 s (90%: 15 s), 15 false alarms in 62.9 h (0.24/h) |
| only coupling (everything else removed) | 0.897 | 38/100 detected (38%), latency median 41 s (90%: 56 s), 0 false alarms in 62.9 h (0.00/h) |
| only posture (everything else removed) | 0.833 | 21/100 detected (21%), latency median 10 s (90%: 18 s), 4 false alarms in 62.9 h (0.06/h) |

## Unseen activities (gradient boosting trained without one activity)

| Left out of training | False alarms on it | Overall event result |
|---|---|---|
| brushing_vigorous | 54 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 54 false alarms in 62.9 h (0.86/h) |
| scrubbing | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 9 s), 0 false alarms in 62.9 h (0.00/h) |
| hand_shake | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| hair_brushing | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| stirring | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| clapping | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |
| running | 0 in 100 occurrences | 100/100 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 62.9 h (0.00/h) |

Run time 60 s.
