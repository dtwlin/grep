<h1 align="center">⚡ Supercharged grep</h1>

<p align="center">
  An enhanced version of GNU grep with multi-threading and speed optimizations.
  Existing GNU grep commands work unchanged.
</p>

<p align="center">
  <a href="https://github.com/dtwlin/grep/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/dtwlin/grep/actions/workflows/ci.yml/badge.svg"></a>
  <a href="COPYING"><img alt="GPLv3 or later" src="https://img.shields.io/badge/license-GPLv3%2B-blue.svg"></a>
  <a href="#install"><img alt="Install from source" src="https://img.shields.io/badge/install-from%20source-blue.svg"></a>
  <a href="BENCHMARK_RESULTS.md"><img alt="61 benchmark scenarios" src="https://img.shields.io/badge/benchmarks-61%20scenarios-brightgreen.svg"></a>
</p>

<p align="center">
  <a href="#install">Install</a> · <a href="#why-its-fast">Why it's fast</a> · <a href="#testing">Testing</a> · <a href="BENCHMARK_RESULTS.md">Benchmark results</a>
</p>

## Benchmarks

Searching 97,399 Linux kernel files for `static int` with line numbers took
**140 ms instead of 3.64 s**. Here are median times for v1.0 on a
72-logical-CPU Linux server, with a warm cache unless noted:

| Search | Supercharged grep | GNU grep | ripgrep | ugrep |
| :-- | --: | --: | --: | --: |
| `static int` with line numbers | **140 ms** | 3.64 s | 281 ms | 421 ms |
| `copyright`, ignoring case | **145 ms** | 4.57 s | 409 ms | 509 ms |
| Count `#include <linux/` per file | **132 ms** | 2.79 s | 617 ms | 771 ms |
| 1,000 fixed strings | **162 ms** | 17.6 s | 285 ms | 411 ms |
| PCRE2 lookaround | **183 ms** | 30.9 s | 1.75 s | 1.16 s |
| One literal in a 1.49 GB file | **30.5 ms** | 701 ms | 229 ms | 399 ms |
| `-m 1` match at 50% of a 1.49 GB file | **17.6 ms** | 568 ms | 193 ms | 399 ms |
| `-m 1` no match in a 1.49 GB file | **29.2 ms** | 987 ms | 219 ms | 418 ms |
| No matches, cold cache | **1.28 s** | 18.4 s | 1.30 s | 1.31 s |

