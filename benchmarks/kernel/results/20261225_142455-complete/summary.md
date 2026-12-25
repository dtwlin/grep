# Linux Kernel-Tree 3-Way Benchmark Results

> Multi-threaded GNU `grep` fork (G1) vs Stock upstream GNU `grep` (G0) vs `ripgrep` 16.0.0 (R0) vs `ugrep` 7.8.5 (U0) vs Distro GNU `grep` 3.12 (G2) vs `git grep` (X1).

## 1. System & Binary Provenance

- **Host**: Intel(R) Xeon(R) Gold 6154 CPU @ 3.00GHz (72 logical cores), 188 GiB RAM
- **Kernel**: `7.3.3`
- **THP**: `[always] madvise never`
- **Corpus**: Linux kernel `v7.4-rc6-40-g07aa4b02beee` clean working tree (97,399 files, 1.68 GB), `linux-all.c` (1.49 GB)
- **Isolation**: All 72 logical CPUs (2 NUMA nodes, CPUs 0-71)
- **Run Note**: Fair 59-scenario Linux kernel benchmark (G0, G1, R0, U0 with matched native LTO builds, full 59-scenario 12t/32t warm parity, and matched 12t/32t cold-cache runs)
- **G0**: Upstream GNU grep baseline `3.12.41` (1 thread)
- **G1**: Our multi-threaded fork (`30383f1`, default 33 threads)
- **R0**: Stock ripgrep 16.0.0 (default 13 threads)
- **U0**: Stock ugrep 7.8.5 (default 13 threads)
- **G2**: Distro GNU grep 3.12 (1 thread)
- **X1**: Git grep 2.56.0 (default 128 threads)

## 2. Headline Results (Full Scenario Matrix)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | G1 vs G0 | R0 vs G0 | U0 vs G0 | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | U0 CPU | G1 RSS | R0 RSS | U0 RSS | Gate A | Gate B | Gate B (U0) |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: | :---: | :---: |
| `B-01` | rare literal ($BIG) | 611.5 ms | 24.4 ms | 208.1 ms | 355.2 ms | **25.11×** | 2.94× | 1.72× | **8.54×** | **14.58×** | 0.59 | 0.20 | 0.37 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-02` | count dense ($BIG) | 662.8 ms | 29.4 ms | 215.5 ms | 315.5 ms | **22.53×** | 3.08× | 2.10× | **7.32×** | **10.72×** | 0.67 | 0.22 | 0.29 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-03` | moderate, line numbers ($BIG) | 1.02 s | 56.2 ms | 305.3 ms | 424.6 ms | **18.19×** | 3.35× | 2.41× | **5.43×** | **7.55×** | 1.40 | 0.31 | 0.44 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-04` | DFA regex ($BIG) | 539.7 ms | 31.1 ms | 238.8 ms | 532.3 ms | **17.37×** | 2.26× | 1.01× | **7.68×** | **17.13×** | 0.69 | 0.27 | 0.53 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-05` | case-insensitive dense ($BIG) | 2.09 s | 54.8 ms | 378.0 ms | 317.1 ms | **38.19×** | 5.54× | 6.60× | **6.90×** | **5.79×** | 1.42 | 0.40 | 0.33 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-06` | word match ($BIG) | 450.8 ms | 28.8 ms | 241.9 ms | 330.9 ms | **15.64×** | 1.86× | 1.36× | **8.39×** | **11.48×** | 0.63 | 0.24 | 0.33 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-07` | literal-free regex ($BIG) | 766.5 ms | 34.9 ms | 1.61 s | 323.6 ms | **21.96×** | 0.48× | 2.37× | **46.03×** | **9.27×** | 0.83 | 1.60 | 0.32 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-08` | PCRE2 lookaround ($BIG) | 25.27 s | 217.4 ms | 25.50 s | 26.07 s | **116.23×** | 0.99× | 0.97× | **117.25×** | **119.89×** | 4.28 | 25.51 | 26.05 | 1488M | 1427M | 45M | **PASS** | PASS | PASS |
| `B-09` | context ($BIG) | 1.06 s | 92.7 ms | 429.6 ms | 435.0 ms | **11.44×** | 2.47× | 2.44× | **4.63×** | **4.69×** | 2.66 | 0.43 | 0.43 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-10` | only-matching ($BIG) | 884.5 ms | 53.2 ms | 267.0 ms | 332.5 ms | **16.62×** | 3.31× | 2.66× | **5.02×** | **6.25×** | 1.28 | 0.27 | 0.33 | 1422M | 1424M | 45M | **PASS** | PASS | PASS |
| `B-11` | inverted count ($BIG) | 1.10 s | 67.3 ms | 1.40 s | 1.15 s | **16.31×** | 0.78× | 0.96× | **20.84×** | **17.07×** | 1.62 | 1.40 | 1.16 | 1422M | 1423M | 45M | **PASS** | PASS | PASS |
| `B-12` | stdin redirect (< $BIG) | 671.9 ms | 45.4 ms | 354.3 ms | 415.5 ms | **14.79×** | 1.90× | 1.62× | **7.80×** | **9.14×** | 1.27 | 0.35 | 0.42 | 1422M | 45M | 45M | **PASS** | PASS | PASS |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.12 s | 620.4 ms | 865.9 ms | 874.0 ms | **1.81×** | 1.29× | 1.28× | **1.40×** | **1.41×** | 0.78 | 0.54 | 0.65 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `B-14` | real 24 MB header (big-24M.h) | 44.0 ms | 12.3 ms | 39.8 ms | 37.6 ms | **3.58×** | 1.11× | 1.17× | **3.24×** | **3.06×** | 0.05 | 0.04 | 0.04 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `L-00` | harness floor (/bin/true) | 1.4 ms | 1.4 ms | 1.4 ms | 1.4 ms | **1.03×** | 1.02× | 1.02× | **1.01×** | **1.01×** | 0.00 | 0.00 | 0.00 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `L-01` | one small file (init/main.c) | 1.4 ms | 1.4 ms | 3.5 ms | 3.5 ms | **1.00×** | 0.39× | 0.39× | **2.56×** | **2.55×** | 0.00 | 0.00 | 0.00 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `L-02` | tiny tree (kernel/sched) | 5.7 ms | 3.5 ms | 5.7 ms | 6.7 ms | **1.61×** | 1.00× | 0.85× | **1.62×** | **1.90×** | 0.01 | 0.01 | 0.01 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `L-03` | quiet first match in big file | 1.4 ms | 1.4 ms | 3.5 ms | 3.5 ms | **1.00×** | 0.39× | 0.39× | **2.55×** | **2.54×** | 0.00 | 0.00 | 0.00 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `M-01` | 100 literals, tree | 13.75 s | 144.3 ms | 502.7 ms | 452.3 ms | **95.27×** | 27.35× | 30.39× | **3.48×** | **3.13×** | 4.05 | 5.72 | 5.56 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `M-02` | 1,000 literals, tree | 17.01 s | 157.1 ms | 541.1 ms | 450.1 ms | **108.26×** | 31.43× | 37.78× | **3.44×** | **2.87×** | 4.47 | 6.23 | 5.45 | 45M | 70M | 45M | **PASS** | PASS | PASS |
| `M-03` | 10,000 literals, tree | 20.15 s | 230.4 ms | 1.17 s | 657.3 ms | **87.45×** | 17.15× | 30.65× | **5.10×** | **2.85×** | 5.27 | 13.65 | 7.08 | 65M | 45M | 51M | **PASS** | PASS | PASS |
| `M-04` | 1,000 literals, -i | 83.58 s | 174.0 ms | 1.34 s | 574.2 ms | **480.41×** | 62.36× | 145.57× | **7.70×** | **3.30×** | 4.97 | 15.54 | 6.80 | 45M | 155M | 45M | **PASS** | PASS | PASS |
| `M-05` | 1,000 literals, -w | 17.00 s | 156.2 ms | 846.3 ms | 452.3 ms | **108.86×** | 20.09× | 37.59× | **5.42×** | **2.90×** | 4.35 | 9.89 | 5.49 | 45M | 79M | 45M | **PASS** | PASS | PASS |
| `M-06` | 1,000 literals, $BIG | 12.43 s | 55.5 ms | 2.72 s | 1.59 s | **224.15×** | 4.57× | 7.80× | **49.00×** | **28.73×** | 1.31 | 2.72 | 1.61 | 1428M | 1436M | 45M | **PASS** | PASS | PASS |
| `T-01` | zero-match literal | 2.78 s | 133.7 ms | 248.3 ms | 356.9 ms | **20.80×** | 11.20× | 7.80× | **1.86×** | **2.67×** | 3.69 | 2.89 | 4.44 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-02` | rare literal | 2.99 s | 134.8 ms | 248.2 ms | 360.9 ms | **22.14×** | 12.03× | 8.27× | **1.84×** | **2.68×** | 3.75 | 2.89 | 4.50 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-03` | moderate literal, line numbers | 3.42 s | 137.5 ms | 252.2 ms | 368.4 ms | **24.90×** | 13.58× | 9.29× | **1.83×** | **2.68×** | 3.82 | 2.95 | 4.58 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-04` | dense literal, line numbers | 3.60 s | 146.4 ms | 288.9 ms | 430.7 ms | **24.56×** | 12.45× | 8.35× | **1.97×** | **2.94×** | 3.99 | 3.26 | 4.75 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-05` | very dense literal | 3.73 s | 220.3 ms | 413.4 ms | 624.4 ms | **16.91×** | 9.01× | 5.97× | **1.88×** | **2.83×** | 4.53 | 3.65 | 5.18 | 68M | 45M | 45M | **PASS** | PASS | PASS |
| `T-06` | files-with-matches | 2.92 s | 136.4 ms | 258.5 ms | 350.4 ms | **21.40×** | 11.29× | 8.33× | **1.90×** | **2.57×** | 3.74 | 3.04 | 4.34 | 96M | 45M | 45M | **PASS** | PASS | PASS |
| `T-07` | files-without-match | 2.52 s | 132.1 ms | 291.2 ms | 348.3 ms | **19.11×** | 8.67× | 7.25× | **2.20×** | **2.64×** | 3.61 | 3.46 | 4.19 | 89M | 45M | 45M | **PASS** | SOFT_DIFF | PASS |
| `T-08` | count per file | 2.77 s | 137.8 ms | 581.7 ms | 771.2 ms | **20.14×** | 4.77× | 3.60× | **4.22×** | **5.60×** | 3.79 | 6.52 | 5.18 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-09` | case-insensitive literal | 4.40 s | 142.0 ms | 410.0 ms | 518.3 ms | **30.95×** | 10.72× | 8.48× | **2.89×** | **3.65×** | 3.94 | 3.88 | 4.75 | 45M | 45M | 45M | **PASS** | KNOWN-SEMANTIC | KNOWN-SEMANTIC |
| `T-10` | word match | 3.29 s | 136.5 ms | 257.5 ms | 364.2 ms | **24.09×** | 12.77× | 9.02× | **1.89×** | **2.67×** | 3.78 | 3.02 | 4.55 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-11` | DFA regex with must-literal | 2.87 s | 137.9 ms | 253.5 ms | 352.9 ms | **20.84×** | 11.34× | 8.14× | **1.84×** | **2.56×** | 3.81 | 3.08 | 4.42 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-12` | anchored dense regex | 3.94 s | 153.9 ms | 318.1 ms | 443.2 ms | **25.60×** | 12.39× | 8.89× | **2.07×** | **2.88×** | 4.33 | 3.47 | 4.58 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-13` | literal alternation + word boundary | 2.97 s | 139.1 ms | 264.0 ms | 331.2 ms | **21.38×** | 11.27× | 8.98× | **1.90×** | **2.38×** | 3.83 | 3.09 | 4.14 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-14` | optional group + alternation | 2.90 s | 138.3 ms | 248.6 ms | 354.7 ms | **20.97×** | 11.67× | 8.18× | **1.80×** | **2.56×** | 3.80 | 2.89 | 4.41 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-15` | literal-free regex | 3.18 s | 157.3 ms | 278.8 ms | 327.9 ms | **20.24×** | 11.41× | 9.71× | **1.77×** | **2.08×** | 4.57 | 3.26 | 4.13 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-16` | PCRE2 lookaround, dense | 30.95 s | 268.2 ms | 2.77 s | 2.97 s | **115.41×** | 11.18× | 10.42× | **10.32×** | **11.08×** | 8.24 | 31.71 | 35.80 | 75M | 45M | 45M | **PASS** | PASS | PASS |
| `T-17` | PCRE2 rare with literal | 4.52 s | 138.3 ms | 433.3 ms | 339.7 ms | **32.65×** | 10.42× | 13.29× | **3.13×** | **2.46×** | 3.92 | 5.10 | 4.23 | 75M | 45M | 45M | **PASS** | PASS | PASS |
| `T-18` | only-matching | 3.22 s | 155.5 ms | 252.4 ms | 360.9 ms | **20.68×** | 12.74× | 8.91× | **1.62×** | **2.32×** | 4.39 | 2.93 | 4.48 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-19` | context, rare | 3.41 s | 136.0 ms | 262.4 ms | 366.3 ms | **25.08×** | 13.00× | 9.31× | **1.93×** | **2.69×** | 3.75 | 3.08 | 4.56 | 45M | 45M | 45M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-20` | context, moderate | 3.44 s | 138.1 ms | 266.5 ms | 386.4 ms | **24.87×** | 12.89× | 8.89× | **1.93×** | **2.80×** | 3.83 | 3.14 | 4.78 | 45M | 45M | 45M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-21` | inverted count | 3.52 s | 180.8 ms | 638.4 ms | 775.8 ms | **19.49×** | 5.52× | 4.54× | **3.53×** | **4.29×** | 5.44 | 7.39 | 6.18 | 45M | 45M | 45M | **PASS** | SOFT_DIFF | SOFT_DIFF |
| `T-22` | glob include | 1.68 s | 75.0 ms | 117.1 ms | 253.6 ms | **22.37×** | 14.34× | 6.62× | **1.56×** | **3.38×** | 1.60 | 1.33 | 2.08 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-23` | glob + sub-scope | 92.6 ms | 8.9 ms | 15.2 ms | 20.6 ms | **10.37×** | 6.07× | 4.49× | **1.71×** | **2.31×** | 0.12 | 0.11 | 0.16 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-24` | max-count per file | 2.87 s | 134.9 ms | 248.4 ms | 356.5 ms | **21.27×** | 11.55× | 8.05× | **1.84×** | **2.64×** | 3.71 | 2.89 | 4.44 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-25a` | quiet, no match | 2.78 s | 134.0 ms | 250.2 ms | 340.6 ms | **20.77×** | 11.12× | 8.17× | **1.87×** | **2.54×** | 3.69 | 2.91 | 4.24 | 96M | 45M | 45M | **PASS** | PASS | PASS |
| `T-25b` | quiet, immediate match | 2.4 ms | 8.9 ms | 5.7 ms | 9.8 ms | **0.27×** | 0.43× | 0.25× | **0.64×** | **1.11×** | 0.10 | 0.01 | 0.04 | 45M | 45M | 45M | **PASS** | PASS | PASS |
| `T-26` | byte offsets | 3.43 s | 137.4 ms | 255.6 ms | 372.0 ms | **24.96×** | 13.42× | 9.22× | **1.86×** | **2.71×** | 3.90 | 3.10 | 4.75 | 45M | 45M | 45M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-27` | sub-scope drivers/ | 1.68 s | 67.2 ms | 119.5 ms | 168.3 ms | **24.97×** | 14.04× | 9.97× | **1.78×** | **2.51×** | 1.83 | 1.35 | 2.03 | 56M | 56M | 56M | **PASS** | PASS | PASS |
| `T-28` | sub-scope kernel mm fs | 137.9 ms | 10.1 ms | 15.4 ms | 19.6 ms | **13.64×** | 8.97× | 7.03× | **1.52×** | **1.94×** | 0.14 | 0.11 | 0.16 | 56M | 56M | 56M | **PASS** | PASS | PASS |
| `U-01` | out-of-the-box UX | 3.45 s | 137.0 ms | 283.5 ms | 365.5 ms | **25.14×** | 12.15× | 9.43× | **2.07×** | **2.67×** | 3.80 | 3.44 | 4.56 | 56M | 56M | 56M | **PASS** | PASS | PASS |
| `U-02` | naive invocation (scans 6 GB .git) | 4.49 s | 187.5 ms | 284.8 ms* | 368.3 ms* | **23.94×** | 15.76× | 12.18× | **1.52×** | **1.96×** | 4.92 | 3.29 | 4.69 | 762M | 56M | 56M | **PASS** | N/A | N/A |
| `X-01` | git ls-files \\| xargs | 3.27 s | 315.7 ms | 862.0 ms | 1.06 s | **10.37×** | 3.80× | 3.08× | **2.73×** | **3.37×** | 4.17 | 4.06 | 5.86 | 56M | 56M | 56M | **PASS** | PASS | PASS |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 47.10 s | 318.7 ms | 841.7 ms | 1.07 s | **147.77×** | 55.95× | 43.93× | **2.64×** | **3.36×** | 9.97 | 10.04 | 13.06 | 56M | 56M | 56M | **PASS** | PASS | PASS |
| `P-02` | 1,000-way regex alternation | 13.40 s | 167.5 ms | 980.2 ms | 461.8 ms | **80.01×** | 13.67× | 29.01× | **5.85×** | **2.76×** | 4.29 | 11.53 | 5.51 | 56M | 144M | 56M | **PASS** | PASS | PASS |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.81 s | 140.0 ms | 255.1 ms | 444.6 ms | **20.04×** | 11.00× | 6.31× | **1.82×** | **3.18×** | 3.93 | 3.09 | 5.10 | 56M | 56M | 56M | **PASS** | PASS | PASS |

