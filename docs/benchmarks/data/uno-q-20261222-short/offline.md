<!-- VoiceBench (-O2 armv7l GNU 14.2.0): CPU part 0x801, 4 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- raw: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| raw | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 18 / 58 / 59 | 0.08 / 0.08 | 2.5 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 29 / 83 / 108 | 0.11 / 0.15 | 4.0 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 52 / 170 / 186 | 0.23 / 0.26 | 7.2 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 98 / 268 / 270 | 0.37 / 0.37 | 13.6 | 0 / 0 | - |  |
| raw | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 145 / 357 / 385 | 0.49 / 0.53 | 20.0 | 0 / 0 | - |  |
<!-- FIT raw block 32: 1.45 us a voice + 6.1 us, budget 725.6 us: predicted N_max 497 -->
| raw | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 35 / 138 / 138 | 0.05 / 0.05 | 1.2 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 57 / 148 / 148 | 0.05 / 0.05 | 2.0 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 100 / 228 / 228 | 0.08 / 0.08 | 3.4 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 190 / 374 / 374 | 0.13 / 0.13 | 6.6 | 0 / 0 | - |  |
| raw | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 276 / 519 / 519 | 0.18 / 0.18 | 9.5 | 0 / 0 | - |  |
<!-- FIT raw block 128: 2.75 us a voice + 13.0 us, budget 2902.5 us: predicted N_max 1051 -->
<!-- filtered: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| filtered | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 36 / 84 / 96 | 0.12 / 0.13 | 5.0 | 8 / 8 | - |  |
| filtered | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 66 / 125 / 132 | 0.17 / 0.18 | 9.1 | 16 / 16 | - |  |
| filtered | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 125 / 228 / 248 | 0.31 / 0.34 | 17.2 | 32 / 32 | - |  |
| filtered | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 245 / 426 / 448 | 0.59 / 0.62 | 33.7 | 64 / 64 | - |  |
| filtered | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 364 / 618 / 622 | 0.85 / 0.86 | 50.2 | 96 / 96 | - |  |
<!-- FIT filtered block 32: 3.73 us a voice + 6.1 us, budget 725.6 us: predicted N_max 192 -->
| filtered | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 105 / 185 / 185 | 0.06 / 0.06 | 3.6 | 8 / 8 | - |  |
| filtered | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 195 / 294 / 294 | 0.10 / 0.10 | 6.7 | 16 / 16 | - |  |
| filtered | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 375 / 470 / 470 | 0.16 / 0.16 | 12.9 | 32 / 32 | - |  |
| filtered | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 741 / 946 / 946 | 0.33 / 0.33 | 25.5 | 64 / 64 | - |  |
| filtered | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 1105 / 1430 / 1430 | 0.49 / 0.49 | 38.1 | 96 / 96 | - |  |
<!-- FIT filtered block 128: 11.38 us a voice + 12.4 us, budget 2902.5 us: predicted N_max 253 -->
<!-- fm: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| fm | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 19 / 69 / 75 | 0.10 / 0.10 | 2.6 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 30 / 75 / 88 | 0.10 / 0.12 | 4.1 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 53 / 111 / 118 | 0.15 / 0.16 | 7.3 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 102 / 238 / 254 | 0.33 / 0.35 | 14.0 | 0 / 0 | - |  |
| fm | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 148 / 342 / 353 | 0.47 / 0.49 | 20.5 | 0 / 0 | - |  |
<!-- FIT fm block 32: 1.48 us a voice + 6.4 us, budget 725.6 us: predicted N_max 485 -->
| fm | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 43 / 143 / 143 | 0.05 / 0.05 | 1.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 72 / 179 / 179 | 0.06 / 0.06 | 2.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 129 / 233 / 233 | 0.08 / 0.08 | 4.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 247 / 416 / 416 | 0.14 / 0.14 | 8.5 | 0 / 0 | - |  |
| fm | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 365 / 617 / 617 | 0.21 / 0.21 | 12.6 | 0 / 0 | - |  |
<!-- FIT fm block 128: 3.66 us a voice + 13.0 us, budget 2902.5 us: predicted N_max 788 -->
