# Benchmark Correctness and Equivalence Audit

## 1. Gate A: G1 vs G0 Byte-Exact Identity

| Scenario | Description | G0 Exit | G1 Exit | G0 Stdout SHA-256 | G1 Stdout SHA-256 | Gate A Verdict |
| :--- | :--- | :---: | :---: | :--- | :--- | :---: |
| `B-01` | rare literal ($BIG) | 0 | 0 | `577b9115903a48ea...` | `577b9115903a48ea...` | **PASS** |
| `B-02` | count dense ($BIG) | 0 | 0 | `0087749e84b3d84a...` | `0087749e84b3d84a...` | **PASS** |
| `B-03` | moderate, line numbers ($BIG) | 0 | 0 | `15efa009027837fe...` | `15efa009027837fe...` | **PASS** |
| `B-04` | DFA regex ($BIG) | 0 | 0 | `a37ae666f9a50d8b...` | `a37ae666f9a50d8b...` | **PASS** |
| `B-05` | case-insensitive dense ($BIG) | 0 | 0 | `57e69492c07a6c41...` | `57e69492c07a6c41...` | **PASS** |
| `B-06` | word match ($BIG) | 0 | 0 | `a4c87f4e21d6e6c1...` | `a4c87f4e21d6e6c1...` | **PASS** |
| `B-07` | literal-free regex ($BIG) | 0 | 0 | `f96b39e81f5cd85d...` | `f96b39e81f5cd85d...` | **PASS** |
| `B-08` | PCRE2 lookaround ($BIG) | 0 | 0 | `2f1a055d4bd6531b...` | `2f1a055d4bd6531b...` | **PASS** |
| `B-09` | context ($BIG) | 0 | 0 | `b946e3beb73ade77...` | `b946e3beb73ade77...` | **PASS** |
| `B-10` | only-matching ($BIG) | 0 | 0 | `6491d2e0f1c33856...` | `6491d2e0f1c33856...` | **PASS** |
| `B-11` | inverted count ($BIG) | 0 | 0 | `02449c2cdd097ffe...` | `02449c2cdd097ffe...` | **PASS** |
| `B-12` | stdin redirect (< $BIG) | 0 | 0 | `577b9115903a48ea...` | `577b9115903a48ea...` | **PASS** |
| `B-13` | FIFO pipe (cat $BIG \\|) | 0 | 0 | `15efa009027837fe...` | `15efa009027837fe...` | **PASS** |
| `B-14` | real 24 MB header (big-24M.h) | 0 | 0 | `3862b23249847b1a...` | `3862b23249847b1a...` | **PASS** |
| `B-15` | max-count 1, midpoint ($BIG) | 0 | 0 | `47c084f4eb8df90e...` | `47c084f4eb8df90e...` | **PASS** |
| `B-16` | max-count 1, no match ($BIG) | 1 | 1 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `L-00` | harness floor (/bin/true) | 0 | 0 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `L-01` | one small file (init/main.c) | 0 | 0 | `72fffd5e0667c979...` | `72fffd5e0667c979...` | **PASS** |
| `L-02` | tiny tree (kernel/sched) | 0 | 0 | `c02a209274dcb158...` | `c02a209274dcb158...` | **PASS** |
| `L-03` | quiet first match in big file | 0 | 0 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `M-01` | 100 literals, tree | 0 | 0 | `2ade4b72c04d7f0a...` | `2ade4b72c04d7f0a...` | **PASS** |
| `M-02` | 1,000 literals, tree | 0 | 0 | `42c2d7461d15ed5a...` | `42c2d7461d15ed5a...` | **PASS** |
| `M-03` | 10,000 literals, tree | 0 | 0 | `30c3bcae5a8e0993...` | `30c3bcae5a8e0993...` | **PASS** |
| `M-04` | 1,000 literals, -i | 0 | 0 | `246ba4b3d5a140ca...` | `246ba4b3d5a140ca...` | **PASS** |
| `M-05` | 1,000 literals, -w | 0 | 0 | `76f1d55faeeb71ca...` | `76f1d55faeeb71ca...` | **PASS** |
| `M-06` | 1,000 literals, $BIG | 0 | 0 | `b2b543410a9d9c0b...` | `b2b543410a9d9c0b...` | **PASS** |
| `T-01` | zero-match literal | 1 | 1 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `T-02` | rare literal | 0 | 0 | `ecb6d3a9d1b9c215...` | `ecb6d3a9d1b9c215...` | **PASS** |
| `T-03` | moderate literal, line numbers | 0 | 0 | `ac5c741d19899c3d...` | `ac5c741d19899c3d...` | **PASS** |
| `T-04` | dense literal, line numbers | 0 | 0 | `0a53fa7b996e3923...` | `0a53fa7b996e3923...` | **PASS** |
| `T-05` | very dense literal | 0 | 0 | `8aded5ed6d981b40...` | `8aded5ed6d981b40...` | **PASS** |
| `T-06` | files-with-matches | 0 | 0 | `4507d3d657eaa047...` | `4507d3d657eaa047...` | **PASS** |
| `T-07` | files-without-match | 0 | 0 | `77b1c47b91fac56d...` | `77b1c47b91fac56d...` | **PASS** |
| `T-08` | count per file | 0 | 0 | `1c018c900ac96b00...` | `1c018c900ac96b00...` | **PASS** |
| `T-09` | case-insensitive literal | 0 | 0 | `ec3043e5c6208884...` | `ec3043e5c6208884...` | **PASS** |
| `T-10` | word match | 0 | 0 | `8297ee0ebde4581e...` | `8297ee0ebde4581e...` | **PASS** |
| `T-11` | DFA regex with must-literal | 0 | 0 | `c8c2c35eb36344da...` | `c8c2c35eb36344da...` | **PASS** |
| `T-12` | anchored dense regex | 0 | 0 | `cc3b85d8c6a30d04...` | `cc3b85d8c6a30d04...` | **PASS** |
| `T-13` | literal alternation + word boundary | 0 | 0 | `9519db376f5e52c2...` | `9519db376f5e52c2...` | **PASS** |
| `T-14` | optional group + alternation | 0 | 0 | `6acafe311bb8a7cc...` | `6acafe311bb8a7cc...` | **PASS** |
| `T-15` | literal-free regex | 0 | 0 | `c22b84c344579bd1...` | `c22b84c344579bd1...` | **PASS** |
| `T-16` | PCRE2 lookaround, dense | 0 | 0 | `3dfcda536304b29e...` | `3dfcda536304b29e...` | **PASS** |
| `T-17` | PCRE2 rare with literal | 0 | 0 | `4e52dfe9a5448be5...` | `4e52dfe9a5448be5...` | **PASS** |
| `T-18` | only-matching | 0 | 0 | `5dc4cb4a6166eb76...` | `5dc4cb4a6166eb76...` | **PASS** |
| `T-19` | context, rare | 0 | 0 | `aa44854687b8b141...` | `aa44854687b8b141...` | **PASS** |
| `T-20` | context, moderate | 0 | 0 | `1ee38519a3daa998...` | `1ee38519a3daa998...` | **PASS** |
| `T-21` | inverted count | 0 | 0 | `21f5e9f93d31b0a1...` | `21f5e9f93d31b0a1...` | **PASS** |
| `T-22` | glob include | 0 | 0 | `dcc2409d5cfc8517...` | `dcc2409d5cfc8517...` | **PASS** |
| `T-23` | glob + sub-scope | 0 | 0 | `d214637219acd861...` | `d214637219acd861...` | **PASS** |
| `T-24` | max-count per file | 0 | 0 | `a9f4dad3287492df...` | `a9f4dad3287492df...` | **PASS** |
| `T-25a` | quiet, no match | 1 | 1 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `T-25b` | quiet, immediate match | 0 | 0 | `e3b0c44298fc1c14...` | `e3b0c44298fc1c14...` | **PASS** |
| `T-26` | byte offsets | 0 | 0 | `eb989a3b79756d42...` | `eb989a3b79756d42...` | **PASS** |
| `T-27` | sub-scope drivers/ | 0 | 0 | `39e7f8f72cd53b79...` | `39e7f8f72cd53b79...` | **PASS** |
| `T-28` | sub-scope kernel mm fs | 0 | 0 | `ac738aaffde2cec0...` | `ac738aaffde2cec0...` | **PASS** |
| `U-01` | out-of-the-box UX | 0 | 0 | `ac5c741d19899c3d...` | `ac5c741d19899c3d...` | **PASS** |
| `U-02` | naive invocation (scans 6 GB .git) | 0 | 0 | `ac5c741d19899c3d...` | `ac5c741d19899c3d...` | **PASS** |
| `X-01` | git ls-files \\| xargs | 123 | 123 | `625cf5aa60b3033b...` | `625cf5aa60b3033b...` | **PASS** |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | 0 | 0 | `53c0c33f50666341...` | `53c0c33f50666341...` | **PASS** |
| `P-02` | 1,000-way regex alternation | 0 | 0 | `6eb16283e719a74e...` | `6eb16283e719a74e...` | **PASS** |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | 0 | 0 | `2e6259b1a0d9c91c...` | `2e6259b1a0d9c91c...` | **PASS** |

