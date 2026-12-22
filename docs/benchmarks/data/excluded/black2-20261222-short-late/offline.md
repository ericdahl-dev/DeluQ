<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- raw: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| raw | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 6 / 34 / 35 | 0.05 / 0.05 | 0.8 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 10 / 38 / 48 | 0.05 / 0.07 | 1.4 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 18 / 53 / 55 | 0.07 / 0.08 | 2.5 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 35 / 97 / 105 | 0.13 / 0.15 | 4.8 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 51 / 119 / 140 | 0.16 / 0.19 | 7.0 | 0 / 0 | - |  |
<!-- FIT raw block 32: 0.51 us a voice + 1.7 us, budget 725.6 us: predicted N_max 1407 -->
| raw | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 15 / 54 / 54 | 0.02 / 0.02 | 0.5 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 28 / 70 / 70 | 0.02 / 0.02 | 1.0 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 51 / 116 / 116 | 0.04 / 0.04 | 1.8 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 97 / 222 / 222 | 0.08 / 0.08 | 3.3 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 145 / 288 / 288 | 0.10 / 0.10 | 5.0 | 0 / 0 | - |  |
<!-- FIT raw block 128: 1.46 us a voice + 4.4 us, budget 2902.5 us: predicted N_max 1990 -->
<!-- filtered: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| filtered | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 15 / 45 / 49 | 0.06 / 0.07 | 2.1 | 8 / 8 | - |  |
| filtered | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 26 / 70 / 85 | 0.10 / 0.12 | 3.6 | 16 / 16 | - |  |
| filtered | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 50 / 99 / 108 | 0.14 / 0.15 | 6.9 | 32 / 32 | - |  |
| filtered | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 97 / 214 / 235 | 0.30 / 0.32 | 13.3 | 64 / 64 | - |  |
| filtered | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 146 / 224 / 237 | 0.31 / 0.33 | 20.2 | 96 / 96 | - |  |
<!-- FIT filtered block 32: 1.49 us a voice + 2.7 us, budget 725.6 us: predicted N_max 485 -->
| filtered | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 50 / 110 / 110 | 0.04 / 0.04 | 1.7 | 8 / 8 | - |  |
| filtered | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 93 / 238 / 238 | 0.08 / 0.08 | 3.2 | 16 / 16 | - |  |
| filtered | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 174 / 272 / 272 | 0.09 / 0.09 | 6.0 | 32 / 32 | - |  |
| filtered | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 346 / 483 / 483 | 0.17 / 0.17 | 11.9 | 64 / 64 | - |  |
| filtered | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 536 / 744 / 744 | 0.26 / 0.26 | 18.5 | 96 / 96 | - |  |
<!-- FIT filtered block 128: 5.50 us a voice + 2.1 us, budget 2902.5 us: predicted N_max 527 -->
<!-- fm: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| fm | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 10 / 40 / 54 | 0.05 / 0.07 | 1.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 19 / 61 / 69 | 0.08 / 0.09 | 2.6 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 36 / 83 / 95 | 0.11 / 0.13 | 5.0 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 69 / 143 / 148 | 0.20 / 0.20 | 9.5 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 105 / 200 / 207 | 0.28 / 0.29 | 14.5 | 0 / 0 | - |  |
<!-- FIT fm block 32: 1.07 us a voice + 1.8 us, budget 725.6 us: predicted N_max 677 -->
| fm | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 37 / 82 / 82 | 0.03 / 0.03 | 1.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 68 / 130 / 130 | 0.04 / 0.04 | 2.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 126 / 240 / 240 | 0.08 / 0.08 | 4.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 246 / 362 / 362 | 0.12 / 0.12 | 8.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 366 / 587 / 587 | 0.20 / 0.20 | 12.6 | 0 / 0 | - |  |
<!-- FIT fm block 128: 3.73 us a voice + 7.3 us, budget 2902.5 us: predicted N_max 775 -->
