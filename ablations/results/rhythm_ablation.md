# Rhythm-measure ablation (2026-12-07)

`python3 ablations/explore_rhythm.py`: Level 1's score (100 x intensity x rhythm, intensity unchanged) with different rhythm measures, as detectors with 8-of-10 and 16-of-20 confirmation.

```
993 recordings replayed

== rhythm: axis (Level 1): 94/1059 clonic windows score >= 70 (9%)
   8 of 10    3/24 seizures (latency median 10.7 s) | false alarms: synthetic   7, real WISDM  14 (0.31/h), team recordings 0 | hand-shake checks 3
   16 of 20   2/24 seizures (latency median 18.7 s) | false alarms: synthetic   6, real WISDM   6 (0.13/h), team recordings 0 | hand-shake checks 1

== rhythm: magnitude: 130/1059 clonic windows score >= 70 (12%)
   8 of 10    6/24 seizures (latency median 10.2 s) | false alarms: synthetic  10, real WISDM  41 (0.91/h), team recordings 0 | hand-shake checks 1
   16 of 20   3/24 seizures (latency median 16.1 s) | false alarms: synthetic  10, real WISDM  37 (0.82/h), team recordings 0 | hand-shake checks 0

== rhythm: timing: 185/1059 clonic windows score >= 70 (17%)
   8 of 10   11/24 seizures (latency median  9.3 s) | false alarms: synthetic   5, real WISDM  21 (0.47/h), team recordings 0 | hand-shake checks 1
   16 of 20   4/24 seizures (latency median 16.7 s) | false alarms: synthetic   3, real WISDM  12 (0.27/h), team recordings 0 | hand-shake checks 0

== rhythm: best of the three: 185/1059 clonic windows score >= 70 (17%)
   8 of 10   11/24 seizures (latency median  9.3 s) | false alarms: synthetic  12, real WISDM  52 (1.16/h), team recordings 0 | hand-shake checks 3
   16 of 20   4/24 seizures (latency median 16.7 s) | false alarms: synthetic  11, real WISDM  41 (0.91/h), team recordings 0 | hand-shake checks 1
```

**Reading:**
- Jerk timing (regularity of the gaps around their trend) is the best single rhythm measure: 11 of 24 synthetic seizures with 8-of-10, against 3 for the axis rhythm, and fewer synthetic false alarms.
- Even so, only 17% of clonic windows reach a score of 70. The multiplicative score needs strong intensity, so weak jerking (under about 0.9 g RMS) never gets there whatever the rhythm.
- Next: a confidence fitted by logistic regression over all the features (ROADMAP L2-4) as the candidate gate, then the persistence rule. Logistic regression also had the fewest real false alarms (0.07/h on WISDM).
