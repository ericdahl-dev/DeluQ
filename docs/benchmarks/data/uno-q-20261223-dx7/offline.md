host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19194805 Hz), read in user space
<!-- VoiceBench (-O2 armv7l GNU 14.2.0): CPU part 0x801, 4 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19195764 Hz), read in user space
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-modern | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 37 / 96 / 102 | 0.13 / 0.14 | 5.1 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 66 / 143 / 182 | 0.20 / 0.25 | 9.1 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 125 / 236 / 246 | 0.33 / 0.34 | 17.2 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 245 / 413 / 485 | 0.57 / 0.67 | 33.7 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 366 / 667 / 707 | 0.92 / 0.97 | 50.4 | 0 / 0 | - |  |
<!-- FIT dx7-modern block 32: 3.74 us a voice + 6.3 us, budget 725.6 us: predicted N_max 192 -->
| dx7-modern | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 80 / 168 / 168 | 0.06 / 0.06 | 2.8 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 145 / 251 / 251 | 0.09 / 0.09 | 5.0 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 275 / 432 / 432 | 0.15 / 0.15 | 9.5 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 536 / 774 / 774 | 0.27 / 0.27 | 18.5 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 804 / 1096 / 1096 | 0.38 / 0.38 | 27.7 | 0 / 0 | - |  |
<!-- FIT dx7-modern block 128: 8.22 us a voice + 13.0 us, budget 2902.5 us: predicted N_max 351 -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19195265 Hz), read in user space
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-mki | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 51 / 110 / 147 | 0.15 / 0.20 | 7.0 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 94 / 171 / 192 | 0.24 / 0.27 | 13.0 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 181 / 289 / 308 | 0.40 / 0.42 | 24.9 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 358 / 551 / 582 | 0.76 / 0.80 | 49.3 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 537 / 815 / 870 | 1.12 / 1.20 | 74.0 | 0 / 0 | - |  |
<!-- FIT dx7-mki block 32: 5.52 us a voice + 5.5 us, budget 725.6 us: predicted N_max 130 -->
| dx7-mki | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 142 / 229 / 229 | 0.08 / 0.08 | 4.9 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 268 / 376 / 376 | 0.13 / 0.13 | 9.3 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 523 / 666 / 666 | 0.23 / 0.23 | 18.1 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 1046 / 1290 / 1290 | 0.44 / 0.44 | 36.1 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 1580 / 1901 / 1901 | 0.65 / 0.65 | 54.5 | 0 / 0 | - |  |
<!-- FIT dx7-mki block 128: 16.34 us a voice + 6.1 us, budget 2902.5 us: predicted N_max 177 -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19197680 Hz), read in user space
<!-- wavetable: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| wavetable | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 27 / 93 / 101 | 0.13 / 0.14 | 3.8 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 48 / 110 / 125 | 0.15 / 0.17 | 6.6 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 89 / 177 / 210 | 0.24 / 0.29 | 12.2 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 172 / 324 / 342 | 0.45 / 0.47 | 23.7 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 254 / 477 / 491 | 0.66 / 0.68 | 35.1 | 0 / 0 | - |  |
<!-- FIT wavetable block 32: 2.58 us a voice + 6.5 us, budget 725.6 us: predicted N_max 278 -->
| wavetable | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 70 / 147 / 147 | 0.05 / 0.05 | 2.4 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 124 / 221 / 221 | 0.08 / 0.08 | 4.3 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 235 / 406 / 406 | 0.14 / 0.14 | 8.1 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 459 / 662 / 662 | 0.23 / 0.23 | 15.8 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 681 / 963 / 963 | 0.33 / 0.33 | 23.5 | 0 / 0 | - |  |
<!-- FIT wavetable block 128: 6.96 us a voice + 13.2 us, budget 2902.5 us: predicted N_max 415 -->