### Summary vs ugrep (U0)

| Scenarios | N | G1 vs G0 | U0 (12t) vs G0 | U0 (-J 32) vs G0 | G1 vs U0 (12t) | G1 vs U0 (-J 32) | W/T/L vs U0 (12t) | W/T/L vs U0 (-J 32) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| All | 59 | 20.05× | 5.31× | 5.08× | **3.78×** | **3.94×** | 58/1/0 | 57/2/0 |
| Category B | 14 | 16.13× | 1.76× | 1.71× | **9.16×** | **9.43×** | 14/0/0 | 14/0/0 |
| Category T | 29 | 19.65× | 7.04× | 6.25× | **2.79×** | **3.15×** | 29/0/0 | 28/1/0 |
| Category M | 6 | 148.15× | 33.84× | 39.49× | **4.38×** | **3.75×** | 6/0/0 | 6/0/0 |
| Category L | 4 | 1.14× | 0.60× | 0.58× | **1.88×** | **1.95×** | 3/1/0 | 3/1/0 |
| Category U | 2 | 24.53× | 10.72× | 8.97× | **2.29×** | **2.74×** | 2/0/0 | 2/0/0 |
| Category X | 1 | 10.37× | 3.08× | 2.86× | **3.37×** | **3.62×** | 1/0/0 | 1/0/0 |
| Category P | 3 | 61.88× | 20.04× | 27.79× | **3.09×** | **2.23×** | 3/0/0 | 3/0/0 |

> G1 at 12 threads vs U0 at its default (12 threads): **2.80×** geometric mean over 59 scenarios (57 Wins / 1 Tie / 1 Loss); Category T: **2.01×** (29 Wins / 0 Ties / 0 Losses). Ties are within ±2%.

## 3. Correctness & Equivalence Gates

- **Gate A (Hard)**: G1 byte-exact match against G0 on stdout, normalized stderr, and exit code.
- **Gate B (Soft)**: R0 / U0 / G2 / X1 equivalence against G0 (sorted match set).
- **Gate C**: Exit-code consistency.
- **Gate D**: G1 thread invariance (identical output across all swept thread counts).

Detailed equivalence records are available in [equivalence.md](./equivalence.md).

## 4. Per-Category Breakdowns

