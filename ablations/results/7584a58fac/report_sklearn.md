# ML results (scikit-learn), dataset 7584a58fac

Synthetic, randomised data (ablations/build_dataset.py). **Not clinical data**: these numbers compare features and models with each other.

Training: 3298 windows (47 clonic). Test: 20 held-out occurrences. Event rule: alert when the probability is at or above the threshold in 8 of the last 10 detector runs; the threshold is the lowest that keeps false alarms at or below 0.5/h on the test activities.

## Level 1 detector on the same test occurrences

0/1 detected (0%), latency median nan s (90%: nan s), 3 false alarms in 0.6 h (4.67/h)

False alarms by activity: hair_brushing 1, hand_shake 1, scrubbing 1

## Models with every feature

| Model | Window AUC | Threshold | Event result | False alarms by activity |
|---|---|---|---|---|
| logistic regression | 0.999 | 0.5 | 1/1 detected (100%), latency median 8 s (90%: 8 s), 0 false alarms in 0.6 h (0.00/h) | none |
| decision tree (depth 4) | 0.809 | 0.99 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) | none |
| random forest (100 trees, depth 12) | 0.996 | 0.5 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) | none |
| gradient boosting (histogram) | 0.995 | 0.5 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) | none |
| neural network (MLP 32-16) | 0.754 | 0.5 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) | none |

## Ablations (gradient boosting): each feature group removed

| Removed | Window AUC | Event result |
|---|---|---|
| nothing | 0.995 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| energy | 0.965 | 1/1 detected (100%), latency median 22 s (90%: 22 s), 0 false alarms in 0.6 h (0.00/h) |
| amplitude | 0.999 | 1/1 detected (100%), latency median 17 s (90%: 17 s), 0 false alarms in 0.6 h (0.00/h) |
| rhythm | 0.993 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| jerk | 0.998 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| axis | 0.994 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| coupling | 0.987 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| posture | 0.998 | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| only energy (everything else removed) | 0.999 | 1/1 detected (100%), latency median 14 s (90%: 14 s), 0 false alarms in 0.6 h (0.00/h) |
| only amplitude (everything else removed) | 0.964 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) |
| only rhythm (everything else removed) | 0.684 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) |
| only jerk (everything else removed) | 0.993 | 1/1 detected (100%), latency median 10 s (90%: 10 s), 0 false alarms in 0.6 h (0.00/h) |
| only axis (everything else removed) | 0.713 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) |
| only coupling (everything else removed) | 0.845 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) |
| only posture (everything else removed) | 0.893 | 0/1 detected (0%), latency median nan s (90%: nan s), 0 false alarms in 0.6 h (0.00/h) |

## Unseen activities (gradient boosting trained without one activity)

| Left out of training | False alarms on it | Overall event result |
|---|---|---|
| brushing_vigorous | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| scrubbing | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| hand_shake | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| hair_brushing | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| stirring | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| clapping | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |
| running | 0 in 1 occurrences | 1/1 detected (100%), latency median 20 s (90%: 20 s), 0 false alarms in 0.6 h (0.00/h) |

Run time 34 s.
