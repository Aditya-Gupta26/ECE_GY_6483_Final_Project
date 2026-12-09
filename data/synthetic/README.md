# Synthetic IMU recordings

These files are illustrative motion, not clinical data. `tools/synth_imu.py` generated
them so the detector could be built before real recordings existed. Thresholds still need
tuning on real recordings (`data/recordings/`).

| File | Content |
|---|---|
| `synthetic_rest_52hz.csv` | 60 s, wrist still |
| `synthetic_walking_52hz.csv` | 60 s, arm swing ~0.9 Hz with steps |
| `synthetic_brushing_52hz.csv` | 60 s, 4.5 Hz strokes in 4 s bursts |
| `synthetic_clapping_52hz.csv` | 30 s, sharp impacts twice per second |
| `synthetic_seizure_52hz.csv` | 90 s: rest 0–8 s, tonic 8–20 s, clonic 20–70 s (jerks slowing 5 → 1.5 Hz), post-ictal 70–90 s |

Same format as the firmware's recorder (raw counts; see `tools/imu_csv.py`). The seizure
file has a `# labels=` line with the phase times.

Regenerate (or make 104 Hz versions):

```sh
python3 tools/synth_imu.py --all data/synthetic
python3 tools/synth_imu.py --all data/synthetic --odr 104
```

Load in Python with no extra packages (run from the project root):

```python
import sys; sys.path.insert(0, "tools")
import imu_csv
seg = imu_csv.read("data/synthetic/synthetic_seizure_52hz.csv").segments[0]
t_ms = [r[0] for r in seg.samples]
ax_g = [r[1] * seg.acc_g_per_lsb for r in seg.samples]      # g
gx_dps = [r[4] * seg.gyro_dps_per_lsb for r in seg.samples]  # dps
```

Or with pandas (real recordings may start with a few `---` lines from the serial
monitor; `imu_csv` skips those, pandas does not):

```python
import pandas as pd
df = pd.read_csv("synthetic_seizure_52hz.csv", comment="#", header=None,
                 names=["t_ms", "ax", "ay", "az", "gx", "gy", "gz"])
df[["ax", "ay", "az"]] *= 0.000488   # g
df[["gx", "gy", "gz"]] *= 0.070      # dps
```
