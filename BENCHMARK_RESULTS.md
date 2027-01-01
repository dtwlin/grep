<!-- Copyright (C) 2026 David Lin <dtwlin@gmail.com> -->
# Multi-Threaded GNU Grep: Benchmark & Performance Evaluation

> Comprehensive performance, scalability, and correctness evaluation comparing
> our parallel multi-threaded GNU `grep` fork (`G1`, release `v1.0`, default 32 worker threads)
> against upstream GNU `grep` baseline (`G0`, version 3.12.41, 1 thread), stock `ripgrep` (`R0`,
> version 16.0.0 with PCRE2, evaluated both at its default 12 worker threads and at thread-matched `-j 32`),
> and stock `ugrep` (`U0`, version 7.8.5 with PCRE2, evaluated both at its default 12 worker threads and at thread-matched `-J 32`).

---

## 1. Executive Summary & Headline Takeaways

This document presents the complete benchmark results for the parallel GNU `grep` drop-in replacement.
All measurements were conducted on a 72-logical-CPU dual-socket Intel(R) Xeon(R) Gold 6154 CPU @ 3.00GHz server across the full
Linux kernel codebase (`v7.4-rc6-40-g07aa4b02beee`, 97,399 tracked files, 1.68 GB working tree) and a 1.49 GB unified source
concatenation (`linux-all.c`), alongside a 266-test automated
edge-case, boundary, and multithreaded conformance suite, 176
Automake tests, continuous stress testing, and 13 synthetic
workloads.

To ensure complete fairness across all four tools:
- `G0` (upstream GNU `grep`) and `G1` (parallel GNU `grep`) are compiled with the **exact same compiler, PCRE2 library, and native `-O3 -march=native -flto=thin` flags**.
- `R0` (`ripgrep`) and `U0` (`ugrep`) are tested using their fastest native-optimized / SIMD-enabled `+pcre2` builds.
- Because `ripgrep` caps its default directory-walk pool at `min(cores, 12)` (12 worker threads) while `G1` defaults to `min(cores, 32)` (32 worker threads),
  every scenario was evaluated against **both** out-of-the-box `ripgrep` (12 threads) and thread-matched `ripgrep -j 32` (32 threads),
  as well as a full thread-matched suite running `G1` at 12 threads against `ripgrep` at 12 threads (including cold page-cache runs).
- `ugrep` (`U0`) caps its default at `min(cores − 1, 12)` (12 worker threads on this server) and was evaluated the same way:
  at its default, at thread-matched `ugrep -J 32`, and against `G1` at 12 threads (both warm and cold cache).

### High-Level Summary Statistics (Warm Cache, en_US.UTF-8)

| Metric | G1 (32t) vs Stock G0 (1t) | R0 Default (12t) vs G0 (1t) | R0 Matched (-j 32) vs G0 (1t) | G1 (32t) vs R0 Default (12t) | G1 (32t) vs R0 Matched (-j 32) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **Geometric Mean Speedup (All 61 Scenarios)** | **22.51×** | **5.55×** | **7.50×** | **4.05×** | **3.00×** |
| **Category B — Single Huge File (16 Scenarios)** | **21.81×** | 1.68× | 2.09× | **13.02×** | **10.41×** |
| **Category T — Tree Traversal (29 Scenarios)** | **21.36×** | 9.21× | 13.17× | **2.32×** | **1.62×** |
| **Category M — Multi-Pattern Sets (6 Scenarios)** | **151.85×** | 21.41× | 31.28× | **7.09×** | **4.85×** |
| **Category L — Invocation Latency (4 Scenarios)** | **1.13×** (zero pool cost) | 0.62× | 0.56× | **1.82×** | **2.00×** |
| **Category U — UX & Defaults (2 Scenarios)** | **24.79×** | 13.37× | 23.86× | **1.85×** | **1.04×** |
| **Category X — xargs Parallelism (1 Scenario)** | **12.22×** | 3.83× | 4.05× | **3.19×** | **3.02×** |
| **Category P — Complex Regexes (3 Scenarios)** | **60.33×** | 19.59× | 29.89× | **3.08×** | **2.02×** |
| **Win / Tie / Loss Count vs Ripgrep** | — | — | — | **60 Wins / 1 Tie / 0 Losses** | **56 Wins / 2 Ties / 3 Losses** |
| **Gate A Hard Correctness (Byte-Exact vs G0)** | **61 / 61 PASS (100%)** | — | — | — | — |
| **Gate D Determinism (1..72 Thread Invariance)** | **9 / 9 PASS (100%)** | — | — | — | — |

> **Fair 12-Thread Matched Comparison (G1 @ 12t vs R0 @ 12t on 61 Scenarios):**
> Across all 61 scenarios, G1 running on the same 12 threads
> achieves a **2.94× geometric mean speedup** over `ripgrep` (**59 Wins / 0 Ties / 2 Losses**).
> In Category T alone, G1 @ 12t beats R0 @ 12t with a **1.51× geomean** (**29 Wins / 0 Ties / 0 Losses**).

### Summary Statistics vs ugrep (Warm Cache, en_US.UTF-8)

| Metric | G1 (32t) vs Stock G0 (1t) | U0 Default (12t) vs G0 (1t) | U0 Matched (-J 32) vs G0 (1t) | G1 (32t) vs U0 Default (12t) | G1 (32t) vs U0 Matched (-J 32) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **Geometric Mean Speedup (All 61 Scenarios)** | **22.51×** | **5.06×** | **4.99×** | **4.45×** | **4.51×** |
| **Category B — Single Huge File (16 Scenarios)** | **21.81×** | 1.68× | 1.85× | **13.01×** | **11.77×** |
| **Category T — Tree Traversal (29 Scenarios)** | **21.36×** | 7.02× | 6.20× | **3.04×** | **3.45×** |
| **Category M — Multi-Pattern Sets (6 Scenarios)** | **151.85×** | 35.06× | 41.23× | **4.33×** | **3.68×** |
| **Category L — Invocation Latency (4 Scenarios)** | **1.13×** (zero pool cost) | 0.58× | 0.56× | **1.93×** | **2.02×** |
| **Category U — UX & Defaults (2 Scenarios)** | **24.79×** | 10.75× | 8.83× | **2.31×** | **2.81×** |
| **Category X — xargs Parallelism (1 Scenario)** | **12.22×** | 3.10× | 2.86× | **3.95×** | **4.28×** |
| **Category P — Complex Regexes (3 Scenarios)** | **60.33×** | 20.27× | 27.50× | **2.98×** | **2.19×** |
| **Win / Tie / Loss Count vs ugrep** | — | — | — | **60 Wins / 1 Tie / 0 Losses** | **61 Wins / 0 Ties / 0 Losses** |

> **Fair 12-Thread Matched Comparison (G1 @ 12t vs U0 @ 12t on 61 Scenarios):**
> Across all 61 scenarios, G1 running on the same 12 threads
> achieves a **3.22× geometric mean speedup** over `ugrep` (**60 Wins / 0 Ties / 1 Loss**).
> In Category T alone, G1 @ 12t beats U0 @ 12t with a **1.98× geomean** (**29 Wins / 0 Ties / 0 Losses**).

> Win / tie / loss counts treat speedups within ±2% as ties.

### Key Takeaways

1. **Decisive Multi-Core Speedup Over Stock GNU Grep:**
   - On whole-tree searches across the 97,399-file Linux kernel tree, G1 accelerates execution from seconds to sub-second
     runtimes (**126–183 ms**, a **21.36×** category geometric mean speedup).
   - On massive multi-pattern dictionary searches (100 to 10,000 keywords), G1 delivers up to **454.83×** speedup over G0 (`M-04`, 175.0 ms vs 79.60 s)
     and **251.08×** on large single files (`M-06`, 51.9 ms vs 13.02 s) via parallelized dense Aho-Corasick DFA and SIMD pre-filtering.
   - On complex regexes (`Category P`), G1 achieves **137.11×** speedup on backreferences (`P-01`, 326.4 ms vs 44.75 s) and **79.03×** on 1,000-way alternations (`P-02`, 171.7 ms vs 13.57 s).
   - On a 1.49 GB single file, intra-file chunking yields up to **194.17×** speedup over G0 on PCRE2 lookaround (`B-08`, 130.3 ms vs 25.29 s) and **60.36×** on case-insensitive search (`B-05`, 39.9 ms vs 2.41 s).