Tree searches here exclude `.git`. GNU grep and Supercharged grep used the
same Clang ThinLTO build flags; GNU grep used one thread and this fork up to
32. Each row gives [ripgrep](https://github.com/BurntSushi/ripgrep) 16.0.0
and [ugrep](https://github.com/Genivia/ugrep) 7.8.5 the better of their
default (12 workers) and 32-thread times.

Across [61 warm-cache scenarios](BENCHMARK_RESULTS.md), the geometric mean
speedup at default settings was **22.5× over GNU grep, 4.1× over ripgrep,
and 4.5× over ugrep**. With matched thread settings, the speedups over
ripgrep and ugrep were **2.9× and 3.2×** at 12 threads, and **3.0× and
4.5×** at 32. [Reproduce the benchmarks](benchmarks/kernel/README.md).

On one small file (`init/main.c`), startup time matched stock GNU grep:
1.1 ms versus 1.2 ms for GNU grep, 2.9 ms for ripgrep, and 3.2 ms for ugrep.
For `-m N` on a large cached file, a match 5–16 MB into the file can take up
to 0.9 ms longer while worker threads start.

## Install

Even if you prefer ripgrep, you may still want to install Supercharged grep
alongside it in case an AI agent falls back to the default `grep` for any
reason.

This installs Supercharged grep for your account on Linux x86-64 or macOS
(experimental). Back up any existing `grep`, `egrep`, or `fgrep` in
`~/.local/bin` first, then install the required build packages:

<details>
<summary>Linux prerequisites (including PCRE2 for grep -P)</summary>

On **Debian or Ubuntu**, install missing build tools:

```bash
sudo apt update && sudo apt install build-essential clang lld llvm git \
  autoconf automake autopoint gettext gperf pkg-config wget xz-utils \
  libpcre2-dev
```

On **Fedora**, use this instead:

```bash
sudo dnf install clang lld llvm gcc make git autoconf automake gettext \
  gettext-devel gperf pkgconf-pkg-config wget xz pcre2-devel
```

</details>

<details>
<summary>macOS prerequisites (experimental, tested on Apple Silicon)</summary>

With Xcode Command Line Tools and [Homebrew](https://brew.sh), install missing
build tools:

```bash
brew install autoconf automake gettext gperf pkgconf wget xz pcre2
```

`make install` picks up Homebrew's gettext and aclocal paths automatically.

</details>

Then clone the repository and install:

```bash
git clone https://github.com/dtwlin/grep.git && cd grep && make install
```

Already in a fresh clone? Just run `make install`. The first build fetches
gnulib and installs under `~/.local`, leaving `/usr/bin/grep` alone.
Previously configured builds keep their chosen install location. For a
portable binary you can copy to another CPU, run `make install CFLAGS=-O3`
on the first build; disabling AVX2 makes literal and multi-pattern searches
slower (a 10-word kernel-tree search took 1.8× as long). For custom
`./configure` options, run `./bootstrap --skip-po` and `./configure --help`.

**Check:** Run `grep --version` and look for `Supercharged grep`. If it isn't
there, your shell still uses the system copy, so run:

```bash
export PATH="$HOME/.local/bin:$PATH"
```

Add that line to your shell startup file only if you want to keep the change.
Scripts that call `/usr/bin/grep` directly still use the system copy.

**Uninstall:** Run `make uninstall` from the same build directory. If you
added the `PATH` line, remove it and open a new terminal. Uninstalling won't
restore overwritten files.

**Claude Code or Codex?** The [optional skill](skills/supercharged-grep/SKILL.md)
shows agents how to translate `rg` searches into `grep` commands.

## Why it's fast

Supercharged grep defaults to one thread per CPU (up to 32), which you can
override with `GREP_THREADS`. It distributes work across a worker pool, scans
with specialized filters, and prints results in GNU grep order. When AVX2 is
available, the literal filters check multiple bytes at once; other builds fall
back to portable scalar code.

Each search uses the optimizations that apply:

- **Parallel trees, files, and pipes:** Searches directory trees and file
  lists concurrently, splits large files into chunks at line boundaries, and
  slices `stdin` pipes across the worker pool.
- **Zero-copy file scans:** Reads eligible regular files directly with `mmap`
  instead of buffered `read` calls, including single-pass `-n` line numbering.
- **Early lookahead for `-m N`:** On Linux, lets workers scan ahead in a
  cached file of 64 MiB or more while one reader selects and prints matching
  lines.
- **Faster single-literal scans:** Skips non-matching bytes with an AVX2
  packed-pair check on the pattern's two rarest bytes, and builds Boyer-Moore
  tables in linear time with a Z-algorithm from a flat buffer instead of two
  tries.
- **Faster multi-pattern scans:** Filters sets of up to 32 literals (each at
  least 2 bytes) with an AVX2 Teddy nibble filter, and switches larger sets to
  a dense Aho-Corasick DFA backed by a q-gram bitmap filter.
- **Regex and PCRE2 shortcuts:** Promotes single-literal regular expressions
  to fixed-string search, extracts required literal prefilters for BRE, ERE,
  and PCRE2, defers per-thread DFA compilation when a prefilter is exact, and
  uses an ASCII-mode PCRE2 JIT fast path on all-ASCII UTF-8 input.
- **Fast match counting:** Uses dedicated counting loops for single-byte `-c`
  and `-v -c` searches.
- **Ordered, low-overhead output:** Preserves GNU grep order through a reorder
  buffer and uses larger output buffers when `stdout` is a regular file.

On Linux x86-64, `make install` also tunes the default build: it uses `-O3`,
`-march=native`, ThinLTO with LLD, and `-fno-plt` when Clang and LLVM/LLD
tools are present, or `-flto=auto` with GCC.

## Testing

The test suite compares output, error messages, and exit status against
expected bytes, single-threaded runs, and the GNU grep commit this fork
started from. It covers:

- **GNU grep compatibility:** all 129 upstream tests, every command-line
  option, and option combinations.
- **Patterns:** fixed strings, basic, extended, and PCRE2 regular expressions,
  back-references, and lists of up to 10,000 words.
- **Unusual files:** empty files, missing final newlines, null bytes, invalid
  UTF-8, other encodings, and matches crossing a read or chunk boundary.
- **Unusual directories:** symbolic-link loops, unreadable files, named pipes,
  deep trees, and names with spaces or newlines.
- **Concurrency:** 1 to 64 threads, delays wherever threads hand over work,
  and early exits (`-q`, `-m`, closed pipes).
- **Failures:** short and failing reads, full disks, and low limits on memory,
  stack, and open files.

Every push runs the full suite on Linux (AVX2, portable SWAR, GCC, Clang
`-Werror`, no-PCRE, and included-regex). The unit and multi-threading suites
also run on macOS and under ASan, UBSan, LeakSanitizer, and TSan. CI enforces
94% line coverage across tracked files, and longer differential sweeps against
GNU grep run every night.

To run the tests locally, run `make check` after `make install`. If you change
the code, see the [contributor checks](benchmarks/refactor/README.md).

## Reporting issues

Found a difference from GNU grep? Retry with `GREP_THREADS=1` and
[open an issue](https://github.com/dtwlin/grep/issues) rather than reporting
it upstream, or email <dtwlin@gmail.com>. Include the command, `grep --version`,
and a small input that reproduces it.

## License and credits

Forked from [GNU grep](https://www.gnu.org/software/grep/) at
[`e187ca5`](https://github.com/dtwlin/grep/commit/e187ca53198c7aafb28da64da86d1bd59244c3cc),
modified in 2026–2027, and distributed under [GPLv3 or later](COPYING).
Created using <a href="https://antigravity.google/"><img src="https://antigravity.google/assets/image/antigravity-logo.png" alt="Google Antigravity icon" width="16" height="16"> Google Antigravity</a>.
