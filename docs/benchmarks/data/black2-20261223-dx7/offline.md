<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, offline; at most 148 s (2.5 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-modern | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 18 / 60 / 60 | 0.08 / 0.08 | 2.5 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 32 / 79 / 90 | 0.11 / 0.12 | 4.4 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 59 / 125 / 134 | 0.17 / 0.19 | 8.1 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 112 / 207 / 408 | 0.29 / 0.56 | 15.5 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 166 / 261 / 294 | 0.36 / 0.41 | 22.9 | 0 / 0 | - |  |
<!-- FIT dx7-modern block 32: 1.69 us a voice + 4.6 us, budget 725.6 us: predicted N_max 427 -->
| dx7-modern | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 48 / 92 / 92 | 0.03 / 0.03 | 1.6 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 80 / 147 / 147 | 0.05 / 0.05 | 2.8 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 152 / 299 / 299 | 0.10 / 0.10 | 5.2 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 295 / 411 / 411 | 0.14 / 0.14 | 10.2 | 0 / 0 | - |  |
| dx7-modern | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 437 / 628 / 628 | 0.22 / 0.22 | 15.1 | 0 / 0 | - |  |
<!-- FIT dx7-modern block 128: 4.45 us a voice + 10.2 us, budget 2902.5 us: predicted N_max 650 -->
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-mki | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 24 / 62 / 82 | 0.09 / 0.11 | 3.3 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 42 / 99 / 110 | 0.14 / 0.15 | 5.8 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 80 / 162 / 173 | 0.22 / 0.24 | 11.1 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 155 / 281 / 325 | 0.39 / 0.45 | 21.4 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 232 / 340 / 390 | 0.47 / 0.54 | 32.0 | 0 / 0 | - |  |
<!-- FIT dx7-mki block 32: 2.37 us a voice + 4.3 us, budget 725.6 us: predicted N_max 304 -->
| dx7-mki | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 61 / 133 / 133 | 0.05 / 0.05 | 2.1 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 113 / 186 / 186 | 0.06 / 0.06 | 3.9 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 227 / 405 / 405 | 0.14 / 0.14 | 7.8 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 375 / 529 / 529 | 0.18 / 0.18 | 12.9 | 0 / 0 | - |  |
| dx7-mki | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 456 / 634 / 634 | 0.22 / 0.22 | 15.7 | 0 / 0 | - |  |
<!-- FIT dx7-mki block 128: 4.53 us a voice + 50.9 us, budget 2902.5 us: predicted N_max 629 -->
<!-- wavetable: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| wavetable | lifted | offline | 32 | 8 | 8 (0) | 0 | 0 | - | - | - | 20 / 68 / 79 | 0.09 / 0.11 | 2.8 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 16 | 16 (0) | 0 | 0 | - | - | - | 34 / 95 / 106 | 0.13 / 0.15 | 4.7 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 32 | 32 (0) | 0 | 0 | - | - | - | 65 / 152 / 351 | 0.21 / 0.48 | 9.0 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 64 | 64 (0) | 0 | 0 | - | - | - | 131 / 276 / 307 | 0.38 / 0.42 | 18.0 | 0 / 0 | - |  |
| wavetable | lifted | offline | 32 | 96 | 96 (0) | 0 | 0 | - | - | - | 194 / 359 / 412 | 0.50 / 0.57 | 26.8 | 0 / 0 | - |  |
<!-- FIT wavetable block 32: 1.99 us a voice + 2.8 us, budget 725.6 us: predicted N_max 362 -->
| wavetable | lifted | offline | 128 | 8 | 8 (0) | 0 | 0 | - | - | - | 68 / 220 / 220 | 0.08 / 0.08 | 2.3 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 16 | 16 (0) | 0 | 0 | - | - | - | 128 / 251 / 251 | 0.09 / 0.09 | 4.4 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 32 | 32 (0) | 0 | 0 | - | - | - | 243 / 415 / 415 | 0.14 / 0.14 | 8.4 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 64 | 64 (0) | 0 | 0 | - | - | - | 481 / 902 / 902 | 0.31 / 0.31 | 16.6 | 0 / 0 | - |  |
| wavetable | lifted | offline | 128 | 96 | 96 (0) | 0 | 0 | - | - | - | 704 / 1090 / 1090 | 0.38 / 0.38 | 24.3 | 0 / 0 | - |  |
<!-- FIT wavetable block 128: 7.25 us a voice + 11.5 us, budget 2902.5 us: predicted N_max 398 -->
