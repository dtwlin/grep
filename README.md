<h1 align="center">⚡ Supercharged grep</h1>

<p align="center">
  <i>"Your time is valuable — don't wait a millisecond longer than you have to."</i>
</p>

<p align="center">
  <b>GNU grep, multi-threaded and SIMD-accelerated.</b><br>
  Same flags. Same output, byte for byte. On average <b>20× faster</b> than GNU grep.<br>
  And it beats <a href="https://github.com/BurntSushi/ripgrep">ripgrep</a> and <a href="https://github.com/Genivia/ugrep">ugrep</a> too: <b>3.3× faster</b> than ripgrep and <b>3.8× faster</b> than ugrep at their defaults.
</p>

<p align="center">
  <a href="https://github.com/dtwlin/grep/actions/workflows/ci.yml"><img alt="CI" src="https://github.com/dtwlin/grep/actions/workflows/ci.yml/badge.svg"></a>
  <a href="COPYING"><img alt="License: GPLv3" src="https://img.shields.io/badge/license-GPLv3-blue.svg"></a>
  <img alt="Drop-in replacement" src="https://img.shields.io/badge/GNU%20grep-drop--in%20replacement-brightgreen.svg">
  <img alt="Output" src="https://img.shields.io/badge/output-byte--identical-success.svg">
  <a href="#-benchmarks"><img alt="Speed" src="https://img.shields.io/badge/speed-20%C3%97%20GNU%20grep%20%7C%203.3%E2%80%933.8%C3%97%20ripgrep%20%26%20ugrep-brightgreen.svg"></a>
  <img alt="Platform" src="https://img.shields.io/badge/platform-Linux%20x86--64%20%7C%20macOS%20%28experimental%29-blue.svg">
</p>

---

## ⚡ At a glance

| Everyday search | ⚡ Supercharged grep | ripgrep | ugrep | 🚀 Speedup (vs rg / ugrep) |
| :-- | --: | --: | --: | :-: |
| 🔎 Search a repo: `grep -rn 'static int' .` | **146 ms** | 280 ms | 420 ms | **1.9× / 2.9×** |
| 🔡 Ignore case: `grep -ri copyright .` | **142 ms** | 410 ms | 518 ms | **2.9× / 3.6×** |
| 📂 List matching files: `grep -rl EXPORT_SYMBOL_GPL .` | **136 ms** | 145 ms | 350 ms | **1.1× / 2.6×** |
| 🔢 Count per file: `grep -rc '#include <linux/' .` | **138 ms** | 582 ms | 771 ms | **4.2× / 5.6×** |
| 📄 One 1.49 GB file: `grep -F kmalloc_array_node linux-all.c` | **24.4 ms** | 160 ms | 338 ms | **6.6× / 14×** |