### Category T — Tree Traversal (96k files, 1.64 GB)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `T-01` | zero-match literal | 2.78 s | 133.7 ms | 248.3 ms | 356.9 ms | **20.80×** | **1.86×** | **2.67×** | 3.69 | 2.89 | 45M | 45M | **PASS** |
| `T-02` | rare literal | 2.99 s | 134.8 ms | 248.2 ms | 360.9 ms | **22.14×** | **1.84×** | **2.68×** | 3.75 | 2.89 | 45M | 45M | **PASS** |
| `T-03` | moderate literal, line numbers | 3.42 s | 137.5 ms | 252.2 ms | 368.4 ms | **24.90×** | **1.83×** | **2.68×** | 3.82 | 2.95 | 45M | 45M | **PASS** |
| `T-04` | dense literal, line numbers | 3.60 s | 146.4 ms | 288.9 ms | 430.7 ms | **24.56×** | **1.97×** | **2.94×** | 3.99 | 3.26 | 45M | 45M | **PASS** |
| `T-05` | very dense literal | 3.73 s | 220.3 ms | 413.4 ms | 624.4 ms | **16.91×** | **1.88×** | **2.83×** | 4.53 | 3.65 | 68M | 45M | **PASS** |
| `T-06` | files-with-matches | 2.92 s | 136.4 ms | 258.5 ms | 350.4 ms | **21.40×** | **1.90×** | **2.57×** | 3.74 | 3.04 | 96M | 45M | **PASS** |
| `T-07` | files-without-match | 2.52 s | 132.1 ms | 291.2 ms | 348.3 ms | **19.11×** | **2.20×** | **2.64×** | 3.61 | 3.46 | 89M | 45M | **PASS** |
| `T-08` | count per file | 2.77 s | 137.8 ms | 581.7 ms | 771.2 ms | **20.14×** | **4.22×** | **5.60×** | 3.79 | 6.52 | 45M | 45M | **PASS** |
| `T-09` | case-insensitive literal | 4.40 s | 142.0 ms | 410.0 ms | 518.3 ms | **30.95×** | **2.89×** | **3.65×** | 3.94 | 3.88 | 45M | 45M | **PASS** |
| `T-10` | word match | 3.29 s | 136.5 ms | 257.5 ms | 364.2 ms | **24.09×** | **1.89×** | **2.67×** | 3.78 | 3.02 | 45M | 45M | **PASS** |
| `T-11` | DFA regex with must-literal | 2.87 s | 137.9 ms | 253.5 ms | 352.9 ms | **20.84×** | **1.84×** | **2.56×** | 3.81 | 3.08 | 45M | 45M | **PASS** |
| `T-12` | anchored dense regex | 3.94 s | 153.9 ms | 318.1 ms | 443.2 ms | **25.60×** | **2.07×** | **2.88×** | 4.33 | 3.47 | 45M | 45M | **PASS** |
| `T-13` | literal alternation + word boundary | 2.97 s | 139.1 ms | 264.0 ms | 331.2 ms | **21.38×** | **1.90×** | **2.38×** | 3.83 | 3.09 | 45M | 45M | **PASS** |
| `T-14` | optional group + alternation | 2.90 s | 138.3 ms | 248.6 ms | 354.7 ms | **20.97×** | **1.80×** | **2.56×** | 3.80 | 2.89 | 45M | 45M | **PASS** |
| `T-15` | literal-free regex | 3.18 s | 157.3 ms | 278.8 ms | 327.9 ms | **20.24×** | **1.77×** | **2.08×** | 4.57 | 3.26 | 45M | 45M | **PASS** |
| `T-16` | PCRE2 lookaround, dense | 30.95 s | 268.2 ms | 2.77 s | 2.97 s | **115.41×** | **10.32×** | **11.08×** | 8.24 | 31.71 | 75M | 45M | **PASS** |
| `T-17` | PCRE2 rare with literal | 4.52 s | 138.3 ms | 433.3 ms | 339.7 ms | **32.65×** | **3.13×** | **2.46×** | 3.92 | 5.10 | 75M | 45M | **PASS** |
| `T-18` | only-matching | 3.22 s | 155.5 ms | 252.4 ms | 360.9 ms | **20.68×** | **1.62×** | **2.32×** | 4.39 | 2.93 | 45M | 45M | **PASS** |
| `T-19` | context, rare | 3.41 s | 136.0 ms | 262.4 ms | 366.3 ms | **25.08×** | **1.93×** | **2.69×** | 3.75 | 3.08 | 45M | 45M | **PASS** |
| `T-20` | context, moderate | 3.44 s | 138.1 ms | 266.5 ms | 386.4 ms | **24.87×** | **1.93×** | **2.80×** | 3.83 | 3.14 | 45M | 45M | **PASS** |
| `T-21` | inverted count | 3.52 s | 180.8 ms | 638.4 ms | 775.8 ms | **19.49×** | **3.53×** | **4.29×** | 5.44 | 7.39 | 45M | 45M | **PASS** |
| `T-22` | glob include | 1.68 s | 75.0 ms | 117.1 ms | 253.6 ms | **22.37×** | **1.56×** | **3.38×** | 1.60 | 1.33 | 45M | 45M | **PASS** |
| `T-23` | glob + sub-scope | 92.6 ms | 8.9 ms | 15.2 ms | 20.6 ms | **10.37×** | **1.71×** | **2.31×** | 0.12 | 0.11 | 45M | 45M | **PASS** |
| `T-24` | max-count per file | 2.87 s | 134.9 ms | 248.4 ms | 356.5 ms | **21.27×** | **1.84×** | **2.64×** | 3.71 | 2.89 | 45M | 45M | **PASS** |
| `T-25a` | quiet, no match | 2.78 s | 134.0 ms | 250.2 ms | 340.6 ms | **20.77×** | **1.87×** | **2.54×** | 3.69 | 2.91 | 96M | 45M | **PASS** |
| `T-25b` | quiet, immediate match | 2.4 ms | 8.9 ms | 5.7 ms | 9.8 ms | **0.27×** | **0.64×** | **1.11×** | 0.10 | 0.01 | 45M | 45M | **PASS** |
| `T-26` | byte offsets | 3.43 s | 137.4 ms | 255.6 ms | 372.0 ms | **24.96×** | **1.86×** | **2.71×** | 3.90 | 3.10 | 45M | 45M | **PASS** |
| `T-27` | sub-scope drivers/ | 1.68 s | 67.2 ms | 119.5 ms | 168.3 ms | **24.97×** | **1.78×** | **2.51×** | 1.83 | 1.35 | 56M | 56M | **PASS** |
| `T-28` | sub-scope kernel mm fs | 137.9 ms | 10.1 ms | 15.4 ms | 19.6 ms | **13.64×** | **1.52×** | **1.94×** | 0.14 | 0.11 | 56M | 56M | **PASS** |

### Category B — Single Huge File ($BIG ≈ 1.45 GB)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `B-01` | rare literal ($BIG) | 611.5 ms | 24.4 ms | 208.1 ms | 355.2 ms | **25.11×** | **8.54×** | **14.58×** | 0.59 | 0.20 | 1422M | 1424M | **PASS** |
| `B-02` | count dense ($BIG) | 662.8 ms | 29.4 ms | 215.5 ms | 315.5 ms | **22.53×** | **7.32×** | **10.72×** | 0.67 | 0.22 | 1422M | 1424M | **PASS** |
| `B-03` | moderate, line numbers ($BIG) | 1.02 s | 56.2 ms | 305.3 ms | 424.6 ms | **18.19×** | **5.43×** | **7.55×** | 1.40 | 0.31 | 1422M | 1424M | **PASS** |
| `B-04` | DFA regex ($BIG) | 539.7 ms | 31.1 ms | 238.8 ms | 532.3 ms | **17.37×** | **7.68×** | **17.13×** | 0.69 | 0.27 | 1422M | 1424M | **PASS** |
| `B-05` | case-insensitive dense ($BIG) | 2.09 s | 54.8 ms | 378.0 ms | 317.1 ms | **38.19×** | **6.90×** | **5.79×** | 1.42 | 0.40 | 1422M | 1424M | **PASS** |
| `B-06` | word match ($BIG) | 450.8 ms | 28.8 ms | 241.9 ms | 330.9 ms | **15.64×** | **8.39×** | **11.48×** | 0.63 | 0.24 | 1422M | 1424M | **PASS** |
| `B-07` | literal-free regex ($BIG) | 766.5 ms | 34.9 ms | 1.61 s | 323.6 ms | **21.96×** | **46.03×** | **9.27×** | 0.83 | 1.60 | 1422M | 1424M | **PASS** |
| `B-08` | PCRE2 lookaround ($BIG) | 25.27 s | 217.4 ms | 25.50 s | 26.07 s | **116.23×** | **117.25×** | **119.89×** | 4.28 | 25.51 | 1488M | 1427M | **PASS** |
| `B-09` | context ($BIG) | 1.06 s | 92.7 ms | 429.6 ms | 435.0 ms | **11.44×** | **4.63×** | **4.69×** | 2.66 | 0.43 | 1422M | 1424M | **PASS** |
| `B-10` | only-matching ($BIG) | 884.5 ms | 53.2 ms | 267.0 ms | 332.5 ms | **16.62×** | **5.02×** | **6.25×** | 1.28 | 0.27 | 1422M | 1424M | **PASS** |
| `B-11` | inverted count ($BIG) | 1.10 s | 67.3 ms | 1.40 s | 1.15 s | **16.31×** | **20.84×** | **17.07×** | 1.62 | 1.40 | 1422M | 1423M | **PASS** |
| `B-12` | stdin redirect (< $BIG) | 671.9 ms | 45.4 ms | 354.3 ms | 415.5 ms | **14.79×** | **7.80×** | **9.14×** | 1.27 | 0.35 | 1422M | 45M | **PASS** |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.12 s | 620.4 ms | 865.9 ms | 874.0 ms | **1.81×** | **1.40×** | **1.41×** | 0.78 | 0.54 | 45M | 45M | **PASS** |
| `B-14` | real 24 MB header (big-24M.h) | 44.0 ms | 12.3 ms | 39.8 ms | 37.6 ms | **3.58×** | **3.24×** | **3.06×** | 0.05 | 0.04 | 45M | 45M | **PASS** |

### Category M — Multi-Pattern Sets

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `M-01` | 100 literals, tree | 13.75 s | 144.3 ms | 502.7 ms | 452.3 ms | **95.27×** | **3.48×** | **3.13×** | 4.05 | 5.72 | 45M | 45M | **PASS** |
| `M-02` | 1,000 literals, tree | 17.01 s | 157.1 ms | 541.1 ms | 450.1 ms | **108.26×** | **3.44×** | **2.87×** | 4.47 | 6.23 | 45M | 70M | **PASS** |
| `M-03` | 10,000 literals, tree | 20.15 s | 230.4 ms | 1.17 s | 657.3 ms | **87.45×** | **5.10×** | **2.85×** | 5.27 | 13.65 | 65M | 45M | **PASS** |
| `M-04` | 1,000 literals, -i | 83.58 s | 174.0 ms | 1.34 s | 574.2 ms | **480.41×** | **7.70×** | **3.30×** | 4.97 | 15.54 | 45M | 155M | **PASS** |
| `M-05` | 1,000 literals, -w | 17.00 s | 156.2 ms | 846.3 ms | 452.3 ms | **108.86×** | **5.42×** | **2.90×** | 4.35 | 9.89 | 45M | 79M | **PASS** |
| `M-06` | 1,000 literals, $BIG | 12.43 s | 55.5 ms | 2.72 s | 1.59 s | **224.15×** | **49.00×** | **28.73×** | 1.31 | 2.72 | 1428M | 1436M | **PASS** |

### Category L (Per-Invocation Latency)

> Iteration count: 30–100 measured rounds (5 warm-ups). Net latency = Raw latency − L-00 harness floor median (/bin/true).

#### Detailed Latency Percentiles (Raw vs Net)

