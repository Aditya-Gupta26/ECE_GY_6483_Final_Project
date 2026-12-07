# False alarms on real recordings (WISDM 2019), models trained on synthetic dataset 49772ff311

907 recordings, 44.1 h, 51 people, 18 activities (smartwatch, 20 Hz resampled to 52 Hz). Nobody had a seizure: every alert is a false alarm. Models use the threshold 0.5 and the 8-of-10 persistence rule.

| Activity | Hours | Level 1 detector | logistic regression | random forest | gradient boosting | neural network |
|---|---|---|---|---|---|---|
| brushing_teeth | 2.5 | 4 | 0 | 0 | 0 | 0 |
| clapping | 2.5 | 8 | 0 | 0 | 0 | 2 |
| dribbling | 2.5 | 8 | 0 | 0 | 0 | 0 |
| drinking | 2.5 | 0 | 0 | 0 | 0 | 0 |
| eating_chips | 2.5 | 0 | 0 | 0 | 0 | 0 |
| eating_pasta | 2.4 | 0 | 0 | 0 | 0 | 0 |
| eating_sandwich | 2.4 | 0 | 0 | 0 | 0 | 0 |
| eating_soup | 2.4 | 0 | 0 | 0 | 0 | 0 |
| folding_clothes | 2.5 | 0 | 0 | 0 | 0 | 0 |
| jogging | 2.4 | 5 | 1 | 0 | 0 | 0 |
| kicking | 2.5 | 0 | 0 | 0 | 0 | 0 |
| playing_catch | 2.4 | 0 | 0 | 0 | 0 | 0 |
| sitting | 2.5 | 0 | 0 | 0 | 0 | 0 |
| stairs | 2.3 | 0 | 0 | 0 | 0 | 0 |
| standing | 2.4 | 0 | 0 | 0 | 0 | 0 |
| typing | 2.4 | 0 | 0 | 0 | 0 | 0 |
| walking | 2.5 | 0 | 0 | 0 | 0 | 0 |
| writing | 2.5 | 0 | 0 | 0 | 0 | 0 |
| **all, per hour** | 44.1 | **25** (0.57/h) | **1** (0.02/h) | **0** (0.00/h) | **0** (0.00/h) | **2** (0.05/h) |

Run time 22 s.