## 2. Gate B: Cross-Tool Normalized Match Set Equivalence

| Scenario | Description | R0 Match vs G0 | U0 Match vs G0 | G2 Match vs G0 | X1 Match vs G0 | Notes |
| :--- | :--- | :---: | :---: | :---: | :---: | :--- |
| `B-01` | rare literal ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-02` | count dense ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-03` | moderate, line numbers ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-04` | DFA regex ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-05` | case-insensitive dense ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-06` | word match ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-07` | literal-free regex ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-08` | PCRE2 lookaround ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-09` | context ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-10` | only-matching ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-11` | inverted count ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-12` | stdin redirect (< $BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-13` | FIFO pipe (cat $BIG \\|) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-14` | real 24 MB header (big-24M.h) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-15` | max-count 1, midpoint ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `B-16` | max-count 1, no match ($BIG) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `L-00` | harness floor (/bin/true) | PASS | PASS | N/A | N/A | R0: Exit code 0 vs 0; U0: Exit code 0 vs 0 |
| `L-01` | one small file (init/main.c) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `L-02` | tiny tree (kernel/sched) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `L-03` | quiet first match in big file | PASS | PASS | N/A | N/A | R0: Exit code 0 vs 0; U0: Exit code 0 vs 0 |
| `M-01` | 100 literals, tree | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `M-02` | 1,000 literals, tree | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `M-03` | 10,000 literals, tree | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `M-04` | 1,000 literals, -i | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `M-05` | 1,000 literals, -w | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `M-06` | 1,000 literals, $BIG | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-01` | zero-match literal | PASS | PASS | N/A | N/A | R0: Exit code 1 vs 1; U0: Exit code 1 vs 1 |
| `T-02` | rare literal | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-03` | moderate literal, line numbers | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-04` | dense literal, line numbers | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-05` | very dense literal | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-06` | files-with-matches | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-07` | files-without-match | SOFT_DIFF | PASS | N/A | N/A | R0: Diff / binary formatting; U0: Sorted match |
| `T-08` | count per file | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-09` | case-insensitive literal | KNOWN-SEMANTIC | KNOWN-SEMANTIC | N/A | N/A | R0: KNOWN-SEMANTIC (BOM stripping); U0: KNOWN-SEMANTIC (BOM stripping) |
| `T-10` | word match | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-11` | DFA regex with must-literal | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-12` | anchored dense regex | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-13` | literal alternation + word boundary | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-14` | optional group + alternation | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-15` | literal-free regex | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-16` | PCRE2 lookaround, dense | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-17` | PCRE2 rare with literal | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-18` | only-matching | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-19` | context, rare | PASS | KNOWN-SEMANTIC | N/A | N/A | R0: Sorted match; U0: KNOWN-SEMANTIC (no group separator between files) |
| `T-20` | context, moderate | PASS | KNOWN-SEMANTIC | N/A | N/A | R0: Sorted match; U0: KNOWN-SEMANTIC (no group separator between files) |
| `T-21` | inverted count | SOFT_DIFF | SOFT_DIFF | N/A | N/A | R0: Diff / binary formatting; U0: Diff / binary formatting |
| `T-22` | glob include | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-23` | glob + sub-scope | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-24` | max-count per file | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-25a` | quiet, no match | PASS | PASS | N/A | N/A | R0: Exit code 1 vs 1; U0: Exit code 1 vs 1 |
| `T-25b` | quiet, immediate match | PASS | PASS | N/A | N/A | R0: Exit code 0 vs 0; U0: Exit code 0 vs 0 |
| `T-26` | byte offsets | PASS | KNOWN-SEMANTIC | N/A | N/A | R0: Sorted match; U0: KNOWN-SEMANTIC (-b prints the match offset) |
| `T-27` | sub-scope drivers/ | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `T-28` | sub-scope kernel mm fs | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `U-01` | out-of-the-box UX | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `U-02` | naive invocation (scans 6 GB .git) | N/A | N/A | N/A | N/A | R0: Intentionally divergent; U0: Intentionally divergent |
| `X-01` | git ls-files \\| xargs | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `P-01` | backreference (\b([a-z]{4,})_\1\b) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `P-02` | 1,000-way regex alternation | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |
| `P-03` | dot-star heavy (.*_lock.*_unlock) | PASS | PASS | N/A | N/A | R0: Sorted match; U0: Sorted match |

### Diff Samples & Semantic Classifications

#### `T-07` vs R0 (`SOFT_DIFF`)

```diff
--- /dev/shm/kbench_out/ref_T-07_G0.sorted	2027-01-01 16:12:03.886453416 -0800
+++ /dev/shm/kbench_out/ref_T-07_R0.sorted	2027-01-01 16:12:04.388490000 -0800
@@ -2389,7 +2389,6 @@
 $K/Documentation/iio/iio_configfs.rst
 $K/Documentation/iio/opt4060.rst
 $K/Documentation/images/COPYING-logo