2. **Performance vs Ripgrep (Out-of-the-Box 12t AND Thread-Matched `-j 32`):**
   - **Overall Geometric Mean:** Across all 61 scenarios, G1 is **4.05× faster** than default `ripgrep` (60 Wins / 1 Tie / 0 Losses)
     and **3.00× faster** than thread-matched `ripgrep -j 32` (56 Wins / 2 Ties / 3 Losses).
   - **Single Large Files (16/16 Wins at both 12t and 32t, 10.41×–13.02× geomean):** Ripgrep processes individual files using a single thread
     regardless of `-j`; our intra-file parallel chunking outperforms `ripgrep -j 32` by **1.25× to 195.50×** (and **52.30×** on 1,000-keyword matching `M-06`).
   - **Whole-Tree Traversal (2.32× geomean vs R0 12t; 1.62× geomean vs R0 `-j 32`):**
     - Against out-of-the-box `ripgrep` (12t), G1 records **29 Wins / 0 Ties / 0 Losses** across the 29 tree scenarios (including `T-25b` immediate first-file exit at **1.7 ms vs 4.9 ms**, **2.92×**).
     - When `ripgrep` is explicitly given `-j 32` (`32` threads), G1 beats or ties `ripgrep -j 32` in **27 of 29** tree scenarios and loses 2 (`T-18` only-matching, 158.2 ms vs 150.1 ms; `T-22` glob include, 74.7 ms vs 67.6 ms):
       key matchups include `T-04` dense line numbers (**139.9 ms vs 281.3 ms**, **2.01×**),
       `T-05` very dense literal (**154.1 ms vs 479.3 ms**, **3.11×**), `T-08` count per file (**131.7 ms vs 732.0 ms**, **5.56×**),
       `T-09` case-insensitive (**145.2 ms vs 463.6 ms**, **3.19×**), `T-12` anchored dense regex (**148.3 ms vs 352.1 ms**, **2.37×**),
       `T-16` dense PCRE2 (**183.5 ms vs 1.75 s**, **9.53×**), `T-17` rare PCRE2 (**140.5 ms vs 267.6 ms**, **1.90×**),
       `T-21` inverted count (**139.7 ms vs 750.1 ms**, **5.37×**), and `T-23` glob sub-scope (**8.9 ms vs 16.8 ms**, **1.88×**).
     - On sparse tree traversals (`T-01..T-03`), the parallel directory walker keeps runtime to **131.7–137.4 ms** vs `ripgrep -j 32` at 146.8–149.3 ms (1.09×–1.12×).
   - **Multi-Pattern Dictionary Searches (6/6 Wins at 12t, 6/6 at `-j 32`, 4.85× geomean vs `-j 32`):** G1 vs `ripgrep -j 32` on
     `M-01` (100 literals: **146.2 ms vs 293.1 ms**, **2.00×**), `M-02` (1,000 literals: **161.5 ms vs 284.7 ms**, **1.76×**),
     `M-03` (10,000 literals: **231.8 ms vs 732.8 ms**, **3.16×**), `M-04` (1,000 literals `-i`: **175.0 ms vs 1.34 s**, **7.68×**),
     `M-05` (1,000 literals `-w`: **163.7 ms vs 477.4 ms**, **2.92×**), and `M-06` (`$BIG`: **51.9 ms vs 2.71 s**, **52.30×**).

3. **Performance vs ugrep (Out-of-the-Box 12t AND Thread-Matched `-J 32`):**
   - **Overall Geometric Mean:** Across all 61 scenarios, G1 is **4.45× faster** than default `ugrep` (60 Wins / 1 Tie / 0 Losses)
     and **4.51× faster** than thread-matched `ugrep -J 32` (61 Wins / 0 Ties / 0 Losses).
   - **Single Large Files (13.01× geomean vs U0 12t; 11.77× vs U0 `-J 32`):** 16 Wins / 0 Ties / 0 Losses at the default, 16 Wins / 0 Ties / 0 Losses at `-J 32`.
   - **Whole-Tree Traversal (3.04× geomean vs U0 12t; 3.45× vs U0 `-J 32`):** 29 Wins / 0 Ties / 0 Losses at the default, 29 Wins / 0 Ties / 0 Losses at `-J 32`.
   - **Multi-Pattern Dictionary Searches (4.33× geomean vs U0 12t; 3.68× vs U0 `-J 32`):** 6 Wins / 0 Ties / 0 Losses at the default, 6 Wins / 0 Ties / 0 Losses at `-J 32`.
   - **Complex Regexes (2.98× geomean vs U0 12t; 2.19× vs U0 `-J 32`):** 3 Wins / 0 Ties / 0 Losses at the default, 3 Wins / 0 Ties / 0 Losses at `-J 32`.

4. **Zero Startup Overhead:**
   - Single-file micro-benchmark latency (`L-01`, `init/main.c`) measures **1.1 ms raw** (net **0.37 ms** excluding the 0.74 ms `/bin/true` harness floor), and immediate quiet match on the full tree (`T-25b`) finishes in **1.7 ms**.
   - Stock G0 measures 1.2 ms raw (net 0.47 ms), while ripgrep measures 2.9 ms raw (net 2.2 ms) on `L-01` and 4.9 ms on `T-25b`, and ugrep 3.3 ms raw (net 2.5 ms) and 9.4 ms. Worker threads start lazily after synchronous root-file probing,
     ensuring zero latency penalty for command-line interactive scripts and small single-file queries.

5. **Cold Cache Throughput (Default & Thread-Matched):**
   - Under full page-cache eviction (`posix_fadvise` verified via residency check), G1 achieves **1308–1311 MB/s** tree scan throughput (**1.28 s** on `T-01`, **1.28 s** on `T-06`), vs default ripgrep at 836–848 MB/s (1.98 s, **1.55×**) and stock GNU grep at 85–91 MB/s (18.45 s, **14.4×**); default ugrep reaches 828–829 MB/s (2.03 s, **1.58×**). At matched 32 threads on `T-01`, G1 vs `R0 -j 32` at 1.30 s (1.01×) and `U0 -J 32` at 1.31 s (1.02×). At matched 12 threads on `T-01`, `G1 (12t)` takes **1.86 s** vs `R0 (12t)` **1.98 s** (1.06×) and `U0 (12t)` **2.03 s** (1.09×).

6. **100% Determinism and Zero Semantic Regression:**
   - **Gate A (100% Pass):** In all 61 benchmark scenarios, G1's output matches stock G0 byte-for-byte on `stdout`, `stderr`, and exit codes
     (whereas `ripgrep` prints files in non-deterministic thread-completion order unless `--sort=path` is passed).
   - **Gate D (100% Pass):** Output across 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, and 72 threads produces identical SHA-256 hashes.
   - **Synthetic Conformance (266/266 Pass) & Automake Suite**
     **(166 Pass, 8 Skip, 2 XFail, 0 Fail):** All edge-case
     regressions, context overlap rules, max-count limits, and
     memory limits pass.

---

## 2. System & Binary Provenance

### Hardware & Host Environment
- **Processor**: Intel(R) Xeon(R) Gold 6154 CPU @ 3.00GHz
  - Total Logical Cores: 72 CPUs (2 sockets × 18 physical cores × 2 SMT threads)
  - NUMA Topology: 2 NUMA nodes (NUMA node0 CPU(s): 0-17,36-53; NUMA node1 CPU(s): 18-35,54-71)
  - L3 Cache: 49.5 MiB (2 instances)
- **Memory**: 188 GiB RAM (196,630,320 kB)
- **Operating System & Kernel**: Linux 7.3.3-x86_64
- **Memory Subsystem**: Transparent Huge Pages (THP) set to `[always] madvise never`
- **Storage**: `SAMSUNG MZVLB1T0HALR-000L7 nvme 0` formatted with `ext4`
- **CPU Isolation**: All 72 logical CPUs active (`taskset -c 0-71`), isolated tool config `HOME` (no user `.ripgreprc`/`.ugrep`/`.gitconfig`)

### Corpus Provenance
- **Linux Kernel Working Tree (`$K`)**:
  - Git Tag: `v7.4-rc6-40-g07aa4b02beee`
  - File Count: 97,399 tracked source files (zero untracked/ignored)
  - Working Tree Size: 1,678.8 MB (1.68 GB)
  - Mean File Size: 16.8 KB (58 files ≥ 2 MiB, largest `asic_reg/*_sh_mask.h` at 24.0 MB)
  - `.git` Directory: 6.5 GB packfiles (excluded via `--exclude-dir=.git` except in scenario U-02)
- **Single Huge File (`$BIG`)**:
  - Path: `linux-all.c` (concatenation of all tracked kernel `.c` and `.h` files)
  - File Size: 1,485,943,421 bytes (~1.49 GB)
- **Real Moderate Header (`big-24M.h`)**:
  - Size: 24,009,174 bytes (24.0 MB, AMD ASIC register definitions)
- **Path Manifest (`files.z`)**:
  - Size: 3,939,234 bytes (3.9 MB NUL-delimited list of all 97,399 kernel relative paths)

### Binary Specifications & SHA-256 Hashes

| Tool Identifier | Binary Name & Role | Version | Compiler Flags / Build Details | Default Threads | Binary SHA-256 Checksum |
| :--- | :--- | :---: | :--- | :---: | :--- |
| **`G0`** | Upstream Stock Baseline GNU grep | `3.12.41` | Clang 21.1.8 + LLD `-O3 -march=native -flto=thin -fno-plt -fomit-frame-pointer -falign-functions=32`, PCRE2 10.48 (identical to G1) | 1 | `80fed0053ca3381e61ca1025e443dd4557b77a1919bca0bab5bc430d9dd3bd27` |
| **`G1`** | Parallel Multi-Threaded GNU grep | `3.12` (`v1.0`) | Clang 21.1.8 + LLD `-pthread -O3 -march=native -flto=thin -fno-plt -fomit-frame-pointer -falign-functions=32`, AVX2 kernels, PCRE2 10.48 | 32 (31 workers + active main) | `8ac95c1186c3c82b914d6a8737b10a4a2c8f2bd5cf3d10a8d73b597c8bfbc319` |
| **`R0`** | Stock Ripgrep | `16.0.0` | rustc 1.97.1 `RUSTFLAGS='-C target-cpu=native' cargo build --release --features pcre2` (LTO, compile+runtime AVX2, PCRE2 10.45 JIT) | 13 (12 workers + main; also tested with `-j 32`) | `784d59585943db51fe7bdf17a2fcd5d661dd5252b0cce9251387c30bed067cf0` |
| **`U0`** | Stock ugrep | `7.8.5` | GCC 15.2 `-O3 -march=native -flto=auto -fno-plt -fomit-frame-pointer`, AVX-512BW + AVX2, PCRE2 10.48 JIT | 13 (12 workers + main; also tested with `-J 32`) | `a7a6567d6ff904c28f76bc1f5ebca9d0b7758f9bce3e6b840e574ed180ebf7f4` |