| Scenario | Tool | N | Raw p50 | Raw p90 | Raw p99 | Net p50 | Net p90 | Net p99 | CPU (s) | RSS |
| :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `L-00` | **G0** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.03 ms | 0.04 ms | 0.00 | 45M |
| `L-00` | **G1** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.04 ms | 0.06 ms | 0.00 | 45M |
| `L-00` | **R0** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.03 ms | 0.04 ms | 0.00 | 45M |
| `L-00` | **U0** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.02 ms | 0.02 ms | 0.00 | 45M |
| `L-01` | **G0** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.00 ms | 0.00 ms | 0.00 | 45M |
| `L-01` | **G1** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.01 ms | 0.02 ms | 0.02 ms | 0.00 | 45M |
| `L-01` | **R0** | 5 | 3.5 ms | 3.5 ms | 3.5 ms | 2.1 ms | 2.2 ms | 2.2 ms | 0.00 | 45M |
| `L-01` | **U0** | 5 | 3.5 ms | 3.5 ms | 3.5 ms | 2.1 ms | 2.1 ms | 2.1 ms | 0.00 | 45M |
| `L-02` | **G0** | 5 | 5.7 ms | 5.7 ms | 5.7 ms | 4.3 ms | 4.3 ms | 4.3 ms | 0.00 | 45M |
| `L-02` | **G1** | 5 | 3.5 ms | 3.5 ms | 3.5 ms | 2.2 ms | 2.2 ms | 2.2 ms | 0.01 | 45M |
| `L-02` | **R0** | 5 | 5.7 ms | 6.7 ms | 6.7 ms | 4.3 ms | 5.3 ms | 5.3 ms | 0.01 | 45M |
| `L-02` | **U0** | 5 | 6.7 ms | 6.7 ms | 6.7 ms | 5.3 ms | 5.3 ms | 5.3 ms | 0.01 | 45M |
| `L-03` | **G0** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.00 ms | 0.00 ms | 0.00 ms | 0.00 | 45M |
| `L-03` | **G1** | 5 | 1.4 ms | 1.4 ms | 1.4 ms | 0.02 ms | 0.06 ms | 0.07 ms | 0.00 | 45M |
| `L-03` | **R0** | 5 | 3.5 ms | 3.5 ms | 3.5 ms | 2.1 ms | 2.2 ms | 2.2 ms | 0.00 | 45M |
| `L-03` | **U0** | 5 | 3.5 ms | 3.5 ms | 3.5 ms | 2.1 ms | 2.1 ms | 2.1 ms | 0.00 | 45M |

#### Summary Comparison (Net Latency Median)

| Scenario | Description | G0 Net | G1 Net | R0 Net | U0 Net | G1 vs G0 | G1 vs R0 | G1 vs U0 | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `L-00` | harness floor (/bin/true) | 0.00 ms | 0.00 ms | 0.00 ms | 0.00 ms | **—** | **—** | **—** | **PASS** |
| `L-01` | one small file (init/main.c) | 0.00 ms | 0.01 ms | 2.1 ms | 2.1 ms | **—** | **162.01×** | **160.24×** | **PASS** |
| `L-02` | tiny tree (kernel/sched) | 4.3 ms | 2.2 ms | 4.3 ms | 5.3 ms | **1.97×** | **2.00×** | **2.46×** | **PASS** |
| `L-03` | quiet first match in big file | 0.00 ms | 0.02 ms | 2.1 ms | 2.1 ms | **—** | **100.48×** | **99.75×** | **PASS** |

### Category U — User Experience Defaults

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `U-01` | out-of-the-box UX | 3.45 s | 137.0 ms | 283.5 ms | 365.5 ms | **25.14×** | **2.07×** | **2.67×** | 3.80 | 3.44 | 56M | 56M | **PASS** |
| `U-02` | naive invocation (scans 6 GB .git) | 4.49 s | 187.5 ms | 284.8 ms* | 368.3 ms* | **23.94×** | **1.52×** | **1.96×** | 4.92 | 3.29 | 762M | 56M | **PASS** |

> \* **Note on U-02 (`R0`)**: `rg` skips `.git` by default even without `-g '!.git'`; GNU `grep` requires explicit `--exclude-dir=.git` to avoid traversing `.git` pack files (hence scanning the 6 GB `.git` directory in U-02).
> \* **Note on U-02 (`U0`)**: `ugrep` skips hidden files and directories, `.git` included, unless `--hidden` is given, so its U-01 and U-02 commands are the same.

### Category X — xargs / External Parallelism

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `X-01` | git ls-files \\| xargs | 3.27 s | 315.7 ms | 862.0 ms | 1.06 s | **10.37×** | **2.73×** | **3.37×** | 4.17 | 4.06 | 56M | 56M | **PASS** |

### Category P — Pathological / Complex Regexes

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 47.10 s | 318.7 ms | 841.7 ms | 1.07 s | **147.77×** | **2.64×** | **3.36×** | 9.97 | 10.04 | 56M | 56M | **PASS** |
| `P-02` | 1,000-way regex alternation | 13.40 s | 167.5 ms | 980.2 ms | 461.8 ms | **80.01×** | **5.85×** | **2.76×** | 4.29 | 11.53 | 56M | 144M | **PASS** |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.81 s | 140.0 ms | 255.1 ms | 444.6 ms | **20.04×** | **1.82×** | **3.18×** | 3.93 | 3.09 | 56M | 56M | **PASS** |

## 5. Locale Sensitivity Analysis

### Locale Sensitivity: en_US.UTF-8 vs LC_ALL=C (22 Scenarios)

> Ratio = UTF-8 median / C median. A ratio > 1.00× indicates that the C locale is faster (multibyte/case-folding overhead in UTF-8).

| Scenario | Description | G0 UTF-8 | G0 C | G0 (U/C) | G1 UTF-8 | G1 C | G1 (U/C) | R0 UTF-8 | R0 C | R0 (U/C) | U0 UTF-8 | U0 C | U0 (U/C) |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | rare literal ($BIG) | 611.5 ms | 674.2 ms | **0.91×** | 24.4 ms | 45.8 ms | **0.53×** | 208.1 ms | 243.1 ms | **0.86×** | 355.2 ms | 411.5 ms | **0.86×** |
| `B-03` | moderate, line numbers ($BIG) | 1.02 s | 1.06 s | **0.96×** | 56.2 ms | 112.1 ms | **0.50×** | 305.3 ms | 373.0 ms | **0.82×** | 424.6 ms | 473.0 ms | **0.90×** |
| `B-04` | DFA regex ($BIG) | 539.7 ms | 534.8 ms | **1.01×** | 31.1 ms | 46.3 ms | **0.67×** | 238.8 ms | 240.6 ms | **0.99×** | 532.3 ms | 540.7 ms | **0.98×** |
| `B-05` | case-insensitive dense ($BIG) | 2.09 s | 1.53 s | **1.36×** | 54.8 ms | 108.6 ms | **0.50×** | 378.0 ms | 441.4 ms | **0.86×** | 317.1 ms | 380.5 ms | **0.83×** |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.12 s | 1.11 s | **1.01×** | 620.4 ms | 651.7 ms | **0.95×** | 865.9 ms | 857.2 ms | **1.01×** | 874.0 ms | 852.1 ms | **1.03×** |
| `L-00` | harness floor (/bin/true) | 1.4 ms | 1.4 ms | **1.03×** | 1.4 ms | 1.4 ms | **1.00×** | 1.4 ms | 1.3 ms | **1.02×** | 1.4 ms | 1.3 ms | **1.03×** |
| `L-01` | one small file (init/main.c) | 1.4 ms | 1.4 ms | **1.00×** | 1.4 ms | 1.4 ms | **1.00×** | 3.5 ms | 3.5 ms | **1.00×** | 3.5 ms | 3.5 ms | **0.99×** |
| `M-02` | 1,000 literals, tree | 17.01 s | 16.99 s | **1.00×** | 157.1 ms | 155.4 ms | **1.01×** | 541.1 ms | 542.5 ms | **1.00×** | 450.1 ms | 451.7 ms | **1.00×** |
| `M-04` | 1,000 literals, -i | 83.58 s | 23.00 s | **3.63×** | 174.0 ms | 172.7 ms | **1.01×** | 1.34 s | 1.33 s | **1.00×** | 574.2 ms | 575.8 ms | **1.00×** |
| `T-01` | zero-match literal | 2.78 s | 2.79 s | **1.00×** | 133.7 ms | 135.5 ms | **0.99×** | 248.3 ms | 247.5 ms | **1.00×** | 356.9 ms | 353.6 ms | **1.01×** |
| `T-03` | moderate literal, line numbers | 3.42 s | 3.47 s | **0.99×** | 137.5 ms | 137.9 ms | **1.00×** | 252.2 ms | 253.6 ms | **0.99×** | 368.4 ms | 368.6 ms | **1.00×** |
| `T-04` | dense literal, line numbers | 3.60 s | 3.61 s | **1.00×** | 146.4 ms | 147.4 ms | **0.99×** | 288.9 ms | 288.4 ms | **1.00×** | 430.7 ms | 434.6 ms | **0.99×** |
| `T-06` | files-with-matches | 2.92 s | 2.89 s | **1.01×** | 136.4 ms | 135.0 ms | **1.01×** | 258.5 ms | 256.4 ms | **1.01×** | 350.4 ms | 339.4 ms | **1.03×** |
| `T-09` | case-insensitive literal | 4.40 s | 3.59 s | **1.23×** | 142.0 ms | 141.2 ms | **1.01×** | 410.0 ms | 377.6 ms | **1.09×** | 518.3 ms | 505.8 ms | **1.02×** |
| `T-10` | word match | 3.29 s | 3.19 s | **1.03×** | 136.5 ms | 136.6 ms | **1.00×** | 257.5 ms | 255.1 ms | **1.01×** | 364.2 ms | 360.5 ms | **1.01×** |
| `T-11` | DFA regex with must-literal | 2.87 s | 2.85 s | **1.01×** | 137.9 ms | 137.7 ms | **1.00×** | 253.5 ms | 247.9 ms | **1.02×** | 352.9 ms | 350.6 ms | **1.01×** |
| `T-12` | anchored dense regex | 3.94 s | 3.55 s | **1.11×** | 153.9 ms | 143.9 ms | **1.07×** | 318.1 ms | 311.8 ms | **1.02×** | 443.2 ms | 436.9 ms | **1.01×** |
| `T-15` | literal-free regex | 3.18 s | 3.18 s | **1.00×** | 157.3 ms | 156.4 ms | **1.01×** | 278.8 ms | 278.4 ms | **1.00×** | 327.9 ms | 330.3 ms | **0.99×** |
| `T-16` | PCRE2 lookaround, dense | 30.95 s | 13.64 s | **2.27×** | 268.2 ms | 196.8 ms | **1.36×** | 2.77 s | 2.84 s | **0.98×** | 2.97 s | 2.97 s | **1.00×** |
| `T-25b` | quiet, immediate match | 2.4 ms | 2.5 ms | **0.98×** | 8.9 ms | 10.9 ms | **0.82×** | 5.7 ms | 5.6 ms | **1.00×** | 9.8 ms | 9.9 ms | **0.99×** |
| `U-01` | out-of-the-box UX | 3.45 s | 3.45 s | **1.00×** | 137.0 ms | 137.1 ms | **1.00×** | 283.5 ms | 281.5 ms | **1.01×** | 365.5 ms | 370.7 ms | **0.99×** |
| `U-02` | naive invocation (scans 6 GB .git) | 4.49 s | 4.52 s | **0.99×** | 187.5 ms | 187.5 ms | **1.00×** | 284.8 ms | 282.5 ms | **1.01×** | 368.3 ms | 368.2 ms | **1.00×** |