<sub>Linux kernel source tree (`v7.4-rc6`, 97,399 files, 1.68 GB), warm cache, 72-CPU dual-socket Intel Xeon Gold 6154 server. All tools use matched native optimizations; ripgrep 16.0.0 and ugrep 7.8.5 get the faster of their default (12 threads) and 32-thread runs. Exact flags and the full 59-scenario matrix are in [📊 Benchmarks](#-benchmarks).</sub>

## 🚀 Why use it?

Supercharged grep drops into your `PATH` without changing your workflow:

- **It is GNU grep.** Same options, same output byte for byte, and same
  exit codes. Install it once and every script, editor, and coding agent
  that calls `grep` gets faster, with no new flags or config.
- **It beats ripgrep and ugrep.** At default settings, Supercharged grep
  wins 57 of 58 search workloads against ripgrep 16.0.0 (3.3× faster on
  average) and all 58 of 58 against ugrep 7.8.5 (3.8× faster on average)
  in our Linux kernel benchmark.
- **Small searches stay fast.** A one-file search takes 1.4 ms, matching
  GNU grep. Worker threads start only when an input is large enough to
  benefit.
- **Output matches upstream GNU grep.** `stdout`, `stderr`, and exit codes
  are tested against GNU grep across 59 benchmark scenarios, 266 edge-case
  checks, 6,881 directory-walk comparisons, stress runs, and fuzzing at 1
  to 128 threads. Builds pass GNU grep's 169-test Automake suite and run
  clean under AddressSanitizer, UndefinedBehaviorSanitizer, and
  ThreadSanitizer.

## 🤖 Built for AI coding tools

AI coding agents call `grep` constantly, often across the whole repository.
On the Linux kernel (97k files), a search takes about 0.14 s on 32 threads
or 0.28 s on 8, down from about 2.8–3.6 s with GNU grep. Agents keep using
the `grep` flags they already know, and the output is identical at every
thread count.

Many agent prompts tell models to prefer `rg` because stock `grep` is slow.
The skill in
[`skills/supercharged-grep/SKILL.md`](skills/supercharged-grep/SKILL.md)
explains that `grep` is now faster and translates common ripgrep and ugrep
patterns into `grep` commands:

- **Install the skill:** copy the skill folder into your agent's skills
  directory, such as `~/.claude/skills/` (Claude Code) or
  `~/.codex/skills/` (Codex):

  ```bash
  mkdir -p ~/.claude/skills && cp -r skills/supercharged-grep ~/.claude/skills/
  ```

  If your agent reads an `AGENTS.md` file instead, paste the skill's body
  (everything below the `---` YAML header) into `AGENTS.md`.
- **Optional for Claude Code:** Claude Code's built-in `Grep` tool runs
  ripgrep. Add `"Grep"` to `permissions.deny` in `~/.claude/settings.json`
  so searches run `grep` in Bash instead.

## 📊 Benchmarks

We measured all four tools on the Linux kernel source tree (`v7.4-rc6`,
97,399 files, 1.68 GB) on a 72-CPU dual-socket Intel Xeon Gold 6154 server
(`LC_ALL=en_US.UTF-8`, warm cache unless noted, 2 warm-ups + median of 5
interleaved runs). All four tools use matched native optimizations: GNU
grep 3.12 (1 thread) and Supercharged grep (default 32 threads) share
identical GCC 15.2 `-O3 -march=native -flto=auto` flags and PCRE2 10.48,
while [ripgrep](https://github.com/BurntSushi/ripgrep) 16.0.0
(`-C target-cpu=native`, `+pcre2`, LTO) and
[ugrep](https://github.com/Genivia/ugrep) 7.8.5
(`-O3 -march=native -flto=auto`, `+avx512`, PCRE2 10.48 JIT) were tested at
both their 12-thread default and 32 threads. Tree searches skip `.git` so
every tool scans the same files:

| Workload | GNU grep | ripgrep¹ | ugrep¹ | ⚡ Supercharged grep | vs GNU grep | vs ripgrep | vs ugrep |
| :-- | --: | --: | --: | --: | --: | --: | --: |
| Dense literal: `grep -rn 'static int'` | 3.60 s | 280 ms | 420 ms | **146 ms** | 25× | 1.9× | 2.9× |
| Case-insensitive: `grep -ri copyright` | 4.40 s | 410 ms | 518 ms | **142 ms** | 31× | 2.9× | 3.6× |
| Count per file: `grep -rc '#include <linux/'`² | 2.77 s | 582 ms | 771 ms | **138 ms** | 20× | 4.2× | 5.6× |
| 1,000 fixed strings: `grep -rF -f sym_1000.txt` | 17.0 s | 304 ms | 424 ms | **157 ms** | 108× | 1.9× | 2.7× |
| PCRE2 lookaround: `grep -rP '(?<=\bstruct\s)\w+(?=\s*\*\s*\w+;)'` | 31.0 s | 1.79 s | 1.15 s | **268 ms** | 115× | 6.7× | 4.3× |
| Backreference: `grep -rE '\b([a-z]{4,})_\1\b'`³ | 47.1 s | 577 ms | 439 ms | **319 ms** | 148× | 1.8× | 1.4× |
| 1.49 GB file: `grep -F kmalloc_array_node linux-all.c` | 612 ms | 160 ms | 338 ms | **24.4 ms** | 25× | 6.6× | 14× |
| 1.49 GB file: `grep -ni copyright linux-all.c` | 2.09 s | 378 ms | 317 ms | **54.8 ms** | 38× | 6.9× | 5.8× |
| One small file: `grep -n start_kernel init/main.c` | 1.4 ms | 3.5 ms | 3.5 ms | **1.4 ms** | 1.0× | 2.6× | 2.6× |
| Whole tree, cold cache⁴ | 18.8 s | 1.31 s | 1.31 s | **1.28 s** | 15× | 1.0× | 1.0× |

<sub>¹ The faster of the tool's default (12 threads) and 32-thread runs (both warm and cold); [`BENCHMARK_RESULTS.md`](BENCHMARK_RESULTS.md) lists both. ² ripgrep needs `--include-zero` to print the `file:0` lines that `grep -c` prints; ugrep prints them by default. ³ ripgrep and ugrep need `-P` (PCRE2) for backreferences. ⁴ Zero-match literal after evicting the tree's file data from the page cache with `posix_fadvise` (verified 0% resident via `mincore`; directory metadata stays cached). At matched 32 threads, all three multi-threaded tools saturate local NVMe bandwidth at 1.28–1.31 s (~1.25–1.28 GB/s); at default 12 threads, ripgrep takes 2.00 s and ugrep 2.03 s (Supercharged grep at 12 threads takes 1.79 s).</sub>

**Across all 59 scenarios (geometric mean):** Supercharged grep is 20.1×
faster than GNU grep, 3.3× faster than ripgrep, and 3.8× faster than ugrep
at default settings, winning 57 of 58 search scenarios against ripgrep
(57W/1T/1L; the tie is the `/bin/true` floor and the lone loss is the
8.9 ms vs 5.7 ms immediate quiet tree match `T-25b`) and all 58 against
ugrep (58W/1T/0L). At 32 threads, it is 2.6× faster than `rg -j 32`
(53W/2T/4L) and 3.9× faster than `ugrep -J 32` (57W/2T/0L; ugrep's tree
searches slow down past 12 threads, which is why the table uses each tool's
faster run).

**Is it just more threads?** Only partly. When all three tools run on 12
threads (`GREP_THREADS=12`) across all 59 scenarios, Supercharged grep is
still 2.5× faster than ripgrep (56W/1T/2L; losing only `T-25b` and 0.04 ms
`/bin/true` jitter) and 2.8× faster than ugrep (57W/1T/1L, zero
search-workload losses). Capped at 8 threads, it remains 9–12× faster than
GNU grep on whole-tree searches.

See [`BENCHMARK_RESULTS.md`](BENCHMARK_RESULTS.md) for the full 59-scenario
matrix, thread-scaling curves, locale tests, and cold-cache data, and
[`benchmarks/kernel/`](benchmarks/kernel/README.md) to reproduce the suite.

## 🧠 How it got faster

GNU grep's core matchers were already fast, but they ran on a single CPU
core. Most of the speedup comes from keeping many cores busy while printing
byte-identical output; the rest comes from skipping unnecessary work:

1. **Threads split single large files, not just directories.** Both ripgrep
   and ugrep assign each file to one thread, leaving the other cores idle on
   a single big log or source dump. Supercharged grep slices files of 2 MiB
   or more along newline boundaries (into about two chunks per thread, at
   least 2 MiB each) and searches the chunks in parallel. Pipes and `stdin`
   are sliced the same way. That drops the 1.49 GB single-file search from
   160 ms in ripgrep to 24.4 ms — even though on 1 thread Supercharged grep
   is slower than ripgrep (264 ms vs 169 ms).
2. **Per-thread buffers keep output ordered without lock contention.** Each
   thread writes matches into its own buffer instead of locking `stdout`. A
   reorder buffer (plus a tree cursor for `-r`) flushes completed file and
   chunk buffers in GNU grep's exact order, one whole buffer at a time.
   Printing 244,484 matching lines takes nearly the same time as a search
   that prints nothing (146 ms vs 134 ms).
3. **Workers share the directory walk to overlap kernel calls.** Searching a
   large source tree is mostly system calls: roughly 95% of CPU time is
   spent in the kernel opening, reading, and closing files. Workers pull
   directory-read and file-batch tasks from one shared queue ordered like
   GNU grep's traversal, keeping dozens of system calls in flight at once.
   With cold file caches on local NVMe, scanning the kernel tree takes
   1.28 s versus 2.00 s for default ripgrep (1.31 s at `-j 32`) and 18.8 s
   for GNU grep.
4. **Literal pre-filters shield slow regex engines.** Before running PCRE2
   (`-P`), back-references (`\1`), or a large `-E -f` regex list,
   Supercharged grep scans for plain text that every match must contain and
   sends only candidate lines to the regex engine. In the PCRE2 benchmark,
   that required word is `struct`, which appears on only 6.5% of kernel
   lines (~1 in 15). Stock GNU grep already did this for ordinary regexes,
   but not for these three cases.
5. **SIMD and table lookups speed up the inner loops.** Four hot paths run
   faster even on a single thread:
   - AVX2 instructions scan for newlines, NUL bytes, and literal strings 32
     bytes at a time. Builds without AVX2 (such as Apple Silicon) fall back
     to plain C loops and `memchr`, so they see smaller gains.
   - Fixed-string word lists (`-F -f`) use an AVX2 filter for up to 32
     words, and a single-pass state table (Aho-Corasick) with a sampling
     pre-filter for larger sets. Searching 1,000 words on 1 thread drops
     from 17.0 s in GNU grep to 2.87 s (and 157 ms on 32 threads).
   - Case-insensitive UTF-8 search (`-i`) stays on the fast fixed-string
     path. Stock GNU grep abandons that path whenever a pattern contains
     `i` or `s`, because Turkish `ı` and Latin long `ſ` fold to ASCII `i`
     and `s`; Supercharged grep checks those two characters separately.
   - Single plain regexes like `grep -E foo` promote to the fixed-string
     matcher (stock GNU grep does this only for two or more patterns).
6. **Small searches skip the thread pool.** Spawning 32 threads costs more
   than searching a small file, so the main thread searches small inputs
   directly and creates worker threads only when there is parallel work to
   share.

**What we tried that didn't help:** alternative allocators (`jemalloc`,
`tcmalloc`, and `mimalloc` gave no speedup and raised memory use),
profile-guided optimization (no gain on syscall-heavy tree walks), and more
than 32 threads (tree searches slow down at 64 threads and above).

## 📦 Install

Building from source requires a C11 compiler with POSIX threads (GCC or
Clang), the GNU autotools, and optionally PCRE2 for `-P`.

### 🐧 Linux (x86-64)

1. Install the build dependencies (Debian/Ubuntu shown; adjust package
   names for your distribution):

```bash
sudo apt update
sudo apt install build-essential git autoconf automake autopoint gettext gperf \
  texinfo pkgconf wget xz-utils libpcre2-dev
```

If `apt` prints `Unable to locate package`, your local package lists are
missing or stale; running `sudo apt update` first fixes that.

2. Clone, build, and install:

```bash
git clone --recurse-submodules https://github.com/dtwlin/grep.git
cd grep
./bootstrap --skip-po
./configure CFLAGS='-O3 -march=native -flto=auto -fno-plt -fomit-frame-pointer -falign-functions=32 -falign-loops=32'
make -j"$(nproc)"
make check                # optional (~2 min): GNU grep test suite + parallel tests
sudo make install         # installs /usr/local/bin/grep, ahead of /usr/bin/grep on most PATHs
hash -r && grep --version # last line should start with "Supercharged grep"
```

`-march=native` enables AVX2 for the current CPU (`-mavx2` works too). Drop
`-march=native` when building a portable binary for older x86-64 machines.

### 🍎 macOS (experimental)

macOS builds require the Xcode Command Line Tools (`xcode-select --install`)
and [Homebrew](https://brew.sh).

1. Install the build dependencies and add Homebrew's keg-only tools to your
   current shell:

```bash
brew install autoconf automake gettext gperf texinfo pkg-config wget xz pcre2
export PATH="$(brew --prefix texinfo)/bin:$(brew --prefix gettext)/bin:$PATH"
export ACLOCAL_PATH="$(brew --prefix)/share/aclocal"
```

2. Clone, build, and install:

```bash
git clone --recurse-submodules https://github.com/dtwlin/grep.git
cd grep
./bootstrap --skip-po
./configure CFLAGS='-O3'
make -j"$(sysctl -n hw.ncpu)"
make check                # optional: test suite
sudo make install         # installs /usr/local/bin/grep
hash -r && grep --version # last line should start with "Supercharged grep"
```

On Intel Macs with AVX2, pass `CFLAGS='-O3 -march=native'` to `./configure`.

### 🛠️ Install options

Use these options to install without root access or revert to your system
`grep`:

- **Install without `sudo`:** pass `--prefix="$HOME/.local"` to
  `./configure`, run `make install`, and place `~/.local/bin` before
  `/usr/bin` in `PATH`.
- **Uninstall:** run `sudo make uninstall` (or `make uninstall` for a
  `~/.local` build) from the build directory.

## ⚙️ Tuning

Supercharged grep uses up to 32 threads, capped at the CPUs available to the
process. Set `GREP_THREADS` to override that limit (output and line order
stay identical):

```bash
GREP_THREADS=8 grep -rn pattern .   # use 8 threads
GREP_THREADS=1 grep -rn pattern .   # single-threaded
```

**For contributors:** `make check` also builds three uninstalled test
binaries: `src/dfa-prefilter-test`, `src/grep-hooks`, and `src/grep-shrunk`.
The last two enable `-DGREP_TEST_HOOKS` (compiled out of the installed
`grep`), which reads `GREP_DELAY_AT` to inject thread-handoff delays,
`GREP_ROUTE_LOG` to log which search path each input took, and
`GREP_PREFILTER_LOG` to log the pre-filters extracted per regex. See
`src/grep-test-hooks.h`, `src/grep-tunables.h`, and the speed gates in
[`benchmarks/refactor/`](benchmarks/refactor/README.md).

## ⚠️ Honest notes

Keep these trade-offs and edge cases in mind:

- **It trades CPU and memory for wall-clock speed.** Whole-tree searches use
  more total CPU-seconds and buffer per-file output in memory — staying at
  5–7 MB peak RSS on typical tree scans (`T-01`/`T-04`/`T-09`) but reaching
  ~65 MB on very dense 1.3M-line output (`T-05`), while GNU grep, ripgrep,
  and ugrep stay at 5–15 MB. Lower `GREP_THREADS` on shared machines.
- **Thread-matched ripgrep still wins a few cases.** At 32 threads
  (`rg -j 32`), ripgrep 16.0.0 wins 4 of the 59 scenarios: only-matching
  (`T-18`, 156 ms vs 148 ms), glob include `*.c` (`T-22`, 75 ms vs 71 ms),
  immediate quiet tree exit (`T-25b`, 8.9 ms vs 5.7 ms), and a bare
  `grep -r` without `--exclude-dir=.git` where `grep` scans 6.5 GB of `.git`
  data that ripgrep skips (`U-02`, 188 ms vs 161 ms). On cold local NVMe
  cache at matched 32 threads, all three multi-threaded tools saturate
  storage bandwidth within 3% (1.28 s vs 1.31 s). In the 1–72-thread sweep
  of 9 scenarios, ugrep wins none.
- **Piped input is the one place GNU grep itself isn't deterministic.** When
  data from a pipe contains NUL bytes or invalid text, stock GNU grep's
  output can vary with `read` chunk sizes. Supercharged grep produces
  consistent output matching GNU grep on full buffers; counts, file lists,
  and exit codes (`-c`, `-l`, `-L`, `-q`) always match.
- **Linux first; macOS is experimental.** Every benchmark number comes from
  Linux x86-64 with AVX2. The macOS build has not been tested on Apple
  hardware yet — please report issues if you try it.
- **You own updates.** Installing `/usr/local/bin/grep` shadows your
  distro's `grep`, so upstream GNU grep fixes arrive only when you rebuild.

## 🙏 Credits & license

Supercharged grep is a modified version of [GNU grep](https://www.gnu.org/software/grep/), forked from upstream commit [`e187ca5`](https://git.savannah.gnu.org/cgit/grep.git/commit/?id=e187ca53198c7aafb28da64da86d1bd59244c3cc) (shortly after 3.12) and changed in 2026; the git history records every change. It keeps GNU grep's license, [GPLv3 or later](COPYING), and upstream's documentation (`README`, `NEWS`, `doc/`) still applies because the user-facing behaviour is unchanged.

Found an output difference from GNU grep? Re-run with `GREP_THREADS=1`, then
open a [GitHub issue](https://github.com/dtwlin/grep/issues) or email
<dtwlin@gmail.com> (the address `grep --help` prints) with the command,
`grep --version`, and a sample input if you can share one. Please do not
report issues with this fork to the upstream GNU grep maintainers.
Benchmarks compare against
[ripgrep](https://github.com/BurntSushi/ripgrep) 16.0.0, whose design
inspired several techniques here, and
[ugrep](https://github.com/Genivia/ugrep) 7.8.5.

## 🤝 Acknowledgement

Supercharged grep was created by Argon using [Antigravity](https://antigravity.google/).