---

## 3. Complete Linux Kernel-Tree Benchmark Master Matrix (Default & Thread-Matched)

All 61 warm-cache scenarios evaluated under `LC_ALL=en_US.UTF-8`. Each scenario was executed for 2 unmeasured warm-up
rounds followed by 5 measured rounds in interleaved rotating order (Category L latency scenarios executed for 30–100 measured rounds; Category P for 3).
Both `R0 (12t)` (ripgrep's out-of-the-box 12-thread cap) and `R0 (-j 32)` (thread-matched to `G1`'s 32 worker threads) are reported side by side.

| Scenario | Description | G0 (1t) | G1 (32t) | R0 (12t) | R0 (-j 32) | G1 vs G0 | G1 vs R0 (12t) | G1 vs R0 (32t) | G1 CPU | R0 (12t) CPU | R0 (32t) CPU | G1 RSS | R0 RSS | Gate A | Gate B |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: | :---: |
| `B-01` | rare literal ($BIG) | 700.5 ms | 30.5 ms | 342.4 ms | 228.6 ms | **22.99×** | **11.24×** | **7.50×** | 0.75 | 0.32 | 0.23 | 1414M | 1423M | **PASS** | PASS |
| `B-02` | count dense ($BIG) | 760.8 ms | 33.0 ms | 367.7 ms | 246.9 ms | **23.05×** | **11.14×** | **7.48×** | 0.83 | 0.36 | 0.25 | 1413M | 1423M | **PASS** | PASS |
| `B-03` | moderate, line numbers ($BIG) | 1.10 s | 34.7 ms | 475.3 ms | 340.1 ms | **31.69×** | **13.68×** | **9.79×** | 0.81 | 0.48 | 0.34 | 1414M | 1423M | **PASS** | PASS |
| `B-04` | DFA regex ($BIG) | 571.4 ms | 30.3 ms | 340.3 ms | 233.8 ms | **18.85×** | **11.23×** | **7.71×** | 0.81 | 0.34 | 0.24 | 1414M | 1423M | **PASS** | PASS |
| `B-05` | case-insensitive dense ($BIG) | 2.41 s | 39.9 ms | 559.3 ms | 425.3 ms | **60.36×** | **14.02×** | **10.66×** | 0.84 | 0.56 | 0.42 | 1414M | 1423M | **PASS** | PASS |
| `B-06` | word match ($BIG) | 486.6 ms | 40.3 ms | 360.3 ms | 232.3 ms | **12.07×** | **8.94×** | **5.76×** | 0.99 | 0.36 | 0.23 | 1413M | 1423M | **PASS** | PASS |
| `B-07` | literal-free regex ($BIG) | 817.4 ms | 39.6 ms | 1.68 s | 1.58 s | **20.65×** | **42.35×** | **39.91×** | 0.99 | 1.67 | 1.59 | 1414M | 1423M | **PASS** | PASS |
| `B-08` | PCRE2 lookaround ($BIG) | 25.29 s | 130.3 ms | 25.60 s | 25.47 s | **194.17×** | **196.52×** | **195.50×** | 1.73 | 25.58 | 25.46 | 1480M | 1426M | **PASS** | PASS |
| `B-09` | context ($BIG) | 1.09 s | 31.5 ms | 414.0 ms | 401.7 ms | **34.59×** | **13.15×** | **12.76×** | 0.71 | 0.42 | 0.40 | 1414M | 1423M | **PASS** | PASS |
| `B-10` | only-matching ($BIG) | 910.9 ms | 47.4 ms | 335.3 ms | 245.4 ms | **19.20×** | **7.07×** | **5.17×** | 0.96 | 0.34 | 0.25 | 1414M | 1423M | **PASS** | PASS |
| `B-11` | inverted count ($BIG) | 1.09 s | 30.2 ms | 1.49 s | 1.40 s | **35.99×** | **49.29×** | **46.43×** | 0.72 | 1.49 | 1.40 | 1413M | 1423M | **PASS** | PASS |
| `B-12` | stdin redirect (< $BIG) | 703.1 ms | 33.5 ms | 376.3 ms | 331.1 ms | **20.97×** | **11.22×** | **9.88×** | 0.80 | 0.37 | 0.33 | 1414M | 35M | **PASS** | PASS |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.14 s | 695.1 ms | 888.1 ms | 872.1 ms | **1.64×** | **1.28×** | **1.25×** | 0.87 | 0.55 | 0.57 | 35M | 35M | **PASS** | PASS |
| `B-14` | real 24 MB header (big-24M.h) | 41.6 ms | 13.1 ms | 39.1 ms | 39.7 ms | **3.17×** | **2.98×** | **3.02×** | 0.05 | 0.04 | 0.04 | 38M | 35M | **PASS** | PASS |
| `B-15` | max-count 1, midpoint ($BIG) | 568.0 ms | 17.6 ms | 279.0 ms | 192.8 ms | **32.24×** | **15.84×** | **10.94×** | 0.41 | 0.28 | 0.19 | 35M | 715M | **PASS** | PASS |
| `B-16` | max-count 1, no match ($BIG) | 986.8 ms | 29.2 ms | 319.9 ms | 218.7 ms | **33.78×** | **10.95×** | **7.49×** | 0.77 | 0.32 | 0.22 | 35M | 1424M | **PASS** | PASS |
| `L-00` | harness floor (/bin/true) | 0.74 ms | 0.74 ms | 0.74 ms | 0.80 ms | **1.00×** | **1.00×** | **1.08×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `L-01` | one small file (init/main.c) | 1.2 ms | 1.1 ms | 2.9 ms | 2.9 ms | **1.09×** | **2.64×** | **2.60×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `L-02` | tiny tree (kernel/sched) | 5.3 ms | 3.3 ms | 5.9 ms | 8.1 ms | **1.62×** | **1.81×** | **2.49×** | 0.01 | 0.01 | 0.02 | 35M | 35M | **PASS** | PASS |
| `L-03` | quiet first match in big file | 1.1 ms | 1.2 ms | 2.8 ms | 2.9 ms | **0.92×** | **2.30×** | **2.31×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `M-01` | 100 literals, tree | 15.13 s | 146.2 ms | 489.1 ms | 293.1 ms | **103.45×** | **3.34×** | **2.00×** | 4.07 | 5.72 | 8.33 | 35M | 35M | **PASS** | PASS |
| `M-02` | 1,000 literals, tree | 17.56 s | 161.5 ms | 553.9 ms | 284.7 ms | **108.73×** | **3.43×** | **1.76×** | 4.40 | 6.33 | 7.91 | 35M | 69M | **PASS** | PASS |
| `M-03` | 10,000 literals, tree | 20.57 s | 231.8 ms | 1.19 s | 732.8 ms | **88.73×** | **5.11×** | **3.16×** | 5.34 | 13.65 | 19.71 | 60M | 35M | **PASS** | PASS |
| `M-04` | 1,000 literals, -i | 79.60 s | 175.0 ms | 1.34 s | 1.34 s | **454.83×** | **7.64×** | **7.68×** | 4.93 | 15.62 | 36.07 | 35M | 146M | **PASS** | PASS |
| `M-05` | 1,000 literals, -w | 17.61 s | 163.7 ms | 859.2 ms | 477.4 ms | **107.56×** | **5.25×** | **2.92×** | 4.47 | 10.06 | 13.49 | 35M | 74M | **PASS** | PASS |
| `M-06` | 1,000 literals, $BIG | 13.02 s | 51.9 ms | 2.81 s | 2.71 s | **251.08×** | **54.11×** | **52.30×** | 0.94 | 2.81 | 2.71 | 1420M | 1436M | **PASS** | PASS |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 326.4 ms | 855.1 ms | 539.1 ms | **137.11×** | **2.62×** | **1.65×** | 9.96 | 10.19 | 16.21 | 40M | 40M | **PASS** | PASS |
| `P-02` | 1,000-way regex alternation | 13.57 s | 171.7 ms | 1.02 s | 789.5 ms | **79.03×** | **5.93×** | **4.60×** | 4.35 | 11.84 | 23.91 | 40M | 140M | **PASS** | PASS |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 138.2 ms | 259.9 ms | 149.6 ms | **20.27×** | **1.88×** | **1.08×** | 3.81 | 3.08 | 4.39 | 40M | 40M | **PASS** | PASS |
| `T-01` | zero-match literal | 2.78 s | 131.7 ms | 255.9 ms | 147.9 ms | **21.10×** | **1.94×** | **1.12×** | 3.58 | 3.00 | 4.88 | 35M | 35M | **PASS** | PASS |
| `T-02` | rare literal | 2.99 s | 133.9 ms | 242.0 ms | 146.8 ms | **22.34×** | **1.81×** | **1.10×** | 3.58 | 2.88 | 4.40 | 35M | 35M | **PASS** | PASS |
| `T-03` | moderate literal, line numbers | 3.46 s | 137.4 ms | 265.0 ms | 149.3 ms | **25.17×** | **1.93×** | **1.09×** | 3.66 | 3.02 | 4.41 | 35M | 35M | **PASS** | PASS |
| `T-04` | dense literal, line numbers | 3.64 s | 139.9 ms | 289.5 ms | 281.3 ms | **25.99×** | **2.07×** | **2.01×** | 3.69 | 3.23 | 4.09 | 35M | 35M | **PASS** | PASS |
| `T-05` | very dense literal | 3.75 s | 154.1 ms | 431.5 ms | 479.3 ms | **24.36×** | **2.80×** | **3.11×** | 4.18 | 3.73 | 4.19 | 38M | 35M | **PASS** | PASS |
| `T-06` | files-with-matches | 2.89 s | 128.1 ms | 265.5 ms | 158.0 ms | **22.59×** | **2.07×** | **1.23×** | 3.44 | 3.10 | 5.26 | 99M | 35M | **PASS** | PASS |
| `T-07` | files-without-match | 2.51 s | 126.3 ms | 295.4 ms | 200.3 ms | **19.89×** | **2.34×** | **1.59×** | 3.39 | 3.51 | 6.51 | 87M | 35M | **PASS** | SOFT_DIFF |
| `T-08` | count per file | 2.79 s | 131.7 ms | 616.7 ms | 732.0 ms | **21.16×** | **4.68×** | **5.56×** | 3.53 | 6.72 | 7.84 | 35M | 35M | **PASS** | PASS |
| `T-09` | case-insensitive literal | 4.57 s | 145.2 ms | 409.3 ms | 463.6 ms | **31.47×** | **2.82×** | **3.19×** | 3.87 | 3.82 | 4.32 | 35M | 35M | **PASS** | KNOWN-SEMANTIC |
| `T-10` | word match | 3.20 s | 139.3 ms | 269.0 ms | 148.5 ms | **22.96×** | **1.93×** | **1.07×** | 4.66 | 3.14 | 4.40 | 35M | 35M | **PASS** | PASS |
| `T-11` | DFA regex with must-literal | 2.85 s | 135.2 ms | 251.6 ms | 146.6 ms | **21.08×** | **1.86×** | **1.08×** | 3.60 | 2.97 | 4.38 | 35M | 35M | **PASS** | PASS |
| `T-12` | anchored dense regex | 3.78 s | 148.3 ms | 323.7 ms | 352.1 ms | **25.47×** | **2.18×** | **2.37×** | 4.10 | 3.40 | 4.04 | 35M | 35M | **PASS** | PASS |
| `T-13` | literal alternation + word boundary | 2.95 s | 140.6 ms | 270.8 ms | 153.9 ms | **21.00×** | **1.93×** | **1.09×** | 3.83 | 3.15 | 4.52 | 35M | 35M | **PASS** | PASS |
| `T-14` | optional group + alternation | 2.93 s | 140.3 ms | 262.5 ms | 151.7 ms | **20.89×** | **1.87×** | **1.08×** | 3.78 | 3.06 | 4.50 | 35M | 35M | **PASS** | PASS |
| `T-15` | literal-free regex | 3.20 s | 160.1 ms | 293.1 ms | 162.0 ms | **19.97×** | **1.83×** | **1.01×** | 4.48 | 3.44 | 4.79 | 35M | 35M | **PASS** | PASS |
| `T-16` | PCRE2 lookaround, dense | 30.93 s | 183.5 ms | 2.76 s | 1.75 s | **168.57×** | **15.04×** | **9.53×** | 5.38 | 32.12 | 47.83 | 72M | 35M | **PASS** | PASS |
| `T-17` | PCRE2 rare with literal | 4.51 s | 140.5 ms | 441.0 ms | 267.6 ms | **32.10×** | **3.14×** | **1.90×** | 3.68 | 5.22 | 8.18 | 72M | 35M | **PASS** | PASS |
| `T-18` | only-matching | 3.23 s | 158.2 ms | 264.4 ms | 150.1 ms | **20.41×** | **1.67×** | **0.95×** | 4.27 | 3.08 | 4.39 | 35M | 35M | **PASS** | PASS |
| `T-19` | context, rare | 3.45 s | 133.8 ms | 280.5 ms | 150.9 ms | **25.76×** | **2.10×** | **1.13×** | 4.01 | 3.23 | 4.51 | 35M | 35M | **PASS** | PASS |
| `T-20` | context, moderate | 3.47 s | 142.5 ms | 280.2 ms | 151.7 ms | **24.38×** | **1.97×** | **1.06×** | 3.89 | 3.25 | 4.46 | 35M | 35M | **PASS** | PASS |
| `T-21` | inverted count | 3.51 s | 139.7 ms | 674.5 ms | 750.1 ms | **25.15×** | **4.83×** | **5.37×** | 3.80 | 7.71 | 9.95 | 35M | 35M | **PASS** | SOFT_DIFF |
| `T-22` | glob include | 1.67 s | 74.7 ms | 123.4 ms | 67.6 ms | **22.38×** | **1.65×** | **0.90×** | 1.54 | 1.41 | 1.87 | 35M | 35M | **PASS** | PASS |
| `T-23` | glob + sub-scope | 91.8 ms | 8.9 ms | 16.7 ms | 16.8 ms | **10.28×** | **1.87×** | **1.88×** | 0.14 | 0.12 | 0.15 | 35M | 35M | **PASS** | PASS |
| `T-24` | max-count per file | 2.87 s | 138.3 ms | 258.2 ms | 146.6 ms | **20.71×** | **1.87×** | **1.06×** | 3.78 | 3.05 | 4.32 | 35M | 35M | **PASS** | PASS |
| `T-25a` | quiet, no match | 2.76 s | 149.4 ms | 264.2 ms | 148.3 ms | **18.47×** | **1.77×** | **0.99×** | 4.53 | 3.17 | 4.42 | 99M | 35M | **PASS** | PASS |
| `T-25b` | quiet, immediate match | 1.8 ms | 1.7 ms | 4.9 ms | 6.3 ms | **1.04×** | **2.92×** | **3.74×** | 0.00 | 0.01 | 0.01 | 35M | 35M | **PASS** | PASS |
| `T-26` | byte offsets | 3.44 s | 138.6 ms | 264.6 ms | 148.1 ms | **24.85×** | **1.91×** | **1.07×** | 3.72 | 3.09 | 4.40 | 35M | 35M | **PASS** | PASS |
| `T-27` | sub-scope drivers/ | 1.68 s | 65.3 ms | 125.4 ms | 71.1 ms | **25.69×** | **1.92×** | **1.09×** | 1.73 | 1.42 | 1.94 | 40M | 40M | **PASS** | PASS |
| `T-28` | sub-scope kernel mm fs | 136.8 ms | 9.3 ms | 16.4 ms | 14.0 ms | **14.69×** | **1.77×** | **1.50×** | 0.14 | 0.12 | 0.16 | 40M | 40M | **PASS** | PASS |
| `U-01` | out-of-the-box UX | 3.43 s | 138.3 ms | 293.6 ms | 162.2 ms | **24.82×** | **2.12×** | **1.17×** | 3.76 | 3.37 | 4.69 | 40M | 40M | **PASS** | PASS |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 178.0 ms | 288.2 ms* | 163.9 ms | **24.77×** | **1.62×** | **0.92×** | 4.44 | 3.36 | 4.75 | 856M | 40M | **PASS** | N/A |
| `X-01` | git ls-files \\| xargs | 3.29 s | 269.6 ms | 861.0 ms | 813.0 ms | **12.22×** | **3.19×** | **3.02×** | 4.26 | 4.08 | 6.54 | 40M | 40M | **PASS** | PASS |