## 6. Cold Page Cache Analysis

### Cold Page Cache Performance (fadvise Evicted)

> Eviction via posix_fadvise(POSIX_FADV_DONTNEED) with residency verification (< 2% resident) before every run.
> Cold/Warm Ratio = Cold median / Warm median. Cold Throughput = Corpus Size / Cold Time.

| Scenario | Description | Tool | Warm (ms) | Cold (ms) | Cold / Warm Ratio | Cold Throughput |
| :--- | :--- | :---: | ---: | ---: | ---: | ---: |
| `B-01` | rare literal ($BIG) | **G0** | 611.5 ms | 1.17 s | 1.92× | 1.24 GB/s |
| `B-01` | rare literal ($BIG) | **G1** | 24.4 ms | 890.0 ms | 36.54× | 1.63 GB/s |
| `B-01` | rare literal ($BIG) | **G1 (12t)** | 23.0 ms | 833.6 ms | 36.20× | 1.74 GB/s |
| `B-01` | rare literal ($BIG) | **R0** | 208.1 ms | 981.0 ms | 4.71× | 1.48 GB/s |
| `B-01` | rare literal ($BIG) | **R0 (-j 32)** | 160.1 ms | 978.7 ms | 6.11× | 1.48 GB/s |
| `B-01` | rare literal ($BIG) | **U0** | 355.2 ms | 1.24 s | 3.49× | 1.17 GB/s |
| `B-01` | rare literal ($BIG) | **U0 (-J 32)** | 337.5 ms | 1.37 s | 4.06× | 1.06 GB/s |
| `T-01` | zero-match literal | **G0** | 2.78 s | 18.79 s | 6.75× | 89 MB/s |
| `T-01` | zero-match literal | **G1** | 133.7 ms | 1.28 s | 9.57× | 1.28 GB/s |
| `T-01` | zero-match literal | **G1 (12t)** | 200.4 ms | 1.79 s | 8.92× | 939 MB/s |
| `T-01` | zero-match literal | **R0** | 248.3 ms | 2.00 s | 8.05× | 839 MB/s |
| `T-01` | zero-match literal | **R0 (-j 32)** | 140.7 ms | 1.31 s | 9.32× | 1.25 GB/s |
| `T-01` | zero-match literal | **U0** | 356.9 ms | 2.03 s | 5.70× | 825 MB/s |
| `T-01` | zero-match literal | **U0 (-J 32)** | 445.5 ms | 1.31 s | 2.95× | 1.25 GB/s |
| `T-03` | moderate literal, line numbers | **G0** | 3.42 s | 19.74 s | 5.76× | 85 MB/s |
| `T-03` | moderate literal, line numbers | **G1** | 137.5 ms | 1.28 s | 9.34× | 1.28 GB/s |
| `T-03` | moderate literal, line numbers | **G1 (12t)** | 215.2 ms | 1.79 s | 8.31× | 939 MB/s |
| `T-03` | moderate literal, line numbers | **R0** | 252.2 ms | 2.02 s | 8.00× | 832 MB/s |
| `T-03` | moderate literal, line numbers | **R0 (-j 32)** | 145.0 ms | 1.31 s | 9.01× | 1.25 GB/s |
| `T-03` | moderate literal, line numbers | **U0** | 368.4 ms | 2.04 s | 5.54× | 822 MB/s |
| `T-03` | moderate literal, line numbers | **U0 (-J 32)** | 446.1 ms | 1.31 s | 2.93× | 1.25 GB/s |
| `T-06` | files-with-matches | **G0** | 2.92 s | 19.00 s | 6.51× | 88 MB/s |
| `T-06` | files-with-matches | **G1** | 136.4 ms | 1.27 s | 9.33× | 1.29 GB/s |
| `T-06` | files-with-matches | **G1 (12t)** | 200.5 ms | 1.79 s | 8.91× | 939 MB/s |
| `T-06` | files-with-matches | **R0** | 258.5 ms | 2.02 s | 7.80× | 833 MB/s |
| `T-06` | files-with-matches | **R0 (-j 32)** | 145.4 ms | 1.30 s | 8.96× | 1.26 GB/s |
| `T-06` | files-with-matches | **U0** | 350.4 ms | 2.02 s | 5.76× | 832 MB/s |
| `T-06` | files-with-matches | **U0 (-J 32)** | 448.9 ms | 1.31 s | 2.91× | 1.25 GB/s |

## 7. Thread Scaling Analysis

### Multi-Thread Scaling Sweep

| Scenario | Tool | T=1 | T=2 | T=4 | T=8 | T=12 | T=16 | T=24 | T=32 | T=48 | T=64 | T=72 | Peak Speedup vs G0 |
| :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | **G1** | 264.1 ms (2.3×) | 101.4 ms (6.0×) | 54.2 ms (11.3×) | 29.5 ms (20.7×) | 23.0 ms (26.6×) | 19.8 ms (30.8×) | 21.8 ms (28.0×) | 18.7 ms (32.7×) | 21.9 ms (27.9×) | 23.1 ms (26.5×) | 23.0 ms (26.6×) | **32.67×** |
| `B-01` | **R0** | 169.4 ms (3.6×) | 169.0 ms (3.6×) | 169.8 ms (3.6×) | 165.7 ms (3.7×) | 168.0 ms (3.6×) | 169.8 ms (3.6×) | 165.6 ms (3.7×) | 160.1 ms (3.8×) | 175.6 ms (3.5×) | 179.6 ms (3.4×) | 176.8 ms (3.5×) | **3.82×** |
| `B-01` | **U0** | 342.7 ms (1.8×) | 342.2 ms (1.8×) | 344.8 ms (1.8×) | 335.1 ms (1.8×) | 336.0 ms (1.8×) | 335.3 ms (1.8×) | 333.0 ms (1.8×) | 337.5 ms (1.8×) | 343.2 ms (1.8×) | 346.9 ms (1.8×) | 335.7 ms (1.8×) | **1.84×** |
| `B-04` | **G1** | 282.8 ms (1.9×) | 112.4 ms (4.8×) | 60.7 ms (8.9×) | 33.5 ms (16.1×) | 24.2 ms (22.3×) | 20.9 ms (25.9×) | 22.1 ms (24.5×) | 19.8 ms (27.2×) | 20.0 ms (27.0×) | 22.9 ms (23.5×) | 21.7 ms (24.8×) | **27.24×** |
| `B-04` | **R0** | 179.4 ms (3.0×) | 173.2 ms (3.1×) | 175.2 ms (3.1×) | 169.1 ms (3.2×) | 162.2 ms (3.3×) | 154.0 ms (3.5×) | 154.6 ms (3.5×) | 155.0 ms (3.5×) | 157.3 ms (3.4×) | 156.8 ms (3.4×) | 153.4 ms (3.5×) | **3.52×** |
| `B-04` | **U0** | 477.6 ms (1.1×) | 476.7 ms (1.1×) | 477.5 ms (1.1×) | 470.3 ms (1.1×) | 473.8 ms (1.1×) | 463.6 ms (1.2×) | 463.2 ms (1.2×) | 464.8 ms (1.2×) | 465.0 ms (1.2×) | 466.1 ms (1.2×) | 467.3 ms (1.2×) | **1.17×** |
| `M-02` | **G1** | 2.87 s (5.9×) | 1.00 s (17.0×) | 596.6 ms (28.5×) | 334.1 ms (50.9×) | 237.9 ms (71.5×) | 186.9 ms (91.0×) | 166.7 ms (102.0×) | 150.5 ms (113.0×) | 150.5 ms (113.0×) | 157.2 ms (108.2×) | 162.4 ms (104.7×) | **113.01×** |
| `M-02` | **R0** | 5.83 s (2.9×) | 2.98 s (5.7×) | 1.52 s (11.2×) | 786.2 ms (21.6×) | 527.0 ms (32.3×) | 416.1 ms (40.9×) | 339.1 ms (50.2×) | 304.0 ms (55.9×) | 235.7 ms (72.1×) | 229.8 ms (74.0×) | 229.0 ms (74.3×) | **74.25×** |
| `M-02` | **U0** | 4.86 s (3.5×) | 2.54 s (6.7×) | 1.26 s (13.5×) | 650.6 ms (26.1×) | 445.9 ms (38.1×) | 369.0 ms (46.1×) | 410.6 ms (41.4×) | 423.9 ms (40.1×) | 524.9 ms (32.4×) | 515.7 ms (33.0×) | 595.7 ms (28.5×) | **46.09×** |
| `T-01` | **G1** | 2.35 s (1.2×) | 796.6 ms (3.5×) | 487.7 ms (5.7×) | 278.4 ms (10.0×) | 200.4 ms (13.9×) | 170.3 ms (16.3×) | 147.3 ms (18.9×) | 129.3 ms (21.5×) | 136.4 ms (20.4×) | 148.0 ms (18.8×) | 149.3 ms (18.6×) | **21.52×** |
| `T-01` | **R0** | 2.83 s (1.0×) | 1.34 s (2.1×) | 679.3 ms (4.1×) | 348.4 ms (8.0×) | 237.4 ms (11.7×) | 193.7 ms (14.4×) | 158.5 ms (17.5×) | 140.7 ms (19.8×) | 140.8 ms (19.8×) | 144.5 ms (19.3×) | 152.2 ms (18.3×) | **19.78×** |
| `T-01` | **U0** | 3.62 s (0.8×) | 1.94 s (1.4×) | 971.0 ms (2.9×) | 502.1 ms (5.5×) | 351.1 ms (7.9×) | 381.0 ms (7.3×) | 470.4 ms (5.9×) | 445.5 ms (6.2×) | 577.2 ms (4.8×) | 557.2 ms (5.0×) | 614.7 ms (4.5×) | **7.92×** |
| `T-04` | **G1** | 2.49 s (1.4×) | 853.1 ms (4.2×) | 519.5 ms (6.9×) | 297.1 ms (12.1×) | 212.7 ms (16.9×) | 189.5 ms (19.0×) | 157.9 ms (22.8×) | 142.5 ms (25.2×) | 151.1 ms (23.8×) | 159.7 ms (22.5×) | 162.2 ms (22.2×) | **25.24×** |
| `T-04` | **R0** | 3.00 s (1.2×) | 1.48 s (2.4×) | 744.4 ms (4.8×) | 385.0 ms (9.3×) | 277.0 ms (13.0×) | 246.8 ms (14.6×) | 271.6 ms (13.2×) | 280.4 ms (12.8×) | 290.3 ms (12.4×) | 304.3 ms (11.8×) | 303.9 ms (11.8×) | **14.57×** |
| `T-04` | **U0** | 3.85 s (0.9×) | 2.04 s (1.8×) | 1.05 s (3.4×) | 563.9 ms (6.4×) | 431.3 ms (8.3×) | 400.9 ms (9.0×) | 424.2 ms (8.5×) | 420.2 ms (8.6×) | 502.1 ms (7.2×) | 532.8 ms (6.8×) | 624.7 ms (5.8×) | **8.97×** |
| `T-06` | **G1** | 2.33 s (1.3×) | 796.7 ms (3.7×) | 485.5 ms (6.0×) | 279.3 ms (10.4×) | 200.5 ms (14.6×) | 163.2 ms (17.9×) | 148.1 ms (19.7×) | 127.2 ms (22.9×) | 138.7 ms (21.0×) | 149.4 ms (19.5×) | 150.7 ms (19.4×) | **22.93×** |
| `T-06` | **R0** | 2.89 s (1.0×) | 1.38 s (2.1×) | 696.9 ms (4.2×) | 359.4 ms (8.1×) | 247.3 ms (11.8×) | 191.4 ms (15.2×) | 169.5 ms (17.2×) | 145.4 ms (20.1×) | 163.8 ms (17.8×) | 173.6 ms (16.8×) | 176.4 ms (16.5×) | **20.07×** |
| `T-06` | **U0** | 3.46 s (0.8×) | 1.82 s (1.6×) | 925.1 ms (3.2×) | 481.1 ms (6.1×) | 341.5 ms (8.5×) | 404.9 ms (7.2×) | 472.7 ms (6.2×) | 448.9 ms (6.5×) | 561.2 ms (5.2×) | 552.9 ms (5.3×) | 617.7 ms (4.7×) | **8.54×** |
| `T-10` | **G1** | 2.37 s (1.4×) | 811.8 ms (4.0×) | 491.5 ms (6.7×) | 282.1 ms (11.7×) | 202.8 ms (16.2×) | 162.2 ms (20.3×) | 140.7 ms (23.4×) | 128.3 ms (25.6×) | 142.5 ms (23.1×) | 146.7 ms (22.4×) | 152.4 ms (21.6×) | **25.62×** |
| `T-10` | **R0** | 2.87 s (1.1×) | 1.38 s (2.4×) | 697.7 ms (4.7×) | 372.3 ms (8.8×) | 244.4 ms (13.4×) | 187.1 ms (17.6×) | 160.0 ms (20.5×) | 145.8 ms (22.5×) | 147.4 ms (22.3×) | 149.6 ms (22.0×) | 150.5 ms (21.8×) | **22.54×** |
| `T-10` | **U0** | 3.66 s (0.9×) | 1.93 s (1.7×) | 980.7 ms (3.4×) | 510.0 ms (6.4×) | 357.9 ms (9.2×) | 368.0 ms (8.9×) | 467.5 ms (7.0×) | 450.3 ms (7.3×) | 555.9 ms (5.9×) | 548.7 ms (6.0×) | 614.1 ms (5.4×) | **9.18×** |
| `T-15` | **G1** | 2.86 s (1.1×) | 985.1 ms (3.2×) | 588.7 ms (5.4×) | 338.3 ms (9.4×) | 239.1 ms (13.3×) | 201.5 ms (15.8×) | 163.2 ms (19.5×) | 149.4 ms (21.3×) | 151.0 ms (21.1×) | 158.0 ms (20.1×) | 159.5 ms (20.0×) | **21.30×** |
| `T-15` | **R0** | 3.03 s (1.0×) | 1.53 s (2.1×) | 769.2 ms (4.1×) | 410.7 ms (7.7×) | 266.8 ms (11.9×) | 211.7 ms (15.0×) | 172.6 ms (18.4×) | 158.9 ms (20.0×) | 150.4 ms (21.2×) | 151.4 ms (21.0×) | 153.0 ms (20.8×) | **21.17×** |
| `T-15` | **U0** | 3.32 s (1.0×) | 1.75 s (1.8×) | 886.6 ms (3.6×) | 462.9 ms (6.9×) | 332.2 ms (9.6×) | 450.5 ms (7.1×) | 474.8 ms (6.7×) | 445.5 ms (7.1×) | 526.0 ms (6.1×) | 522.7 ms (6.1×) | 577.3 ms (5.5×) | **9.58×** |
| `T-16` | **G1** | 5.02 s (6.2×) | 1.68 s (18.4×) | 1.02 s (30.4×) | 572.7 ms (54.1×) | 406.4 ms (76.2×) | 329.2 ms (94.0×) | 295.1 ms (104.9×) | 260.9 ms (118.6×) | 208.6 ms (148.4×) | 197.0 ms (157.1×) | 197.8 ms (156.5×) | **157.09×** |
| `T-16` | **R0** | 31.42 s (1.0×) | 15.83 s (2.0×) | 7.98 s (3.9×) | 4.05 s (7.6×) | 2.73 s (11.4×) | 2.17 s (14.3×) | 1.88 s (16.4×) | 1.79 s (17.3×) | 1.30 s (23.9×) | 1.18 s (26.3×) | 1.18 s (26.3×) | **26.32×** |
| `T-16` | **U0** | 34.33 s (0.9×) | 17.39 s (1.8×) | 8.75 s (3.5×) | 4.41 s (7.0×) | 2.97 s (10.4×) | 2.27 s (13.7×) | 1.52 s (20.4×) | 1.15 s (26.8×) | 1.16 s (26.6×) | 1.19 s (26.1×) | 1.23 s (25.1×) | **26.80×** |

