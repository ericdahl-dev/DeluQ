<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- raw: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| raw | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 6 / 33 / 37 | 0.05 / 0.05 | 0.8 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 10 / 39 / 43 | 0.05 / 0.06 | 1.4 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 18 / 61 / 67 | 0.08 / 0.09 | 2.5 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 35 / 84 / 92 | 0.12 / 0.13 | 4.9 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 53 / 105 / 110 | 0.14 / 0.15 | 7.3 | 0 / 0 | - |  |
<!-- FIT raw block 32: 0.53 us a voice + 1.4 us, budget 725.6 us: predicted N_max 1358 -->
| raw | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 18 / 66 / 66 | 0.02 / 0.02 | 0.6 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 31 / 83 / 83 | 0.03 / 0.03 | 1.1 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 54 / 111 / 111 | 0.04 / 0.04 | 1.9 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 104 / 196 / 196 | 0.07 / 0.07 | 3.6 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 148 / 348 / 348 | 0.12 / 0.12 | 5.1 | 0 / 0 | - |  |
<!-- FIT raw block 128: 1.49 us a voice + 6.7 us, budget 2902.5 us: predicted N_max 1946 -->
<!-- filtered: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| filtered | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 14 / 49 / 59 | 0.07 / 0.08 | 1.9 | 8 / 8 | - |  |
| filtered | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 26 / 69 / 87 | 0.10 / 0.12 | 3.6 | 16 / 16 | - |  |
| filtered | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 50 / 99 / 107 | 0.14 / 0.15 | 6.9 | 32 / 32 | - |  |
| filtered | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 98 / 179 / 197 | 0.25 / 0.27 | 13.5 | 64 / 64 | - |  |
| filtered | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 147 / 243 / 260 | 0.34 / 0.36 | 20.3 | 96 / 96 | - |  |
<!-- FIT filtered block 32: 1.51 us a voice + 1.7 us, budget 725.6 us: predicted N_max 479 -->
| filtered | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 50 / 104 / 104 | 0.04 / 0.04 | 1.7 | 8 / 8 | - |  |
| filtered | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 95 / 194 / 194 | 0.07 / 0.07 | 3.3 | 16 / 16 | - |  |
| filtered | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 178 / 294 / 294 | 0.10 / 0.10 | 6.1 | 32 / 32 | - |  |
| filtered | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 354 / 473 / 473 | 0.16 / 0.16 | 12.2 | 64 / 64 | - |  |
| filtered | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 508 / 786 / 786 | 0.27 / 0.27 | 17.5 | 96 / 96 | - |  |
<!-- FIT filtered block 128: 5.24 us a voice + 10.7 us, budget 2902.5 us: predicted N_max 552 -->
<!-- fm: firmware thread SCHED_FIFO, CPU 15 pinned; pacer SCHED_FIFO, CPU 14 pinned; memory locked -->
| fm | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 10 / 42 / 44 | 0.06 / 0.06 | 1.4 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 18 / 57 / 70 | 0.08 / 0.10 | 2.5 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 35 / 98 / 116 | 0.13 / 0.16 | 4.8 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 69 / 149 / 188 | 0.21 / 0.26 | 9.5 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 118 / 245 / 272 | 0.34 / 0.37 | 16.2 | 0 / 0 | - |  |
<!-- FIT fm block 32: 1.20 us a voice + -1.9 us, budget 725.6 us: predicted N_max 604 -->
| fm | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 42 / 121 / 121 | 0.04 / 0.04 | 1.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 68 / 146 / 146 | 0.05 / 0.05 | 2.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 125 / 242 / 242 | 0.08 / 0.08 | 4.3 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 245 / 461 / 461 | 0.16 / 0.16 | 8.4 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 361 / 642 / 642 | 0.22 / 0.22 | 12.4 | 0 / 0 | - |  |
<!-- FIT fm block 128: 3.64 us a voice + 10.8 us, budget 2902.5 us: predicted N_max 793 -->