> **Equivalence Verification:**
> - Gate A (`PASS`): Byte-for-byte exact equality with upstream stock `G0` on `stdout`, normalized `stderr`, and exit code.
> - Gate B (`PASS`): Cross-tool equivalent sorted line set against `R0` and `U0` (differences are listed in section 9).

### 3.1 Master Matrix vs ugrep (Default & Thread-Matched)

The same 61 scenarios with `ugrep` at its default (12 worker threads) and at `-J 32`. Tree scans pass `--hidden`, because `ugrep` skips dotfiles by default while `grep -r` searches them.

| Scenario | Description | G0 (1t) | G1 (32t) | U0 (12t) | U0 (-J 32) | G1 vs G0 | G1 vs U0 (12t) | G1 vs U0 (32t) | G1 CPU | U0 (12t) CPU | U0 (32t) CPU | G1 RSS | U0 RSS | Gate A | Gate B |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: | :---: |
| `B-01` | rare literal ($BIG) | 700.5 ms | 30.5 ms | 443.3 ms | 398.8 ms | **22.99×** | **14.55×** | **13.09×** | 0.75 | 0.43 | 0.40 | 1414M | 34M | **PASS** | PASS |
| `B-02` | count dense ($BIG) | 760.8 ms | 33.0 ms | 366.6 ms | 310.6 ms | **23.05×** | **11.11×** | **9.41×** | 0.83 | 0.36 | 0.31 | 1413M | 34M | **PASS** | PASS |
| `B-03` | moderate, line numbers ($BIG) | 1.10 s | 34.7 ms | 515.9 ms | 459.1 ms | **31.69×** | **14.85×** | **13.21×** | 0.81 | 0.51 | 0.46 | 1414M | 34M | **PASS** | PASS |
| `B-04` | DFA regex ($BIG) | 571.4 ms | 30.3 ms | 575.1 ms | 521.9 ms | **18.85×** | **18.97×** | **17.22×** | 0.81 | 0.57 | 0.52 | 1414M | 34M | **PASS** | PASS |
| `B-05` | case-insensitive dense ($BIG) | 2.41 s | 39.9 ms | 423.6 ms | 370.2 ms | **60.36×** | **10.62×** | **9.28×** | 0.84 | 0.41 | 0.37 | 1414M | 34M | **PASS** | PASS |
| `B-06` | word match ($BIG) | 486.6 ms | 40.3 ms | 363.4 ms | 302.9 ms | **12.07×** | **9.02×** | **7.51×** | 0.99 | 0.36 | 0.30 | 1413M | 34M | **PASS** | PASS |
| `B-07` | literal-free regex ($BIG) | 817.4 ms | 39.6 ms | 356.1 ms | 304.9 ms | **20.65×** | **9.00×** | **7.70×** | 0.99 | 0.36 | 0.31 | 1414M | 34M | **PASS** | PASS |
| `B-08` | PCRE2 lookaround ($BIG) | 25.29 s | 130.3 ms | 26.08 s | 26.01 s | **194.17×** | **200.25×** | **199.65×** | 1.73 | 26.10 | 26.01 | 1480M | 35M | **PASS** | PASS |
| `B-09` | context ($BIG) | 1.09 s | 31.5 ms | 451.6 ms | 414.6 ms | **34.59×** | **14.35×** | **13.17×** | 0.71 | 0.44 | 0.42 | 1414M | 35M | **PASS** | PASS |
| `B-10` | only-matching ($BIG) | 910.9 ms | 47.4 ms | 366.4 ms | 313.7 ms | **19.20×** | **7.72×** | **6.61×** | 0.96 | 0.36 | 0.31 | 1414M | 35M | **PASS** | PASS |
| `B-11` | inverted count ($BIG) | 1.09 s | 30.2 ms | 1.20 s | 1.16 s | **35.99×** | **39.57×** | **38.36×** | 0.72 | 1.19 | 1.18 | 1413M | 35M | **PASS** | PASS |
| `B-12` | stdin redirect (< $BIG) | 703.1 ms | 33.5 ms | 451.7 ms | 393.6 ms | **20.97×** | **13.47×** | **11.74×** | 0.80 | 0.45 | 0.41 | 1414M | 35M | **PASS** | PASS |
| `B-13` | FIFO pipe (cat $BIG \\|) | 1.14 s | 695.1 ms | 888.1 ms | 872.1 ms | **1.64×** | **1.28×** | **1.25×** | 0.87 | 0.65 | 0.69 | 35M | 35M | **PASS** | PASS |
| `B-14` | real 24 MB header (big-24M.h) | 41.6 ms | 13.1 ms | 36.2 ms | 37.1 ms | **3.17×** | **2.76×** | **2.82×** | 0.05 | 0.04 | 0.04 | 38M | 35M | **PASS** | PASS |
| `B-15` | max-count 1, midpoint ($BIG) | 568.0 ms | 17.6 ms | 452.6 ms | 399.4 ms | **32.24×** | **25.69×** | **22.67×** | 0.41 | 0.45 | 0.41 | 35M | 35M | **PASS** | PASS |
| `B-16` | max-count 1, no match ($BIG) | 986.8 ms | 29.2 ms | 468.6 ms | 417.6 ms | **33.78×** | **16.04×** | **14.29×** | 0.77 | 0.47 | 0.42 | 35M | 35M | **PASS** | PASS |
| `L-00` | harness floor (/bin/true) | 0.74 ms | 0.74 ms | 0.74 ms | 0.76 ms | **1.00×** | **1.00×** | **1.02×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `L-01` | one small file (init/main.c) | 1.2 ms | 1.1 ms | 3.3 ms | 3.2 ms | **1.09×** | **2.95×** | **2.86×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `L-02` | tiny tree (kernel/sched) | 5.3 ms | 3.3 ms | 5.9 ms | 7.4 ms | **1.62×** | **1.81×** | **2.27×** | 0.01 | 0.01 | 0.03 | 35M | 35M | **PASS** | PASS |
| `L-03` | quiet first match in big file | 1.1 ms | 1.2 ms | 3.2 ms | 3.1 ms | **0.92×** | **2.59×** | **2.48×** | 0.00 | 0.00 | 0.00 | 35M | 35M | **PASS** | PASS |
| `M-01` | 100 literals, tree | 15.13 s | 146.2 ms | 448.4 ms | 409.7 ms | **103.45×** | **3.07×** | **2.80×** | 4.07 | 5.54 | 6.79 | 35M | 35M | **PASS** | PASS |
| `M-02` | 1,000 literals, tree | 17.56 s | 161.5 ms | 447.4 ms | 410.6 ms | **108.73×** | **2.77×** | **2.54×** | 4.40 | 5.43 | 6.79 | 35M | 35M | **PASS** | PASS |
| `M-03` | 10,000 literals, tree | 20.57 s | 231.8 ms | 651.5 ms | 479.5 ms | **88.73×** | **2.81×** | **2.07×** | 5.34 | 7.00 | 7.76 | 60M | 51M | **PASS** | PASS |
| `M-04` | 1,000 literals, -i | 79.60 s | 175.0 ms | 568.9 ms | 384.0 ms | **454.83×** | **3.25×** | **2.19×** | 4.93 | 6.86 | 8.18 | 35M | 35M | **PASS** | PASS |
| `M-05` | 1,000 literals, -w | 17.61 s | 163.7 ms | 447.4 ms | 419.9 ms | **107.56×** | **2.73×** | **2.57×** | 4.47 | 5.43 | 6.75 | 35M | 35M | **PASS** | PASS |
| `M-06` | 1,000 literals, $BIG | 13.02 s | 51.9 ms | 1.61 s | 1.56 s | **251.08×** | **31.10×** | **30.12×** | 0.94 | 1.61 | 1.56 | 1420M | 35M | **PASS** | PASS |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 326.4 ms | 1.05 s | 442.3 ms | **137.11×** | **3.22×** | **1.35×** | 9.96 | 12.77 | 13.46 | 40M | 40M | **PASS** | PASS |
| `P-02` | 1,000-way regex alternation | 13.57 s | 171.7 ms | 447.0 ms | 423.1 ms | **79.03×** | **2.60×** | **2.46×** | 4.35 | 5.35 | 6.74 | 40M | 40M | **PASS** | PASS |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 138.2 ms | 434.5 ms | 437.2 ms | **20.27×** | **3.14×** | **3.16×** | 3.81 | 4.85 | 6.26 | 40M | 40M | **PASS** | PASS |
| `T-01` | zero-match literal | 2.78 s | 131.7 ms | 353.8 ms | 449.6 ms | **21.10×** | **2.69×** | **3.41×** | 3.58 | 4.41 | 6.06 | 35M | 35M | **PASS** | PASS |
| `T-02` | rare literal | 2.99 s | 133.9 ms | 360.4 ms | 440.0 ms | **22.34×** | **2.69×** | **3.29×** | 3.58 | 4.51 | 5.99 | 35M | 35M | **PASS** | PASS |
| `T-03` | moderate literal, line numbers | 3.46 s | 137.4 ms | 365.9 ms | 437.5 ms | **25.17×** | **2.66×** | **3.18×** | 3.66 | 4.56 | 5.95 | 35M | 35M | **PASS** | PASS |
| `T-04` | dense literal, line numbers | 3.64 s | 139.9 ms | 431.5 ms | 420.9 ms | **25.99×** | **3.08×** | **3.01×** | 3.69 | 4.76 | 5.50 | 35M | 35M | **PASS** | PASS |
| `T-05` | very dense literal | 3.75 s | 154.1 ms | 632.2 ms | 713.2 ms | **24.36×** | **4.10×** | **4.63×** | 4.18 | 5.20 | 5.74 | 38M | 35M | **PASS** | PASS |
| `T-06` | files-with-matches | 2.89 s | 128.1 ms | 340.5 ms | 444.0 ms | **22.59×** | **2.66×** | **3.47×** | 3.44 | 4.25 | 5.89 | 99M | 35M | **PASS** | PASS |
| `T-07` | files-without-match | 2.51 s | 126.3 ms | 347.1 ms | 389.2 ms | **19.89×** | **2.75×** | **3.08×** | 3.39 | 4.15 | 5.39 | 87M | 35M | **PASS** | PASS |
| `T-08` | count per file | 2.79 s | 131.7 ms | 770.7 ms | 878.9 ms | **21.16×** | **5.85×** | **6.67×** | 3.53 | 5.25 | 5.53 | 35M | 35M | **PASS** | PASS |
| `T-09` | case-insensitive literal | 4.57 s | 145.2 ms | 508.9 ms | 598.0 ms | **31.47×** | **3.50×** | **4.12×** | 3.87 | 4.62 | 5.38 | 35M | 35M | **PASS** | KNOWN-SEMANTIC |
| `T-10` | word match | 3.20 s | 139.3 ms | 362.2 ms | 441.5 ms | **22.96×** | **2.60×** | **3.17×** | 4.66 | 4.46 | 5.92 | 35M | 35M | **PASS** | PASS |
| `T-11` | DFA regex with must-literal | 2.85 s | 135.2 ms | 343.4 ms | 440.8 ms | **21.08×** | **2.54×** | **3.26×** | 3.60 | 4.28 | 5.62 | 35M | 35M | **PASS** | PASS |
| `T-12` | anchored dense regex | 3.78 s | 148.3 ms | 434.6 ms | 457.9 ms | **25.47×** | **2.93×** | **3.09×** | 4.10 | 4.47 | 5.07 | 35M | 35M | **PASS** | PASS |
| `T-13` | literal alternation + word boundary | 2.95 s | 140.6 ms | 330.7 ms | 445.4 ms | **21.00×** | **2.35×** | **3.17×** | 3.83 | 4.12 | 5.61 | 35M | 35M | **PASS** | PASS |
| `T-14` | optional group + alternation | 2.93 s | 140.3 ms | 357.2 ms | 441.8 ms | **20.89×** | **2.55×** | **3.15×** | 3.78 | 4.48 | 5.93 | 35M | 35M | **PASS** | PASS |
| `T-15` | literal-free regex | 3.20 s | 160.1 ms | 324.9 ms | 446.5 ms | **19.97×** | **2.03×** | **2.79×** | 4.48 | 4.06 | 5.57 | 35M | 35M | **PASS** | PASS |
| `T-16` | PCRE2 lookaround, dense | 30.93 s | 183.5 ms | 2.95 s | 1.16 s | **168.57×** | **16.09×** | **6.31×** | 5.38 | 35.42 | 35.98 | 72M | 35M | **PASS** | PASS |
| `T-17` | PCRE2 rare with literal | 4.51 s | 140.5 ms | 339.2 ms | 438.3 ms | **32.10×** | **2.42×** | **3.12×** | 3.68 | 4.20 | 5.60 | 72M | 35M | **PASS** | PASS |
| `T-18` | only-matching | 3.23 s | 158.2 ms | 360.4 ms | 433.1 ms | **20.41×** | **2.28×** | **2.74×** | 4.27 | 4.47 | 5.91 | 35M | 35M | **PASS** | PASS |
| `T-19` | context, rare | 3.45 s | 133.8 ms | 364.6 ms | 444.5 ms | **25.76×** | **2.73×** | **3.32×** | 4.01 | 4.55 | 6.06 | 35M | 35M | **PASS** | KNOWN-SEMANTIC |
| `T-20` | context, moderate | 3.47 s | 142.5 ms | 378.7 ms | 430.2 ms | **24.38×** | **2.66×** | **3.02×** | 3.89 | 4.71 | 6.21 | 35M | 35M | **PASS** | KNOWN-SEMANTIC |
| `T-21` | inverted count | 3.51 s | 139.7 ms | 769.9 ms | 879.1 ms | **25.15×** | **5.51×** | **6.29×** | 3.80 | 6.11 | 6.57 | 35M | 35M | **PASS** | SOFT_DIFF |
| `T-22` | glob include | 1.67 s | 74.7 ms | 247.5 ms | 286.2 ms | **22.38×** | **3.31×** | **3.83×** | 1.54 | 2.05 | 2.68 | 35M | 35M | **PASS** | PASS |
| `T-23` | glob + sub-scope | 91.8 ms | 8.9 ms | 20.4 ms | 20.2 ms | **10.28×** | **2.28×** | **2.26×** | 0.14 | 0.16 | 0.23 | 35M | 35M | **PASS** | PASS |
| `T-24` | max-count per file | 2.87 s | 138.3 ms | 351.3 ms | 449.4 ms | **20.71×** | **2.54×** | **3.25×** | 3.78 | 4.37 | 5.89 | 35M | 35M | **PASS** | PASS |
| `T-25a` | quiet, no match | 2.76 s | 149.4 ms | 340.9 ms | 447.3 ms | **18.47×** | **2.28×** | **2.99×** | 4.53 | 4.36 | 6.02 | 99M | 35M | **PASS** | PASS |
| `T-25b` | quiet, immediate match | 1.8 ms | 1.7 ms | 9.4 ms | 8.5 ms | **1.04×** | **5.55×** | **5.03×** | 0.00 | 0.03 | 0.03 | 35M | 35M | **PASS** | PASS |
| `T-26` | byte offsets | 3.44 s | 138.6 ms | 365.0 ms | 441.7 ms | **24.85×** | **2.63×** | **3.19×** | 3.72 | 4.53 | 5.93 | 35M | 35M | **PASS** | KNOWN-SEMANTIC |
| `T-27` | sub-scope drivers/ | 1.68 s | 65.3 ms | 167.1 ms | 181.2 ms | **25.69×** | **2.56×** | **2.77×** | 1.73 | 2.08 | 2.65 | 40M | 40M | **PASS** | PASS |
| `T-28` | sub-scope kernel mm fs | 136.8 ms | 9.3 ms | 19.7 ms | 21.9 ms | **14.69×** | **2.12×** | **2.35×** | 0.14 | 0.16 | 0.25 | 40M | 40M | **PASS** | PASS |
| `U-01` | out-of-the-box UX | 3.43 s | 138.3 ms | 361.6 ms | 438.3 ms | **24.82×** | **2.61×** | **3.17×** | 3.76 | 4.50 | 6.02 | 40M | 40M | **PASS** | PASS |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 178.0 ms | 361.8 ms* | 442.4 ms | **24.77×** | **2.03×** | **2.49×** | 4.44 | 4.69 | 6.04 | 856M | 40M | **PASS** | N/A |
| `X-01` | git ls-files \\| xargs | 3.29 s | 269.6 ms | 1.06 s | 1.15 s | **12.22×** | **3.95×** | **4.28×** | 4.26 | 5.96 | 8.73 | 40M | 40M | **PASS** | PASS |