### Matched Thread Comparison: G1 (32t) vs G1 (12t) vs R0 (Default 12t) vs R0 (-j 32)

> Side-by-side comparison of G1 (default 32 threads and matched 12 threads) against both out-of-the-box R0 (default 12 threads) and thread-matched `R0 -j 32` (32 threads).

| Scenario | Cat | Description | G0 (1t) | G1 (12t) | R0 (12t) | G1 vs R0 (12t) | G1 (32t) | R0 (-j 32) | G1 vs R0 (32t) | G1 (32t) vs R0 (12t) |
| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | B | rare literal ($BIG) | 611.5 ms | 23.0 ms | 208.1 ms | **9.04×** | 24.4 ms | 160.1 ms | **6.57×** | **8.54×** |
| `B-02` | B | count dense ($BIG) | 662.8 ms | 37.8 ms | 215.5 ms | **5.70×** | 29.4 ms | 283.5 ms | **9.64×** | **7.32×** |
| `B-03` | B | moderate, line numbers ($BIG) | 1.02 s | 112.0 ms | 305.3 ms | **2.73×** | 56.2 ms | 411.4 ms | **7.32×** | **5.43×** |
| `B-04` | B | DFA regex ($BIG) | 539.7 ms | 24.2 ms | 238.8 ms | **9.87×** | 31.1 ms | 155.0 ms | **4.99×** | **7.68×** |
| `B-05` | B | case-insensitive dense ($BIG) | 2.09 s | 90.8 ms | 378.0 ms | **4.16×** | 54.8 ms | 490.3 ms | **8.94×** | **6.90×** |
| `B-06` | B | word match ($BIG) | 450.8 ms | 33.3 ms | 241.9 ms | **7.26×** | 28.8 ms | 283.3 ms | **9.83×** | **8.39×** |
| `B-07` | B | literal-free regex ($BIG) | 766.5 ms | 74.2 ms | 1.61 s | **21.65×** | 34.9 ms | 1.59 s | **45.42×** | **46.03×** |
| `B-08` | B | PCRE2 lookaround ($BIG) | 25.27 s | 382.4 ms | 25.50 s | **66.67×** | 217.4 ms | 25.48 s | **117.17×** | **117.25×** |
| `B-09` | B | context ($BIG) | 1.06 s | 87.6 ms | 429.6 ms | **4.90×** | 92.7 ms | 486.5 ms | **5.25×** | **4.63×** |
| `B-10` | B | only-matching ($BIG) | 884.5 ms | 71.6 ms | 267.0 ms | **3.73×** | 53.2 ms | 303.2 ms | **5.70×** | **5.02×** |
| `B-11` | B | inverted count ($BIG) | 1.10 s | 118.4 ms | 1.40 s | **11.86×** | 67.3 ms | 1.40 s | **20.83×** | **20.84×** |
| `B-12` | B | stdin redirect (< $BIG) | 671.9 ms | 30.0 ms | 354.3 ms | **11.81×** | 45.4 ms | 363.6 ms | **8.00×** | **7.80×** |
| `B-13` | B | FIFO pipe (cat $BIG \\|) | 1.12 s | 864.3 ms | 865.9 ms | **1.00×** | 620.4 ms | 874.1 ms | **1.41×** | **1.40×** |
| `B-14` | B | real 24 MB header (big-24M.h) | 44.0 ms | 14.4 ms | 39.8 ms | **2.76×** | 12.3 ms | 39.8 ms | **3.24×** | **3.24×** |
| `L-00` | L | harness floor (/bin/true) | 1.4 ms | 1.4 ms | 1.4 ms | **0.97×** | 1.4 ms | 1.4 ms | **1.01×** | **1.01×** |
| `L-01` | L | one small file (init/main.c) | 1.4 ms | 1.3 ms | 3.5 ms | **2.62×** | 1.4 ms | 3.5 ms | **2.57×** | **2.56×** |
| `L-02` | L | tiny tree (kernel/sched) | 5.7 ms | 3.6 ms | 5.7 ms | **1.59×** | 3.5 ms | 7.7 ms | **2.20×** | **1.62×** |
| `L-03` | L | quiet first match in big file | 1.4 ms | 1.4 ms | 3.5 ms | **2.53×** | 1.4 ms | 3.5 ms | **2.52×** | **2.55×** |
| `M-01` | M | 100 literals, tree | 13.75 s | 233.5 ms | 502.7 ms | **2.15×** | 144.3 ms | 311.0 ms | **2.16×** | **3.48×** |
| `M-02` | M | 1,000 literals, tree | 17.01 s | 237.9 ms | 541.1 ms | **2.27×** | 157.1 ms | 304.0 ms | **1.94×** | **3.44×** |
| `M-03` | M | 10,000 literals, tree | 20.15 s | 346.1 ms | 1.17 s | **3.39×** | 230.4 ms | 722.1 ms | **3.13×** | **5.10×** |
| `M-04` | M | 1,000 literals, -i | 83.58 s | 286.6 ms | 1.34 s | **4.68×** | 174.0 ms | 1.34 s | **7.70×** | **7.70×** |
| `M-05` | M | 1,000 literals, -w | 17.00 s | 247.9 ms | 846.3 ms | **3.41×** | 156.2 ms | 488.3 ms | **3.13×** | **5.42×** |
| `M-06` | M | 1,000 literals, $BIG | 12.43 s | 90.5 ms | 2.72 s | **30.01×** | 55.5 ms | 2.72 s | **49.05×** | **49.00×** |
| `T-01` | T | zero-match literal | 2.78 s | 200.4 ms | 248.3 ms | **1.24×** | 133.7 ms | 140.7 ms | **1.05×** | **1.86×** |
| `T-02` | T | rare literal | 2.99 s | 206.2 ms | 248.2 ms | **1.20×** | 134.8 ms | 143.9 ms | **1.07×** | **1.84×** |
| `T-03` | T | moderate literal, line numbers | 3.42 s | 215.2 ms | 252.2 ms | **1.17×** | 137.5 ms | 145.0 ms | **1.05×** | **1.83×** |
| `T-04` | T | dense literal, line numbers | 3.60 s | 212.7 ms | 288.9 ms | **1.36×** | 146.4 ms | 280.4 ms | **1.91×** | **1.97×** |
| `T-05` | T | very dense literal | 3.73 s | 234.1 ms | 413.4 ms | **1.77×** | 220.3 ms | 489.0 ms | **2.22×** | **1.88×** |
| `T-06` | T | files-with-matches | 2.92 s | 200.5 ms | 258.5 ms | **1.29×** | 136.4 ms | 145.4 ms | **1.07×** | **1.90×** |
| `T-07` | T | files-without-match | 2.52 s | 193.7 ms | 291.2 ms | **1.50×** | 132.1 ms | 182.3 ms | **1.38×** | **2.20×** |
| `T-08` | T | count per file | 2.77 s | 200.9 ms | 581.7 ms | **2.90×** | 137.8 ms | 735.0 ms | **5.33×** | **4.22×** |
| `T-09` | T | case-insensitive literal | 4.40 s | 209.2 ms | 410.0 ms | **1.96×** | 142.0 ms | 458.1 ms | **3.23×** | **2.89×** |
| `T-10` | T | word match | 3.29 s | 202.8 ms | 257.5 ms | **1.27×** | 136.5 ms | 145.8 ms | **1.07×** | **1.89×** |
| `T-11` | T | DFA regex with must-literal | 2.87 s | 200.9 ms | 253.5 ms | **1.26×** | 137.9 ms | 145.3 ms | **1.05×** | **1.84×** |
| `T-12` | T | anchored dense regex | 3.94 s | 225.2 ms | 318.1 ms | **1.41×** | 153.9 ms | 348.4 ms | **2.26×** | **2.07×** |
| `T-13` | T | literal alternation + word boundary | 2.97 s | 203.9 ms | 264.0 ms | **1.29×** | 139.1 ms | 154.6 ms | **1.11×** | **1.90×** |
| `T-14` | T | optional group + alternation | 2.90 s | 201.6 ms | 248.6 ms | **1.23×** | 138.3 ms | 144.1 ms | **1.04×** | **1.80×** |
| `T-15` | T | literal-free regex | 3.18 s | 239.1 ms | 278.8 ms | **1.17×** | 157.3 ms | 158.9 ms | **1.01×** | **1.77×** |
| `T-16` | T | PCRE2 lookaround, dense | 30.95 s | 406.4 ms | 2.77 s | **6.81×** | 268.2 ms | 1.79 s | **6.68×** | **10.32×** |
| `T-17` | T | PCRE2 rare with literal | 4.52 s | 200.4 ms | 433.3 ms | **2.16×** | 138.3 ms | 280.8 ms | **2.03×** | **3.13×** |
| `T-18` | T | only-matching | 3.22 s | 225.2 ms | 252.4 ms | **1.12×** | 155.5 ms | 148.3 ms | **0.95×** | **1.62×** |
| `T-19` | T | context, rare | 3.41 s | 198.6 ms | 262.4 ms | **1.32×** | 136.0 ms | 153.5 ms | **1.13×** | **1.93×** |
| `T-20` | T | context, moderate | 3.44 s | 204.0 ms | 266.5 ms | **1.31×** | 138.1 ms | 159.1 ms | **1.15×** | **1.93×** |
| `T-21` | T | inverted count | 3.52 s | 271.8 ms | 638.4 ms | **2.35×** | 180.8 ms | 746.5 ms | **4.13×** | **3.53×** |
| `T-22` | T | glob include | 1.68 s | 95.7 ms | 117.1 ms | **1.22×** | 75.0 ms | 71.0 ms | **0.95×** | **1.56×** |
| `T-23` | T | glob + sub-scope | 92.6 ms | 9.8 ms | 15.2 ms | **1.55×** | 8.9 ms | 16.4 ms | **1.84×** | **1.71×** |
| `T-24` | T | max-count per file | 2.87 s | 197.4 ms | 248.4 ms | **1.26×** | 134.9 ms | 143.9 ms | **1.07×** | **1.84×** |
| `T-25a` | T | quiet, no match | 2.78 s | 197.7 ms | 250.2 ms | **1.27×** | 134.0 ms | 147.2 ms | **1.10×** | **1.87×** |
| `T-25b` | T | quiet, immediate match | 2.4 ms | 6.7 ms | 5.7 ms | **0.85×** | 8.9 ms | 5.7 ms | **0.64×** | **0.64×** |
| `T-26` | T | byte offsets | 3.43 s | 202.8 ms | 255.6 ms | **1.26×** | 137.4 ms | 146.5 ms | **1.07×** | **1.86×** |
| `T-27` | T | sub-scope drivers/ | 1.68 s | 96.9 ms | 119.5 ms | **1.23×** | 67.2 ms | 76.2 ms | **1.13×** | **1.78×** |
| `T-28` | T | sub-scope kernel mm fs | 137.9 ms | 10.9 ms | 15.4 ms | **1.41×** | 10.1 ms | 13.4 ms | **1.32×** | **1.52×** |
| `U-01` | U | out-of-the-box UX | 3.45 s | 203.0 ms | 283.5 ms | **1.40×** | 137.0 ms | 160.7 ms | **1.17×** | **2.07×** |
| `U-02` | U | naive invocation (scans 6 GB .git) | 4.49 s | 235.8 ms | 284.8 ms | **1.21×** | 187.5 ms | 161.2 ms | **0.86×** | **1.52×** |
| `X-01` | X | git ls-files \\| xargs | 3.27 s | 356.0 ms | 862.0 ms | **2.42×** | 315.7 ms | 795.9 ms | **2.52×** | **2.73×** |
| `P-01` | P | backreference (\b([a-z]{4,})_\1\b) | 47.10 s | 488.7 ms | 841.7 ms | **1.72×** | 318.7 ms | 577.1 ms | **1.81×** | **2.64×** |
| `P-02` | P | 1,000-way regex alternation | 13.40 s | 246.5 ms | 980.2 ms | **3.98×** | 167.5 ms | 919.0 ms | **5.49×** | **5.85×** |
| `P-03` | P | dot-star heavy (.*_lock.*_unlock) | 2.81 s | 200.6 ms | 255.1 ms | **1.27×** | 140.0 ms | 148.6 ms | **1.06×** | **1.82×** |

