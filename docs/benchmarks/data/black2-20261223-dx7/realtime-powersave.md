<!-- VoiceBench (-O2 x86_64 GNU 14.2.0): Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs, realtime; at most 1792 s (29.9 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-modern | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 4 / 40 / 79 | 0.37 / 0.41 | 1.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 92 | 7 / 65 / 109 | 0.41 / 0.50 | 2.8 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 92 | 10 / 85 / 136 | 0.48 / 0.61 | 4.1 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 13 / 97 / 125 | 0.60 / 0.76 | 5.2 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 16 / 115 / 147 | 0.66 / 0.77 | 6.4 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 19 / 149 / 200 | 0.81 / 0.96 | 7.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 22 / 160 / 208 | 0.78 / 0.96 | 8.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 25 / 174 / 243 | 0.85 / 1.21 | 9.9 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 29 / 212 / 486 | 1.08 / 1.49 | 11.1 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 33 / 221 / 323 | 1.20 / 1.53 | 12.6 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 40 / 276 / 368 | 1.32 / 1.49 | 14.6 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 39 / 264 / 333 | 1.16 / 1.38 | 14.5 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 46 / 246 / 488 | 0.48 / 1.08 | 16.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 48 / 249 / 378 | 0.43 / 0.47 | 17.4 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 52 / 256 / 333 | 0.44 / 0.55 | 18.5 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 58 / 316 / 390 | 0.51 / 0.55 | 20.1 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 62 / 325 / 368 | 0.53 / 0.68 | 21.3 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 65 / 287 / 359 | 0.47 / 0.54 | 22.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 67 / 295 / 436 | 0.47 / 0.67 | 22.6 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 104 | 73 / 334 / 427 | 0.58 / 0.71 | 24.2 | 0 / 0 | yes |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 72 / 104 | 74 / 346 / 759 | 0.56 / 0.96 | 24.5 | 0 / 0 | yes |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 104 | 73 / 326 / 480 | 0.54 / 0.75 | 24.2 | 0 / 0 | yes |  |
<!-- EDGE dx7-modern asis: 160 (confirmed); only a floor: 160 held and nothing failed up to the ramp's top -->
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-modern | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 6895 / 0 | 32 / 96 | 4 / 44 / 65 | 0.34 / 0.61 | 1.8 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 7 / 65 / 90 | 0.44 / 0.65 | 2.8 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 10 / 86 / 119 | 0.47 / 0.60 | 4.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 14 / 114 / 163 | 0.69 / 0.94 | 5.5 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 92 | 15 / 111 / 352 | 0.62 / 0.75 | 6.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 18 / 137 / 311 | 0.68 / 3.43 | 7.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 22 / 169 / 222 | 0.86 / 1.19 | 8.9 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 25 / 165 / 225 | 0.81 / 0.91 | 9.8 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 27 / 183 / 339 | 1.06 / 3.74 | 10.6 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 31 / 204 / 267 | 1.09 / 1.23 | 11.9 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 35 / 243 / 320 | 1.17 / 1.30 | 13.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 38 / 239 / 336 | 1.16 / 1.73 | 14.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 42 / 277 / 401 | 1.17 / 1.55 | 15.4 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 46 / 247 / 373 | 1.12 / 1.52 | 16.6 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 49 / 270 / 379 | 0.60 / 0.99 | 17.5 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 54 / 303 / 422 | 0.60 / 0.68 | 18.9 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 59 / 326 / 398 | 0.63 / 0.79 | 20.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 62 / 321 / 575 | 0.62 / 0.72 | 21.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 65 / 355 / 521 | 0.69 / 0.80 | 22.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 73 / 398 / 496 | 0.81 / 1.03 | 24.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 70 / 378 / 683 | 1.67 / 3.81 | 23.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 1 / 0 | 16978 / 0 | 0 / 96 | 70 / 416 / 611 | 1.71 / 4.63 | 23.4 | 0 / 0 | no |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 1 / 0 | 32670 / 0 | 0 / 96 | 69 / 389 / 792 | 1.68 / 4.51 | 23.0 | 0 / 0 | no |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 158 | 158 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 66 / 386 / 649 | 1.77 / 4.30 | 22.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 158 | 158 (0) | 0 | 0 | 0 / 0 | 6 / 0 | 32 / 96 | 68 / 439 / 668 | 1.95 / 2.87 | 22.9 | 0 / 0 | yes |  |
<!-- EDGE dx7-modern lifted: 158 (confirmed); a limit: 158 held, 160 failed -->
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-mki | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 6895 / 0 | 32 / 96 | 5 / 60 / 92 | 0.39 / 0.57 | 2.2 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 9 / 94 / 144 | 0.42 / 0.51 | 3.8 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 24 | 23 (1) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 13 / 123 / 191 | 0.66 / 0.83 | 5.4 | 0 / 0 | no | 23 of 24 held after the warm-up |
| dx7-mki | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 13 / 122 / 182 | 0.58 / 0.69 | 5.4 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 13 / 115 / 179 | 0.57 / 0.75 | 5.5 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 18 / 154 / 197 | 0.73 / 0.89 | 7.1 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 23 / 188 / 256 | 0.71 / 0.90 | 9.0 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 27 / 212 / 269 | 0.88 / 1.08 | 10.6 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 32 / 241 / 319 | 0.88 / 0.94 | 12.1 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 37 / 257 / 361 | 1.03 / 1.24 | 13.7 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 43 / 324 / 390 | 1.09 / 1.32 | 15.7 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 47 / 327 / 530 | 1.20 / 1.45 | 17.0 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 54 / 352 / 515 | 1.39 / 1.65 | 18.9 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 61 / 384 / 549 | 1.42 / 1.73 | 20.8 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 68 / 425 / 565 | 1.53 / 4.25 | 22.7 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 73 / 472 / 576 | 1.73 / 1.91 | 24.0 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 79 / 487 / 732 | 1.62 / 3.28 | 25.5 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 85 / 545 / 682 | 1.76 / 2.40 | 27.1 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 92 / 565 / 758 | 1.85 / 2.04 | 28.7 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 103 / 565 / 788 | 1.94 / 2.41 | 30.7 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 109 / 573 / 790 | 1.87 / 2.25 | 32.2 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 117 / 629 / 758 | 2.13 / 2.50 | 33.7 | 0 / 0 | yes |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 118 / 659 / 1018 | 2.05 / 5.62 | 33.9 | 0 / 0 | yes |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 116 / 624 / 1128 | 2.00 / 2.95 | 33.5 | 0 / 0 | yes |  |
<!-- EDGE dx7-mki asis: 160 (confirmed); only a floor: 160 held and nothing failed up to the ramp's top -->
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| dx7-mki | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 5 / 58 / 85 | 0.34 / 0.58 | 2.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 14 | 0 / 0 | 1 / 0 | 32 / 64 | 9 / 93 / 127 | 0.50 / 0.61 | 3.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 13 / 126 / 328 | 0.55 / 0.65 | 5.4 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 18 / 154 / 330 | 0.75 / 1.05 | 7.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 22 / 180 / 218 | 0.87 / 1.36 | 8.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 27 / 208 / 298 | 0.77 / 1.40 | 10.6 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 32 / 238 / 323 | 0.90 / 1.17 | 12.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 37 / 273 / 322 | 1.05 / 1.24 | 13.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 42 / 281 / 404 | 1.09 / 1.27 | 15.3 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 48 / 346 / 564 | 1.22 / 1.44 | 17.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 52 / 343 / 444 | 1.26 / 1.65 | 18.5 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 59 / 389 / 521 | 1.37 / 1.94 | 20.4 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 67 / 429 / 646 | 1.48 / 1.86 | 22.5 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 73 / 456 / 668 | 1.71 / 2.43 | 24.0 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 83 / 525 / 639 | 1.71 / 2.56 | 26.5 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 83 / 467 / 627 | 1.57 / 1.83 | 26.7 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 93 / 578 / 721 | 1.83 / 3.11 | 29.1 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 102 / 564 / 826 | 1.75 / 2.39 | 30.6 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 108 / 545 / 681 | 1.82 / 2.81 | 31.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 115 / 551 / 916 | 1.99 / 2.42 | 33.4 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 118 / 624 / 972 | 2.06 / 4.77 | 34.0 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 1 | 0 / 0 | 284 / 0 | 32 / 96 | 118 / 618 / 927 | 2.02 / 4.49 | 33.9 | 0 / 0 | yes |  |
<!-- EDGE dx7-mki lifted: 160 (confirmed); only a floor: 160 held and nothing failed up to the ramp's top -->
<!-- wavetable: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| wavetable | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 6894 / 0 | 32 / 96 | 6 / 69 / 117 | 0.36 / 0.47 | 2.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 12 / 122 / 143 | 0.39 / 0.58 | 4.9 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 18 / 163 / 231 | 0.48 / 0.65 | 7.2 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 24 / 224 / 317 | 0.60 / 0.86 | 9.6 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 30 / 250 / 347 | 0.67 / 0.83 | 11.5 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 37 / 312 / 398 | 0.76 / 0.94 | 13.9 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 45 / 363 / 433 | 0.79 / 2.08 | 16.2 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 53 / 443 / 637 | 0.90 / 1.17 | 18.6 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 59 / 425 / 522 | 0.96 / 1.22 | 20.3 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 67 / 432 / 540 | 1.06 / 1.53 | 22.3 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 74 / 469 / 644 | 1.05 / 1.33 | 24.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 85 / 524 / 745 | 1.27 / 1.54 | 27.0 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 95 / 544 / 710 | 1.24 / 1.57 | 29.0 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 105 / 536 / 650 | 1.29 / 1.65 | 31.1 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 1 | 0 / 0 | 0 / 0 | 64 / 96 | 118 / 781 / 988 | 1.59 / 2.86 | 33.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 126 / 563 / 680 | 0.83 / 1.17 | 35.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 138 / 585 / 751 | 0.90 / 1.60 | 37.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 146 / 633 / 800 | 0.86 / 1.00 | 39.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 157 / 641 / 934 | 1.02 / 1.74 | 41.3 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 76 / 108 | 178 / 549 / 994 | 0.74 / 1.03 | 43.6 | 0 / 0 | yes |  |
| wavetable | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 76 / 108 | 180 / 580 / 1411 | 0.78 / 0.98 | 43.8 | 0 / 0 | yes |  |
| wavetable | as is | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 0 | 0 / 0 | 153 / 0 | 44 / 108 | 183 / 909 / 1468 | 0.80 / 1.01 | 44.1 | 0 / 0 | yes |  |
<!-- EDGE wavetable asis: 160 (confirmed); only a floor: 160 held and nothing failed up to the ramp's top -->
<!-- wavetable: firmware thread SCHED_FIFO, CPU 11 pinned; pacer SCHED_FIFO, CPU 10 pinned; memory locked -->
| wavetable | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 14 | 1 / 0 | 1 / 0 | 0 / 32 | 7 / 72 / 121 | 0.34 / 0.43 | 2.8 | 0 / 0 | no |  |
| wavetable | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 7 / 70 / 171 | 0.38 / 1.88 | 2.8 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 6 / 78 / 130 | 0.37 / 0.38 | 2.7 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 12 / 119 / 190 | 0.47 / 0.64 | 5.0 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 17 / 156 / 261 | 0.54 / 0.68 | 7.0 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 24 / 213 / 314 | 0.57 / 0.97 | 9.4 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 31 / 299 / 332 | 0.73 / 0.90 | 11.8 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 36 / 271 / 372 | 0.67 / 0.76 | 13.5 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 44 / 292 / 376 | 0.40 / 0.48 | 15.9 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 54 / 387 / 468 | 0.50 / 0.61 | 18.9 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 59 / 353 / 559 | 0.52 / 0.63 | 20.3 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 68 / 489 / 549 | 0.60 / 0.69 | 22.8 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 100 | 75 / 390 / 532 | 0.58 / 0.69 | 24.7 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 84 / 513 / 631 | 0.74 / 0.90 | 27.0 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 93 / 548 / 760 | 0.76 / 0.85 | 29.1 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 102 / 497 / 678 | 0.76 / 0.93 | 30.9 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 117 / 541 / 679 | 0.80 / 1.07 | 33.6 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 129 / 699 / 832 | 0.94 / 1.84 | 35.9 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 138 / 627 / 815 | 0.93 / 1.82 | 37.7 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 9 | 0 / 0 | 0 / 0 | 56 / 88 | 153 / 1099 / 1272 | 0.97 / 1.13 | 40.6 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 68 / 100 | 160 / 685 / 1086 | 0.95 / 1.91 | 41.8 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 13 | 0 / 0 | 0 / 0 | 56 / 88 | 177 / 796 / 1267 | 0.98 / 1.11 | 44.2 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 14 | 0 / 0 | 0 / 0 | 56 / 88 | 175 / 859 / 1368 | 0.97 / 1.75 | 44.1 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 14 | 2 / 0 | 1270 / 0 | 0 / 88 | 186 / 1197 / 2546 | 1.00 / 1.60 | 45.3 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 160 | 160 (0) | 0 | 14 | 1 / 0 | 2015 / 0 | 20 / 88 | 178 / 819 / 1420 | 0.98 / 1.70 | 44.3 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 158 | 158 (0) | 0 | 14 | 1 / 0 | 1515 / 0 | 20 / 88 | 170 / 729 / 1374 | 0.97 / 1.38 | 43.5 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 158 | 158 (0) | 0 | 12 | 1 / 0 | 1755 / 0 | 20 / 88 | 172 / 773 / 1460 | 0.94 / 1.92 | 43.7 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 154 | 154 (0) | 0 | 0 | 0 / 0 | 1440 / 0 | 32 / 100 | 167 / 723 / 1244 | 0.94 / 1.69 | 42.9 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 154 | 154 (0) | 0 | 12 | 2 / 0 | 172 / 0 | 4 / 88 | 166 / 811 / 1792 | 0.95 / 1.95 | 42.8 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 154 | 154 (0) | 0 | 14 | 1 / 0 | 1491 / 0 | 24 / 88 | 166 / 808 / 1384 | 0.96 / 1.68 | 42.8 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 146 | 146 (0) | 0 | 8 | 0 / 0 | 660 / 0 | 32 / 88 | 151 / 751 / 1346 | 0.90 / 1.46 | 40.3 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 146 | 146 (0) | 0 | 0 | 0 / 0 | 772 / 0 | 32 / 100 | 152 / 794 / 1184 | 0.91 / 1.72 | 40.5 | 0 / 0 | yes |  |
<!-- EDGE wavetable lifted: 146 (confirmed); a limit: 146 held, 154 failed -->