---

## 4. Category Deep-Dives & Architectural Analysis

### Category T: Whole-Tree Traversal (29 Scenarios, 97,399 Files, 1.68 GB)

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

#### Architectural Analysis (Category T):
- **High-Density Output Performance:** On high-volume match scenarios (`T-04` dense line numbers: **139.9 ms vs 289.5 ms / 281.3 ms**, **2.07× / 2.01×**; `T-05` very dense: **154.1 ms vs 431.5 ms / 479.3 ms**, **2.80× / 3.11×**), G1 formats output into per-thread buffers and an in-order Sequence Reorder Buffer (ROB) writes each file's complete output at once, keeping `T-04` close to the zero-match `T-01` scan (`139.9 ms` vs `131.7 ms`).
- **Count Queries:** In count-per-file queries (`T-08` count: **131.7 ms vs 616.7 ms / 732.0 ms**, **4.68× / 5.56×**; `T-21` inverted count: **139.7 ms vs 674.5 ms / 750.1 ms**, **4.83× / 5.37×**), G1 performs line-counting using optimized AVX2 SIMD `nlscan` kernels while skipping all text output serialization.
- **Case-Insensitive & PCRE2 Tree Scans:** On `T-09` (`-ri copyright`), G1 achieves **145.2 ms vs 409.3 ms / 463.6 ms** (**2.82× / 3.19×** vs ripgrep). On `T-16` (`-rP` lookaround), G1's required-literal pre-filter (`struct`) passes only about 6.5% of the kernel's C source lines to PCRE2 JIT, finishing in **183.5 ms vs 2.76 s / 1.75 s** (**15.04× / 9.53×** vs ripgrep and **168.57×** vs stock G0).
- **vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **3.04× / 3.45×** (29 Wins / 0 Ties / 0 Losses at the default; 29 Wins / 0 Ties / 0 Losses at `-J 32`). Largest gap: `T-16` PCRE2 lookaround, dense (**183.5 ms vs 2.95 s**, **16.09×**); smallest: `T-15` literal-free regex (**160.1 ms vs 324.9 ms**, **2.03×**).

