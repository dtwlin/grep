# Linux Kernel-Tree 3-Way Benchmark Results

> Multi-threaded GNU `grep` fork (G1) vs Stock upstream GNU `grep` (G0) vs `ripgrep` 16.0.0 (R0) vs `ugrep` 7.8.5 (U0) vs Distro GNU `grep` 3.12 (G2) vs `git grep` (X1).

## 1. System & Binary Provenance

- **Host**: Intel(R) Xeon(R) Gold 6154 CPU @ 3.00GHz (72 logical cores), 188 GiB RAM
- **Kernel**: `7.3.3`
- **THP**: `[always] madvise never`
- **Corpus**: Linux kernel `v7.4-rc6-40-g07aa4b02beee` clean working tree (97,399 files, 1.68 GB), `linux-all.c` (1.49 GB)
- **Isolation**: All 72 logical CPUs (2 NUMA nodes, CPUs 0-71)
- **Run Note**: Fair 61-scenario Linux kernel benchmark for Supercharged grep v1.0 (G0 and G1 built with identical Clang 21.1.8 ThinLTO + LLD flags, R0 ripgrep 16.0.0 native + PCRE2, U0 ugrep 7.8.5 native + AVX-512 + PCRE2, full 61-scenario 12t/32t warm parity, matched 12t/32t cold-cache runs, and B-15/B-16 -m 1 lookahead scenarios).
- **G0**: Upstream GNU grep baseline `3.12.41` (1 thread)
- **G1**: Our multi-threaded fork (`v1.0`, default 32 threads)
- **R0**: Stock ripgrep 16.0.0 (default 13 threads)
- **U0**: Stock ugrep 7.8.5 (default 13 threads)
- **G2**: Distro GNU grep 3.12 (1 thread)
- **X1**: Git grep 2.56.0 (default 128 threads)