-$K/Documentation/images/logo.gif
 $K/Documentation/images/logo.svg
 $K/Documentation/infiniband/core_locking.rst
 $K/Documentation/infiniband/ipoib.rst
```

#### `T-09` vs R0 (`KNOWN-SEMANTIC (BOM stripping)`)

Ripgrep strips the UTF-8 BOM at the start of `Documentation/translations/zh_CN/dev-tools/sparse.rst` (`\ufeffCopyright 2004 Linus Torvalds`), whereas GNU grep prints the BOM bytes (12,577,386 vs 12,577,383 bytes).

```diff
--- /dev/shm/kbench_out/ref_T-09_G0.sorted	2027-01-01 16:13:16.750311744 -0800
+++ /dev/shm/kbench_out/ref_T-09_R0.sorted	2027-01-01 16:13:17.694312773 -0800
@@ -790,9 +790,9 @@
 $K/Documentation/translations/sp_SP/process/kernel-enforcement-statement.rst:Aunque existe el derecho de hacer valer un copyright distinto en las
 $K/Documentation/translations/sp_SP/process/kernel-enforcement-statement.rst:nuestro y de cualquier sucesor de nuestros derechos de autor (copyright):
 $K/Documentation/translations/zh_CN/admin-guide/reporting-issues.rst:   way if you want to contribute changes to the text, but for copyright