---

### Category B: Single Huge File Parallelism (16 Scenarios, `$BIG` ≈ 1.49 GB)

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

#### Architectural Analysis (Category B):
- **Intra-File Parallelism Gap:** Ripgrep processes single files with a single thread regardless of `-j` flags, taking 342 ms to 559 ms (and 25.6 s on PCRE2 lookaround). G1 maps large files and partitions them across the worker pool into parallel chunks with seamless line boundary handling, achieving **30.5 ms on literals** (**11.24× faster than ripgrep**), **39.9 ms on case-insensitive** (**14.02× faster**), and **130.3 ms on PCRE2 lookaround** (**196.52× faster**).
- **Stream and FIFO Slicing:** Even when reading from stdin redirect (`B-12`: **33.5 ms vs 376.3 ms**, **11.22×**), G1 slices the incoming stream into chunked worker buffers for parallel execution.
- **vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **13.01× / 11.77×** (16 Wins / 0 Ties / 0 Losses at the default; 16 Wins / 0 Ties / 0 Losses at `-J 32`). Largest gap: `B-08` PCRE2 lookaround ($BIG) (**130.3 ms vs 26.08 s**, **200.25×**); smallest: `B-13` FIFO pipe (cat $BIG \|) (**695.1 ms vs 888.1 ms**, **1.28×**).

