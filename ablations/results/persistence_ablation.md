# Confirmation-rule ablation (2026-12-07)

`python3 ablations/explore_persistence.py`, with the Level 1 score unchanged; only the rule that turns per-second scores into alerts differs. Synthetic seizures: 24 sequences. Real: WISDM 2019, 45 h. Team recordings: about 1.1 h on a desk plus the hand-shake checks.

```
Level 1 (4 in a row)    6/24 seizures (latency median  6.2 s) | false alarms: synthetic   9, real WISDM  26 (0.58/h), team recordings 0 | hand-shake checks 3
4 of 5                  6/24 seizures (latency median  6.2 s) | false alarms: synthetic   9, real WISDM  28 (0.62/h), team recordings 0 | hand-shake checks 3
6 of 8                  6/24 seizures (latency median  8.2 s) | false alarms: synthetic   9, real WISDM  19 (0.42/h), team recordings 0 | hand-shake checks 3
8 of 10                 5/24 seizures (latency median 10.3 s) | false alarms: synthetic   7, real WISDM  15 (0.33/h), team recordings 0 | hand-shake checks 3
12 of 15                2/24 seizures (latency median 14.7 s) | false alarms: synthetic   7, real WISDM  12 (0.27/h), team recordings 0 | hand-shake checks 1
16 of 20                2/24 seizures (latency median 18.7 s) | false alarms: synthetic   6, real WISDM   6 (0.13/h), team recordings 0 | hand-shake checks 1
20 of 25                2/24 seizures (latency median 25.7 s) | false alarms: synthetic   4, real WISDM   6 (0.13/h), team recordings 0 | hand-shake checks 0
```

**Reading:**
- Longer confirmation cuts real false alarms by three quarters (26 to 6 at 16-of-20).
- With today's score it also loses seizures (6 to 2 of 24). The score falls while the jerks slow down, so it rarely stays at 70 or more for 20 s.
- So the score has to be fixed first: a rhythm measure that does not depend on direction and copes with a changing rate. Then the longer confirmation (ROADMAP L2-4) can be switched on.