+$K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2004 Linus Torvalds
 $K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2004 Pavel Machek <pavel@ucw.cz>
 $K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2006 Bob Copeland <me@bobcopeland.com>
-$K/Documentation/translations/zh_CN/dev-tools/sparse.rst:﻿Copyright 2004 Linus Torvalds
```

#### `T-09` vs U0 (`KNOWN-SEMANTIC (BOM stripping)`)

Like ripgrep, ugrep strips the UTF-8 BOM at the start of `Documentation/translations/zh_CN/dev-tools/sparse.rst`; every other line is identical.

```diff
--- /dev/shm/kbench_out/ref_T-09_G0.sorted	2027-01-01 16:13:16.750311744 -0800
+++ /dev/shm/kbench_out/ref_T-09_U0.sorted	2027-01-01 16:13:18.386313527 -0800
@@ -790,9 +790,9 @@
 $K/Documentation/translations/sp_SP/process/kernel-enforcement-statement.rst:Aunque existe el derecho de hacer valer un copyright distinto en las
 $K/Documentation/translations/sp_SP/process/kernel-enforcement-statement.rst:nuestro y de cualquier sucesor de nuestros derechos de autor (copyright):
 $K/Documentation/translations/zh_CN/admin-guide/reporting-issues.rst:   way if you want to contribute changes to the text, but for copyright
+$K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2004 Linus Torvalds
 $K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2004 Pavel Machek <pavel@ucw.cz>
 $K/Documentation/translations/zh_CN/dev-tools/sparse.rst:Copyright 2006 Bob Copeland <me@bobcopeland.com>
-$K/Documentation/translations/zh_CN/dev-tools/sparse.rst:﻿Copyright 2004 Linus Torvalds
```

#### `T-19` vs U0 (`KNOWN-SEMANTIC (no group separator between files)`)

Every match and context line is identical. GNU grep also prints the `--` group separator between matches in different files (10 of its 16 separators); ugrep prints it only between groups in the same file.

```diff
--- /dev/shm/kbench_out/ref_T-19_G0.sorted	2027-01-01 16:22:39.593548651 -0800
+++ /dev/shm/kbench_out/ref_T-19_U0.sorted	2027-01-01 16:22:40.455996869 -0800
@@ -4,16 +4,6 @@
 --
 --
 --