## 2. Headline Results (Full Scenario Matrix)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | G1 vs G0 | R0 vs G0 | U0 vs G0 | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | U0 CPU | G1 RSS | R0 RSS | U0 RSS | Gate A | Gate B | Gate B (U0) |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: | :---: | :---: |
| `B-01` | rare literal ($BIG) | 700.5 ms | 30.5 ms | 342.4 ms | 443.3 ms | **22.99×** | 2.05× | 1.58× | **11.24×** | **14.55×** | 0.75 | 0.32 | 0.43 | 1414M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-02` | count dense ($BIG) | 760.8 ms | 33.0 ms | 367.7 ms | 366.6 ms | **23.05×** | 2.07× | 2.08× | **11.14×** | **11.11×** | 0.83 | 0.36 | 0.36 | 1413M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-03` | moderate, line numbers ($BIG) | 1.10 s | 34.7 ms | 475.3 ms | 515.9 ms | **31.69×** | 2.32× | 2.13× | **13.68×** | **14.85×** | 0.81 | 0.48 | 0.51 | 1414M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-04` | DFA regex ($BIG) | 571.4 ms | 30.3 ms | 340.3 ms | 575.1 ms | **18.85×** | 1.68× | 0.99× | **11.23×** | **18.97×** | 0.81 | 0.34 | 0.57 | 1414M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-05` | case-insensitive dense ($BIG) | 2.41 s | 39.9 ms | 559.3 ms | 423.6 ms | **60.36×** | 4.30× | 5.68× | **14.02×** | **10.62×** | 0.84 | 0.56 | 0.41 | 1414M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-06` | word match ($BIG) | 486.6 ms | 40.3 ms | 360.3 ms | 363.4 ms | **12.07×** | 1.35× | 1.34× | **8.94×** | **9.02×** | 0.99 | 0.36 | 0.36 | 1413M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-07` | literal-free regex ($BIG) | 817.4 ms | 39.6 ms | 1.68 s | 356.1 ms | **20.65×** | 0.49× | 2.30× | **42.35×** | **9.00×** | 0.99 | 1.67 | 0.36 | 1414M | 1423M | 34M | **PASS** | PASS | PASS |
| `B-08` | PCRE2 lookaround ($BIG) | 25.29 s | 130.3 ms | 25.60 s | 26.08 s | **194.17×** | 0.99× | 0.97× | **196.52×** | **200.25×** | 1.73 | 25.58 | 26.10 | 1480M | 1426M | 35M | **PASS** | PASS | PASS |
| `B-09` | context ($BIG) | 1.09 s | 31.5 ms | 414.0 ms | 451.6 ms | **34.59×** | 2.63× | 2.41× | **13.15×** | **14.35×** | 0.71 | 0.42 | 0.44 | 1414M | 1423M | 35M | **PASS** | PASS | PASS |
| `B-10` | only-matching ($BIG) | 910.9 ms | 47.4 ms | 335.3 ms | 366.4 ms | **19.20×** | 2.72× | 2.49× | **7.07×** | **7.72×** | 0.96 | 0.34 | 0.36 | 1414M | 1423M | 35M | **PASS** | PASS | PASS |
| `B-11` | inverted count ($BIG) | 1.09 s | 30.2 ms | 1.49 s | 1.20 s | **35.99×** | 0.73× | 0.91× | **49.29×** | **39.57×** | 0.72 | 1.49 | 1.19 | 1413M | 1423M | 35M | **PASS** | PASS | PASS |
| `B-12` | stdin redirect (< $BIG) | 703.1 ms | 33.5 ms | 376.3 ms | 451.7 ms | **20.97×** | 1.87× | 1.56× | **11.22×** | **13.47×** | 0.80 | 0.37 | 0.45 | 1414M | 35M | 35M | **PASS** | PASS | PASS |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.14 s | 695.1 ms | 888.1 ms | 888.1 ms | **1.64×** | 1.29× | 1.29× | **1.28×** | **1.28×** | 0.87 | 0.55 | 0.65 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `B-14` | real 24 MB header (big-24M.h) | 41.6 ms | 13.1 ms | 39.1 ms | 36.2 ms | **3.17×** | 1.06× | 1.15× | **2.98×** | **2.76×** | 0.05 | 0.04 | 0.04 | 38M | 35M | 35M | **PASS** | PASS | PASS |
| `B-15` | max-count 1, midpoint ($BIG) | 568.0 ms | 17.6 ms | 279.0 ms | 452.6 ms | **32.24×** | 2.04× | 1.25× | **15.84×** | **25.69×** | 0.41 | 0.28 | 0.45 | 35M | 715M | 35M | **PASS** | PASS | PASS |
| `B-16` | max-count 1, no match ($BIG) | 986.8 ms | 29.2 ms | 319.9 ms | 468.6 ms | **33.78×** | 3.08× | 2.11× | **10.95×** | **16.04×** | 0.77 | 0.32 | 0.47 | 35M | 1424M | 35M | **PASS** | PASS | PASS |
| `L-00` | harness floor (/bin/true) | 0.74 ms | 0.74 ms | 0.74 ms | 0.74 ms | **1.00×** | 1.00× | 1.00× | **1.00×** | **1.00×** | 0.00 | 0.00 | 0.00 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `L-01` | one small file (init/main.c) | 1.2 ms | 1.1 ms | 2.9 ms | 3.3 ms | **1.09×** | 0.41× | 0.37× | **2.64×** | **2.95×** | 0.00 | 0.00 | 0.00 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `L-02` | tiny tree (kernel/sched) | 5.3 ms | 3.3 ms | 5.9 ms | 5.9 ms | **1.62×** | 0.89× | 0.89× | **1.81×** | **1.81×** | 0.01 | 0.01 | 0.01 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `L-03` | quiet first match in big file | 1.1 ms | 1.2 ms | 2.8 ms | 3.2 ms | **0.92×** | 0.40× | 0.36× | **2.30×** | **2.59×** | 0.00 | 0.00 | 0.00 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `M-01` | 100 literals, tree | 15.13 s | 146.2 ms | 489.1 ms | 448.4 ms | **103.45×** | 30.93× | 33.73× | **3.34×** | **3.07×** | 4.07 | 5.72 | 5.54 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `M-02` | 1,000 literals, tree | 17.56 s | 161.5 ms | 553.9 ms | 447.4 ms | **108.73×** | 31.71× | 39.25× | **3.43×** | **2.77×** | 4.40 | 6.33 | 5.43 | 35M | 69M | 35M | **PASS** | PASS | PASS |
| `M-03` | 10,000 literals, tree | 20.57 s | 231.8 ms | 1.19 s | 651.5 ms | **88.73×** | 17.35× | 31.57× | **5.11×** | **2.81×** | 5.34 | 13.65 | 7.00 | 60M | 35M | 51M | **PASS** | PASS | PASS |
| `M-04` | 1,000 literals, -i | 79.60 s | 175.0 ms | 1.34 s | 568.9 ms | **454.83×** | 59.55× | 139.91× | **7.64×** | **3.25×** | 4.93 | 15.62 | 6.86 | 35M | 146M | 35M | **PASS** | PASS | PASS |
| `M-05` | 1,000 literals, -w | 17.61 s | 163.7 ms | 859.2 ms | 447.4 ms | **107.56×** | 20.49× | 39.36× | **5.25×** | **2.73×** | 4.47 | 10.06 | 5.43 | 35M | 74M | 35M | **PASS** | PASS | PASS |
| `M-06` | 1,000 literals, $BIG | 13.02 s | 51.9 ms | 2.81 s | 1.61 s | **251.08×** | 4.64× | 8.07× | **54.11×** | **31.10×** | 0.94 | 2.81 | 1.61 | 1420M | 1436M | 35M | **PASS** | PASS | PASS |
| `T-01` | zero-match literal | 2.78 s | 131.7 ms | 255.9 ms | 353.8 ms | **21.10×** | 10.86× | 7.86× | **1.94×** | **2.69×** | 3.58 | 3.00 | 4.41 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-02` | rare literal | 2.99 s | 133.9 ms | 242.0 ms | 360.4 ms | **22.34×** | 12.36× | 8.30× | **1.81×** | **2.69×** | 3.58 | 2.88 | 4.51 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-03` | moderate literal, line numbers | 3.46 s | 137.4 ms | 265.0 ms | 365.9 ms | **25.17×** | 13.05× | 9.45× | **1.93×** | **2.66×** | 3.66 | 3.02 | 4.56 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-04` | dense literal, line numbers | 3.64 s | 139.9 ms | 289.5 ms | 431.5 ms | **25.99×** | 12.56× | 8.43× | **2.07×** | **3.08×** | 3.69 | 3.23 | 4.76 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-05` | very dense literal | 3.75 s | 154.1 ms | 431.5 ms | 632.2 ms | **24.36×** | 8.70× | 5.94× | **2.80×** | **4.10×** | 4.18 | 3.73 | 5.20 | 38M | 35M | 35M | **PASS** | PASS | PASS |
| `T-06` | files-with-matches | 2.89 s | 128.1 ms | 265.5 ms | 340.5 ms | **22.59×** | 10.90× | 8.50× | **2.07×** | **2.66×** | 3.44 | 3.10 | 4.25 | 99M | 35M | 35M | **PASS** | PASS | PASS |
| `T-07` | files-without-match | 2.51 s | 126.3 ms | 295.4 ms | 347.1 ms | **19.89×** | 8.51× | 7.24× | **2.34×** | **2.75×** | 3.39 | 3.51 | 4.15 | 87M | 35M | 35M | **PASS** | SOFT_DIFF | PASS |
| `T-08` | count per file | 2.79 s | 131.7 ms | 616.7 ms | 770.7 ms | **21.16×** | 4.52× | 3.62× | **4.68×** | **5.85×** | 3.53 | 6.72 | 5.25 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-09` | case-insensitive literal | 4.57 s | 145.2 ms | 409.3 ms | 508.9 ms | **31.47×** | 11.17× | 8.98× | **2.82×** | **3.50×** | 3.87 | 3.82 | 4.62 | 35M | 35M | 35M | **PASS** | KNOWN-SEMANTIC | KNOWN-SEMANTIC |
| `T-10` | word match | 3.20 s | 139.3 ms | 269.0 ms | 362.2 ms | **22.96×** | 11.90× | 8.83× | **1.93×** | **2.60×** | 4.66 | 3.14 | 4.46 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-11` | DFA regex with must-literal | 2.85 s | 135.2 ms | 251.6 ms | 343.4 ms | **21.08×** | 11.32× | 8.30× | **1.86×** | **2.54×** | 3.60 | 2.97 | 4.28 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-12` | anchored dense regex | 3.78 s | 148.3 ms | 323.7 ms | 434.6 ms | **25.47×** | 11.67× | 8.69× | **2.18×** | **2.93×** | 4.10 | 3.40 | 4.47 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-13` | literal alternation + word boundary | 2.95 s | 140.6 ms | 270.8 ms | 330.7 ms | **21.00×** | 10.90× | 8.93× | **1.93×** | **2.35×** | 3.83 | 3.15 | 4.12 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-14` | optional group + alternation | 2.93 s | 140.3 ms | 262.5 ms | 357.2 ms | **20.89×** | 11.17× | 8.20× | **1.87×** | **2.55×** | 3.78 | 3.06 | 4.48 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-15` | literal-free regex | 3.20 s | 160.1 ms | 293.1 ms | 324.9 ms | **19.97×** | 10.91× | 9.84× | **1.83×** | **2.03×** | 4.48 | 3.44 | 4.06 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-16` | PCRE2 lookaround, dense | 30.93 s | 183.5 ms | 2.76 s | 2.95 s | **168.57×** | 11.21× | 10.48× | **15.04×** | **16.09×** | 5.38 | 32.12 | 35.42 | 72M | 35M | 35M | **PASS** | PASS | PASS |
| `T-17` | PCRE2 rare with literal | 4.51 s | 140.5 ms | 441.0 ms | 339.2 ms | **32.10×** | 10.23× | 13.29× | **3.14×** | **2.42×** | 3.68 | 5.22 | 4.20 | 72M | 35M | 35M | **PASS** | PASS | PASS |
| `T-18` | only-matching | 3.23 s | 158.2 ms | 264.4 ms | 360.4 ms | **20.41×** | 12.21× | 8.96× | **1.67×** | **2.28×** | 4.27 | 3.08 | 4.47 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-19` | context, rare | 3.45 s | 133.8 ms | 280.5 ms | 364.6 ms | **25.76×** | 12.29× | 9.45× | **2.10×** | **2.73×** | 4.01 | 3.23 | 4.55 | 35M | 35M | 35M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-20` | context, moderate | 3.47 s | 142.5 ms | 280.2 ms | 378.7 ms | **24.38×** | 12.40× | 9.17× | **1.97×** | **2.66×** | 3.89 | 3.25 | 4.71 | 35M | 35M | 35M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-21` | inverted count | 3.51 s | 139.7 ms | 674.5 ms | 769.9 ms | **25.15×** | 5.21× | 4.56× | **4.83×** | **5.51×** | 3.80 | 7.71 | 6.11 | 35M | 35M | 35M | **PASS** | SOFT_DIFF | SOFT_DIFF |
| `T-22` | glob include | 1.67 s | 74.7 ms | 123.4 ms | 247.5 ms | **22.38×** | 13.55× | 6.75× | **1.65×** | **3.31×** | 1.54 | 1.41 | 2.05 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-23` | glob + sub-scope | 91.8 ms | 8.9 ms | 16.7 ms | 20.4 ms | **10.28×** | 5.51× | 4.51× | **1.87×** | **2.28×** | 0.14 | 0.12 | 0.16 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-24` | max-count per file | 2.87 s | 138.3 ms | 258.2 ms | 351.3 ms | **20.71×** | 11.10× | 8.16× | **1.87×** | **2.54×** | 3.78 | 3.05 | 4.37 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-25a` | quiet, no match | 2.76 s | 149.4 ms | 264.2 ms | 340.9 ms | **18.47×** | 10.45× | 8.10× | **1.77×** | **2.28×** | 4.53 | 3.17 | 4.36 | 99M | 35M | 35M | **PASS** | PASS | PASS |
| `T-25b` | quiet, immediate match | 1.8 ms | 1.7 ms | 4.9 ms | 9.4 ms | **1.04×** | 0.36× | 0.19× | **2.92×** | **5.55×** | 0.00 | 0.01 | 0.03 | 35M | 35M | 35M | **PASS** | PASS | PASS |
| `T-26` | byte offsets | 3.44 s | 138.6 ms | 264.6 ms | 365.0 ms | **24.85×** | 13.02× | 9.44× | **1.91×** | **2.63×** | 3.72 | 3.09 | 4.53 | 35M | 35M | 35M | **PASS** | PASS | KNOWN-SEMANTIC |
| `T-27` | sub-scope drivers/ | 1.68 s | 65.3 ms | 125.4 ms | 167.1 ms | **25.69×** | 13.39× | 10.05× | **1.92×** | **2.56×** | 1.73 | 1.42 | 2.08 | 40M | 40M | 40M | **PASS** | PASS | PASS |
| `T-28` | sub-scope kernel mm fs | 136.8 ms | 9.3 ms | 16.4 ms | 19.7 ms | **14.69×** | 8.32× | 6.94× | **1.77×** | **2.12×** | 0.14 | 0.12 | 0.16 | 40M | 40M | 40M | **PASS** | PASS | PASS |
| `U-01` | out-of-the-box UX | 3.43 s | 138.3 ms | 293.6 ms | 361.6 ms | **24.82×** | 11.69× | 9.49× | **2.12×** | **2.61×** | 3.76 | 3.37 | 4.50 | 40M | 40M | 40M | **PASS** | PASS | PASS |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 178.0 ms | 288.2 ms* | 361.8 ms* | **24.77×** | 15.30× | 12.18× | **1.62×** | **2.03×** | 4.44 | 3.36 | 4.69 | 856M | 40M | 40M | **PASS** | N/A | N/A |
| `X-01` | git ls-files \\| xargs | 3.29 s | 269.6 ms | 861.0 ms | 1.06 s | **12.22×** | 3.83× | 3.10× | **3.19×** | **3.95×** | 4.26 | 4.08 | 5.96 | 40M | 40M | 40M | **PASS** | PASS | PASS |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 326.4 ms | 855.1 ms | 1.05 s | **137.11×** | 52.34× | 42.55× | **2.62×** | **3.22×** | 9.96 | 10.19 | 12.77 | 40M | 40M | 40M | **PASS** | PASS | PASS |
| `P-02` | 1,000-way regex alternation | 13.57 s | 171.7 ms | 1.02 s | 447.0 ms | **79.03×** | 13.33× | 30.36× | **5.93×** | **2.60×** | 4.35 | 11.84 | 5.35 | 40M | 140M | 40M | **PASS** | PASS | PASS |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 138.2 ms | 259.9 ms | 434.5 ms | **20.27×** | 10.78× | 6.44× | **1.88×** | **3.14×** | 3.81 | 3.08 | 4.85 | 40M | 40M | 40M | **PASS** | PASS | PASS |

### Summary vs ugrep (U0)

| Scenarios | N | G1 vs G0 | U0 (12t) vs G0 | U0 (-J 32) vs G0 | G1 vs U0 (12t) | G1 vs U0 (-J 32) | W/T/L vs U0 (12t) | W/T/L vs U0 (-J 32) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| All | 61 | 22.51× | 5.06× | 4.99× | **4.45×** | **4.51×** | 60/1/0 | 61/0/0 |
| Category B | 16 | 21.81× | 1.68× | 1.85× | **13.01×** | **11.77×** | 16/0/0 | 16/0/0 |
| Category T | 29 | 21.36× | 7.02× | 6.20× | **3.04×** | **3.45×** | 29/0/0 | 29/0/0 |
| Category M | 6 | 151.85× | 35.06× | 41.23× | **4.33×** | **3.68×** | 6/0/0 | 6/0/0 |
| Category L | 4 | 1.13× | 0.58× | 0.56× | **1.93×** | **2.02×** | 3/1/0 | 4/0/0 |
| Category U | 2 | 24.79× | 10.75× | 8.83× | **2.31×** | **2.81×** | 2/0/0 | 2/0/0 |
| Category X | 1 | 12.22× | 3.10× | 2.86× | **3.95×** | **4.28×** | 1/0/0 | 1/0/0 |
| Category P | 3 | 60.33× | 20.27× | 27.50× | **2.98×** | **2.19×** | 3/0/0 | 3/0/0 |

> G1 at 12 threads vs U0 at its default (12 threads): **3.22×** geometric mean over 61 scenarios (60 Wins / 0 Ties / 1 Loss); Category T: **1.98×** (29 Wins / 0 Ties / 0 Losses). Ties are within ±2%.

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
| `T-01` | zero-match literal | 2.78 s | 131.7 ms | 255.9 ms | 353.8 ms | **21.10×** | **1.94×** | **2.69×** | 3.58 | 3.00 | 35M | 35M | **PASS** |
| `T-02` | rare literal | 2.99 s | 133.9 ms | 242.0 ms | 360.4 ms | **22.34×** | **1.81×** | **2.69×** | 3.58 | 2.88 | 35M | 35M | **PASS** |
| `T-03` | moderate literal, line numbers | 3.46 s | 137.4 ms | 265.0 ms | 365.9 ms | **25.17×** | **1.93×** | **2.66×** | 3.66 | 3.02 | 35M | 35M | **PASS** |
| `T-04` | dense literal, line numbers | 3.64 s | 139.9 ms | 289.5 ms | 431.5 ms | **25.99×** | **2.07×** | **3.08×** | 3.69 | 3.23 | 35M | 35M | **PASS** |
| `T-05` | very dense literal | 3.75 s | 154.1 ms | 431.5 ms | 632.2 ms | **24.36×** | **2.80×** | **4.10×** | 4.18 | 3.73 | 38M | 35M | **PASS** |
| `T-06` | files-with-matches | 2.89 s | 128.1 ms | 265.5 ms | 340.5 ms | **22.59×** | **2.07×** | **2.66×** | 3.44 | 3.10 | 99M | 35M | **PASS** |
| `T-07` | files-without-match | 2.51 s | 126.3 ms | 295.4 ms | 347.1 ms | **19.89×** | **2.34×** | **2.75×** | 3.39 | 3.51 | 87M | 35M | **PASS** |
| `T-08` | count per file | 2.79 s | 131.7 ms | 616.7 ms | 770.7 ms | **21.16×** | **4.68×** | **5.85×** | 3.53 | 6.72 | 35M | 35M | **PASS** |
| `T-09` | case-insensitive literal | 4.57 s | 145.2 ms | 409.3 ms | 508.9 ms | **31.47×** | **2.82×** | **3.50×** | 3.87 | 3.82 | 35M | 35M | **PASS** |
| `T-10` | word match | 3.20 s | 139.3 ms | 269.0 ms | 362.2 ms | **22.96×** | **1.93×** | **2.60×** | 4.66 | 3.14 | 35M | 35M | **PASS** |
| `T-11` | DFA regex with must-literal | 2.85 s | 135.2 ms | 251.6 ms | 343.4 ms | **21.08×** | **1.86×** | **2.54×** | 3.60 | 2.97 | 35M | 35M | **PASS** |
| `T-12` | anchored dense regex | 3.78 s | 148.3 ms | 323.7 ms | 434.6 ms | **25.47×** | **2.18×** | **2.93×** | 4.10 | 3.40 | 35M | 35M | **PASS** |
| `T-13` | literal alternation + word boundary | 2.95 s | 140.6 ms | 270.8 ms | 330.7 ms | **21.00×** | **1.93×** | **2.35×** | 3.83 | 3.15 | 35M | 35M | **PASS** |
| `T-14` | optional group + alternation | 2.93 s | 140.3 ms | 262.5 ms | 357.2 ms | **20.89×** | **1.87×** | **2.55×** | 3.78 | 3.06 | 35M | 35M | **PASS** |
| `T-15` | literal-free regex | 3.20 s | 160.1 ms | 293.1 ms | 324.9 ms | **19.97×** | **1.83×** | **2.03×** | 4.48 | 3.44 | 35M | 35M | **PASS** |
| `T-16` | PCRE2 lookaround, dense | 30.93 s | 183.5 ms | 2.76 s | 2.95 s | **168.57×** | **15.04×** | **16.09×** | 5.38 | 32.12 | 72M | 35M | **PASS** |
| `T-17` | PCRE2 rare with literal | 4.51 s | 140.5 ms | 441.0 ms | 339.2 ms | **32.10×** | **3.14×** | **2.42×** | 3.68 | 5.22 | 72M | 35M | **PASS** |
| `T-18` | only-matching | 3.23 s | 158.2 ms | 264.4 ms | 360.4 ms | **20.41×** | **1.67×** | **2.28×** | 4.27 | 3.08 | 35M | 35M | **PASS** |
| `T-19` | context, rare | 3.45 s | 133.8 ms | 280.5 ms | 364.6 ms | **25.76×** | **2.10×** | **2.73×** | 4.01 | 3.23 | 35M | 35M | **PASS** |
| `T-20` | context, moderate | 3.47 s | 142.5 ms | 280.2 ms | 378.7 ms | **24.38×** | **1.97×** | **2.66×** | 3.89 | 3.25 | 35M | 35M | **PASS** |
| `T-21` | inverted count | 3.51 s | 139.7 ms | 674.5 ms | 769.9 ms | **25.15×** | **4.83×** | **5.51×** | 3.80 | 7.71 | 35M | 35M | **PASS** |
| `T-22` | glob include | 1.67 s | 74.7 ms | 123.4 ms | 247.5 ms | **22.38×** | **1.65×** | **3.31×** | 1.54 | 1.41 | 35M | 35M | **PASS** |
| `T-23` | glob + sub-scope | 91.8 ms | 8.9 ms | 16.7 ms | 20.4 ms | **10.28×** | **1.87×** | **2.28×** | 0.14 | 0.12 | 35M | 35M | **PASS** |
| `T-24` | max-count per file | 2.87 s | 138.3 ms | 258.2 ms | 351.3 ms | **20.71×** | **1.87×** | **2.54×** | 3.78 | 3.05 | 35M | 35M | **PASS** |
| `T-25a` | quiet, no match | 2.76 s | 149.4 ms | 264.2 ms | 340.9 ms | **18.47×** | **1.77×** | **2.28×** | 4.53 | 3.17 | 99M | 35M | **PASS** |
| `T-25b` | quiet, immediate match | 1.8 ms | 1.7 ms | 4.9 ms | 9.4 ms | **1.04×** | **2.92×** | **5.55×** | 0.00 | 0.01 | 35M | 35M | **PASS** |
| `T-26` | byte offsets | 3.44 s | 138.6 ms | 264.6 ms | 365.0 ms | **24.85×** | **1.91×** | **2.63×** | 3.72 | 3.09 | 35M | 35M | **PASS** |
| `T-27` | sub-scope drivers/ | 1.68 s | 65.3 ms | 125.4 ms | 167.1 ms | **25.69×** | **1.92×** | **2.56×** | 1.73 | 1.42 | 40M | 40M | **PASS** |
| `T-28` | sub-scope kernel mm fs | 136.8 ms | 9.3 ms | 16.4 ms | 19.7 ms | **14.69×** | **1.77×** | **2.12×** | 0.14 | 0.12 | 40M | 40M | **PASS** |

### Category B — Single Huge File ($BIG ≈ 1.45 GB)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `B-01` | rare literal ($BIG) | 700.5 ms | 30.5 ms | 342.4 ms | 443.3 ms | **22.99×** | **11.24×** | **14.55×** | 0.75 | 0.32 | 1414M | 1423M | **PASS** |
| `B-02` | count dense ($BIG) | 760.8 ms | 33.0 ms | 367.7 ms | 366.6 ms | **23.05×** | **11.14×** | **11.11×** | 0.83 | 0.36 | 1413M | 1423M | **PASS** |
| `B-03` | moderate, line numbers ($BIG) | 1.10 s | 34.7 ms | 475.3 ms | 515.9 ms | **31.69×** | **13.68×** | **14.85×** | 0.81 | 0.48 | 1414M | 1423M | **PASS** |
| `B-04` | DFA regex ($BIG) | 571.4 ms | 30.3 ms | 340.3 ms | 575.1 ms | **18.85×** | **11.23×** | **18.97×** | 0.81 | 0.34 | 1414M | 1423M | **PASS** |
| `B-05` | case-insensitive dense ($BIG) | 2.41 s | 39.9 ms | 559.3 ms | 423.6 ms | **60.36×** | **14.02×** | **10.62×** | 0.84 | 0.56 | 1414M | 1423M | **PASS** |
| `B-06` | word match ($BIG) | 486.6 ms | 40.3 ms | 360.3 ms | 363.4 ms | **12.07×** | **8.94×** | **9.02×** | 0.99 | 0.36 | 1413M | 1423M | **PASS** |
| `B-07` | literal-free regex ($BIG) | 817.4 ms | 39.6 ms | 1.68 s | 356.1 ms | **20.65×** | **42.35×** | **9.00×** | 0.99 | 1.67 | 1414M | 1423M | **PASS** |
| `B-08` | PCRE2 lookaround ($BIG) | 25.29 s | 130.3 ms | 25.60 s | 26.08 s | **194.17×** | **196.52×** | **200.25×** | 1.73 | 25.58 | 1480M | 1426M | **PASS** |
| `B-09` | context ($BIG) | 1.09 s | 31.5 ms | 414.0 ms | 451.6 ms | **34.59×** | **13.15×** | **14.35×** | 0.71 | 0.42 | 1414M | 1423M | **PASS** |
| `B-10` | only-matching ($BIG) | 910.9 ms | 47.4 ms | 335.3 ms | 366.4 ms | **19.20×** | **7.07×** | **7.72×** | 0.96 | 0.34 | 1414M | 1423M | **PASS** |
| `B-11` | inverted count ($BIG) | 1.09 s | 30.2 ms | 1.49 s | 1.20 s | **35.99×** | **49.29×** | **39.57×** | 0.72 | 1.49 | 1413M | 1423M | **PASS** |
| `B-12` | stdin redirect (< $BIG) | 703.1 ms | 33.5 ms | 376.3 ms | 451.7 ms | **20.97×** | **11.22×** | **13.47×** | 0.80 | 0.37 | 1414M | 35M | **PASS** |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.14 s | 695.1 ms | 888.1 ms | 888.1 ms | **1.64×** | **1.28×** | **1.28×** | 0.87 | 0.55 | 35M | 35M | **PASS** |
| `B-14` | real 24 MB header (big-24M.h) | 41.6 ms | 13.1 ms | 39.1 ms | 36.2 ms | **3.17×** | **2.98×** | **2.76×** | 0.05 | 0.04 | 38M | 35M | **PASS** |
| `B-15` | max-count 1, midpoint ($BIG) | 568.0 ms | 17.6 ms | 279.0 ms | 452.6 ms | **32.24×** | **15.84×** | **25.69×** | 0.41 | 0.28 | 35M | 715M | **PASS** |
| `B-16` | max-count 1, no match ($BIG) | 986.8 ms | 29.2 ms | 319.9 ms | 468.6 ms | **33.78×** | **10.95×** | **16.04×** | 0.77 | 0.32 | 35M | 1424M | **PASS** |

### Category M — Multi-Pattern Sets

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `M-01` | 100 literals, tree | 15.13 s | 146.2 ms | 489.1 ms | 448.4 ms | **103.45×** | **3.34×** | **3.07×** | 4.07 | 5.72 | 35M | 35M | **PASS** |
| `M-02` | 1,000 literals, tree | 17.56 s | 161.5 ms | 553.9 ms | 447.4 ms | **108.73×** | **3.43×** | **2.77×** | 4.40 | 6.33 | 35M | 69M | **PASS** |
| `M-03` | 10,000 literals, tree | 20.57 s | 231.8 ms | 1.19 s | 651.5 ms | **88.73×** | **5.11×** | **2.81×** | 5.34 | 13.65 | 60M | 35M | **PASS** |
| `M-04` | 1,000 literals, -i | 79.60 s | 175.0 ms | 1.34 s | 568.9 ms | **454.83×** | **7.64×** | **3.25×** | 4.93 | 15.62 | 35M | 146M | **PASS** |
| `M-05` | 1,000 literals, -w | 17.61 s | 163.7 ms | 859.2 ms | 447.4 ms | **107.56×** | **5.25×** | **2.73×** | 4.47 | 10.06 | 35M | 74M | **PASS** |
| `M-06` | 1,000 literals, $BIG | 13.02 s | 51.9 ms | 2.81 s | 1.61 s | **251.08×** | **54.11×** | **31.10×** | 0.94 | 2.81 | 1420M | 1436M | **PASS** |

### Category L (Per-Invocation Latency)

> Iteration count: 30–100 measured rounds (5 warm-ups). Net latency = Raw latency − L-00 harness floor median (/bin/true).

#### Detailed Latency Percentiles (Raw vs Net)

| Scenario | Tool | N | Raw p50 | Raw p90 | Raw p99 | Net p50 | Net p90 | Net p99 | CPU (s) | RSS |
| :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `L-00` | **G0** | 5 | 0.74 ms | 0.79 ms | 0.80 ms | 0.00 ms | 0.05 ms | 0.06 ms | 0.00 | 35M |
| `L-00` | **G1** | 5 | 0.74 ms | 0.84 ms | 0.86 ms | 0.00 ms | 0.10 ms | 0.12 ms | 0.00 | 35M |
| `L-00` | **R0** | 5 | 0.74 ms | 0.93 ms | 1.0 ms | 0.00 ms | 0.19 ms | 0.29 ms | 0.00 | 35M |
| `L-00` | **U0** | 5 | 0.74 ms | 1.2 ms | 1.4 ms | 0.00 ms | 0.42 ms | 0.66 ms | 0.00 | 35M |
| `L-01` | **G0** | 5 | 1.2 ms | 1.3 ms | 1.3 ms | 0.47 ms | 0.52 ms | 0.54 ms | 0.00 | 35M |
| `L-01` | **G1** | 5 | 1.1 ms | 1.2 ms | 1.3 ms | 0.37 ms | 0.49 ms | 0.52 ms | 0.00 | 35M |
| `L-01` | **R0** | 5 | 2.9 ms | 3.0 ms | 3.0 ms | 2.2 ms | 2.2 ms | 2.2 ms | 0.00 | 35M |
| `L-01` | **U0** | 5 | 3.3 ms | 3.4 ms | 3.4 ms | 2.5 ms | 2.6 ms | 2.6 ms | 0.00 | 35M |
| `L-02` | **G0** | 5 | 5.3 ms | 6.2 ms | 6.7 ms | 4.5 ms | 5.5 ms | 6.0 ms | 0.01 | 35M |
| `L-02` | **G1** | 5 | 3.3 ms | 3.5 ms | 3.5 ms | 2.5 ms | 2.8 ms | 2.8 ms | 0.01 | 35M |
| `L-02` | **R0** | 5 | 5.9 ms | 6.4 ms | 6.7 ms | 5.2 ms | 5.7 ms | 5.9 ms | 0.01 | 35M |
| `L-02` | **U0** | 5 | 5.9 ms | 6.3 ms | 6.5 ms | 5.2 ms | 5.6 ms | 5.8 ms | 0.01 | 35M |
| `L-03` | **G0** | 5 | 1.1 ms | 1.2 ms | 1.2 ms | 0.40 ms | 0.47 ms | 0.47 ms | 0.00 | 35M |
| `L-03` | **G1** | 5 | 1.2 ms | 1.3 ms | 1.3 ms | 0.50 ms | 0.54 ms | 0.55 ms | 0.00 | 35M |
| `L-03` | **R0** | 5 | 2.8 ms | 2.9 ms | 3.0 ms | 2.1 ms | 2.2 ms | 2.2 ms | 0.00 | 35M |
| `L-03` | **U0** | 5 | 3.2 ms | 3.2 ms | 3.2 ms | 2.5 ms | 2.5 ms | 2.5 ms | 0.00 | 35M |

#### Summary Comparison (Net Latency Median)

| Scenario | Description | G0 Net | G1 Net | R0 Net | U0 Net | G1 vs G0 | G1 vs R0 | G1 vs U0 | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `L-00` | harness floor (/bin/true) | 0.00 ms | 0.00 ms | 0.00 ms | 0.00 ms | **—** | **—** | **—** | **PASS** |
| `L-01` | one small file (init/main.c) | 0.47 ms | 0.37 ms | 2.2 ms | 2.5 ms | **1.26×** | **5.92×** | **6.84×** | **PASS** |
| `L-02` | tiny tree (kernel/sched) | 4.5 ms | 2.5 ms | 5.2 ms | 5.2 ms | **1.80×** | **2.05×** | **2.05×** | **PASS** |
| `L-03` | quiet first match in big file | 0.40 ms | 0.50 ms | 2.1 ms | 2.5 ms | **0.81×** | **4.24×** | **4.96×** | **PASS** |

### Category U — User Experience Defaults

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `U-01` | out-of-the-box UX | 3.43 s | 138.3 ms | 293.6 ms | 361.6 ms | **24.82×** | **2.12×** | **2.61×** | 3.76 | 3.37 | 40M | 40M | **PASS** |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 178.0 ms | 288.2 ms* | 361.8 ms* | **24.77×** | **1.62×** | **2.03×** | 4.44 | 3.36 | 856M | 40M | **PASS** |

> \* **Note on U-02 (`R0`)**: `rg` skips `.git` by default even without `-g '!.git'`; GNU `grep` requires explicit `--exclude-dir=.git` to avoid traversing `.git` pack files (hence scanning the 6 GB `.git` directory in U-02).
> \* **Note on U-02 (`U0`)**: `ugrep` skips hidden files and directories, `.git` included, unless `--hidden` is given, so its U-01 and U-02 commands are the same.

### Category X — xargs / External Parallelism

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `X-01` | git ls-files \\| xargs | 3.29 s | 269.6 ms | 861.0 ms | 1.06 s | **12.22×** | **3.19×** | **3.95×** | 4.26 | 4.08 | 40M | 40M | **PASS** |

### Category P — Pathological / Complex Regexes

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 326.4 ms | 855.1 ms | 1.05 s | **137.11×** | **2.62×** | **3.22×** | 9.96 | 10.19 | 40M | 40M | **PASS** |
| `P-02` | 1,000-way regex alternation | 13.57 s | 171.7 ms | 1.02 s | 447.0 ms | **79.03×** | **5.93×** | **2.60×** | 4.35 | 11.84 | 40M | 140M | **PASS** |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 138.2 ms | 259.9 ms | 434.5 ms | **20.27×** | **1.88×** | **3.14×** | 3.81 | 3.08 | 40M | 40M | **PASS** |

## 5. Locale Sensitivity Analysis

### Locale Sensitivity: en_US.UTF-8 vs LC_ALL=C (22 Scenarios)

> Ratio = UTF-8 median / C median. A ratio > 1.00× indicates that the C locale is faster (multibyte/case-folding overhead in UTF-8).

| Scenario | Description | G0 UTF-8 | G0 C | G0 (U/C) | G1 UTF-8 | G1 C | G1 (U/C) | R0 UTF-8 | R0 C | R0 (U/C) | U0 UTF-8 | U0 C | U0 (U/C) |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | rare literal ($BIG) | 700.5 ms | 615.0 ms | **1.14×** | 30.5 ms | 23.5 ms | **1.29×** | 342.4 ms | 249.4 ms | **1.37×** | 443.3 ms | 364.4 ms | **1.22×** |
| `B-03` | moderate, line numbers ($BIG) | 1.10 s | 1.01 s | **1.09×** | 34.7 ms | 29.2 ms | **1.19×** | 475.3 ms | 371.9 ms | **1.28×** | 515.9 ms | 426.2 ms | **1.21×** |
| `B-04` | DFA regex ($BIG) | 571.4 ms | 475.3 ms | **1.20×** | 30.3 ms | 22.2 ms | **1.36×** | 340.3 ms | 272.2 ms | **1.25×** | 575.1 ms | 485.3 ms | **1.18×** |
| `B-05` | case-insensitive dense ($BIG) | 2.41 s | 1.40 s | **1.72×** | 39.9 ms | 33.0 ms | **1.21×** | 559.3 ms | 463.0 ms | **1.21×** | 423.6 ms | 332.9 ms | **1.27×** |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.14 s | 1.13 s | **1.01×** | 695.1 ms | 776.0 ms | **0.90×** | 888.1 ms | 881.1 ms | **1.01×** | 888.1 ms | 873.7 ms | **1.02×** |
| `B-15` | max-count 1, midpoint ($BIG) | 568.0 ms | 525.2 ms | **1.08×** | 17.6 ms | 17.3 ms | **1.02×** | 279.0 ms | 221.9 ms | **1.26×** | 452.6 ms | 391.6 ms | **1.16×** |
| `B-16` | max-count 1, no match ($BIG) | 986.8 ms | 909.4 ms | **1.09×** | 29.2 ms | 25.6 ms | **1.14×** | 319.9 ms | 263.0 ms | **1.22×** | 468.6 ms | 391.9 ms | **1.20×** |
| `L-00` | harness floor (/bin/true) | 0.74 ms | 0.74 ms | **1.00×** | 0.74 ms | 0.74 ms | **1.01×** | 0.74 ms | 0.75 ms | **0.98×** | 0.74 ms | 0.75 ms | **0.99×** |
| `L-01` | one small file (init/main.c) | 1.2 ms | 1.2 ms | **1.05×** | 1.1 ms | 1.0 ms | **1.06×** | 2.9 ms | 3.0 ms | **0.99×** | 3.3 ms | 3.4 ms | **0.96×** |
| `M-02` | 1,000 literals, tree | 17.56 s | 17.63 s | **1.00×** | 161.5 ms | 164.6 ms | **0.98×** | 553.9 ms | 544.0 ms | **1.02×** | 447.4 ms | 444.8 ms | **1.01×** |
| `M-04` | 1,000 literals, -i | 79.60 s | 23.93 s | **3.33×** | 175.0 ms | 178.5 ms | **0.98×** | 1.34 s | 1.37 s | **0.98×** | 568.9 ms | 567.6 ms | **1.00×** |
| `T-01` | zero-match literal | 2.78 s | 2.75 s | **1.01×** | 131.7 ms | 137.7 ms | **0.96×** | 255.9 ms | 262.6 ms | **0.97×** | 353.8 ms | 348.7 ms | **1.01×** |
| `T-03` | moderate literal, line numbers | 3.46 s | 3.46 s | **1.00×** | 137.4 ms | 138.0 ms | **1.00×** | 265.0 ms | 257.6 ms | **1.03×** | 365.9 ms | 365.6 ms | **1.00×** |
| `T-04` | dense literal, line numbers | 3.64 s | 3.59 s | **1.01×** | 139.9 ms | 144.2 ms | **0.97×** | 289.5 ms | 293.2 ms | **0.99×** | 431.5 ms | 427.6 ms | **1.01×** |
| `T-06` | files-with-matches | 2.89 s | 2.87 s | **1.01×** | 128.1 ms | 135.2 ms | **0.95×** | 265.5 ms | 265.4 ms | **1.00×** | 340.5 ms | 338.7 ms | **1.01×** |
| `T-09` | case-insensitive literal | 4.57 s | 3.47 s | **1.32×** | 145.2 ms | 141.9 ms | **1.02×** | 409.3 ms | 401.2 ms | **1.02×** | 508.9 ms | 503.1 ms | **1.01×** |
| `T-10` | word match | 3.20 s | 3.18 s | **1.01×** | 139.3 ms | 137.6 ms | **1.01×** | 269.0 ms | 263.0 ms | **1.02×** | 362.2 ms | 354.3 ms | **1.02×** |
| `T-11` | DFA regex with must-literal | 2.85 s | 2.81 s | **1.02×** | 135.2 ms | 137.8 ms | **0.98×** | 251.6 ms | 258.7 ms | **0.97×** | 343.4 ms | 342.5 ms | **1.00×** |
| `T-12` | anchored dense regex | 3.78 s | 3.56 s | **1.06×** | 148.3 ms | 145.0 ms | **1.02×** | 323.7 ms | 340.5 ms | **0.95×** | 434.6 ms | 433.0 ms | **1.00×** |
| `T-15` | literal-free regex | 3.20 s | 3.21 s | **1.00×** | 160.1 ms | 159.4 ms | **1.00×** | 293.1 ms | 288.5 ms | **1.02×** | 324.9 ms | 323.1 ms | **1.01×** |
| `T-16` | PCRE2 lookaround, dense | 30.93 s | 13.65 s | **2.27×** | 183.5 ms | 196.3 ms | **0.93×** | 2.76 s | 2.80 s | **0.98×** | 2.95 s | 2.94 s | **1.00×** |
| `T-25b` | quiet, immediate match | 1.8 ms | 1.8 ms | **0.98×** | 1.7 ms | 1.8 ms | **0.92×** | 4.9 ms | 5.1 ms | **0.97×** | 9.4 ms | 9.6 ms | **0.97×** |
| `U-01` | out-of-the-box UX | 3.43 s | 3.42 s | **1.00×** | 138.3 ms | 138.0 ms | **1.00×** | 293.6 ms | 290.5 ms | **1.01×** | 361.6 ms | 360.3 ms | **1.00×** |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 4.38 s | **1.01×** | 178.0 ms | 169.3 ms | **1.05×** | 288.2 ms | 288.5 ms | **1.00×** | 361.8 ms | 362.7 ms | **1.00×** |

## 6. Cold Page Cache Analysis

### Cold Page Cache Performance (fadvise Evicted)

> Eviction via posix_fadvise(POSIX_FADV_DONTNEED) with residency verification (< 2% resident) before every run.
> Cold/Warm Ratio = Cold median / Warm median. Cold Throughput = Corpus Size / Cold Time.

| Scenario | Description | Tool | Warm (ms) | Cold (ms) | Cold / Warm Ratio | Cold Throughput |
| :--- | :--- | :---: | ---: | ---: | ---: | ---: |
| `B-01` | rare literal ($BIG) | **G0** | 700.5 ms | 1.11 s | 1.58× | 1.31 GB/s |
| `B-01` | rare literal ($BIG) | **G1** | 30.5 ms | 896.3 ms | 29.42× | 1.62 GB/s |
| `B-01` | rare literal ($BIG) | **G1 (12t)** | 28.8 ms | 847.6 ms | 29.48× | 1.71 GB/s |
| `B-01` | rare literal ($BIG) | **R0** | 342.4 ms | 974.9 ms | 2.85× | 1.49 GB/s |
| `B-01` | rare literal ($BIG) | **R0 (-j 32)** | 228.6 ms | 904.4 ms | 3.96× | 1.60 GB/s |
| `B-01` | rare literal ($BIG) | **U0** | 443.3 ms | 1.17 s | 2.65× | 1.24 GB/s |
| `B-01` | rare literal ($BIG) | **U0 (-J 32)** | 398.8 ms | 1.18 s | 2.96× | 1.23 GB/s |
| `T-01` | zero-match literal | **G0** | 2.78 s | 18.45 s | 6.64× | 91 MB/s |
| `T-01` | zero-match literal | **G1** | 131.7 ms | 1.28 s | 9.73× | 1.28 GB/s |
| `T-01` | zero-match literal | **G1 (12t)** | 220.3 ms | 1.86 s | 8.47× | 900 MB/s |
| `T-01` | zero-match literal | **R0** | 255.9 ms | 1.98 s | 7.74× | 848 MB/s |
| `T-01` | zero-match literal | **R0 (-j 32)** | 147.9 ms | 1.30 s | 8.77× | 1.26 GB/s |
| `T-01` | zero-match literal | **U0** | 353.8 ms | 2.03 s | 5.73× | 829 MB/s |
| `T-01` | zero-match literal | **U0 (-J 32)** | 449.6 ms | 1.31 s | 2.91× | 1.25 GB/s |
| `T-03` | moderate literal, line numbers | **G0** | 3.46 s | 19.64 s | 5.68× | 85 MB/s |
| `T-03` | moderate literal, line numbers | **G1** | 137.4 ms | 1.28 s | 9.34× | 1.28 GB/s |
| `T-03` | moderate literal, line numbers | **G1 (12t)** | 219.0 ms | 1.86 s | 8.49× | 903 MB/s |
| `T-03` | moderate literal, line numbers | **R0** | 265.0 ms | 2.01 s | 7.57× | 836 MB/s |
| `T-03` | moderate literal, line numbers | **R0 (-j 32)** | 149.3 ms | 1.30 s | 8.73× | 1.26 GB/s |
| `T-03` | moderate literal, line numbers | **U0** | 365.9 ms | 2.03 s | 5.54× | 828 MB/s |
| `T-03` | moderate literal, line numbers | **U0 (-J 32)** | 437.5 ms | 1.31 s | 2.98× | 1.26 GB/s |
| `T-06` | files-with-matches | **G0** | 2.89 s | 19.04 s | 6.58× | 88 MB/s |
| `T-06` | files-with-matches | **G1** | 128.1 ms | 1.28 s | 9.99× | 1.28 GB/s |
| `T-06` | files-with-matches | **G1 (12t)** | 212.5 ms | 1.85 s | 8.72× | 907 MB/s |
| `T-06` | files-with-matches | **R0** | 265.5 ms | 1.99 s | 7.50× | 843 MB/s |
| `T-06` | files-with-matches | **R0 (-j 32)** | 158.0 ms | 1.31 s | 8.30× | 1.25 GB/s |
| `T-06` | files-with-matches | **U0** | 340.5 ms | 2.02 s | 5.95× | 829 MB/s |
| `T-06` | files-with-matches | **U0 (-J 32)** | 444.0 ms | 1.32 s | 2.97× | 1.24 GB/s |

## 7. Thread Scaling Analysis

### Multi-Thread Scaling Sweep

| Scenario | Tool | T=1 | T=2 | T=4 | T=8 | T=12 | T=16 | T=24 | T=32 | T=48 | T=64 | T=72 | Peak Speedup vs G0 |
| :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | **G1** | 208.6 ms (3.4×) | 108.9 ms (6.4×) | 59.1 ms (11.9×) | 35.0 ms (20.0×) | 28.8 ms (24.4×) | 23.2 ms (30.2×) | 23.8 ms (29.4×) | 21.3 ms (32.9×) | 21.0 ms (33.3×) | 21.9 ms (32.1×) | 23.6 ms (29.7×) | **33.31×** |
| `B-01` | **R0** | 227.2 ms (3.1×) | 227.0 ms (3.1×) | 232.8 ms (3.0×) | 249.7 ms (2.8×) | 254.5 ms (2.8×) | 242.5 ms (2.9×) | 234.2 ms (3.0×) | 228.6 ms (3.1×) | 231.9 ms (3.0×) | 231.8 ms (3.0×) | 235.0 ms (3.0×) | **3.09×** |
| `B-01` | **U0** | 399.6 ms (1.8×) | 406.7 ms (1.7×) | 404.5 ms (1.7×) | 403.7 ms (1.7×) | 402.0 ms (1.7×) | 407.7 ms (1.7×) | 400.8 ms (1.7×) | 398.8 ms (1.8×) | 401.1 ms (1.7×) | 399.9 ms (1.8×) | 399.2 ms (1.8×) | **1.76×** |
| `B-04` | **G1** | 214.5 ms (2.7×) | 113.2 ms (5.0×) | 61.2 ms (9.3×) | 35.7 ms (16.0×) | 27.5 ms (20.8×) | 24.1 ms (23.7×) | 23.6 ms (24.2×) | 22.0 ms (26.0×) | 23.1 ms (24.7×) | 23.8 ms (24.0×) | 25.4 ms (22.5×) | **25.96×** |
| `B-04` | **R0** | 235.6 ms (2.4×) | 240.7 ms (2.4×) | 242.6 ms (2.4×) | 246.9 ms (2.3×) | 247.1 ms (2.3×) | 248.7 ms (2.3×) | 258.7 ms (2.2×) | 233.8 ms (2.4×) | 245.2 ms (2.3×) | 242.6 ms (2.4×) | 244.8 ms (2.3×) | **2.44×** |
| `B-04` | **U0** | 526.7 ms (1.1×) | 524.9 ms (1.1×) | 528.9 ms (1.1×) | 529.9 ms (1.1×) | 523.8 ms (1.1×) | 525.5 ms (1.1×) | 529.0 ms (1.1×) | 521.9 ms (1.1×) | 526.9 ms (1.1×) | 525.4 ms (1.1×) | 525.5 ms (1.1×) | **1.09×** |
| `M-02` | **G1** | 2.95 s (5.9×) | 1.40 s (12.5×) | 707.2 ms (24.8×) | 387.6 ms (45.3×) | 273.2 ms (64.3×) | 214.5 ms (81.9×) | 173.2 ms (101.4×) | 158.8 ms (110.6×) | 153.9 ms (114.1×) | 159.1 ms (110.4×) | 163.9 ms (107.2×) | **114.09×** |
| `M-02` | **R0** | 5.76 s (3.1×) | 2.91 s (6.0×) | 1.48 s (11.9×) | 790.3 ms (22.2×) | 537.5 ms (32.7×) | 432.8 ms (40.6×) | 320.9 ms (54.7×) | 284.7 ms (61.7×) | 250.2 ms (70.2×) | 236.3 ms (74.3×) | 248.6 ms (70.7×) | **74.34×** |
| `M-02` | **U0** | 4.75 s (3.7×) | 2.40 s (7.3×) | 1.22 s (14.4×) | 628.4 ms (28.0×) | 432.5 ms (40.6×) | 356.3 ms (49.3×) | 382.4 ms (45.9×) | 410.6 ms (42.8×) | 518.1 ms (33.9×) | 516.6 ms (34.0×) | 604.2 ms (29.1×) | **49.29×** |
| `T-01` | **G1** | 2.36 s (1.2×) | 1.14 s (2.4×) | 555.4 ms (5.0×) | 297.6 ms (9.3×) | 220.3 ms (12.6×) | 177.1 ms (15.7×) | 138.4 ms (20.1×) | 138.7 ms (20.0×) | 145.8 ms (19.1×) | 150.2 ms (18.5×) | 152.6 ms (18.2×) | **20.08×** |
| `T-01` | **R0** | 2.82 s (1.0×) | 1.38 s (2.0×) | 669.1 ms (4.2×) | 363.7 ms (7.6×) | 245.5 ms (11.3×) | 206.9 ms (13.4×) | 164.8 ms (16.9×) | 147.9 ms (18.8×) | 145.7 ms (19.1×) | 149.4 ms (18.6×) | 149.8 ms (18.6×) | **19.07×** |
| `T-01` | **U0** | 3.65 s (0.8×) | 1.91 s (1.5×) | 932.0 ms (3.0×) | 496.3 ms (5.6×) | 334.7 ms (8.3×) | 359.9 ms (7.7×) | 471.0 ms (5.9×) | 449.6 ms (6.2×) | 566.1 ms (4.9×) | 555.3 ms (5.0×) | 616.1 ms (4.5×) | **8.30×** |
| `T-04` | **G1** | 2.48 s (1.5×) | 1.15 s (3.2×) | 624.1 ms (5.8×) | 314.0 ms (11.6×) | 224.8 ms (16.2×) | 192.5 ms (18.9×) | 150.0 ms (24.2×) | 136.5 ms (26.6×) | 150.2 ms (24.2×) | 157.1 ms (23.1×) | 157.9 ms (23.0×) | **26.64×** |
| `T-04` | **R0** | 3.01 s (1.2×) | 1.44 s (2.5×) | 782.8 ms (4.6×) | 399.0 ms (9.1×) | 283.5 ms (12.8×) | 252.1 ms (14.4×) | 266.0 ms (13.7×) | 281.3 ms (12.9×) | 298.3 ms (12.2×) | 306.1 ms (11.9×) | 311.5 ms (11.7×) | **14.42×** |
| `T-04` | **U0** | 3.89 s (0.9×) | 1.97 s (1.8×) | 1.01 s (3.6×) | 545.5 ms (6.7×) | 416.4 ms (8.7×) | 386.1 ms (9.4×) | 414.2 ms (8.8×) | 420.9 ms (8.6×) | 492.3 ms (7.4×) | 528.1 ms (6.9×) | 603.9 ms (6.0×) | **9.42×** |
| `T-06` | **G1** | 2.38 s (1.2×) | 1.08 s (2.7×) | 558.5 ms (5.2×) | 294.8 ms (9.8×) | 212.5 ms (13.6×) | 174.4 ms (16.6×) | 158.0 ms (18.3×) | 134.3 ms (21.5×) | 143.1 ms (20.2×) | 148.5 ms (19.5×) | 151.3 ms (19.1×) | **21.55×** |
| `T-06` | **R0** | 2.88 s (1.0×) | 1.36 s (2.1×) | 727.1 ms (4.0×) | 377.4 ms (7.7×) | 264.0 ms (11.0×) | 206.1 ms (14.0×) | 169.7 ms (17.1×) | 158.0 ms (18.3×) | 173.6 ms (16.7×) | 176.1 ms (16.4×) | 188.0 ms (15.4×) | **18.32×** |
| `T-06` | **U0** | 3.45 s (0.8×) | 1.74 s (1.7×) | 926.4 ms (3.1×) | 462.3 ms (6.3×) | 324.3 ms (8.9×) | 411.9 ms (7.0×) | 469.0 ms (6.2×) | 444.0 ms (6.5×) | 556.4 ms (5.2×) | 549.1 ms (5.3×) | 616.4 ms (4.7×) | **8.92×** |
| `T-10` | **G1** | 2.51 s (1.3×) | 1.17 s (2.7×) | 596.9 ms (5.4×) | 296.4 ms (10.8×) | 217.1 ms (14.7×) | 173.4 ms (18.4×) | 145.1 ms (22.0×) | 130.3 ms (24.5×) | 144.5 ms (22.1×) | 151.5 ms (21.1×) | 152.4 ms (21.0×) | **24.55×** |
| `T-10` | **R0** | 3.01 s (1.1×) | 1.43 s (2.2×) | 735.6 ms (4.3×) | 378.7 ms (8.4×) | 260.8 ms (12.3×) | 201.9 ms (15.8×) | 167.7 ms (19.1×) | 148.5 ms (21.5×) | 144.1 ms (22.2×) | 151.7 ms (21.1×) | 152.6 ms (21.0×) | **22.20×** |
| `T-10` | **U0** | 3.79 s (0.8×) | 1.93 s (1.7×) | 981.8 ms (3.3×) | 504.3 ms (6.3×) | 341.6 ms (9.4×) | 378.3 ms (8.5×) | 466.8 ms (6.9×) | 441.5 ms (7.2×) | 558.4 ms (5.7×) | 550.4 ms (5.8×) | 620.1 ms (5.2×) | **9.37×** |
| `T-15` | **G1** | 2.93 s (1.1×) | 1.38 s (2.3×) | 709.1 ms (4.5×) | 377.4 ms (8.5×) | 265.5 ms (12.0×) | 204.4 ms (15.6×) | 175.5 ms (18.2×) | 157.4 ms (20.3×) | 150.9 ms (21.2×) | 153.9 ms (20.8×) | 154.9 ms (20.7×) | **21.20×** |
| `T-15` | **R0** | 2.96 s (1.1×) | 1.54 s (2.1×) | 764.3 ms (4.2×) | 413.9 ms (7.7×) | 280.4 ms (11.4×) | 231.1 ms (13.8×) | 174.0 ms (18.4×) | 162.0 ms (19.7×) | 150.5 ms (21.2×) | 146.6 ms (21.8×) | 151.9 ms (21.1×) | **21.82×** |
| `T-15` | **U0** | 3.28 s (1.0×) | 1.68 s (1.9×) | 857.1 ms (3.7×) | 443.8 ms (7.2×) | 321.8 ms (9.9×) | 447.5 ms (7.1×) | 466.9 ms (6.8×) | 446.5 ms (7.2×) | 519.2 ms (6.2×) | 519.5 ms (6.2×) | 588.6 ms (5.4×) | **9.94×** |
| `T-16` | **G1** | 3.69 s (8.4×) | 1.70 s (18.2×) | 862.9 ms (35.8×) | 446.0 ms (69.4×) | 316.3 ms (97.8×) | 258.1 ms (119.9×) | 207.0 ms (149.5×) | 190.9 ms (162.0×) | 167.4 ms (184.7×) | 167.5 ms (184.7×) | 171.1 ms (180.8×) | **184.74×** |
| `T-16` | **R0** | 31.46 s (1.0×) | 15.78 s (2.0×) | 7.96 s (3.9×) | 4.00 s (7.7×) | 2.85 s (10.9×) | 2.21 s (14.0×) | 1.84 s (16.8×) | 1.75 s (17.7×) | 1.27 s (24.3×) | 1.16 s (26.6×) | 1.15 s (26.8×) | **26.82×** |
| `T-16` | **U0** | 34.35 s (0.9×) | 17.36 s (1.8×) | 8.71 s (3.6×) | 4.37 s (7.1×) | 2.95 s (10.5×) | 2.22 s (13.9×) | 1.52 s (20.4×) | 1.16 s (26.7×) | 1.16 s (26.6×) | 1.15 s (27.0×) | 1.19 s (25.9×) | **26.96×** |

### Matched Thread Comparison: G1 (32t) vs G1 (12t) vs R0 (Default 12t) vs R0 (-j 32)

> Side-by-side comparison of G1 (default 32 threads and matched 12 threads) against both out-of-the-box R0 (default 12 threads) and thread-matched `R0 -j 32` (32 threads).

| Scenario | Cat | Description | G0 (1t) | G1 (12t) | R0 (12t) | G1 vs R0 (12t) | G1 (32t) | R0 (-j 32) | G1 vs R0 (32t) | G1 (32t) vs R0 (12t) |
| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | B | rare literal ($BIG) | 700.5 ms | 28.8 ms | 342.4 ms | **11.91×** | 30.5 ms | 228.6 ms | **7.50×** | **11.24×** |
| `B-02` | B | count dense ($BIG) | 760.8 ms | 35.8 ms | 367.7 ms | **10.26×** | 33.0 ms | 246.9 ms | **7.48×** | **11.14×** |
| `B-03` | B | moderate, line numbers ($BIG) | 1.10 s | 33.8 ms | 475.3 ms | **14.07×** | 34.7 ms | 340.1 ms | **9.79×** | **13.68×** |
| `B-04` | B | DFA regex ($BIG) | 571.4 ms | 27.5 ms | 340.3 ms | **12.36×** | 30.3 ms | 233.8 ms | **7.71×** | **11.23×** |
| `B-05` | B | case-insensitive dense ($BIG) | 2.41 s | 40.5 ms | 559.3 ms | **13.81×** | 39.9 ms | 425.3 ms | **10.66×** | **14.02×** |
| `B-06` | B | word match ($BIG) | 486.6 ms | 26.7 ms | 360.3 ms | **13.51×** | 40.3 ms | 232.3 ms | **5.76×** | **8.94×** |
| `B-07` | B | literal-free regex ($BIG) | 817.4 ms | 74.8 ms | 1.68 s | **22.40×** | 39.6 ms | 1.58 s | **39.91×** | **42.35×** |
| `B-08` | B | PCRE2 lookaround ($BIG) | 25.29 s | 198.6 ms | 25.60 s | **128.87×** | 130.3 ms | 25.47 s | **195.50×** | **196.52×** |
| `B-09` | B | context ($BIG) | 1.09 s | 30.2 ms | 414.0 ms | **13.70×** | 31.5 ms | 401.7 ms | **12.76×** | **13.15×** |
| `B-10` | B | only-matching ($BIG) | 910.9 ms | 70.4 ms | 335.3 ms | **4.76×** | 47.4 ms | 245.4 ms | **5.17×** | **7.07×** |
| `B-11` | B | inverted count ($BIG) | 1.09 s | 29.7 ms | 1.49 s | **50.21×** | 30.2 ms | 1.40 s | **46.43×** | **49.29×** |
| `B-12` | B | stdin redirect (< $BIG) | 703.1 ms | 26.3 ms | 376.3 ms | **14.30×** | 33.5 ms | 331.1 ms | **9.88×** | **11.22×** |
| `B-13` | B | FIFO pipe (cat $BIG \\|) | 1.14 s | 757.8 ms | 888.1 ms | **1.17×** | 695.1 ms | 872.1 ms | **1.25×** | **1.28×** |
| `B-14` | B | real 24 MB header (big-24M.h) | 41.6 ms | 13.0 ms | 39.1 ms | **3.01×** | 13.1 ms | 39.7 ms | **3.02×** | **2.98×** |
| `B-15` | B | max-count 1, midpoint ($BIG) | 568.0 ms | 21.2 ms | 279.0 ms | **13.19×** | 17.6 ms | 192.8 ms | **10.94×** | **15.84×** |
| `B-16` | B | max-count 1, no match ($BIG) | 986.8 ms | 39.3 ms | 319.9 ms | **8.14×** | 29.2 ms | 218.7 ms | **7.49×** | **10.95×** |
| `L-00` | L | harness floor (/bin/true) | 0.74 ms | 0.90 ms | 0.74 ms | **0.82×** | 0.74 ms | 0.80 ms | **1.08×** | **1.00×** |
| `L-01` | L | one small file (init/main.c) | 1.2 ms | 1.2 ms | 2.9 ms | **2.39×** | 1.1 ms | 2.9 ms | **2.60×** | **2.64×** |
| `L-02` | L | tiny tree (kernel/sched) | 5.3 ms | 3.4 ms | 5.9 ms | **1.74×** | 3.3 ms | 8.1 ms | **2.49×** | **1.81×** |
| `L-03` | L | quiet first match in big file | 1.1 ms | 1.2 ms | 2.8 ms | **2.30×** | 1.2 ms | 2.9 ms | **2.31×** | **2.30×** |
| `M-01` | M | 100 literals, tree | 15.13 s | 242.9 ms | 489.1 ms | **2.01×** | 146.2 ms | 293.1 ms | **2.00×** | **3.34×** |
| `M-02` | M | 1,000 literals, tree | 17.56 s | 273.2 ms | 553.9 ms | **2.03×** | 161.5 ms | 284.7 ms | **1.76×** | **3.43×** |
| `M-03` | M | 10,000 literals, tree | 20.57 s | 380.7 ms | 1.19 s | **3.11×** | 231.8 ms | 732.8 ms | **3.16×** | **5.11×** |
| `M-04` | M | 1,000 literals, -i | 79.60 s | 298.8 ms | 1.34 s | **4.47×** | 175.0 ms | 1.34 s | **7.68×** | **7.64×** |
| `M-05` | M | 1,000 literals, -w | 17.61 s | 265.2 ms | 859.2 ms | **3.24×** | 163.7 ms | 477.4 ms | **2.92×** | **5.25×** |
| `M-06` | M | 1,000 literals, $BIG | 13.02 s | 76.7 ms | 2.81 s | **36.60×** | 51.9 ms | 2.71 s | **52.30×** | **54.11×** |
| `T-01` | T | zero-match literal | 2.78 s | 220.3 ms | 255.9 ms | **1.16×** | 131.7 ms | 147.9 ms | **1.12×** | **1.94×** |
| `T-02` | T | rare literal | 2.99 s | 223.4 ms | 242.0 ms | **1.08×** | 133.9 ms | 146.8 ms | **1.10×** | **1.81×** |
| `T-03` | T | moderate literal, line numbers | 3.46 s | 219.0 ms | 265.0 ms | **1.21×** | 137.4 ms | 149.3 ms | **1.09×** | **1.93×** |
| `T-04` | T | dense literal, line numbers | 3.64 s | 224.8 ms | 289.5 ms | **1.29×** | 139.9 ms | 281.3 ms | **2.01×** | **2.07×** |
| `T-05` | T | very dense literal | 3.75 s | 234.1 ms | 431.5 ms | **1.84×** | 154.1 ms | 479.3 ms | **3.11×** | **2.80×** |
| `T-06` | T | files-with-matches | 2.89 s | 212.5 ms | 265.5 ms | **1.25×** | 128.1 ms | 158.0 ms | **1.23×** | **2.07×** |
| `T-07` | T | files-without-match | 2.51 s | 218.9 ms | 295.4 ms | **1.35×** | 126.3 ms | 200.3 ms | **1.59×** | **2.34×** |
| `T-08` | T | count per file | 2.79 s | 211.6 ms | 616.7 ms | **2.92×** | 131.7 ms | 732.0 ms | **5.56×** | **4.68×** |
| `T-09` | T | case-insensitive literal | 4.57 s | 220.7 ms | 409.3 ms | **1.85×** | 145.2 ms | 463.6 ms | **3.19×** | **2.82×** |
| `T-10` | T | word match | 3.20 s | 217.1 ms | 269.0 ms | **1.24×** | 139.3 ms | 148.5 ms | **1.07×** | **1.93×** |
| `T-11` | T | DFA regex with must-literal | 2.85 s | 213.3 ms | 251.6 ms | **1.18×** | 135.2 ms | 146.6 ms | **1.08×** | **1.86×** |
| `T-12` | T | anchored dense regex | 3.78 s | 235.9 ms | 323.7 ms | **1.37×** | 148.3 ms | 352.1 ms | **2.37×** | **2.18×** |
| `T-13` | T | literal alternation + word boundary | 2.95 s | 217.8 ms | 270.8 ms | **1.24×** | 140.6 ms | 153.9 ms | **1.09×** | **1.93×** |
| `T-14` | T | optional group + alternation | 2.93 s | 208.3 ms | 262.5 ms | **1.26×** | 140.3 ms | 151.7 ms | **1.08×** | **1.87×** |
| `T-15` | T | literal-free regex | 3.20 s | 265.5 ms | 293.1 ms | **1.10×** | 160.1 ms | 162.0 ms | **1.01×** | **1.83×** |
| `T-16` | T | PCRE2 lookaround, dense | 30.93 s | 316.3 ms | 2.76 s | **8.72×** | 183.5 ms | 1.75 s | **9.53×** | **15.04×** |
| `T-17` | T | PCRE2 rare with literal | 4.51 s | 224.4 ms | 441.0 ms | **1.97×** | 140.5 ms | 267.6 ms | **1.90×** | **3.14×** |
| `T-18` | T | only-matching | 3.23 s | 247.8 ms | 264.4 ms | **1.07×** | 158.2 ms | 150.1 ms | **0.95×** | **1.67×** |
| `T-19` | T | context, rare | 3.45 s | 214.4 ms | 280.5 ms | **1.31×** | 133.8 ms | 150.9 ms | **1.13×** | **2.10×** |
| `T-20` | T | context, moderate | 3.47 s | 212.3 ms | 280.2 ms | **1.32×** | 142.5 ms | 151.7 ms | **1.06×** | **1.97×** |
| `T-21` | T | inverted count | 3.51 s | 226.2 ms | 674.5 ms | **2.98×** | 139.7 ms | 750.1 ms | **5.37×** | **4.83×** |
| `T-22` | T | glob include | 1.67 s | 109.3 ms | 123.4 ms | **1.13×** | 74.7 ms | 67.6 ms | **0.90×** | **1.65×** |
| `T-23` | T | glob + sub-scope | 91.8 ms | 10.8 ms | 16.7 ms | **1.55×** | 8.9 ms | 16.8 ms | **1.88×** | **1.87×** |
| `T-24` | T | max-count per file | 2.87 s | 205.3 ms | 258.2 ms | **1.26×** | 138.3 ms | 146.6 ms | **1.06×** | **1.87×** |
| `T-25a` | T | quiet, no match | 2.76 s | 218.8 ms | 264.2 ms | **1.21×** | 149.4 ms | 148.3 ms | **0.99×** | **1.77×** |
| `T-25b` | T | quiet, immediate match | 1.8 ms | 2.0 ms | 4.9 ms | **2.51×** | 1.7 ms | 6.3 ms | **3.74×** | **2.92×** |
| `T-26` | T | byte offsets | 3.44 s | 216.3 ms | 264.6 ms | **1.22×** | 138.6 ms | 148.1 ms | **1.07×** | **1.91×** |
| `T-27` | T | sub-scope drivers/ | 1.68 s | 105.4 ms | 125.4 ms | **1.19×** | 65.3 ms | 71.1 ms | **1.09×** | **1.92×** |
| `T-28` | T | sub-scope kernel mm fs | 136.8 ms | 11.6 ms | 16.4 ms | **1.42×** | 9.3 ms | 14.0 ms | **1.50×** | **1.77×** |
| `U-01` | U | out-of-the-box UX | 3.43 s | 224.8 ms | 293.6 ms | **1.31×** | 138.3 ms | 162.2 ms | **1.17×** | **2.12×** |
| `U-02` | U | naive invocation (scans 6 GB .git) | 4.41 s | 306.9 ms | 288.2 ms | **0.94×** | 178.0 ms | 163.9 ms | **0.92×** | **1.62×** |
| `X-01` | X | git ls-files \\| xargs | 3.29 s | 331.6 ms | 861.0 ms | **2.60×** | 269.6 ms | 813.0 ms | **3.02×** | **3.19×** |
| `P-01` | P | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 543.6 ms | 855.1 ms | **1.57×** | 326.4 ms | 539.1 ms | **1.65×** | **2.62×** |
| `P-02` | P | 1,000-way regex alternation | 13.57 s | 281.4 ms | 1.02 s | **3.62×** | 171.7 ms | 789.5 ms | **4.60×** | **5.93×** |
| `P-03` | P | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 219.6 ms | 259.9 ms | **1.18×** | 138.2 ms | 149.6 ms | **1.08×** | **1.88×** |

### Matched Thread Comparison: G1 (32t) vs G1 (12t) vs U0 (Default 12t) vs U0 (-J 32)

> Side-by-side comparison of G1 (default 32 threads and matched 12 threads) against both out-of-the-box U0 (default 12 threads) and thread-matched `U0 -J 32` (32 threads).

| Scenario | Cat | Description | G0 (1t) | G1 (12t) | U0 (12t) | G1 vs U0 (12t) | G1 (32t) | U0 (-J 32) | G1 vs U0 (32t) | G1 (32t) vs U0 (12t) |
| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B-01` | B | rare literal ($BIG) | 700.5 ms | 28.8 ms | 443.3 ms | **15.42×** | 30.5 ms | 398.8 ms | **13.09×** | **14.55×** |
| `B-02` | B | count dense ($BIG) | 760.8 ms | 35.8 ms | 366.6 ms | **10.23×** | 33.0 ms | 310.6 ms | **9.41×** | **11.11×** |
| `B-03` | B | moderate, line numbers ($BIG) | 1.10 s | 33.8 ms | 515.9 ms | **15.27×** | 34.7 ms | 459.1 ms | **13.21×** | **14.85×** |
| `B-04` | B | DFA regex ($BIG) | 571.4 ms | 27.5 ms | 575.1 ms | **20.89×** | 30.3 ms | 521.9 ms | **17.22×** | **18.97×** |
| `B-05` | B | case-insensitive dense ($BIG) | 2.41 s | 40.5 ms | 423.6 ms | **10.46×** | 39.9 ms | 370.2 ms | **9.28×** | **10.62×** |
| `B-06` | B | word match ($BIG) | 486.6 ms | 26.7 ms | 363.4 ms | **13.62×** | 40.3 ms | 302.9 ms | **7.51×** | **9.02×** |
| `B-07` | B | literal-free regex ($BIG) | 817.4 ms | 74.8 ms | 356.1 ms | **4.76×** | 39.6 ms | 304.9 ms | **7.70×** | **9.00×** |
| `B-08` | B | PCRE2 lookaround ($BIG) | 25.29 s | 198.6 ms | 26.08 s | **131.31×** | 130.3 ms | 26.01 s | **199.65×** | **200.25×** |
| `B-09` | B | context ($BIG) | 1.09 s | 30.2 ms | 451.6 ms | **14.95×** | 31.5 ms | 414.6 ms | **13.17×** | **14.35×** |
| `B-10` | B | only-matching ($BIG) | 910.9 ms | 70.4 ms | 366.4 ms | **5.21×** | 47.4 ms | 313.7 ms | **6.61×** | **7.72×** |
| `B-11` | B | inverted count ($BIG) | 1.09 s | 29.7 ms | 1.20 s | **40.30×** | 30.2 ms | 1.16 s | **38.36×** | **39.57×** |
| `B-12` | B | stdin redirect (< $BIG) | 703.1 ms | 26.3 ms | 451.7 ms | **17.17×** | 33.5 ms | 393.6 ms | **11.74×** | **13.47×** |
| `B-13` | B | FIFO pipe (cat $BIG \\|) | 1.14 s | 757.8 ms | 888.1 ms | **1.17×** | 695.1 ms | 872.1 ms | **1.25×** | **1.28×** |
| `B-14` | B | real 24 MB header (big-24M.h) | 41.6 ms | 13.0 ms | 36.2 ms | **2.79×** | 13.1 ms | 37.1 ms | **2.82×** | **2.76×** |
| `B-15` | B | max-count 1, midpoint ($BIG) | 568.0 ms | 21.2 ms | 452.6 ms | **21.39×** | 17.6 ms | 399.4 ms | **22.67×** | **25.69×** |
| `B-16` | B | max-count 1, no match ($BIG) | 986.8 ms | 39.3 ms | 468.6 ms | **11.92×** | 29.2 ms | 417.6 ms | **14.29×** | **16.04×** |
| `L-00` | L | harness floor (/bin/true) | 0.74 ms | 0.90 ms | 0.74 ms | **0.82×** | 0.74 ms | 0.76 ms | **1.02×** | **1.00×** |
| `L-01` | L | one small file (init/main.c) | 1.2 ms | 1.2 ms | 3.3 ms | **2.67×** | 1.1 ms | 3.2 ms | **2.86×** | **2.95×** |
| `L-02` | L | tiny tree (kernel/sched) | 5.3 ms | 3.4 ms | 5.9 ms | **1.74×** | 3.3 ms | 7.4 ms | **2.27×** | **1.81×** |
| `L-03` | L | quiet first match in big file | 1.1 ms | 1.2 ms | 3.2 ms | **2.59×** | 1.2 ms | 3.1 ms | **2.48×** | **2.59×** |
| `M-01` | M | 100 literals, tree | 15.13 s | 242.9 ms | 448.4 ms | **1.85×** | 146.2 ms | 409.7 ms | **2.80×** | **3.07×** |
| `M-02` | M | 1,000 literals, tree | 17.56 s | 273.2 ms | 447.4 ms | **1.64×** | 161.5 ms | 410.6 ms | **2.54×** | **2.77×** |
| `M-03` | M | 10,000 literals, tree | 20.57 s | 380.7 ms | 651.5 ms | **1.71×** | 231.8 ms | 479.5 ms | **2.07×** | **2.81×** |
| `M-04` | M | 1,000 literals, -i | 79.60 s | 298.8 ms | 568.9 ms | **1.90×** | 175.0 ms | 384.0 ms | **2.19×** | **3.25×** |
| `M-05` | M | 1,000 literals, -w | 17.61 s | 265.2 ms | 447.4 ms | **1.69×** | 163.7 ms | 419.9 ms | **2.57×** | **2.73×** |
| `M-06` | M | 1,000 literals, $BIG | 13.02 s | 76.7 ms | 1.61 s | **21.04×** | 51.9 ms | 1.56 s | **30.12×** | **31.10×** |
| `T-01` | T | zero-match literal | 2.78 s | 220.3 ms | 353.8 ms | **1.61×** | 131.7 ms | 449.6 ms | **3.41×** | **2.69×** |
| `T-02` | T | rare literal | 2.99 s | 223.4 ms | 360.4 ms | **1.61×** | 133.9 ms | 440.0 ms | **3.29×** | **2.69×** |
| `T-03` | T | moderate literal, line numbers | 3.46 s | 219.0 ms | 365.9 ms | **1.67×** | 137.4 ms | 437.5 ms | **3.18×** | **2.66×** |
| `T-04` | T | dense literal, line numbers | 3.64 s | 224.8 ms | 431.5 ms | **1.92×** | 139.9 ms | 420.9 ms | **3.01×** | **3.08×** |
| `T-05` | T | very dense literal | 3.75 s | 234.1 ms | 632.2 ms | **2.70×** | 154.1 ms | 713.2 ms | **4.63×** | **4.10×** |
| `T-06` | T | files-with-matches | 2.89 s | 212.5 ms | 340.5 ms | **1.60×** | 128.1 ms | 444.0 ms | **3.47×** | **2.66×** |
| `T-07` | T | files-without-match | 2.51 s | 218.9 ms | 347.1 ms | **1.59×** | 126.3 ms | 389.2 ms | **3.08×** | **2.75×** |
| `T-08` | T | count per file | 2.79 s | 211.6 ms | 770.7 ms | **3.64×** | 131.7 ms | 878.9 ms | **6.67×** | **5.85×** |
| `T-09` | T | case-insensitive literal | 4.57 s | 220.7 ms | 508.9 ms | **2.31×** | 145.2 ms | 598.0 ms | **4.12×** | **3.50×** |
| `T-10` | T | word match | 3.20 s | 217.1 ms | 362.2 ms | **1.67×** | 139.3 ms | 441.5 ms | **3.17×** | **2.60×** |
| `T-11` | T | DFA regex with must-literal | 2.85 s | 213.3 ms | 343.4 ms | **1.61×** | 135.2 ms | 440.8 ms | **3.26×** | **2.54×** |
| `T-12` | T | anchored dense regex | 3.78 s | 235.9 ms | 434.6 ms | **1.84×** | 148.3 ms | 457.9 ms | **3.09×** | **2.93×** |
| `T-13` | T | literal alternation + word boundary | 2.95 s | 217.8 ms | 330.7 ms | **1.52×** | 140.6 ms | 445.4 ms | **3.17×** | **2.35×** |
| `T-14` | T | optional group + alternation | 2.93 s | 208.3 ms | 357.2 ms | **1.72×** | 140.3 ms | 441.8 ms | **3.15×** | **2.55×** |
| `T-15` | T | literal-free regex | 3.20 s | 265.5 ms | 324.9 ms | **1.22×** | 160.1 ms | 446.5 ms | **2.79×** | **2.03×** |
| `T-16` | T | PCRE2 lookaround, dense | 30.93 s | 316.3 ms | 2.95 s | **9.33×** | 183.5 ms | 1.16 s | **6.31×** | **16.09×** |
| `T-17` | T | PCRE2 rare with literal | 4.51 s | 224.4 ms | 339.2 ms | **1.51×** | 140.5 ms | 438.3 ms | **3.12×** | **2.42×** |
| `T-18` | T | only-matching | 3.23 s | 247.8 ms | 360.4 ms | **1.45×** | 158.2 ms | 433.1 ms | **2.74×** | **2.28×** |
| `T-19` | T | context, rare | 3.45 s | 214.4 ms | 364.6 ms | **1.70×** | 133.8 ms | 444.5 ms | **3.32×** | **2.73×** |
| `T-20` | T | context, moderate | 3.47 s | 212.3 ms | 378.7 ms | **1.78×** | 142.5 ms | 430.2 ms | **3.02×** | **2.66×** |
| `T-21` | T | inverted count | 3.51 s | 226.2 ms | 769.9 ms | **3.40×** | 139.7 ms | 879.1 ms | **6.29×** | **5.51×** |
| `T-22` | T | glob include | 1.67 s | 109.3 ms | 247.5 ms | **2.27×** | 74.7 ms | 286.2 ms | **3.83×** | **3.31×** |
| `T-23` | T | glob + sub-scope | 91.8 ms | 10.8 ms | 20.4 ms | **1.89×** | 8.9 ms | 20.2 ms | **2.26×** | **2.28×** |
| `T-24` | T | max-count per file | 2.87 s | 205.3 ms | 351.3 ms | **1.71×** | 138.3 ms | 449.4 ms | **3.25×** | **2.54×** |
| `T-25a` | T | quiet, no match | 2.76 s | 218.8 ms | 340.9 ms | **1.56×** | 149.4 ms | 447.3 ms | **2.99×** | **2.28×** |
| `T-25b` | T | quiet, immediate match | 1.8 ms | 2.0 ms | 9.4 ms | **4.78×** | 1.7 ms | 8.5 ms | **5.03×** | **5.55×** |
| `T-26` | T | byte offsets | 3.44 s | 216.3 ms | 365.0 ms | **1.69×** | 138.6 ms | 441.7 ms | **3.19×** | **2.63×** |
| `T-27` | T | sub-scope drivers/ | 1.68 s | 105.4 ms | 167.1 ms | **1.59×** | 65.3 ms | 181.2 ms | **2.77×** | **2.56×** |
| `T-28` | T | sub-scope kernel mm fs | 136.8 ms | 11.6 ms | 19.7 ms | **1.70×** | 9.3 ms | 21.9 ms | **2.35×** | **2.12×** |
| `U-01` | U | out-of-the-box UX | 3.43 s | 224.8 ms | 361.6 ms | **1.61×** | 138.3 ms | 438.3 ms | **3.17×** | **2.61×** |
| `U-02` | U | naive invocation (scans 6 GB .git) | 4.41 s | 306.9 ms | 361.8 ms | **1.18×** | 178.0 ms | 442.4 ms | **2.49×** | **2.03×** |
| `X-01` | X | git ls-files \\| xargs | 3.29 s | 331.6 ms | 1.06 s | **3.21×** | 269.6 ms | 1.15 s | **4.28×** | **3.95×** |
| `P-01` | P | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 543.6 ms | 1.05 s | **1.93×** | 326.4 ms | 442.3 ms | **1.35×** | **3.22×** |
| `P-02` | P | 1,000-way regex alternation | 13.57 s | 281.4 ms | 447.0 ms | **1.59×** | 171.7 ms | 423.1 ms | **2.46×** | **2.60×** |
| `P-03` | P | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 219.6 ms | 434.5 ms | **1.98×** | 138.2 ms | 437.2 ms | **3.16×** | **3.14×** |