### Matched Thread Comparison: G1 (32t) vs G1 (12t) vs U0 (Default 12t) vs U0 (-J 32)

> Side-by-side comparison of G1 (default 32 threads and matched 12 threads) against both out-of-the-box U0 (default 12 threads) and thread-matched `U0 -J 32` (32 threads).

| Scenario | Cat | Description | G0 (1t) | G1 (12t) | U0 (12t) | G1 vs U0 (12t) | G1 (32t) | U0 (-J 32) | G1 vs U0 (32t) | G1 (32t) vs U0 (12t) |
| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | B | rare literal ($BIG) | 611.5 ms | 23.0 ms | 355.2 ms | **15.43×** | 24.4 ms | 337.5 ms | **13.86×** | **14.58×** |
| `B-02` | B | count dense ($BIG) | 662.8 ms | 37.8 ms | 315.5 ms | **8.34×** | 29.4 ms | 339.7 ms | **11.55×** | **10.72×** |
| `B-03` | B | moderate, line numbers ($BIG) | 1.02 s | 112.0 ms | 424.6 ms | **3.79×** | 56.2 ms | 490.7 ms | **8.73×** | **7.55×** |
| `B-04` | B | DFA regex ($BIG) | 539.7 ms | 24.2 ms | 532.3 ms | **22.00×** | 31.1 ms | 464.8 ms | **14.96×** | **17.13×** |
| `B-05` | B | case-insensitive dense ($BIG) | 2.09 s | 90.8 ms | 317.1 ms | **3.49×** | 54.8 ms | 396.7 ms | **7.24×** | **5.79×** |
| `B-06` | B | word match ($BIG) | 450.8 ms | 33.3 ms | 330.9 ms | **9.94×** | 28.8 ms | 333.0 ms | **11.55×** | **11.48×** |
| `B-07` | B | literal-free regex ($BIG) | 766.5 ms | 74.2 ms | 323.6 ms | **4.36×** | 34.9 ms | 333.1 ms | **9.54×** | **9.27×** |
| `B-08` | B | PCRE2 lookaround ($BIG) | 25.27 s | 382.4 ms | 26.07 s | **68.17×** | 217.4 ms | 26.07 s | **119.88×** | **119.89×** |
| `B-09` | B | context ($BIG) | 1.06 s | 87.6 ms | 435.0 ms | **4.97×** | 92.7 ms | 443.4 ms | **4.78×** | **4.69×** |
| `B-10` | B | only-matching ($BIG) | 884.5 ms | 71.6 ms | 332.5 ms | **4.64×** | 53.2 ms | 343.5 ms | **6.46×** | **6.25×** |
| `B-11` | B | inverted count ($BIG) | 1.10 s | 118.4 ms | 1.15 s | **9.71×** | 67.3 ms | 1.19 s | **17.61×** | **17.07×** |
| `B-12` | B | stdin redirect (< $BIG) | 671.9 ms | 30.0 ms | 415.5 ms | **13.86×** | 45.4 ms | 425.1 ms | **9.35×** | **9.14×** |
| `B-13` | B | FIFO pipe (cat $BIG \\|) | 1.12 s | 864.3 ms | 874.0 ms | **1.01×** | 620.4 ms | 895.6 ms | **1.44×** | **1.41×** |
| `B-14` | B | real 24 MB header (big-24M.h) | 44.0 ms | 14.4 ms | 37.6 ms | **2.61×** | 12.3 ms | 36.6 ms | **2.98×** | **3.06×** |
| `L-00` | L | harness floor (/bin/true) | 1.4 ms | 1.4 ms | 1.4 ms | **0.98×** | 1.4 ms | 1.4 ms | **1.00×** | **1.01×** |
| `L-01` | L | one small file (init/main.c) | 1.4 ms | 1.3 ms | 3.5 ms | **2.60×** | 1.4 ms | 3.5 ms | **2.56×** | **2.55×** |
| `L-02` | L | tiny tree (kernel/sched) | 5.7 ms | 3.6 ms | 6.7 ms | **1.87×** | 3.5 ms | 7.8 ms | **2.23×** | **1.90×** |
| `L-03` | L | quiet first match in big file | 1.4 ms | 1.4 ms | 3.5 ms | **2.52×** | 1.4 ms | 3.5 ms | **2.55×** | **2.54×** |
| `M-01` | M | 100 literals, tree | 13.75 s | 233.5 ms | 452.3 ms | **1.94×** | 144.3 ms | 416.5 ms | **2.89×** | **3.13×** |
| `M-02` | M | 1,000 literals, tree | 17.01 s | 237.9 ms | 450.1 ms | **1.89×** | 157.1 ms | 423.9 ms | **2.70×** | **2.87×** |
| `M-03` | M | 10,000 literals, tree | 20.15 s | 346.1 ms | 657.3 ms | **1.90×** | 230.4 ms | 488.7 ms | **2.12×** | **2.85×** |
| `M-04` | M | 1,000 literals, -i | 83.58 s | 286.6 ms | 574.2 ms | **2.00×** | 174.0 ms | 383.4 ms | **2.20×** | **3.30×** |
| `M-05` | M | 1,000 literals, -w | 17.00 s | 247.9 ms | 452.3 ms | **1.82×** | 156.2 ms | 415.5 ms | **2.66×** | **2.90×** |
| `M-06` | M | 1,000 literals, $BIG | 12.43 s | 90.5 ms | 1.59 s | **17.60×** | 55.5 ms | 1.59 s | **28.75×** | **28.73×** |
| `T-01` | T | zero-match literal | 2.78 s | 200.4 ms | 356.9 ms | **1.78×** | 133.7 ms | 445.5 ms | **3.33×** | **2.67×** |
| `T-02` | T | rare literal | 2.99 s | 206.2 ms | 360.9 ms | **1.75×** | 134.8 ms | 442.6 ms | **3.28×** | **2.68×** |
| `T-03` | T | moderate literal, line numbers | 3.42 s | 215.2 ms | 368.4 ms | **1.71×** | 137.5 ms | 446.1 ms | **3.24×** | **2.68×** |
| `T-04` | T | dense literal, line numbers | 3.60 s | 212.7 ms | 430.7 ms | **2.03×** | 146.4 ms | 420.2 ms | **2.87×** | **2.94×** |
| `T-05` | T | very dense literal | 3.73 s | 234.1 ms | 624.4 ms | **2.67×** | 220.3 ms | 715.1 ms | **3.25×** | **2.83×** |
| `T-06` | T | files-with-matches | 2.92 s | 200.5 ms | 350.4 ms | **1.75×** | 136.4 ms | 448.9 ms | **3.29×** | **2.57×** |
| `T-07` | T | files-without-match | 2.52 s | 193.7 ms | 348.3 ms | **1.80×** | 132.1 ms | 399.1 ms | **3.02×** | **2.64×** |
| `T-08` | T | count per file | 2.77 s | 200.9 ms | 771.2 ms | **3.84×** | 137.8 ms | 885.6 ms | **6.43×** | **5.60×** |
| `T-09` | T | case-insensitive literal | 4.40 s | 209.2 ms | 518.3 ms | **2.48×** | 142.0 ms | 588.2 ms | **4.14×** | **3.65×** |
| `T-10` | T | word match | 3.29 s | 202.8 ms | 364.2 ms | **1.80×** | 136.5 ms | 450.3 ms | **3.30×** | **2.67×** |
| `T-11` | T | DFA regex with must-literal | 2.87 s | 200.9 ms | 352.9 ms | **1.76×** | 137.9 ms | 441.8 ms | **3.20×** | **2.56×** |
| `T-12` | T | anchored dense regex | 3.94 s | 225.2 ms | 443.2 ms | **1.97×** | 153.9 ms | 456.8 ms | **2.97×** | **2.88×** |
| `T-13` | T | literal alternation + word boundary | 2.97 s | 203.9 ms | 331.2 ms | **1.62×** | 139.1 ms | 442.2 ms | **3.18×** | **2.38×** |
| `T-14` | T | optional group + alternation | 2.90 s | 201.6 ms | 354.7 ms | **1.76×** | 138.3 ms | 436.8 ms | **3.16×** | **2.56×** |
| `T-15` | T | literal-free regex | 3.18 s | 239.1 ms | 327.9 ms | **1.37×** | 157.3 ms | 445.5 ms | **2.83×** | **2.08×** |
| `T-16` | T | PCRE2 lookaround, dense | 30.95 s | 406.4 ms | 2.97 s | **7.31×** | 268.2 ms | 1.15 s | **4.31×** | **11.08×** |
| `T-17` | T | PCRE2 rare with literal | 4.52 s | 200.4 ms | 339.7 ms | **1.70×** | 138.3 ms | 441.2 ms | **3.19×** | **2.46×** |
| `T-18` | T | only-matching | 3.22 s | 225.2 ms | 360.9 ms | **1.60×** | 155.5 ms | 432.3 ms | **2.78×** | **2.32×** |
| `T-19` | T | context, rare | 3.41 s | 198.6 ms | 366.3 ms | **1.84×** | 136.0 ms | 442.9 ms | **3.26×** | **2.69×** |
| `T-20` | T | context, moderate | 3.44 s | 204.0 ms | 386.4 ms | **1.89×** | 138.1 ms | 439.4 ms | **3.18×** | **2.80×** |
| `T-21` | T | inverted count | 3.52 s | 271.8 ms | 775.8 ms | **2.85×** | 180.8 ms | 895.4 ms | **4.95×** | **4.29×** |
| `T-22` | T | glob include | 1.68 s | 95.7 ms | 253.6 ms | **2.65×** | 75.0 ms | 288.4 ms | **3.84×** | **3.38×** |
| `T-23` | T | glob + sub-scope | 92.6 ms | 9.8 ms | 20.6 ms | **2.09×** | 8.9 ms | 20.6 ms | **2.31×** | **2.31×** |
| `T-24` | T | max-count per file | 2.87 s | 197.4 ms | 356.5 ms | **1.81×** | 134.9 ms | 441.5 ms | **3.27×** | **2.64×** |
| `T-25a` | T | quiet, no match | 2.78 s | 197.7 ms | 340.6 ms | **1.72×** | 134.0 ms | 444.9 ms | **3.32×** | **2.54×** |
| `T-25b` | T | quiet, immediate match | 2.4 ms | 6.7 ms | 9.8 ms | **1.47×** | 8.9 ms | 8.8 ms | **0.99×** | **1.11×** |
| `T-26` | T | byte offsets | 3.43 s | 202.8 ms | 372.0 ms | **1.83×** | 137.4 ms | 448.0 ms | **3.26×** | **2.71×** |
| `T-27` | T | sub-scope drivers/ | 1.68 s | 96.9 ms | 168.3 ms | **1.74×** | 67.2 ms | 180.7 ms | **2.69×** | **2.51×** |
| `T-28` | T | sub-scope kernel mm fs | 137.9 ms | 10.9 ms | 19.6 ms | **1.79×** | 10.1 ms | 21.6 ms | **2.13×** | **1.94×** |
| `U-01` | U | out-of-the-box UX | 3.45 s | 203.0 ms | 365.5 ms | **1.80×** | 137.0 ms | 436.5 ms | **3.18×** | **2.67×** |
| `U-02` | U | naive invocation (scans 6 GB .git) | 4.49 s | 235.8 ms | 368.3 ms | **1.56×** | 187.5 ms | 440.3 ms | **2.35×** | **1.96×** |
| `X-01` | X | git ls-files \\| xargs | 3.27 s | 356.0 ms | 1.06 s | **2.99×** | 315.7 ms | 1.14 s | **3.62×** | **3.37×** |
| `P-01` | P | backreference (\b([a-z]{4,})_\1\b) | 47.10 s | 488.7 ms | 1.07 s | **2.19×** | 318.7 ms | 439.2 ms | **1.38×** | **3.36×** |
| `P-02` | P | 1,000-way regex alternation | 13.40 s | 246.5 ms | 461.8 ms | **1.87×** | 167.5 ms | 422.1 ms | **2.52×** | **2.76×** |
| `P-03` | P | dot-star heavy (.*_lock.*_unlock) | 2.81 s | 200.6 ms | 444.6 ms | **2.22×** | 140.0 ms | 444.9 ms | **3.18×** | **3.18×** |