---
---
---
---
```

#### `T-20` vs U0 (`KNOWN-SEMANTIC (no group separator between files)`)

Every match and context line is identical. GNU grep also prints the `--` group separator between matches in different files (3,422 of its 15,719 separators); ugrep prints it only between groups in the same file.

```diff
--- /dev/shm/kbench_out/ref_T-20_G0.sorted	2027-01-01 16:23:11.404448520 -0800
+++ /dev/shm/kbench_out/ref_T-20_U0.sorted	2027-01-01 16:23:12.482886358 -0800
@@ -12381,3444 +12381,6 @@
 --
 --
 --
---
---
---
---
```

#### `T-21` vs R0 (`SOFT_DIFF`)

```diff
--- /dev/shm/kbench_out/ref_T-21_G0.sorted	2027-01-01 16:23:48.855359465 -0800
+++ /dev/shm/kbench_out/ref_T-21_R0.sorted	2027-01-01 16:23:50.320819224 -0800
@@ -1 +1 @@
-SUM:32928223
+SUM:32827443
```

#### `T-21` vs U0 (`SOFT_DIFF`)

The counts differ in 118 of 95,932 files. In the 5 binary files GNU grep counts NUL-terminated records, because it treats NUL bytes as line ends in binary files, while ugrep counts newline-terminated lines. In the 113 files whose last line has no newline, `ugrep -v -c` reports one line fewer than the lines `ugrep -v` prints (a file holding just `a` gives 1 with GNU grep and 0 with ugrep 7.8.5).

```diff
--- /dev/shm/kbench_out/ref_T-21_G0.sorted	2027-01-01 16:23:48.855359465 -0800
+++ /dev/shm/kbench_out/ref_T-21_U0.sorted	2027-01-01 16:23:51.416039710 -0800
@@ -1 +1 @@
-SUM:32928223
+SUM:32827623
```

#### `T-26` vs U0 (`KNOWN-SEMANTIC (-b prints the match offset)`)

Every file, line number and line is identical. ugrep's `-b` prints the byte offset of the first match on the line, GNU grep's the offset of the line itself; they agree on the 14 lines where the match starts the line.

```diff
--- /dev/shm/kbench_out/ref_T-26_G0.sorted	2027-01-01 16:25:43.514131122 -0800
+++ /dev/shm/kbench_out/ref_T-26_U0.sorted	2027-01-01 16:25:44.379017882 -0800
@@ -1,15895 +1,15895 @@
 $K/Documentation/PCI/msi-howto.rst:202:8393:spin_lock_irqsave() or spin_lock_irq() which disable local interrupts
-$K/Documentation/RCU/Design/Memory-Ordering/Tree-RCU-Memory-Ordering.rst:53:2371:``raw_spin_lock_irq_rcu_node()``, and ``raw_spin_lock_irqsave_rcu_node()``.
-$K/Documentation/RCU/Design/Requirements/Requirements.rst:2081:100199:       raw_spin_lock_irqsave_rcu_node(rnp, flags);
-$K/Documentation/RCU/UP.rst:131:5630:	spin_lock_irqsave().
-$K/Documentation/RCU/listRCU.rst:469:16880:			spin_lock_irqsave(&ctx->wqh.lock, flags);
-$K/Documentation/RCU/whatisRCU.rst:1316:49662:			spin_lock_irqsave().
-$K/Documentation/core-api/dma-api.rst:762:27491:	[<ffffffff8064784f>] _spin_lock_irqsave+0x1f/0x50
```

## 3. Gate D: G1 Thread Invariance

G1 deterministic output verification across thread counts:

| Scenario | Description | Threads Checked | Identical Stdout SHA-256 | Gate D Verdict |
| :--- | :--- | :--- | :---: | :---: |
| `B-01` | rare literal ($BIG) | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `B-04` | DFA regex ($BIG) | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `M-02` | 1,000 literals, tree | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-01` | zero-match literal | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-04` | dense literal, line numbers | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-06` | files-with-matches | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-10` | word match | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-15` | literal-free regex | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |
| `T-16` | PCRE2 lookaround, dense | 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 72 | YES | **PASS** |

