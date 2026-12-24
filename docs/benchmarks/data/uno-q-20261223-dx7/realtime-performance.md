host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19191941 Hz), read in user space
<!-- VoiceBench (-O2 armv7l GNU 14.2.0): CPU part 0x801, 4 CPUs, realtime; at most 1792 s (29.9 min), retries aside -->
| Scenario | Limits | Phase | Block | N | Started (culled at start) | Culled measuring | Direness max | Underruns host / engine | Near misses host / engine | Fewest queued host / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on | Passed | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19194322 Hz), read in user space
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-modern | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 15 / 106 / 153 | 1.04 / 1.37 | 6.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 26 / 155 / 205 | 1.39 / 1.74 | 10.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 39 / 210 / 267 | 1.90 / 2.16 | 14.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 52 / 260 / 330 | 2.35 / 2.69 | 18.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 6899 / 0 | 32 / 96 | 67 / 330 / 395 | 2.78 / 3.03 | 22.1 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 6899 / 0 | 36 / 96 | 84 / 388 / 463 | 2.99 / 3.47 | 26.2 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 6899 / 0 | 36 / 96 | 105 / 461 / 527 | 3.51 / 4.14 | 30.5 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 8 / 0 | 32 / 96 | 126 / 508 / 575 | 4.19 / 5.01 | 34.5 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 13 / 0 | 32 / 96 | 149 / 606 / 1076 | 4.42 / 4.91 | 38.5 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 28 / 0 | 32 / 96 | 177 / 723 / 1180 | 5.01 / 5.48 | 42.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 1 | 0 / 0 | 42 / 0 | 32 / 96 | 212 / 1024 / 1235 | 5.00 / 5.64 | 47.0 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 1 | 0 / 0 | 123 / 0 | 32 / 96 | 250 / 1175 / 1285 | 5.38 / 6.04 | 50.9 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 8 | 0 / 0 | 714 / 0 | 32 / 92 | 299 / 1335 / 1413 | 4.73 / 6.58 | 55.4 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 10 | 0 / 0 | 1307 / 0 | 32 / 92 | 346 / 1463 / 1525 | 4.80 / 5.33 | 59.7 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 14 | 0 / 0 | 2 / 0 | 32 / 92 | 423 / 1556 / 1664 | 4.33 / 5.74 | 63.9 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 13 | 0 / 0 | 6 / 0 | 32 / 92 | 519 / 1633 / 1812 | 4.41 / 5.01 | 68.4 | 0 / 0 | yes |  |
| dx7-modern | as is | coarse | 32 (ring 128) | 136 | 128 (8) | 7 | 14 | 0 / 0 | 0 / 0 | 64 / 72 | 494 / 1646 / 2103 | 1.14 / 1.43 | 67.4 | 0 / 0 | no | 128 of 136 held after the warm-up |
| dx7-modern | as is | coarse | 32 (ring 128) | 136 | 130 (6) | 10 | 14 | 0 / 0 | 1 / 0 | 32 / 72 | 500 / 1711 / 2099 | 1.20 / 1.29 | 67.6 | 0 / 0 | no | 130 of 136 held after the warm-up |
| dx7-modern | as is | bisect | 32 (ring 128) | 132 | 127 (5) | 5 | 14 | 0 / 0 | 0 / 0 | 60 / 72 | 494 / 1643 / 2135 | 1.63 / 1.96 | 67.0 | 0 / 0 | no | 127 of 132 held after the warm-up |
| dx7-modern | as is | bisect | 32 (ring 128) | 132 | 131 (1) | 2 | 14 | 0 / 0 | 4 / 0 | 32 / 88 | 571 / 1699 / 2052 | 1.68 / 1.92 | 70.1 | 0 / 0 | no | 131 of 132 held after the warm-up |
| dx7-modern | as is | bisect | 32 (ring 128) | 130 | 130 (0) | 0 | 14 | 0 / 0 | 4 / 0 | 36 / 92 | 563 / 1666 / 1879 | 4.49 / 5.29 | 70.4 | 0 / 0 | yes |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 130 | 130 (0) | 7 | 14 | 0 / 0 | 72 / 0 | 32 / 64 | 527 / 1683 / 2213 | 4.39 / 5.74 | 68.6 | 0 / 0 | no |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 130 | 130 (0) | 14 | 14 | 0 / 0 | 37 / 0 | 32 / 64 | 445 / 1553 / 2218 | 4.49 / 6.43 | 65.0 | 0 / 0 | no |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 128 | 128 (0) | 24 | 14 | 1 / 0 | 5 / 0 | 4 / 64 | 351 / 1457 / 2188 | 3.85 / 4.88 | 59.6 | 0 / 0 | no |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 128 | 128 (0) | 14 | 14 | 1 / 0 | 71 / 0 | 0 / 60 | 527 / 1684 / 2100 | 4.54 / 5.82 | 68.7 | 0 / 0 | no |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 124 | 120 (4) | 16 | 14 | 0 / 0 | 25 / 0 | 32 / 72 | 346 / 1439 / 1851 | 1.09 / 1.48 | 59.3 | 0 / 0 | no | 120 of 124 held after the warm-up |
| dx7-modern | as is | confirm | 32 (ring 128) | 124 | 121 (3) | 17 | 14 | 0 / 0 | 28 / 0 | 32 / 72 | 329 / 1425 / 1934 | 1.11 / 1.58 | 58.1 | 0 / 0 | no | 121 of 124 held after the warm-up |
| dx7-modern | as is | confirm | 32 (ring 128) | 116 | 114 (2) | 10 | 14 | 0 / 0 | 12 / 0 | 32 / 72 | 320 / 1367 / 2023 | 1.09 / 1.55 | 57.5 | 0 / 0 | no | 114 of 116 held after the warm-up |
| dx7-modern | as is | confirm | 32 (ring 128) | 116 | 114 (2) | 9 | 14 | 0 / 0 | 11 / 0 | 32 / 72 | 325 / 1403 / 1564 | 1.15 / 1.50 | 57.8 | 0 / 0 | no | 114 of 116 held after the warm-up |
| dx7-modern | as is | confirm | 32 (ring 128) | 100 | 100 (0) | 0 | 0 | 0 / 0 | 911 / 0 | 32 / 104 | 275 / 1297 / 1459 | 1.07 / 1.50 | 53.8 | 0 / 0 | yes |  |
| dx7-modern | as is | confirm | 32 (ring 128) | 100 | 100 (0) | 0 | 0 | 0 / 0 | 643 / 0 | 40 / 104 | 275 / 1292 / 1475 | 1.10 / 1.46 | 53.6 | 0 / 0 | yes |  |
<!-- EDGE dx7-modern asis: 100 (confirmed); a limit: 100 held, 116 failed -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19195760 Hz), read in user space
<!-- dx7-modern: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-modern | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 15 / 115 / 147 | 1.21 / 1.57 | 6.0 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 128 / 96 | 26 / 159 / 210 | 1.40 / 2.05 | 10.0 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 39 / 221 / 277 | 2.11 / 2.28 | 14.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 53 / 278 / 314 | 2.28 / 2.74 | 18.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 67 / 334 / 377 | 2.72 / 3.03 | 22.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 6899 / 0 | 32 / 96 | 84 / 392 / 459 | 2.97 / 3.41 | 26.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 3 / 0 | 32 / 96 | 105 / 476 / 781 | 3.31 / 3.62 | 30.7 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 7 / 0 | 32 / 96 | 127 / 515 / 594 | 4.22 / 5.01 | 34.7 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 6 / 0 | 32 / 96 | 149 / 544 / 573 | 3.72 / 3.91 | 38.7 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 1 | 0 / 0 | 38 / 0 | 32 / 96 | 182 / 930 / 1134 | 4.96 / 5.67 | 43.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 41 / 0 | 32 / 96 | 220 / 1046 / 1176 | 5.25 / 5.73 | 47.5 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 14 | 2 / 0 | 172 / 0 | 0 / 64 | 257 / 1163 / 1266 | 4.94 / 5.95 | 51.4 | 0 / 0 | no |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 2 | 0 / 0 | 174 / 0 | 32 / 96 | 254 / 1179 / 1303 | 4.68 / 5.91 | 51.2 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 3 | 0 / 0 | 146 / 0 | 32 / 96 | 253 / 1111 / 1296 | 5.15 / 6.22 | 51.1 | 0 / 0 | yes |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 9 | 1 / 0 | 983 / 0 | 28 / 92 | 316 / 1367 / 1526 | 4.82 / 6.66 | 57.2 | 0 / 0 | no |  |
| dx7-modern | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 9 | 1 / 0 | 932 / 0 | 28 / 92 | 310 / 1343 / 1452 | 5.28 / 7.20 | 56.6 | 0 / 0 | no |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 100 | 100 (0) | 0 | 7 | 1 / 0 | 586 / 0 | 28 / 92 | 289 / 1314 / 1382 | 5.21 / 6.73 | 54.3 | 0 / 0 | no |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 100 | 100 (0) | 0 | 7 | 0 / 0 | 508 / 0 | 32 / 92 | 283 / 1295 / 1352 | 4.09 / 5.45 | 53.8 | 0 / 0 | yes |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 100 | 100 (0) | 0 | 7 | 0 / 0 | 550 / 0 | 32 / 92 | 285 / 1305 / 1352 | 5.07 / 6.30 | 54.0 | 0 / 0 | yes |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 102 | 102 (0) | 0 | 8 | 5 / 1 | 674 / 0 | 0 / 92 | 295 / 1313 / 1359 | 4.71 / 6.39 | 54.9 | 0 / 0 | no |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 102 | 102 (0) | 0 | 9 | 0 / 0 | 741 / 0 | 32 / 92 | 305 / 1349 / 1428 | 5.05 / 6.59 | 56.0 | 0 / 0 | yes |  |
| dx7-modern | lifted | bisect | 32 (ring 128) | 102 | 102 (0) | 0 | 8 | 0 / 0 | 659 / 0 | 32 / 92 | 299 / 1268 / 1390 | 5.40 / 6.48 | 55.3 | 0 / 0 | yes |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 102 | 102 (0) | 0 | 10 | 0 / 0 | 7417 / 0 | 32 / 92 | 291 / 1330 / 1541 | 4.83 / 6.95 | 54.5 | 0 / 0 | yes |  |
| dx7-modern | lifted | confirm | 32 (ring 128) | 102 | 102 (0) | 0 | 8 | 0 / 0 | 7518 / 0 | 32 / 92 | 291 / 1320 / 1499 | 4.74 / 7.20 | 54.6 | 0 / 0 | yes |  |
<!-- EDGE dx7-modern lifted: 102 (confirmed); a limit: 102 held, 104 failed -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19195526 Hz), read in user space
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-mki | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 6898 / 0 | 32 / 96 | 20 / 138 / 168 | 1.03 / 1.42 | 7.9 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 38 / 212 / 251 | 1.32 / 1.81 | 13.8 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 59 / 304 / 370 | 1.88 / 2.18 | 19.9 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 82 / 389 / 443 | 1.88 / 2.28 | 25.8 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 1 / 0 | 2298 / 0 | 0 / 96 | 112 / 477 / 535 | 2.56 / 3.27 | 31.9 | 0 / 0 | no |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 2 / 0 | 32 / 96 | 112 / 478 / 549 | 2.42 / 3.25 | 31.9 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 4 / 0 | 32 / 96 | 112 / 486 / 552 | 2.54 / 3.24 | 31.9 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 12 / 0 | 32 / 96 | 143 / 574 / 661 | 2.71 / 3.28 | 38.0 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 183 / 0 | 32 / 96 | 187 / 680 / 982 | 3.29 / 3.73 | 44.3 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 1 | 0 / 0 | 1139 / 0 | 32 / 96 | 234 / 756 / 993 | 3.68 / 4.16 | 50.2 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 13 | 1 / 0 | 2106 / 0 | 28 / 92 | 312 / 1169 / 1423 | 4.00 / 4.85 | 56.2 | 0 / 0 | no |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 2 | 0 / 0 | 2123 / 0 | 32 / 96 | 312 / 1111 / 1194 | 3.96 / 5.02 | 56.2 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 3 | 0 / 0 | 2117 / 0 | 32 / 96 | 312 / 1072 / 1208 | 3.70 / 4.94 | 56.2 | 0 / 0 | yes |  |
| dx7-mki | as is | coarse | 32 (ring 128) | 80 | 77 (3) | 0 | 4 | 0 / 0 | 0 / 0 | 64 / 96 | 364 / 1261 / 1318 | 3.19 / 5.05 | 60.0 | 0 / 0 | no | 77 of 80 held after the warm-up |
| dx7-mki | as is | coarse | 32 (ring 128) | 80 | 72 (8) | 0 | 3 | 0 / 0 | 2145 / 0 | 36 / 96 | 316 / 1107 / 1235 | 3.58 / 4.84 | 56.5 | 0 / 0 | no | 72 of 80 held after the warm-up |
| dx7-mki | as is | bisect | 32 (ring 128) | 76 | 76 (0) | 0 | 7 | 1 / 0 | 2625 / 0 | 28 / 92 | 355 / 1188 / 1294 | 3.77 / 4.90 | 59.3 | 0 / 0 | no |  |
| dx7-mki | as is | bisect | 32 (ring 128) | 76 | 76 (0) | 0 | 7 | 1 / 0 | 2629 / 0 | 28 / 92 | 355 / 1211 / 1300 | 3.18 / 4.35 | 59.4 | 0 / 0 | no |  |
| dx7-mki | as is | bisect | 32 (ring 128) | 74 | 74 (0) | 0 | 9 | 0 / 0 | 0 / 0 | 64 / 92 | 332 / 1188 / 1308 | 3.93 / 4.93 | 57.9 | 0 / 0 | yes |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 74 | 74 (0) | 0 | 10 | 5 / 1 | 3 / 0 | 0 / 92 | 330 / 1179 / 1550 | 3.71 / 5.03 | 57.8 | 0 / 0 | no |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 74 | 74 (0) | 0 | 14 | 1 / 0 | 14276 / 0 | 28 / 88 | 329 / 1180 / 1374 | 1.56 / 1.92 | 58.1 | 0 / 0 | no |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 72 | 72 (0) | 0 | 13 | 2 / 0 | 2899 / 0 | 0 / 88 | 303 / 1108 / 1651 | 1.44 / 1.97 | 56.6 | 0 / 0 | no |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 72 | 72 (0) | 2 | 14 | 2 / 0 | 794 / 0 | 0 / 36 | 295 / 1076 / 1816 | 3.84 / 4.90 | 54.9 | 0 / 0 | no |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 68 | 68 (0) | 0 | 2 | 0 / 0 | 19788 / 0 | 32 / 96 | 277 / 1024 / 1189 | 3.77 / 4.84 | 53.3 | 0 / 0 | yes |  |
| dx7-mki | as is | confirm | 32 (ring 128) | 68 | 68 (0) | 0 | 3 | 0 / 0 | 19740 / 0 | 32 / 96 | 277 / 993 / 1228 | 3.84 / 4.86 | 53.3 | 0 / 0 | yes |  |
<!-- EDGE dx7-mki asis: 68 (confirmed); a limit: 68 held, 72 failed -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19194538 Hz), read in user space
<!-- dx7-mki: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| dx7-mki | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 6897 / 0 | 32 / 96 | 20 / 132 / 178 | 1.08 / 1.42 | 7.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 38 / 212 / 263 | 1.26 / 1.84 | 13.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 58 / 308 / 361 | 1.80 / 1.98 | 19.8 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 81 / 388 / 441 | 2.01 / 2.58 | 25.8 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 2 / 0 | 32 / 96 | 112 / 473 / 536 | 2.55 / 2.99 | 31.8 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 4 / 1 | 15 / 0 | 0 / 96 | 142 / 583 / 641 | 2.72 / 3.30 | 37.9 | 0 / 0 | no |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 13 / 0 | 32 / 96 | 143 / 576 / 641 | 2.87 / 3.24 | 38.0 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 11 / 0 | 32 / 96 | 142 / 579 / 619 | 2.75 / 3.24 | 37.9 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 213 / 0 | 32 / 96 | 183 / 683 / 893 | 3.43 / 3.92 | 44.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 2 | 0 / 0 | 1165 / 0 | 32 / 96 | 233 / 814 / 1202 | 3.94 / 4.55 | 50.1 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 3 | 0 / 0 | 2126 / 0 | 36 / 96 | 310 / 1128 / 1220 | 3.38 / 4.65 | 56.0 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 10 | 0 / 0 | 3065 / 0 | 32 / 92 | 398 / 1293 / 1343 | 3.22 / 4.42 | 62.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 12 | 0 / 0 | 4 / 0 | 32 / 92 | 519 / 1461 / 2193 | 2.79 / 3.72 | 68.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 14 | 0 / 0 | 6 / 0 | 32 / 92 | 699 / 1602 / 2256 | 2.92 / 3.87 | 74.1 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 14 | 0 / 0 | 23 / 0 | 32 / 92 | 992 / 2408 / 2567 | 2.97 / 3.04 | 80.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 14 | 0 / 0 | 59 / 0 | 32 / 60 | 944 / 2748 / 2804 | 1.26 / 1.33 | 79.5 | 0 / 0 | yes |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 14 | 2 / 0 | 5 / 0 | 28 / 60 | 1103 / 2957 / 3067 | 1.24 / 1.37 | 81.8 | 0 / 0 | no |  |
| dx7-mki | lifted | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 14 | 1 / 0 | 0 / 0 | 28 / 60 | 1087 / 2909 / 2968 | 1.33 / 1.38 | 81.6 | 0 / 0 | no |  |
| dx7-mki | lifted | bisect | 32 (ring 128) | 116 | 116 (0) | 0 | 14 | 0 / 0 | 0 / 0 | 60 / 92 | 852 / 2810 / 2876 | 1.14 / 1.33 | 77.7 | 0 / 0 | yes |  |
| dx7-mki | lifted | bisect | 32 (ring 128) | 118 | 118 (0) | 0 | 14 | 1 / 0 | 0 / 0 | 28 / 60 | 858 / 2853 / 2936 | 1.22 / 1.37 | 77.9 | 0 / 0 | no |  |
| dx7-mki | lifted | bisect | 32 (ring 128) | 118 | 118 (0) | 0 | 14 | 0 / 0 | 0 / 0 | 60 / 92 | 1040 / 2899 / 2931 | 1.20 / 1.28 | 81.0 | 0 / 0 | yes |  |
| dx7-mki | lifted | bisect | 32 (ring 128) | 118 | 118 (0) | 0 | 14 | 0 / 0 | 0 / 0 | 60 / 92 | 1000 / 2869 / 2957 | 1.02 / 1.18 | 80.4 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 118 | 118 (0) | 0 | 14 | 14 / 0 | 26 / 0 | 4 / 32 | 1040 / 2898 / 3423 | 1.27 / 1.42 | 81.0 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 118 | 118 (0) | 0 | 14 | 11 / 0 | 0 / 0 | 28 / 60 | 1061 / 2865 / 2952 | 1.25 / 1.41 | 81.3 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 116 | 116 (0) | 0 | 14 | 8 / 0 | 6 / 0 | 28 / 60 | 893 / 2837 / 2956 | 1.20 / 1.39 | 78.5 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 116 | 116 (0) | 0 | 14 | 6 / 0 | 160 / 0 | 0 / 60 | 890 / 2827 / 2980 | 1.17 / 3.91 | 78.5 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 112 | 112 (0) | 0 | 14 | 6 / 0 | 18 / 0 | 0 / 32 | 928 / 2744 / 3211 | 1.18 / 1.35 | 79.2 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 112 | 112 (0) | 0 | 14 | 3 / 0 | 66 / 0 | 0 / 60 | 945 / 2725 / 2914 | 1.20 / 1.33 | 79.5 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 104 | 104 (0) | 0 | 14 | 0 / 0 | 318 / 0 | 32 / 92 | 988 / 2416 / 2691 | 2.98 / 3.94 | 80.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 104 | 104 (0) | 0 | 14 | 1 / 0 | 26 / 0 | 0 / 60 | 1003 / 2446 / 2598 | 3.01 / 3.47 | 80.4 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 104 | 104 (0) | 0 | 14 | 1 / 0 | 79 / 0 | 0 / 60 | 991 / 2425 / 2650 | 2.98 / 3.24 | 80.2 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 88 | 88 (0) | 0 | 14 | 3 / 0 | 1824 / 0 | 0 / 32 | 517 / 1444 / 2375 | 2.90 / 4.77 | 68.2 | 0 / 0 | no | invalid: the codec's pacer woke late;  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 88 | 88 (0) | 0 | 14 | 0 / 0 | 2 / 0 | 36 / 92 | 516 / 1444 / 2180 | 2.94 / 4.56 | 68.1 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 88 | 88 (0) | 0 | 14 | 2 / 0 | 5011 / 0 | 4 / 92 | 516 / 1435 / 2119 | 2.96 / 4.54 | 68.1 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 88 | 88 (0) | 0 | 14 | 1 / 0 | 8093 / 0 | 4 / 92 | 515 / 1443 / 1532 | 2.96 / 4.89 | 68.1 | 0 / 0 | no |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 56 | 56 (0) | 0 | 2 | 0 / 0 | 2572 / 0 | 32 / 96 | 184 / 680 / 1047 | 3.33 / 4.40 | 44.2 | 0 / 0 | yes |  |
| dx7-mki | lifted | confirm | 32 (ring 128) | 56 | 56 (0) | 0 | 4 | 0 / 0 | 2556 / 0 | 32 / 96 | 185 / 689 / 1109 | 3.42 / 4.50 | 44.2 | 0 / 0 | yes |  |
<!-- EDGE dx7-mki lifted: 56 (confirmed); a limit: 56 held, 88 failed -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19194097 Hz), read in user space
<!-- wavetable: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| wavetable | as is | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 2 / 0 | 32 / 96 | 12 / 92 / 139 | 0.86 / 1.09 | 4.6 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 14 | 0 / 0 | 1 / 0 | 32 / 60 | 19 / 126 / 232 | 1.05 / 1.29 | 7.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 1 | 14 | 1 / 0 | 1 / 0 | 4 / 32 | 26 / 168 / 328 | 1.36 / 1.64 | 9.9 | 0 / 0 | no |  |
| wavetable | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 27 / 168 / 214 | 1.37 / 1.47 | 10.1 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 96 / 96 | 27 / 166 / 209 | 1.31 / 1.86 | 10.1 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 35 / 207 / 282 | 1.67 / 1.92 | 12.9 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 44 / 252 / 304 | 1.86 / 2.32 | 15.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 53 / 292 / 355 | 2.16 / 2.82 | 18.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 64 / 360 / 415 | 2.41 / 3.11 | 21.5 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 75 / 397 / 461 | 2.80 / 3.22 | 24.2 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 2 / 0 | 32 / 96 | 88 / 456 / 523 | 3.03 / 3.39 | 27.1 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 0 / 0 | 7 / 0 | 32 / 96 | 101 / 517 / 565 | 3.33 / 4.04 | 29.9 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 88 | 87 (1) | 1 | 14 | 0 / 0 | 1 / 0 | 32 / 60 | 113 / 529 / 874 | 3.60 / 4.27 | 32.2 | 0 / 0 | no | 87 of 88 held after the warm-up |
| wavetable | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 12 / 0 | 32 / 96 | 115 / 561 / 613 | 3.81 / 4.17 | 32.6 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 88 | 88 (0) | 0 | 0 | 0 / 0 | 10 / 0 | 32 / 96 | 115 / 540 / 620 | 3.69 / 4.19 | 32.6 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 96 | 96 (0) | 0 | 0 | 0 / 0 | 15 / 0 | 32 / 96 | 129 / 600 / 861 | 3.87 / 4.57 | 35.4 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 104 | 104 (0) | 0 | 0 | 0 / 0 | 30 / 0 | 32 / 96 | 148 / 637 / 962 | 4.09 / 4.61 | 38.5 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 112 | 112 (0) | 0 | 0 | 0 / 0 | 35 / 0 | 32 / 96 | 167 / 740 / 1148 | 4.10 / 4.86 | 41.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 120 | 120 (0) | 0 | 0 | 0 / 0 | 88 / 0 | 32 / 96 | 200 / 951 / 1204 | 4.47 / 5.21 | 45.5 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 128 | 128 (0) | 0 | 4 | 0 / 0 | 469 / 0 | 32 / 96 | 231 / 1166 / 1250 | 4.24 / 5.53 | 49.2 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 136 | 136 (0) | 0 | 4 | 0 / 0 | 671 / 0 | 36 / 96 | 253 / 1162 / 1312 | 4.81 / 5.73 | 51.3 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 144 | 144 (0) | 0 | 11 | 0 / 0 | 1528 / 0 | 32 / 92 | 318 / 1384 / 1469 | 4.76 / 6.14 | 56.7 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 152 | 152 (0) | 0 | 11 | 0 / 0 | 2503 / 0 | 32 / 92 | 439 / 1480 / 1532 | 4.41 / 5.34 | 64.3 | 0 / 0 | yes |  |
| wavetable | as is | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 14 | 1 / 0 | 4 / 0 | 28 / 92 | 562 / 1552 / 1935 | 4.20 / 4.71 | 69.9 | 0 / 0 | no |  |
| wavetable | as is | coarse | 32 (ring 128) | 160 | 160 (0) | 0 | 14 | 1 / 0 | 4 / 0 | 28 / 92 | 488 / 1571 / 1938 | 4.04 / 5.49 | 66.7 | 0 / 0 | no |  |
| wavetable | as is | bisect | 32 (ring 128) | 156 | 156 (0) | 0 | 12 | 1 / 0 | 571 / 0 | 4 / 92 | 457 / 1495 / 1540 | 4.13 / 5.07 | 65.2 | 0 / 0 | no |  |
| wavetable | as is | bisect | 32 (ring 128) | 156 | 156 (0) | 0 | 14 | 1 / 0 | 199 / 0 | 4 / 92 | 506 / 1522 / 1605 | 4.21 / 5.87 | 67.6 | 0 / 0 | no |  |
| wavetable | as is | bisect | 32 (ring 128) | 154 | 154 (0) | 0 | 11 | 0 / 0 | 2586 / 0 | 32 / 92 | 446 / 1484 / 1516 | 4.21 / 5.44 | 64.7 | 0 / 0 | yes |  |
| wavetable | as is | confirm | 32 (ring 128) | 154 | 154 (0) | 0 | 14 | 7 / 1 | 3858 / 0 | 0 / 92 | 417 / 1471 / 2114 | 4.08 / 6.01 | 63.2 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 154 | 154 (0) | 3 | 14 | 0 / 0 | 16 / 0 | 32 / 92 | 433 / 1471 / 2147 | 4.11 / 6.10 | 64.0 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 152 | 152 (0) | 0 | 14 | 0 / 0 | 5 / 0 | 32 / 92 | 467 / 1466 / 1675 | 4.22 / 5.81 | 65.7 | 0 / 0 | yes |  |
| wavetable | as is | confirm | 32 (ring 128) | 152 | 152 (0) | 0 | 14 | 2 / 0 | 2425 / 0 | 4 / 92 | 394 / 1450 / 2022 | 4.14 / 6.04 | 61.8 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 152 | 152 (0) | 0 | 14 | 1 / 0 | 2637 / 0 | 4 / 92 | 393 / 1450 / 1600 | 4.08 / 5.83 | 61.7 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 148 | 148 (0) | 0 | 14 | 1 / 0 | 7738 / 0 | 4 / 92 | 464 / 1432 / 1564 | 4.20 / 6.32 | 65.6 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 148 | 148 (0) | 0 | 14 | 1 / 0 | 175 / 0 | 4 / 92 | 351 / 1403 / 1551 | 4.23 / 6.67 | 59.3 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 140 | 140 (0) | 0 | 10 | 0 / 0 | 0 / 0 | 64 / 92 | 299 / 1296 / 1489 | 4.38 / 6.12 | 55.2 | 0 / 0 | yes |  |
| wavetable | as is | confirm | 32 (ring 128) | 140 | 140 (0) | 0 | 11 | 1 / 0 | 8040 / 0 | 4 / 92 | 291 / 1328 / 1479 | 4.29 / 6.41 | 54.5 | 0 / 0 | no |  |
| wavetable | as is | confirm | 32 (ring 128) | 140 | 140 (0) | 0 | 12 | 0 / 0 | 16563 / 0 | 32 / 92 | 303 / 1303 / 1475 | 4.48 / 6.52 | 55.5 | 0 / 0 | yes |  |
<!-- EDGE wavetable asis: 140 (confirmed); a limit: 140 held, 148 failed -->
host clock: the ARM counter (CNTVCT, 19200000 Hz, counted 19195362 Hz), read in user space
<!-- wavetable: firmware thread SCHED_FIFO, CPU 3 pinned; pacer SCHED_FIFO, CPU 2 pinned; memory locked -->
| wavetable | lifted | coarse | 32 (ring 128) | 8 | 8 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 12 / 86 / 111 | 0.80 / 1.18 | 4.6 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 16 | 16 (0) | 0 | 0 | 0 / 0 | 6897 / 0 | 32 / 96 | 19 / 128 / 170 | 1.17 / 1.32 | 7.4 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 24 | 24 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 27 / 166 / 218 | 1.39 / 1.46 | 10.2 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 32 | 32 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 35 / 225 / 268 | 1.67 / 1.89 | 13.0 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 40 | 40 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 45 / 268 / 303 | 1.89 / 2.13 | 15.7 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 48 | 48 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 54 / 302 / 358 | 2.22 / 2.61 | 18.5 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 14 | 0 / 0 | 2 / 0 | 36 / 60 | 64 / 339 / 414 | 2.12 / 2.52 | 21.5 | 0 / 0 | no | invalid: the codec's pacer woke late;  |
| wavetable | lifted | coarse | 32 (ring 128) | 56 | 56 (0) | 0 | 0 | 0 / 0 | 6899 / 0 | 32 / 96 | 65 / 396 / 429 | 2.80 / 3.07 | 21.8 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 64 | 64 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 76 / 396 / 458 | 2.99 / 3.20 | 24.4 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 72 | 72 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 88 / 459 / 523 | 3.15 / 3.81 | 27.1 | 0 / 0 | yes |  |
| wavetable | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 5 / 1 | 598 / 0 | 0 / 96 | 102 / 500 / 709 | 3.37 / 3.85 | 29.9 | 0 / 0 | no |  |
| wavetable | lifted | coarse | 32 (ring 128) | 80 | 80 (0) | 0 | 0 | 1 / 0 | 1490 / 0 | 0 / 96 | 102 / 503 / 578 | 3.12 / 3.86 | 29.9 | 0 / 0 | no |  |
| wavetable | lifted | bisect | 32 (ring 128) | 76 | 76 (0) | 0 | 0 | 0 / 0 | 4 / 0 | 32 / 96 | 95 / 481 / 565 | 3.18 / 3.67 | 28.5 | 0 / 0 | yes |  |
| wavetable | lifted | bisect | 32 (ring 128) | 78 | 78 (0) | 0 | 0 | 0 / 0 | 2 / 0 | 32 / 96 | 99 / 481 / 560 | 3.35 / 3.97 | 29.2 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 78 | 78 (0) | 0 | 0 | 1 / 0 | 45 / 0 | 28 / 92 | 98 / 494 / 579 | 3.24 / 3.93 | 29.2 | 0 / 0 | no |  |
| wavetable | lifted | confirm | 32 (ring 128) | 78 | 78 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 92 | 98 / 493 / 575 | 3.24 / 4.06 | 29.1 | 0 / 0 | yes |  |
| wavetable | lifted | confirm | 32 (ring 128) | 78 | 78 (0) | 0 | 0 | 0 / 0 | 0 / 0 | 64 / 96 | 98 / 493 / 853 | 3.22 / 4.01 | 29.2 | 0 / 0 | yes |  |
<!-- EDGE wavetable lifted: 78 (confirmed); a limit: 78 held, 80 failed -->