---

### Category M: Multi-Pattern Dictionary Sets (6 Scenarios)

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `M-01` | 100 literals, tree | 15.13 s | 146.2 ms | 489.1 ms | 448.4 ms | **103.45×** | **3.34×** | **3.07×** | 4.07 | 5.72 | 35M | 35M | **PASS** |
| `M-02` | 1,000 literals, tree | 17.56 s | 161.5 ms | 553.9 ms | 447.4 ms | **108.73×** | **3.43×** | **2.77×** | 4.40 | 6.33 | 35M | 69M | **PASS** |
| `M-03` | 10,000 literals, tree | 20.57 s | 231.8 ms | 1.19 s | 651.5 ms | **88.73×** | **5.11×** | **2.81×** | 5.34 | 13.65 | 60M | 35M | **PASS** |
| `M-04` | 1,000 literals, -i | 79.60 s | 175.0 ms | 1.34 s | 568.9 ms | **454.83×** | **7.64×** | **3.25×** | 4.93 | 15.62 | 35M | 146M | **PASS** |
| `M-05` | 1,000 literals, -w | 17.61 s | 163.7 ms | 859.2 ms | 447.4 ms | **107.56×** | **5.25×** | **2.73×** | 4.47 | 10.06 | 35M | 74M | **PASS** |
| `M-06` | 1,000 literals, $BIG | 13.02 s | 51.9 ms | 2.81 s | 1.61 s | **251.08×** | **54.11×** | **31.10×** | 0.94 | 2.81 | 1420M | 1436M | **PASS** |

#### Architectural Analysis (Category M):
- **Dense Aho-Corasick & AVX2 Teddy Filter:** Stock GNU grep scales poorly on large dictionary sets because its kwset trie degrades under thousands of patterns (taking 15.1 s to 79.6 s). G1 compiles pattern sets into a dense, cache-friendly Aho-Corasick automaton backed by 16-way and 32-way AVX2 SIMD pre-filter vector kernels.
- **Tree and Single File Speedups:** Across 100 to 10,000 patterns, G1 scans the entire 1.68 GB kernel tree in **146.2 ms to 231.8 ms** (**88.73× to 454.83× faster than G0**, and **3.34× to 7.64× vs ripgrep**). On single large files (`M-06`), G1 finishes in **51.9 ms** (**251.08× faster than G0**, and **54.11× faster than ripgrep**).
- **vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **4.33× / 3.68×** (6 Wins / 0 Ties / 0 Losses at the default; 6 Wins / 0 Ties / 0 Losses at `-J 32`). Largest gap: `M-06` 1,000 literals, $BIG (**51.9 ms vs 1.61 s**, **31.10×**); smallest: `M-05` 1,000 literals, -w (**163.7 ms vs 447.4 ms**, **2.73×**).

---

### Category L: Invocation Latency & Micro-Benchmarks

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

#### Latency Insights:
- **Zero Thread-Pool Penalty:** G1 thread-pool creation is lazy: small file queries (`L-01`) and immediate early-exit tree queries (`T-25b`) search on the calling thread before spawning worker threads. Net startup latency on `L-01` is **0.37 ms** (matching single-threaded stock GNU grep at 0.47 ms), while ripgrep takes **2.2 ms** net latency.
- **ugrep Startup:** `ugrep` takes **2.5 ms** net on `L-01` (3.3 ms raw) and **9.4 ms** on the immediate quiet tree match (`T-25b`).

---

### Categories U, X, and P: UX, Tools, and Complex Regexes

#### Category U — User Experience Defaults

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `U-01` | out-of-the-box UX | 3.43 s | 138.3 ms | 293.6 ms | 361.6 ms | **24.82×** | **2.12×** | **2.61×** | 3.76 | 3.37 | 40M | 40M | **PASS** |
| `U-02` | naive invocation (scans 6 GB .git) | 4.41 s | 178.0 ms | 288.2 ms* | 361.8 ms* | **24.77×** | **1.62×** | **2.03×** | 4.44 | 3.36 | 856M | 40M | **PASS** |

#### Category X — xargs / External Parallelism

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `X-01` | git ls-files \\| xargs | 3.29 s | 269.6 ms | 861.0 ms | 1.06 s | **12.22×** | **3.19×** | **3.95×** | 4.26 | 4.08 | 40M | 40M | **PASS** |

#### Category P — Pathological / Complex Regexes

| Scenario | Description | G0 (ms) | G1 (ms) | R0 (ms) | U0 (ms) | Speedup (vs G0) | G1 vs R0 | G1 vs U0 | G1 CPU | R0 CPU | G1 RSS | R0 RSS | Gate A |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 44.75 s | 326.4 ms | 855.1 ms | 1.05 s | **137.11×** | **2.62×** | **3.22×** | 9.96 | 10.19 | 40M | 40M | **PASS** |
| `P-02` | 1,000-way regex alternation | 13.57 s | 171.7 ms | 1.02 s | 447.0 ms | **79.03×** | **5.93×** | **2.60×** | 4.35 | 11.84 | 40M | 140M | **PASS** |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 2.80 s | 138.2 ms | 259.9 ms | 434.5 ms | **20.27×** | **1.88×** | **3.14×** | 3.81 | 3.08 | 40M | 40M | **PASS** |

#### Architectural Analysis vs ugrep (Categories U, X, and P):
- **Category U vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **2.31× / 2.81×** (2 Wins / 0 Ties / 0 Losses at the default; 2 Wins / 0 Ties / 0 Losses at `-J 32`). Largest gap: `U-01` out-of-the-box UX (**138.3 ms vs 361.6 ms**, **2.61×**); smallest: `U-02` naive invocation (scans 6 GB .git) (**178.0 ms vs 361.8 ms**, **2.03×**).
- **Category X vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **3.95× / 4.28×** (1 Win / 0 Ties / 0 Losses at the default; 1 Win / 0 Ties / 0 Losses at `-J 32`). `X-01` git ls-files \| xargs: **269.6 ms vs 1.06 s**, **3.95×**.
- **Category P vs ugrep:** Against `ugrep` at its default (12t) / `-J 32`, G1's category geomean is **2.98× / 2.19×** (3 Wins / 0 Ties / 0 Losses at the default; 3 Wins / 0 Ties / 0 Losses at `-J 32`). Largest gap: `P-01` backreference (\b([a-z]{4,})_\1\b) (**326.4 ms vs 1.05 s**, **3.22×**); smallest: `P-02` 1,000-way regex alternation (**171.7 ms vs 447.0 ms**, **2.60×**).

---

## 5. Locale Sensitivity Analysis: en_US.UTF-8 vs LC_ALL=C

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

### Key Observations on Locale Sensitivity:
- **ASCII Case-Fold Acceleration:** Upstream GNU grep experiences a 3.33× slowdown on multi-pattern case-insensitive search (`M-04`) and 1.72× slowdown on single-file case-insensitive search (`B-05`) in UTF-8 locales. G1's AVX2 ASCII case-folding fast path reduces the UTF-8 penalty to near zero (**0.98× to 1.21×**), matching C locale throughput.
- **ugrep Ignores the Locale:** `ugrep` matches Unicode whatever `LC_ALL` says, so it does the same work in both locales; its UTF-8/C ratio is 1.00×–1.27× on the 21 scenarios that take at least 100 ms (the 10 ms `T-25b` varies more), as ripgrep's does.

---

## 6. Cold Page Cache Performance (fadvise Evicted)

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

### Cold Cache Performance Insights:
- Under cold cache conditions where all file data is evicted from RAM, G1 achieves **1308–1311 MB/s tree scan throughput** (**1.28 s** on `T-01`, **1.28 s** on `T-06`), vs default ripgrep at **836–848 MB/s** (**1.98 s** on `T-01`, **1.55×**) and stock GNU grep at **85–91 MB/s** (**18.45 s** on `T-01`, **14.4×**). Default `ugrep` reaches **828–829 MB/s** (**2.03 s** on `T-01`; G1 is **1.58×**).
- **Thread-Matched Cold Cache:** At matched 32 threads on `T-01`, G1 vs `R0 -j 32` at 1.30 s (1.01×) and `U0 -J 32` at 1.31 s (1.02×). At matched 12 threads on `T-01`, `G1 (12t)` takes **1.86 s** vs `R0 (12t)` **1.98 s** (1.06×) and `U0 (12t)` **2.03 s** (1.09×).
- Concurrent worker prefetching keeps deep I/O request queues filled on underlying NVMe/block storage, eliminating the latency stalls that plague single-threaded traversal.