## 8. Hypothesis Scorecard

### Hypothesis Scorecard (H1 – H9)

| # | Hypothesis | Target Criterion | Observed Outcome | Status |
| :-: | :--- | :--- | :--- | :---: |
| **H1** | Tree literal scan speedup | Ours ≥ 5× G0; within ±30% of R0 | T-01: 21.10× vs G0, 1.94× vs R0; T-04: 25.99× vs G0, 2.07× vs R0 | ✅ PASS |
| **H2** | $BIG intra-file parallelism | Ours ≥ 4× R0 (R0 searches 1 file with 1 thread) | B-01: 11.24× vs R0; B-03: 13.68× vs R0 | ✅ PASS |
| **H3** | Tiny invocation startup latency | Ours ≤ 1.5× G0; R0 ≈ 2–3× G0 | G0: 1.2 ms, G1: 1.1 ms (0.92×), R0: 2.9 ms | ✅ PASS |
| **H4** | Output-bound queries (~1.3M lines) | Ours never slower than G0 | T-05: G1 is 24.36× vs G0 | ✅ PASS |
| **H5** | UTF-8 vs C locale sensitivity | Both greps slower in UTF-8 on -i; R0 unaffected | T-09 (-i): G0 1.32× slower in UTF-8, G1 1.02×; R0 1.02× (unaffected) | ⚠️ CHECK |
| **H6** | Cold page cache | All tools bounded by storage bandwidth at matched threads | T-01: G1 1.28 s (1310 MB/s), R0@32t 1.30 s (1294 MB/s), R0@12t 1.98 s (848 MB/s), G0 18.45 s | ✅ PASS |
| **H7** | 1,000-literal multi-pattern (M-02) | Ours within 2× of R0 | M-02: 108.73× vs G0, 3.43× vs R0 | ✅ PASS |
| **H8** | PCRE2 lookaround (T-16, B-08) | Ours ≫ G0 (literal pre-filter + threads) and ≥ R0 | T-16: 168.57× vs G0, 15.04× vs R0; B-08: 194.17× vs G0 | ✅ PASS |
| **H9** | Scaling past 16 threads | Gains throughput past 16 threads | B-01: 1.10× (16→48 th), T-01: 1.28× (16→24 th); 1..72 thread sweep across 72 logical CPUs (2 NUMA nodes) | ✅ PASS |

