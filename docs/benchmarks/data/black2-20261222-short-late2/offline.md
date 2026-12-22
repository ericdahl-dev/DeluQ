<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- raw: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| raw | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 6 / 30 / 47 | 0.04 / 0.07 | 0.8 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 10 / 36 / 38 | 0.05 / 0.05 | 1.3 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 19 / 56 / 62 | 0.08 / 0.09 | 2.6 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 34 / 93 / 96 | 0.13 / 0.13 | 4.7 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 52 / 117 / 127 | 0.16 / 0.17 | 7.1 | 0 / 0 | - |  |
<!-- FIT raw block 32: 0.52 us a voice + 1.6 us, budget 725.6 us: predicted N_max 1399 -->
| raw | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 18 / 58 / 58 | 0.02 / 0.02 | 0.6 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 30 / 78 / 78 | 0.03 / 0.03 | 1.0 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 52 / 117 / 117 | 0.04 / 0.04 | 1.8 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 96 / 220 / 220 | 0.08 / 0.08 | 3.3 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 144 / 291 / 291 | 0.10 / 0.10 | 5.0 | 0 / 0 | - |  |
<!-- FIT raw block 128: 1.42 us a voice + 6.9 us, budget 2902.5 us: predicted N_max 2044 -->
<!-- filtered: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| filtered | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 14 / 55 / 60 | 0.08 / 0.08 | 1.9 | 8 / 8 | - |  |
| filtered | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 26 / 80 / 91 | 0.11 / 0.13 | 3.6 | 16 / 16 | - |  |
| filtered | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 49 / 116 / 130 | 0.16 / 0.18 | 6.8 | 32 / 32 | - |  |
| filtered | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 96 / 240 / 340 | 0.33 / 0.47 | 13.2 | 64 / 64 | - |  |
| filtered | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 143 / 275 / 304 | 0.38 / 0.42 | 19.7 | 96 / 96 | - |  |
<!-- FIT filtered block 32: 1.47 us a voice + 2.2 us, budget 725.6 us: predicted N_max 493 -->
| filtered | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 49 / 114 / 114 | 0.04 / 0.04 | 1.7 | 8 / 8 | - |  |
| filtered | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 91 / 201 / 201 | 0.07 / 0.07 | 3.1 | 16 / 16 | - |  |
| filtered | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 209 / 329 / 329 | 0.11 / 0.11 | 7.2 | 32 / 32 | - |  |
| filtered | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 355 / 514 / 514 | 0.18 / 0.18 | 12.2 | 64 / 64 | - |  |
| filtered | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 513 / 879 / 879 | 0.30 / 0.30 | 17.7 | 96 / 96 | - |  |
<!-- FIT filtered block 128: 5.25 us a voice + 16.6 us, budget 2902.5 us: predicted N_max 549 -->
<!-- fm: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| fm | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 10 / 41 / 55 | 0.06 / 0.08 | 1.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 19 / 63 / 76 | 0.09 / 0.10 | 2.6 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 34 / 78 / 115 | 0.11 / 0.16 | 4.7 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 68 / 156 / 178 | 0.22 / 0.25 | 9.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 99 / 194 / 306 | 0.27 / 0.42 | 13.7 | 0 / 0 | - |  |
<!-- FIT fm block 32: 1.01 us a voice + 2.3 us, budget 725.6 us: predicted N_max 713 -->
| fm | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 39 / 82 / 82 | 0.03 / 0.03 | 1.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 66 / 156 / 156 | 0.05 / 0.05 | 2.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 126 / 244 / 244 | 0.08 / 0.08 | 4.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 246 / 425 / 425 | 0.15 / 0.15 | 8.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 356 / 576 / 576 | 0.20 / 0.20 | 12.3 | 0 / 0 | - |  |
<!-- FIT fm block 128: 3.64 us a voice + 9.4 us, budget 2902.5 us: predicted N_max 795 -->
