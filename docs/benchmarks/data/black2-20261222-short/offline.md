<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- raw: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| raw | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 6 / 31 / 32 | 0.04 / 0.04 | 0.8 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 10 / 41 / 51 | 0.06 / 0.07 | 1.4 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 21 / 75 / 76 | 0.10 / 0.10 | 2.9 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 50 / 121 / 126 | 0.17 / 0.17 | 6.9 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 51 / 140 / 151 | 0.19 / 0.21 | 7.1 | 0 / 0 | - |  |
<!-- FIT raw block 32: 0.57 us a voice + 2.8 us, budget 725.6 us: predicted N_max 1260 -->
| raw | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 18 / 62 / 62 | 0.02 / 0.02 | 0.6 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 31 / 76 / 76 | 0.03 / 0.03 | 1.1 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 54 / 156 / 156 | 0.05 / 0.05 | 1.9 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 97 / 200 / 200 | 0.07 / 0.07 | 3.4 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 141 / 228 / 228 | 0.08 / 0.08 | 4.9 | 0 / 0 | - |  |
<!-- FIT raw block 128: 1.39 us a voice + 8.2 us, budget 2902.5 us: predicted N_max 2085 -->
<!-- filtered: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| filtered | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 13 / 56 / 75 | 0.08 / 0.10 | 1.9 | 8 / 8 | - |  |
| filtered | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 25 / 66 / 68 | 0.09 / 0.09 | 3.4 | 16 / 16 | - |  |
| filtered | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 49 / 121 / 128 | 0.17 / 0.18 | 6.8 | 32 / 32 | - |  |
| filtered | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 96 / 178 / 223 | 0.25 / 0.31 | 13.2 | 64 / 64 | - |  |
| filtered | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 142 / 249 / 291 | 0.34 / 0.40 | 19.6 | 96 / 96 | - |  |
<!-- FIT filtered block 32: 1.47 us a voice + 1.8 us, budget 725.6 us: predicted N_max 494 -->
| filtered | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 49 / 113 / 113 | 0.04 / 0.04 | 1.7 | 8 / 8 | - |  |
| filtered | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 92 / 180 / 180 | 0.06 / 0.06 | 3.2 | 16 / 16 | - |  |
| filtered | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 176 / 347 / 347 | 0.12 / 0.12 | 6.1 | 32 / 32 | - |  |
| filtered | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 344 / 588 / 588 | 0.20 / 0.20 | 11.9 | 64 / 64 | - |  |
| filtered | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 511 / 740 / 740 | 0.25 / 0.25 | 17.6 | 96 / 96 | - |  |
<!-- FIT filtered block 128: 5.25 us a voice + 7.7 us, budget 2902.5 us: predicted N_max 551 -->
<!-- fm: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| fm | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 10 / 51 / 71 | 0.07 / 0.10 | 1.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 18 / 60 / 63 | 0.08 / 0.09 | 2.5 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 35 / 86 / 96 | 0.12 / 0.13 | 4.8 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 68 / 176 / 207 | 0.24 / 0.29 | 9.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 102 / 269 / 446 | 0.37 / 0.61 | 14.1 | 0 / 0 | - |  |
<!-- FIT fm block 32: 1.04 us a voice + 1.9 us, budget 725.6 us: predicted N_max 694 -->
| fm | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 37 / 99 / 99 | 0.03 / 0.03 | 1.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 65 / 133 / 133 | 0.05 / 0.05 | 2.2 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 124 / 216 / 216 | 0.07 / 0.07 | 4.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 239 / 495 / 495 | 0.17 / 0.17 | 8.2 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 354 / 632 / 632 | 0.22 / 0.22 | 12.2 | 0 / 0 | - |  |
<!-- FIT fm block 128: 3.61 us a voice + 7.9 us, budget 2902.5 us: predicted N_max 802 -->