---

## 7. Multi-Thread Scaling & Fairness Analysis (1 to 72 Threads)

### 7.1 Multi-Thread Scaling Sweep (1 to 72 Threads)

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

### 7.2 Matched Thread Comparison Table: G1 (32t) vs G1 (12t) vs R0 (Default 12t) vs R0 (-j 32)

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

### 7.2.1 Matched Thread Comparison Table: G1 (32t) vs G1 (12t) vs U0 (Default 12t) vs U0 (-J 32)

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

### 7.3 Why Ripgrep Defaults to 12 Threads vs Matched `-j 32` Behavior
1. **Default Heuristic Difference:**
   - Stock `ripgrep` caps its default directory-traversal thread count at `std::cmp::min(cores, 12)` (`12` worker threads on this 72-CPU server),
     whereas `G1` defaults to `MIN(count, 32)` (`32` total threads).
2. **What Happens When Ripgrep Is Given `-j 32` Across All 61 Scenarios:**
   - **Single Large Files (`B-01..B-16`, `M-06`):** `-j 32` has **zero effect** on `ripgrep` (`229–559 ms`) because `ripgrep` does not parallelize
     within a single file. `G1` beats `ripgrep -j 32` on **16/16** `B-*` scenarios (**10.41× geomean**) and by **52.30×** on `M-06`.
   - **High-Output & Dense Match Tree Walks (`T-04`, `T-05`, `T-08`, `T-09`, `T-12`, `T-21`):** Increasing `ripgrep` from 12 to 32 threads
     **degrades** `ripgrep`'s runtime on 4 of these 6 scenarios (`T-05`: `431.5 ms` → `479.3 ms`; `T-08`: `616.7 ms` → `732.0 ms`; `T-09`: `409.3 ms` → `463.6 ms`; `T-21`: `674.5 ms` → `750.1 ms`).
     `G1` vs `ripgrep -j 32` ranges from **2.01× to 5.56×** across these scenarios.
   - **Heavy Multi-Pattern & PCRE2 Tree Walks (`M-01..M-05`, `T-16`, `T-17`):** At matched 32 threads, `G1` vs `ripgrep -j 32` achieves
     `M-01`: **2.00×**, `M-02`: **1.76×**, `M-03`: **3.16×**, `M-04`: **7.68×**, `M-05`: **2.92×**,
     dense PCRE2 lookaround (`T-16`: **183.5 ms vs 1.75 s**, **9.53×**), and rare PCRE2 (`T-17`: **140.5 ms vs 267.6 ms**, **1.90×**).
   - **Matched 12 Threads (`G1 @ 12t` vs `R0 @ 12t`):** When both tools run on 12 threads across 61 matched scenarios, G1 achieves **2.94× geomean** (59 Wins / 0 Ties / 2 Losses); on the 29 Category T tree scenarios, **1.51× category geomean** (29 Wins / 0 Ties / 0 Losses).
3. **ugrep's Default and `-J 32`:**
   - Stock `ugrep` defaults to `min(cores − 1, 12)` worker threads (`DEFAULT_MAX_JOBS`; `12` here). Its main thread walks the directory tree and hands
     files to the workers, which steal jobs from each other; a single file is searched by one thread whatever `-J` says.
   - Raising `ugrep` from 12 to 32 threads makes 25 of 29 tree scenarios slower and 3 faster (by more than 2%); on geometric mean, a tree scan takes 1.13× as long as at the default.
     The sweep shows where it turns: `T-01` takes 334.7 ms at 12 threads, 359.9 ms at 16 and 449.6 ms at 32, while CPU time keeps rising; CPU-heavy `T-16` (PCRE2) peaks at 1.15 s at 64 threads.
   - **Matched 12 Threads (`G1 @ 12t` vs `U0 @ 12t`):** on 61 scenarios G1 has a **3.22× geomean** (60 Wins / 0 Ties / 1 Loss); in Category T, **1.98×** (29 Wins / 0 Ties / 0 Losses).

---

## 8. Synthetic Benchmark Suite & Edge-Case Conformance

In addition to real-world kernel tree benchmarks, the project maintains an automated 13-workload synthetic benchmark
suite (`benchmarks/run_benchmarks.py`, 1 warm-up + 5 interleaved iterations per workload, identical native LTO flags for `G0` and `G1`),
a 266-test automated edge-case, boundary, and multithreaded conformance harness, 176 Automake tests
(166 Pass, 8 Skip, 2 XFail, 0 Fail), and a continuous stress test harness (`benchmarks/stress_test.py`).

### 13-Workload Synthetic Benchmark (5 Interleaved Iterations per Workload)

| Workload ID | Description | Corpus Size | Stock Baseline G0 (ms) | Baseline Throughput | G1 (t=1) (ms) | G1 (t=4) (ms) | G1 Default (32t) (ms) | Speedup (vs G0) | Equivalence |
| :--- | :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| `BM-01` | -F rare literal | 1572 MB | 580.3 ms | 2.65 GB/s | 261.3 ms | 77.5 ms | **35.9 ms** | **16.18×** | **PASS** |
| `BM-02` | -Fi case-insensitive | 1572 MB | 629.2 ms | 2.44 GB/s | 261.8 ms | 61.0 ms | **33.6 ms** | **18.74×** | **PASS** |
| `BM-03` | -E DFA medium regex | 1572 MB | 463.3 ms | 3.31 GB/s | 259.3 ms | 79.0 ms | **31.7 ms** | **14.60×** | **PASS** |
| `BM-04` | -E backreference | 1572 MB | 1326.6 ms | 1.16 GB/s | 256.8 ms | 75.9 ms | **29.6 ms** | **44.84×** | **PASS** |
| `BM-05` | -P PCRE2 lookbehind | 1572 MB | 882.7 ms | 1.74 GB/s | 181.5 ms | 53.2 ms | **28.8 ms** | **30.62×** | **PASS** |
| `BM-06` | -n -b -F line+offset | 1572 MB | 637.6 ms | 2.41 GB/s | 220.8 ms | 59.5 ms | **27.0 ms** | **23.60×** | **PASS** |
| `BM-07` | -n -C 3 context | 1572 MB | 679.5 ms | 2.26 GB/s | 479.3 ms | 89.7 ms | **31.1 ms** | **21.86×** | **PASS** |
| `BM-08` | -c -E count | 1572 MB | 454.3 ms | 3.38 GB/s | 243.8 ms | 52.4 ms | **27.7 ms** | **16.40×** | **PASS** |
| `BM-09` | -r -n tree lineno | 566 MB | 353.0 ms | 1.57 GB/s | 220.0 ms | 58.6 ms | **17.4 ms** | **20.34×** | **PASS** |
| `BM-10` | -r -l tree list | 566 MB | 160.8 ms | 3.44 GB/s | 157.7 ms | 43.6 ms | **15.2 ms** | **10.59×** | **PASS** |
| `BM-11` | -r -F multi-pattern | 566 MB | 204.7 ms | 2.70 GB/s | 222.1 ms | 58.6 ms | **17.2 ms** | **11.93×** | **PASS** |
| `BM-12` | Stdin file redirect (<) | 1572 MB | 549.5 ms | 2.79 GB/s | 195.7 ms | 57.0 ms | **29.6 ms** | **18.57×** | **PASS** |
| `BM-13` | True FIFO pipe (cat \| grep) | 1572 MB | 899.8 ms | 1.71 GB/s | 833.2 ms | 722.7 ms | **1040.7 ms** | **0.86×** | **PASS** |

### Automated Edge-Case, Boundary & Multithreaded Conformance (266 / 266 PASS)
All 266/266 automated conformance checks in `benchmarks/run_benchmarks.py` passed 100% byte-for-byte against stock baseline `G0`
alongside the full Automake test suite (166 Pass, 8 Skip, 2 XFail, 0 Fail).

---

## 9. Correctness Audit & Hypothesis Scorecard

### Multi-Tier Verification Gates
- **Gate A (Hard Correctness)**: `G1` output is byte-exact identical to `G0` on `stdout`, normalized `stderr`, and exit code.
  **Result: 61 / 61 Scenarios PASS (100%)**.
- **Gate B (Cross-Tool Equivalence)**: `R0` and `U0` output sets match `G0` after sorting.
  **Result: PASS on all matching scenarios**. T-07 and T-21 soft diffs stem from binary file message differences; T-09 soft diff
  stems from ripgrep stripping the UTF-8 BOM in `sparse.rst`. `U0` differs from `G0` on `T-09` (KNOWN-SEMANTIC), `T-19` (KNOWN-SEMANTIC), `T-20` (KNOWN-SEMANTIC), `T-21` (SOFT_DIFF), `T-26` (KNOWN-SEMANTIC); see `equivalence.md` in the results directory for the diff samples and their causes.
- **Gate C (Exit Code Consistency)**: `G1` and `G0` exit codes match identically across all tests (0 for match, 1 for no match, 123 for xargs).
- **Gate D (Thread Invariance Determinism)**: `G1` output across all thread counts {1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72}
  produces identical SHA-256 hashes.
  **Result: 9 / 9 Scenarios PASS (100%)**.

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

---

*Report generated automatically from primary benchmark artifacts.*