## 8. Hypothesis Scorecard

### Hypothesis Scorecard (H1 – H9)

| # | Hypothesis | Target Criterion | Observed Outcome | Status |
| :-: | :--- | :--- | :--- | :---: |
| **H1** | Tree literal scan speedup | Ours ≥ 5× G0; within ±30% of R0 | T-01: 20.80× vs G0, 1.86× vs R0; T-04: 24.56× vs G0, 1.97× vs R0 | ✅ PASS |
| **H2** | $BIG intra-file parallelism | Ours ≥ 4× R0 (R0 searches 1 file with 1 thread) | B-01: 8.54× vs R0; B-03: 5.43× vs R0 | ✅ PASS |
| **H3** | Tiny invocation startup latency | Ours ≤ 1.5× G0; R0 ≈ 2–3× G0 | G0: 1.4 ms, G1: 1.4 ms (1.00×), R0: 3.5 ms | ✅ PASS |
| **H4** | Output-bound queries (~1.3M lines) | Ours never slower than G0 | T-05: G1 is 16.91× vs G0 | ✅ PASS |
| **H5** | UTF-8 vs C locale sensitivity | Both greps slower in UTF-8 on -i; R0 unaffected | T-09 (-i): G0 1.23× slower in UTF-8, G1 1.01×; R0 1.09× (unaffected) | ⚠️ CHECK |
| **H6** | Cold page cache | All tools bounded by storage bandwidth at matched threads | T-01: G1 1.28 s (1311 MB/s), R0@32t 1.31 s (1281 MB/s), R0@12t 2.00 s (839 MB/s), G0 18.79 s | ✅ PASS |
| **H7** | 1,000-literal multi-pattern (M-02) | Ours within 2× of R0 | M-02: 108.26× vs G0, 3.44× vs R0 | ✅ PASS |
| **H8** | PCRE2 lookaround (T-16, B-08) | Ours ≫ G0 (literal pre-filter + threads) and ≥ R0 | T-16: 115.41× vs G0, 10.32× vs R0; B-08: 116.23× vs G0 | ✅ PASS |
| **H9** | Scaling past 16 threads | Gains throughput past 16 threads | B-01: 1.06× (16→32 th), T-01: 1.32× (16→32 th); 1..72 thread sweep across 72 logical CPUs (2 NUMA nodes) | ✅ PASS |

