# Sequence evidence for the Level 2 safety net

Output of `python3 ablations/explore_sequence.py` on 2026-12-07 (993 evaluation recordings:
24 synthetic seizure sequences, 57 synthetic activities, the team's recordings, 907 WISDM
recordings; plus 898 WISDM recordings of a vigorous activity joined to sitting or standing).
Discussion: docs/EVALUATION.md, "Sequence evidence for the safety net".

```
firmware DetectorL2 vs this Python rule, model on: alert times and paths identical in 993 of 993 recordings []
firmware DetectorL2 vs this Python rule, model off: alert times and paths identical in 993 of 993 recordings []
paths: 1 model, 2 safety net with slowing, 3 safety net after 5 minutes, 4 safety net after stillness
(an alert up to 40 s after a labelled seizure or hand-shake check counts for it)

Slowing signal (tau <= -0.6, change <= 0.85 over the last 20 runs):
  jerk onset rate                    slowing seen in 24/24 clonic phases (median 12.1 s after the clonic start); model off: false alarms 2; model on: 24/24, false alarms 2
  rhythm frequency f_dom             slowing seen in 24/24 clonic phases (median  5.3 s after the clonic start); model off: false alarms 2; model on: 24/24, false alarms 3
  magnitude rhythm frequency f_mag   slowing seen in 24/24 clonic phases (median 15.4 s after the clonic start); model off: false alarms 1; model on: 24/24, false alarms 2
  onset rate within 25% of f_dom     slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off: false alarms 0; model on: 24/24, false alarms 1
    ... and f_dom falling (chosen)   slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off: false alarms 0; model on: 24/24, false alarms 1

Slowing thresholds (chosen signal):
  tau <= -0.4, change <= 0.90: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.4, change <= 0.85: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.4, change <= 0.80: slowing seen in 23/24 clonic phases (median 12.4 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.5, change <= 0.90: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.5, change <= 0.85: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.5, change <= 0.80: slowing seen in 23/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.6, change <= 0.90: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.6, change <= 0.85: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0  <- chosen before the sweep
  tau <= -0.6, change <= 0.80: slowing seen in 23/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.7, change <= 0.90: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.7, change <= 0.85: slowing seen in 24/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0
  tau <= -0.7, change <= 0.80: slowing seen in 23/24 clonic phases (median 12.5 s after the clonic start); model off:  2/24 detected, false alarms 0

before (net alerts at 16/20)   24/24 seizures (latency median   7.6 s, max   9.1 s, by path {1: 24}) | false alarms: synthetic 6, real WISDM 6, team 0 | hand-shake checks 1
                                synthetic: hand_shake_01@126s:p2, hand_shake_02@126s:p2, hand_shake_03@126s:p2, hair_brushing_01@128s:p2, hair_brushing_03@129s:p2, scrubbing_03@145s:p2
                                wisdm: wisdm_1605_jogging@146s:p2, wisdm_1608_clapping@254s:p2, wisdm_1609_jogging@142s:p2, wisdm_1611_dribbling@119s:p2, wisdm_1626_dribbling@233s:p2, wisdm_1638_jogging@182s:p2
with the sequence gate         24/24 seizures (latency median   7.6 s, max   9.1 s, by path {1: 24}) | false alarms: synthetic 0, real WISDM 1, team 0 | hand-shake checks 1
                                wisdm: wisdm_1638_jogging@209s:p1
                                net still waiting when the recording ended (>= 60 s): hair_brushing_01 (71 s), hair_brushing_03 (70 s), wisdm_1605_jogging (133 s), wisdm_1611_dribbling (160 s)
before, MODEL OFF               2/24 seizures (latency median  18.7 s, max  18.7 s, by path {2: 2}) | false alarms: synthetic 6, real WISDM 6, team 0 | hand-shake checks 1
                                synthetic: hand_shake_01@126s:p2, hand_shake_02@126s:p2, hand_shake_03@126s:p2, hair_brushing_01@128s:p2, hair_brushing_03@129s:p2, scrubbing_03@145s:p2
                                wisdm: wisdm_1605_jogging@146s:p2, wisdm_1608_clapping@254s:p2, wisdm_1609_jogging@142s:p2, wisdm_1611_dribbling@119s:p2, wisdm_1626_dribbling@233s:p2, wisdm_1638_jogging@182s:p2
with the gate, MODEL OFF        2/24 seizures (latency median  18.7 s, max  18.7 s, by path {2: 2}) | false alarms: synthetic 0, real WISDM 0, team 0 | hand-shake checks 1
                                net still waiting when the recording ended (>= 60 s): hair_brushing_01 (71 s), hair_brushing_03 (70 s), wisdm_1605_jogging (133 s), wisdm_1611_dribbling (160 s), wisdm_1638_jogging (97 s)

Vigorous activity then rest: each WISDM subject's jogging, dribbling, clapping, kicking, playing_catch, brushing_teeth, folding_clothes, walking, stairs joined to the same subject's sitting or standing (898 recordings, 89 h):
  before (net alerts at 16/20)   false alarms  13 
  with the sequence gate         false alarms   3 ['wisdm_1608_clapping_then_sitting@311s:p4', 'wisdm_1638_jogging_then_sitting@209s:p1', 'wisdm_1638_jogging_then_standing@209s:p1']
  with the gate, MODEL OFF       false alarms   2 ['wisdm_1608_clapping_then_sitting@311s:p4', 'wisdm_1638_jogging_then_sitting@322s:p4']
  firmware vs Python on these: identical in 898 of 898
```
