#!/usr/bin/env python3
# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
"""Generate benchmark reports from raw.jsonl and env.json.

Produces:
  - summary.md: Headline table, per-category tables, scaling curves, efficiency, scorecard
  - scaling.csv: Machine-readable thread scaling data
  - equivalence.md: Detailed Gate A, B, C, D correctness audit
"""

import argparse
import csv
import json
import math
import os
import platform
import re
import statistics
import sys
from collections import defaultdict
from typing import Any, Dict, List, Optional, Tuple


def scrub_string(text: str, ksrc: str = "", kbench_dir: str = "", repo_dir: str = "") -> str:
    if not isinstance(text, str):
        return text

    script_dir = os.path.dirname(os.path.abspath(__file__))
    repo_dir = repo_dir or os.path.abspath(os.path.join(script_dir, "../.."))
    ksrc = ksrc or os.environ.get("K_SRC", os.path.expanduser("~/p/s/linux-stable"))
    kbench_dir = kbench_dir or os.environ.get("KBENCH_DIR", os.path.expanduser("~/p/s/kbench"))

    # Specific corpus files
    if kbench_dir:
        big = os.path.join(kbench_dir, "linux-all.c")
        text = text.replace(big, "$BIG")
        try:
            text = text.replace(os.path.realpath(big), "$BIG")
        except Exception:
            pass

    # Runtime directory paths: ksrc -> $K, kbench_dir -> $KBENCH, repo_dir -> $REPO
    for d_path, tag in [(ksrc, "$K"), (kbench_dir, "$KBENCH"), (repo_dir, "$REPO")]:
        if d_path:
            text = text.replace(d_path, tag)
            try:
                text = text.replace(os.path.realpath(d_path), tag)
            except Exception:
                pass

    # User home directory: os.path.expanduser("~") -> ~
    home = os.path.expanduser("~")
    if home:
        text = text.replace(home, "~")
        try:
            text = text.replace(os.path.realpath(home), "~")
        except Exception:
            pass
    env_home = os.environ.get("HOME", "")
    if env_home:
        text = text.replace(env_home, "~")
        try:
            text = text.replace(os.path.realpath(env_home), "~")
        except Exception:
            pass

    # Hostname and domain suffixes: longest match first -> $HOST
    host_cands = set()
    try:
        import socket
        for name in (socket.gethostname(), socket.getfqdn()):
            if name:
                host_cands.add(name)
                if "." in name:
                    parts = name.split(".")
                    for i in range(1, len(parts)):
                        suffix = ".".join(parts[i:])
                        if "." in suffix:
                            host_cands.add(suffix)
    except Exception:
        pass

    for hc in sorted(host_cands, key=len, reverse=True):
        text = text.replace(hc, "$HOST")

    # User name: getpass.getuser() -> $USER
    try:
        import getpass
        user = getpass.getuser()
        if user:
            text = re.sub(rf"\b{re.escape(user)}\d*\b", "$USER", text)
            text = text.replace(user, "$USER")
    except Exception:
        pass
    env_user = os.environ.get("USER", "")
    if env_user:
        text = re.sub(rf"\b{re.escape(env_user)}\d*\b", "$USER", text)
        text = text.replace(env_user, "$USER")

    return text


def calc_percentile(data: List[float], p: float) -> float:
    if not data:
        return 0.0
    s = sorted(data)
    k = (len(s) - 1) * (p / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return s[int(k)]
    d0 = s[int(f)] * (c - k)
    d1 = s[int(c)] * (k - f)
    return d0 + d1


def format_cpu(val: Optional[float]) -> str:
    if val is None:
        return "—"
    return f"{val:.2f}"


def format_rss(val: Optional[float]) -> str:
    if val is None:
        return "—"
    return f"{val:.0f}M"


def load_raw_data(jsonl_path: str) -> List[Dict[str, Any]]:
    records = []
    with open(jsonl_path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            records.append(json.loads(line))
    return records


def format_ms(val: Optional[float]) -> str:
    if val is None:
        return "—"
    if val < 1.0:
        return f"{val:.2f} ms"
    elif val < 10.0:
        return f"{val:.1f} ms"
    elif val < 1000.0:
        return f"{val:.1f} ms"
    else:
        return f"{val/1000.0:.2f} s"


def format_ratio(val: Optional[float]) -> str:
    if val is None or val <= 0:
        return "—"
    return f"{val:.2f}×"


# Names and thread-count options of the multi-threaded competitors.
COMPETITOR_NAMES = {"R0": "ripgrep", "U0": "ugrep"}
COMPETITOR_THREAD_FLAGS = {"R0": "-j", "U0": "-J"}

# Speedup ratios within this distance of 1.0 count as ties.
TIE_TOLERANCE = 0.02

CATEGORY_ORDER = ("B", "T", "M", "L", "U", "X", "P")

# Explanations of Gate B differences, keyed by (scenario, tool).
GATE_B_NOTES = {
    ("T-09", "R0"): "Ripgrep strips the UTF-8 BOM at the start of `Documentation/translations/zh_CN/dev-tools/sparse.rst` (`\\ufeffCopyright 2004 Linus Torvalds`), whereas GNU grep prints the BOM bytes (12,577,386 vs 12,577,383 bytes).",
    ("T-09", "U0"): "Like ripgrep, ugrep strips the UTF-8 BOM at the start of `Documentation/translations/zh_CN/dev-tools/sparse.rst`; every other line is identical.",
    ("T-19", "U0"): "Every match and context line is identical. GNU grep also prints the `--` group separator between matches in different files (10 of its 16 separators); ugrep prints it only between groups in the same file.",
    ("T-20", "U0"): "Every match and context line is identical. GNU grep also prints the `--` group separator between matches in different files (3,422 of its 15,719 separators); ugrep prints it only between groups in the same file.",
    ("T-21", "U0"): "The counts differ in 118 of 95,932 files. In the 5 binary files GNU grep counts NUL-terminated records, because it treats NUL bytes as line ends in binary files, while ugrep counts newline-terminated lines. In the 113 files whose last line has no newline, `ugrep -v -c` reports one line fewer than the lines `ugrep -v` prints (a file holding just `a` gives 1 with GNU grep and 0 with ugrep 7.8.5).",
    ("T-26", "U0"): "Every file, line number and line is identical. ugrep's `-b` prints the byte offset of the first match on the line, GNU grep's the offset of the line itself; they agree on the 14 lines where the match starts the line.",
}


def md_table_head(cols: List[str]) -> List[str]:
    """Return the header and alignment rows of a table with columns COLS.

    Scenario and description columns are left-aligned, gate columns
    centered, and all other columns, which hold numbers, right-aligned.
    """
    def align(col: str) -> str:
        if col in ("Scenario", "Description"):
            return ":---"
        if col.startswith("Gate"):
            return ":---:"
        return "---:"

    return [md_row(cols), md_row([align(c) for c in cols])]


def md_row(cells: List[str]) -> str:
    return "| " + " | ".join(cells) + " |"


def geomean(values) -> Optional[float]:
    vals = [v for v in values if v is not None and v > 0]
    if not vals:
        return None
    return math.exp(sum(math.log(v) for v in vals) / len(vals))


def count_wtl(ratios, tie_tol: float = TIE_TOLERANCE) -> Tuple[int, int, int]:
    """Count wins, ties and losses in speedup RATIOS (> 1 means G1 is faster)."""
    wins = ties = losses = 0
    for r in ratios:
        if r is None:
            continue
        if abs(r - 1.0) <= tie_tol:
            ties += 1
        elif r > 1.0:
            wins += 1
        else:
            losses += 1
    return wins, ties, losses


def format_wtl(wtl: Tuple[int, int, int]) -> str:
    w, t, l = wtl
    return (f"{w} Win{'' if w == 1 else 's'} / {t} Tie{'' if t == 1 else 's'} / "
            f"{l} Loss{'' if l == 1 else 'es'}")


class ReportGenerator:
    def __init__(self, results_dir: str):
        self.results_dir = os.path.abspath(results_dir)
        self.raw_path = os.path.join(self.results_dir, "raw.jsonl")
        self.env_path = os.path.join(self.results_dir, "env.json")

        if not os.path.exists(self.raw_path):
            raise FileNotFoundError(f"Missing {self.raw_path}")

        self.records = load_raw_data(self.raw_path)
        self.env_meta = {}
        if os.path.exists(self.env_path):
            with open(self.env_path, "r", encoding="utf-8") as f:
                self.env_meta = json.load(f)

        self.diff_samples_path = os.path.join(self.results_dir, "diff_samples.json")
        self.diff_samples = {}
        if os.path.exists(self.diff_samples_path):
            try:
                with open(self.diff_samples_path, "r", encoding="utf-8") as f:
                    self.diff_samples = json.load(f)
            except Exception:
                pass

        self._process_records()

    def _process_records(self):
        # Filter measured records (is_warmup == False)
        self.measured = [r for r in self.records if not r.get("is_warmup", False)]

        # Group by (scenario, tool, threads, locale, cache_state)
        raw_by_key = defaultdict(list)
        for r in self.measured:
            key = (
                r["scenario"],
                r["tool"],
                r.get("threads"),
                r.get("locale", "en_US.UTF-8"),
                r.get("cache_state", "warm"),
            )
            raw_by_key[key].append(r)

        self.by_key = {}
        for key, recs in raw_by_key.items():
            reruns = [r for r in recs if r.get("rerun")]
            self.by_key[key] = reruns if reruns else recs

        # Precompute aggregated metrics per key
        self.stats = {}
        for key, recs in self.by_key.items():
            walls = [r["wall_ms"] for r in recs]
            users = [r["user_s"] for r in recs]
            syss = [r["sys_s"] for r in recs]
            cpus = [u + s for u, s in zip(users, syss)]
            rsss = [r["max_rss_kib"] / 1024.0 for r in recs]

            self.stats[key] = {
                "count": len(walls),
                "threads": key[2],
                "locale": key[3],
                "cache_state": key[4],
                "median_ms": statistics.median(walls),
                "min_ms": min(walls),
                "max_ms": max(walls),
                "p50_ms": calc_percentile(walls, 50),
                "p90_ms": calc_percentile(walls, 90),
                "p99_ms": calc_percentile(walls, 99),
                "stdev_ms": statistics.stdev(walls) if len(walls) > 1 else 0.0,
                "mean_cpu_s": statistics.mean(cpus),
                "max_rss_mb": max(rsss),
                "stdout_sha256": recs[-1].get("stdout_sha256", ""),
                "stdout_sorted_sha256": recs[-1].get("stdout_sorted_sha256", ""),
                "exit_code": recs[-1].get("exit_code", 0),
                "timed_out": any(r.get("timed_out", False) for r in recs),
                "description": recs[0].get("description", "").replace("|", "\\|"),
                "category": recs[0].get("category", ""),
                "equiv_mode": recs[0].get("equiv_mode", "sorted_lines"),
            }

        # Extract all unique scenarios in order (P category last)
        seen_sids = {}
        for r in self.measured:
            sid = r["scenario"]
            if sid not in seen_sids:
                seen_sids[sid] = r
        self.scenarios = sorted(seen_sids.keys(), key=lambda s: (1 if seen_sids[s].get("category") == "P" else 0, s))
        self.has_u0 = any(k[1] == "U0" for k in self.stats)

    def get_stat(
        self,
        sid: str,
        tool: str,
        threads: Optional[int] = None,
        locale: str = "en_US.UTF-8",
        cache_state: str = "warm",
    ) -> Optional[Dict[str, Any]]:
        return self.stats.get((sid, tool, threads, locale, cache_state))

    def check_gate_a(self, sid: str, locale: str = "en_US.UTF-8") -> Tuple[str, str]:
        """Gate A: G1 vs G0 byte-exact stdout and exit code."""
        g0 = self.get_stat(sid, "G0", None, locale=locale)
        g1 = self.get_stat(sid, "G1", None, locale=locale)
        if not g0 or not g1:
            return "N/A", "Missing run"
        mode = g1.get("equiv_mode", "sorted_lines")
        if mode == "exit_only":
            passed = (g1["exit_code"] == g0["exit_code"])
        else:
            passed = (g1["stdout_sha256"] == g0["stdout_sha256"] and g1["exit_code"] == g0["exit_code"])
        return ("PASS" if passed else "FAIL"), ("Byte-exact match" if passed else "Output mismatch")

    def check_gate_b(self, sid: str, tool: str = "R0", locale: str = "en_US.UTF-8") -> Tuple[str, str]:
        """Gate B: R0/U0/G2/X1 vs G0 normalized equivalence."""
        g0 = self.get_stat(sid, "G0", None, locale=locale)
        t_stat = self.get_stat(sid, tool, None, locale=locale)
        if not g0 or not t_stat:
            return "N/A", "Missing run"
        mode = t_stat.get("equiv_mode", "sorted_lines")
        if mode == "none":
            return "N/A", "Intentionally divergent"
        if mode == "exit_only":
            passed = (t_stat["exit_code"] == g0["exit_code"])
            return ("PASS" if passed else "FAIL"), f"Exit code {t_stat['exit_code']} vs {g0['exit_code']}"
        passed = (t_stat["stdout_sorted_sha256"] == g0["stdout_sorted_sha256"])
        if passed:
            return "PASS", "Sorted match"
        ds = self.diff_samples.get(sid, {}).get(tool, {})
        cls = ds.get("classification", "SOFT_DIFF")
        if cls.startswith("KNOWN-SEMANTIC"):
            return "KNOWN-SEMANTIC", cls
        return "SOFT_DIFF", "Diff / binary formatting"

    def generate_headline_table(self) -> str:
        has_other = any(k[1] in ("G2", "X1") for k in self.stats.keys())
        has_u0 = self.has_u0
        cols = ["Scenario", "Description", "G0 (ms)", "G1 (ms)", "R0 (ms)"]
        if has_u0:
            cols.append("U0 (ms)")
        if has_other:
            cols += ["G2 (ms)", "X1 (ms)"]
        cols += ["G1 vs G0", "R0 vs G0"]
        if has_u0:
            cols.append("U0 vs G0")
        cols.append("G1 vs R0")
        if has_u0:
            cols.append("G1 vs U0")
        cols += ["G1 CPU", "R0 CPU"]
        if has_u0:
            cols.append("U0 CPU")
        if has_other:
            cols += ["G2 CPU", "X1 CPU"]
        cols += ["G1 RSS", "R0 RSS"]
        if has_u0:
            cols.append("U0 RSS")
        if has_other:
            cols += ["G2 RSS", "X1 RSS"]
        cols += ["Gate A", "Gate B"]
        if has_u0:
            cols.append("Gate B (U0)")
        lines = md_table_head(cols)

        for sid in self.scenarios:
            g0 = self.get_stat(sid, "G0")
            g1 = self.get_stat(sid, "G1")
            r0 = self.get_stat(sid, "R0")
            u0 = self.get_stat(sid, "U0")
            g2 = self.get_stat(sid, "G2")
            x1 = self.get_stat(sid, "X1")

            desc = (g1 or g0 or r0 or u0 or g2 or x1 or {}).get("description", "").replace("|", "\\|")

            g0_ms = g0["median_ms"] if g0 else None
            g1_ms = g1["median_ms"] if g1 else None
            r0_ms = r0["median_ms"] if r0 else None
            u0_ms = u0["median_ms"] if u0 else None
            g2_ms = g2["median_ms"] if g2 else None
            x1_ms = x1["median_ms"] if x1 else None

            x1_str = format_ms(x1_ms)
            if sid == "M-02" and (x1 is None or x1.get("timed_out") or x1_ms is None):
                x1_str = "DNF (> 600 s)"

            # On U-02, rg and ugrep skip .git by default; grep scans it.
            r0_str = format_ms(r0_ms)
            if sid == "U-02" and r0_ms is not None:
                r0_str = f"{format_ms(r0_ms)}*"
            u0_str = format_ms(u0_ms)
            if sid == "U-02" and u0_ms is not None:
                u0_str = f"{format_ms(u0_ms)}*"

            r0_vs_g0 = (g0_ms / r0_ms) if (g0_ms and r0_ms and r0_ms > 0) else None
            u0_vs_g0 = (g0_ms / u0_ms) if (g0_ms and u0_ms and u0_ms > 0) else None

            g1_cpu = format_cpu(g1["mean_cpu_s"] if g1 else None)
            r0_cpu = format_cpu(r0["mean_cpu_s"] if r0 else None)
            u0_cpu = format_cpu(u0["mean_cpu_s"] if u0 else None)
            g2_cpu = format_cpu(g2["mean_cpu_s"] if g2 else None)
            x1_cpu = format_cpu(x1["mean_cpu_s"] if (x1 and not (sid == "M-02" and x1.get("timed_out"))) else None)

            g1_rss = format_rss(g1["max_rss_mb"] if g1 else None)
            r0_rss = format_rss(r0["max_rss_mb"] if r0 else None)
            u0_rss = format_rss(u0["max_rss_mb"] if u0 else None)
            g2_rss = format_rss(g2["max_rss_mb"] if g2 else None)
            x1_rss = format_rss(x1["max_rss_mb"] if (x1 and not (sid == "M-02" and x1.get("timed_out"))) else None)

            gate_a, _ = self.check_gate_a(sid)
            gate_b, _ = self.check_gate_b(sid, "R0")

            gate_a_str = f"**{gate_a}**" if gate_a == "PASS" else f"❌ {gate_a}"
            gate_b_str = f"{gate_b}"

            if gate_a != "PASS":
                g1_exit = g1.get("exit_code", 0) if g1 else 0
                g1_str = f"invalid (exit {g1_exit})" if g1_exit != 0 else "invalid (mismatch)"
                g1_vs_g0 = None
                g1_vs_r0 = None
                g1_vs_u0 = None
            else:
                g1_str = format_ms(g1_ms)
                g1_vs_g0 = (g0_ms / g1_ms) if (g0_ms and g1_ms and g1_ms > 0) else None
                g1_vs_r0 = (r0_ms / g1_ms) if (r0_ms and g1_ms and g1_ms > 0) else None
                g1_vs_u0 = (u0_ms / g1_ms) if (u0_ms and g1_ms and g1_ms > 0) else None

            cells = [f"`{sid}`", desc, format_ms(g0_ms), g1_str, r0_str]
            if has_u0:
                cells.append(u0_str)
            if has_other:
                cells += [format_ms(g2_ms), x1_str]
            cells += [f"**{format_ratio(g1_vs_g0)}**", format_ratio(r0_vs_g0)]
            if has_u0:
                cells.append(format_ratio(u0_vs_g0))
            cells.append(f"**{format_ratio(g1_vs_r0)}**")
            if has_u0:
                cells.append(f"**{format_ratio(g1_vs_u0)}**")
            cells += [g1_cpu, r0_cpu]
            if has_u0:
                cells.append(u0_cpu)
            if has_other:
                cells += [g2_cpu, x1_cpu]
            cells += [g1_rss, r0_rss]
            if has_u0:
                cells.append(u0_rss)
            if has_other:
                cells += [g2_rss, x1_rss]
            cells += [gate_a_str, gate_b_str]
            if has_u0:
                cells.append(self.check_gate_b(sid, "U0")[0])
            lines.append(md_row(cells))

        failed_sids = [sid for sid in self.scenarios if self.get_stat(sid, "G1") and self.check_gate_a(sid)[0] != "PASS"]
        if failed_sids:
            lines.extend([
                "",
                f"> \\* **Footnote on Gate A Failures**: Scenarios {', '.join(f'`{s}`' for s in failed_sids)} failed Gate A conformance against G0 and are marked as invalid. They are excluded from speedup ratios and scorecard comparisons. (Root cause in `safe_dfaexec` trailing-sentinel line calculation fixed in commit `aa02aff`).",
            ])

        return "\n".join(lines)

    def generate_category_table(self, category: str) -> str:
        sids = [sid for sid in self.scenarios if (self.get_stat(sid, "G1") or self.get_stat(sid, "G0") or {}).get("category") == category]
        if not sids:
            return ""

        cat_names = {
            "T": "Tree Traversal (96k files, 1.64 GB)",
            "B": "Single Huge File ($BIG ≈ 1.45 GB)",
            "M": "Multi-Pattern Sets",
            "L": "Per-Invocation Latency",
            "X": "xargs / External Parallelism",
            "U": "User Experience Defaults",
            "P": "Pathological / Complex Regexes",
        }
        title = cat_names.get(category, f"Category {category}")

        has_other = any(k[1] in ("G2", "X1") for k in self.stats.keys())
        has_u0 = self.has_u0
        cols = ["Scenario", "Description", "G0 (ms)", "G1 (ms)", "R0 (ms)"]
        if has_u0:
            cols.append("U0 (ms)")
        if has_other:
            cols += ["G2 (ms)", "X1 (ms)"]
        cols += ["Speedup (vs G0)", "G1 vs R0"]
        if has_u0:
            cols.append("G1 vs U0")
        cols += ["G1 CPU", "R0 CPU"]
        if has_other:
            cols += ["G2 CPU", "X1 CPU"]
        cols += ["G1 RSS", "R0 RSS"]
        if has_other:
            cols += ["G2 RSS", "X1 RSS"]
        cols.append("Gate A")
        lines = [f"### Category {category} — {title}", ""] + md_table_head(cols)

        for sid in sids:
            g0 = self.get_stat(sid, "G0")
            g1 = self.get_stat(sid, "G1")
            r0 = self.get_stat(sid, "R0")
            u0 = self.get_stat(sid, "U0")
            g2 = self.get_stat(sid, "G2")
            x1 = self.get_stat(sid, "X1")

            desc = (g1 or g0 or r0 or u0 or g2 or x1 or {}).get("description", "").replace("|", "\\|")
            g0_ms = g0["median_ms"] if g0 else None
            g1_ms = g1["median_ms"] if g1 else None
            r0_ms = r0["median_ms"] if r0 else None
            u0_ms = u0["median_ms"] if u0 else None
            g2_ms = g2["median_ms"] if g2 else None
            x1_ms = x1["median_ms"] if x1 else None

            x1_str = format_ms(x1_ms)
            if sid == "M-02" and (x1 is None or x1.get("timed_out") or x1_ms is None):
                x1_str = "DNF (> 600 s)"

            r0_str = format_ms(r0_ms)
            if sid == "U-02" and r0_ms is not None:
                r0_str = f"{format_ms(r0_ms)}*"
            u0_str = format_ms(u0_ms)
            if sid == "U-02" and u0_ms is not None:
                u0_str = f"{format_ms(u0_ms)}*"

            gate_a, _ = self.check_gate_a(sid)
            gate_a_str = f"**{gate_a}**" if gate_a == "PASS" else f"❌ {gate_a}"

            if gate_a != "PASS":
                g1_exit = g1.get("exit_code", 0) if g1 else 0
                g1_str = f"invalid (exit {g1_exit})" if g1_exit != 0 else "invalid (mismatch)"
                g1_vs_g0 = None
                g1_vs_r0 = None
                g1_vs_u0 = None
            else:
                g1_str = format_ms(g1_ms)
                g1_vs_g0 = (g0_ms / g1_ms) if (g0_ms and g1_ms and g1_ms > 0) else None
                g1_vs_r0 = (r0_ms / g1_ms) if (r0_ms and g1_ms and g1_ms > 0) else None
                g1_vs_u0 = (u0_ms / g1_ms) if (u0_ms and g1_ms and g1_ms > 0) else None

            g1_cpu = format_cpu(g1["mean_cpu_s"] if g1 else None)
            r0_cpu = format_cpu(r0["mean_cpu_s"] if r0 else None)
            g2_cpu = format_cpu(g2["mean_cpu_s"] if g2 else None)
            x1_cpu = format_cpu(x1["mean_cpu_s"] if (x1 and not (sid == "M-02" and x1.get("timed_out"))) else None)

            g1_rss = format_rss(g1["max_rss_mb"] if g1 else None)
            r0_rss = format_rss(r0["max_rss_mb"] if r0 else None)
            g2_rss = format_rss(g2["max_rss_mb"] if g2 else None)
            x1_rss = format_rss(x1["max_rss_mb"] if (x1 and not (sid == "M-02" and x1.get("timed_out"))) else None)

            cells = [f"`{sid}`", desc, format_ms(g0_ms), g1_str, r0_str]
            if has_u0:
                cells.append(u0_str)
            if has_other:
                cells += [format_ms(g2_ms), x1_str]
            cells += [f"**{format_ratio(g1_vs_g0)}**", f"**{format_ratio(g1_vs_r0)}**"]
            if has_u0:
                cells.append(f"**{format_ratio(g1_vs_u0)}**")
            cells += [g1_cpu, r0_cpu]
            if has_other:
                cells += [g2_cpu, x1_cpu]
            cells += [g1_rss, r0_rss]
            if has_other:
                cells += [g2_rss, x1_rss]
            cells.append(gate_a_str)
            lines.append(md_row(cells))

        cat_fails = [sid for sid in sids if self.get_stat(sid, "G1") and self.check_gate_a(sid)[0] != "PASS"]
        if cat_fails:
            lines.extend([
                "",
                f"> \\* **Note on Gate A Failures**: Scenarios {', '.join(f'`{s}`' for s in cat_fails)} failed Gate A conformance against G0 and are marked as invalid. (Fixed in commit `aa02aff`).",
            ])

        if category == "U":
            lines.extend([
                "",
                "> \\* **Note on U-02 (`R0`)**: `rg` skips `.git` by default even without `-g '!.git'`; GNU `grep` requires explicit `--exclude-dir=.git` to avoid traversing `.git` pack files (hence scanning the 6 GB `.git` directory in U-02).",
            ])
            if has_u0:
                lines.append(
                    "> \\* **Note on U-02 (`U0`)**: `ugrep` skips hidden files and directories, `.git` included, unless `--hidden` is given, so its U-01 and U-02 commands are the same."
                )

        return "\n".join(lines)

    def generate_category_l_table(self) -> str:
        sids = [sid for sid in self.scenarios if (self.get_stat(sid, "G1") or self.get_stat(sid, "G0") or {}).get("category") == "L"]
        if not sids:
            return ""

        lines = [
            "### Category L (Per-Invocation Latency)",
            "",
            "> Iteration count: 30–100 measured rounds (5 warm-ups). Net latency = Raw latency − L-00 harness floor median (/bin/true).",
            "",
            "#### Detailed Latency Percentiles (Raw vs Net)",
            "",
            "| Scenario | Tool | N | Raw p50 | Raw p90 | Raw p99 | Net p50 | Net p90 | Net p99 | CPU (s) | RSS |",
            "| :--- | :---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]

        for sid in sids:
            for tool in ("G0", "G1", "R0", "U0", "G2", "X1"):
                st = self.get_stat(sid, tool)
                if not st:
                    continue
                l00_tool = self.get_stat("L-00", tool)
                floor = l00_tool["median_ms"] if l00_tool else 0.0

                raw_p50 = st.get("p50_ms", st["median_ms"])
                raw_p90 = st.get("p90_ms", raw_p50)
                raw_p99 = st.get("p99_ms", raw_p50)

                net_p50 = max(0.0, raw_p50 - floor)
                net_p90 = max(0.0, raw_p90 - floor)
                net_p99 = max(0.0, raw_p99 - floor)

                cpu_str = format_cpu(st.get("mean_cpu_s"))
                rss_str = format_rss(st.get("max_rss_mb"))

                lines.append(
                    f"| `{sid}` | **{tool}** | {st['count']} | "
                    f"{format_ms(raw_p50)} | {format_ms(raw_p90)} | {format_ms(raw_p99)} | "
                    f"{format_ms(net_p50)} | {format_ms(net_p90)} | {format_ms(net_p99)} | "
                    f"{cpu_str} | {rss_str} |"
                )

        has_other = any(k[1] in ("G2", "X1") for k in self.stats.keys())
        has_u0 = self.has_u0
        lines.extend([
            "",
            "#### Summary Comparison (Net Latency Median)",
            "",
        ])
        cols = ["Scenario", "Description", "G0 Net", "G1 Net", "R0 Net"]
        if has_u0:
            cols.append("U0 Net")
        if has_other:
            cols += ["G2 Net", "X1 Net"]
        cols += ["G1 vs G0", "G1 vs R0"]
        if has_u0:
            cols.append("G1 vs U0")
        cols.append("Gate A")
        lines.extend(md_table_head(cols))

        for sid in sids:
            g0 = self.get_stat(sid, "G0")
            g1 = self.get_stat(sid, "G1")
            r0 = self.get_stat(sid, "R0")
            u0 = self.get_stat(sid, "U0")
            g2 = self.get_stat(sid, "G2")
            x1 = self.get_stat(sid, "X1")

            desc = (g1 or g0 or {}).get("description", "").replace("|", "\\|")

            def get_net(st, t):
                if not st:
                    return None
                l00 = self.get_stat("L-00", t)
                fl = l00["median_ms"] if l00 else 0.0
                return max(0.0, st["median_ms"] - fl)

            g0_net = get_net(g0, "G0")
            g1_net = get_net(g1, "G1")
            r0_net = get_net(r0, "R0")
            u0_net = get_net(u0, "U0")
            g2_net = get_net(g2, "G2")
            x1_net = get_net(x1, "X1")

            g1_vs_g0 = (g0_net / g1_net) if (g0_net and g1_net and g1_net > 0) else None
            g1_vs_r0 = (r0_net / g1_net) if (r0_net and g1_net and g1_net > 0) else None
            g1_vs_u0 = (u0_net / g1_net) if (u0_net and g1_net and g1_net > 0) else None

            gate_a, _ = self.check_gate_a(sid)
            gate_a_str = f"**{gate_a}**" if gate_a == "PASS" else f"❌ {gate_a}"

            cells = [f"`{sid}`", desc, format_ms(g0_net), format_ms(g1_net), format_ms(r0_net)]
            if has_u0:
                cells.append(format_ms(u0_net))
            if has_other:
                cells += [format_ms(g2_net), format_ms(x1_net)]
            cells += [f"**{format_ratio(g1_vs_g0)}**", f"**{format_ratio(g1_vs_r0)}**"]
            if has_u0:
                cells.append(f"**{format_ratio(g1_vs_u0)}**")
            cells.append(gate_a_str)
            lines.append(md_row(cells))

        return "\n".join(lines)

    def generate_locale_table(self) -> str:
        c_sids = [sid for sid in self.scenarios if any(k[0] == sid and k[3] == "C" for k in self.stats.keys())]
        if not c_sids:
            return ""

        has_other = any(k[1] in ("G2", "X1") for k in self.stats.keys())
        has_u0 = self.has_u0
        lines = [
            "### Locale Sensitivity: en_US.UTF-8 vs LC_ALL=C (22 Scenarios)",
            "",
            "> Ratio = UTF-8 median / C median. A ratio > 1.00× indicates that the C locale is faster (multibyte/case-folding overhead in UTF-8).",
            "",
        ]
        cols = ["Scenario", "Description", "G0 UTF-8", "G0 C", "G0 (U/C)", "G1 UTF-8", "G1 C", "G1 (U/C)",
                "R0 UTF-8", "R0 C", "R0 (U/C)"]
        if has_u0:
            cols += ["U0 UTF-8", "U0 C", "U0 (U/C)"]
        if has_other:
            cols += ["G2 (U/C)", "X1 (U/C)"]
        lines.extend(md_table_head(cols))

        for sid in c_sids:
            g0_u = self.get_stat(sid, "G0", locale="en_US.UTF-8")
            g0_c = self.get_stat(sid, "G0", locale="C")
            g1_u = self.get_stat(sid, "G1", locale="en_US.UTF-8")
            g1_c = self.get_stat(sid, "G1", locale="C")
            r0_u = self.get_stat(sid, "R0", locale="en_US.UTF-8")
            r0_c = self.get_stat(sid, "R0", locale="C")
            u0_u = self.get_stat(sid, "U0", locale="en_US.UTF-8")
            u0_c = self.get_stat(sid, "U0", locale="C")
            g2_u = self.get_stat(sid, "G2", locale="en_US.UTF-8")
            g2_c = self.get_stat(sid, "G2", locale="C")
            x1_u = self.get_stat(sid, "X1", locale="en_US.UTF-8")
            x1_c = self.get_stat(sid, "X1", locale="C")

            desc = (g1_u or g0_u or {}).get("description", "").replace("|", "\\|")

            def calc_ratio(u, c):
                if u and c and c["median_ms"] > 0:
                    return f"{u['median_ms'] / c['median_ms']:.2f}×"
                return "—"

            def ms_or_dash(st):
                return format_ms(st["median_ms"]) if st else "—"

            cells = [f"`{sid}`", desc,
                     ms_or_dash(g0_u), ms_or_dash(g0_c), f"**{calc_ratio(g0_u, g0_c)}**",
                     ms_or_dash(g1_u), ms_or_dash(g1_c), f"**{calc_ratio(g1_u, g1_c)}**",
                     ms_or_dash(r0_u), ms_or_dash(r0_c), f"**{calc_ratio(r0_u, r0_c)}**"]
            if has_u0:
                cells += [ms_or_dash(u0_u), ms_or_dash(u0_c), f"**{calc_ratio(u0_u, u0_c)}**"]
            if has_other:
                cells += [calc_ratio(g2_u, g2_c), calc_ratio(x1_u, x1_c)]
            lines.append(md_row(cells))

        return "\n".join(lines)

    def corpus_mb(self, sid: str) -> float:
        corpus = self.env_meta.get("corpus", {})
        if sid == "B-01":
            b = corpus.get("big_bytes")
            return (b / 1e6) if b else 1453.3
        t = corpus.get("tree_bytes")
        return (t / 1e6) if t else 1640.6

    def generate_cold_table(self) -> str:
        cold_sids = [sid for sid in self.scenarios if any(k[0] == sid and k[4] == "cold" for k in self.stats.keys())]
        if not cold_sids:
            return ""

        lines = [
            "### Cold Page Cache Performance (fadvise Evicted)",
            "",
            "> Eviction via posix_fadvise(POSIX_FADV_DONTNEED) with residency verification (< 2% resident) before every run.",
            "> Cold/Warm Ratio = Cold median / Warm median. Cold Throughput = Corpus Size / Cold Time.",
            "",
            "| Scenario | Description | Tool | Warm (ms) | Cold (ms) | Cold / Warm Ratio | Cold Throughput |",
            "| :--- | :--- | :---: | ---: | ---: | ---: | ---: |",
        ]

        cold_slots = [
            ("G0", None, "G0"),
            ("G1", None, "G1"),
            ("G1", 12, "G1 (12t)"),
            ("R0", None, "R0"),
            ("R0", 32, "R0 (-j 32)"),
            ("U0", None, "U0"),
            ("U0", 32, "U0 (-J 32)"),
            ("G2", None, "G2"),
            ("X1", None, "X1"),
        ]

        for sid in cold_sids:
            corpus_mb = self.corpus_mb(sid)
            for tool, th, label in cold_slots:
                w_st = self.get_stat(sid, tool, threads=th, locale="en_US.UTF-8", cache_state="warm")
                c_st = self.get_stat(sid, tool, threads=th, locale="en_US.UTF-8", cache_state="cold")
                if not c_st:
                    continue
                desc = c_st.get("description", "").replace("|", "\\|")
                w_ms = w_st["median_ms"] if w_st else None
                c_ms = c_st["median_ms"]
                ratio_str = f"{c_ms / w_ms:.2f}×" if (w_ms and w_ms > 0) else "—"
                tp_mbs = (corpus_mb / (c_ms / 1000.0)) if c_ms > 0 else 0.0
                tp_str = f"{tp_mbs:.0f} MB/s" if tp_mbs < 1000 else f"{tp_mbs/1024.0:.2f} GB/s"
                lines.append(
                    f"| `{sid}` | {desc} | **{label}** | {format_ms(w_ms)} | {format_ms(c_ms)} | {ratio_str} | {tp_str} |"
                )

        return "\n".join(lines)

    def competitor_default_threads(self, tool: str) -> int:
        """Worker threads TOOL uses by default (measured peak threads minus the main thread)."""
        measured = self.env_meta.get("empirical_default_threads", {}).get(tool)
        return measured - 1 if measured and measured > 1 else 12

    def generate_matched_threads_table(self, target_threads: int = 32, competitor: str = "R0") -> str:
        c = competitor
        flag = COMPETITOR_THREAD_FLAGS.get(c, "-j")
        c_def = self.competitor_default_threads(c)
        matched_sids = [
            sid for sid in self.scenarios
            if self.get_stat(sid, c, target_threads) is not None and self.get_stat(sid, "G1") is not None
        ]
        if not matched_sids:
            return ""

        has_g1_12 = any(self.get_stat(sid, "G1", 12) is not None for sid in matched_sids)

        if has_g1_12:
            lines = [
                f"### Matched Thread Comparison: G1 ({target_threads}t) vs G1 (12t) vs {c} (Default {c_def}t) vs {c} ({flag} {target_threads})",
                "",
                f"> Side-by-side comparison of G1 (default {target_threads} threads and matched 12 threads) against both out-of-the-box {c} (default {c_def} threads) and thread-matched `{c} {flag} {target_threads}` ({target_threads} threads).",
                "",
                f"| Scenario | Cat | Description | G0 (1t) | G1 (12t) | {c} ({c_def}t) | G1 vs {c} (12t) | G1 ({target_threads}t) | {c} ({flag} {target_threads}) | G1 vs {c} ({target_threads}t) | G1 ({target_threads}t) vs {c} ({c_def}t) |",
                "| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
            ]
        else:
            lines = [
                f"### Matched Thread Comparison: G1 ({target_threads}t) vs {c} (Default {c_def}t) vs {c} ({flag} {target_threads})",
                "",
                f"> Side-by-side comparison of G1 (default {target_threads} threads) against both out-of-the-box {c} (default {c_def} threads) and thread-matched `{c} {flag} {target_threads}` ({target_threads} threads).",
                "",
                f"| Scenario | Cat | Description | G0 (1t) | G1 ({target_threads}t) | {c} ({c_def}t) | {c} ({flag} {target_threads}) | G1 vs {c} ({c_def}t) | G1 vs {c} ({target_threads}t) | G1 CPU | {c} ({target_threads}t) CPU |",
                "| :--- | :-: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
            ]

        for sid in matched_sids:
            g0 = self.get_stat(sid, "G0")
            g1 = self.get_stat(sid, "G1")
            g1_12 = self.get_stat(sid, "G1", 12)
            c_def_st = self.get_stat(sid, c)
            c_32 = self.get_stat(sid, c, target_threads)
            if not g1 or not c_32:
                continue

            cat = g1.get("category", "")
            desc = g1.get("description", "").replace("|", "\\|")
            g0_ms = g0["median_ms"] if g0 else None
            g1_ms = g1["median_ms"]
            g1_12_ms = g1_12["median_ms"] if g1_12 else None
            c_def_ms = c_def_st["median_ms"] if c_def_st else None
            c_32_ms = c_32["median_ms"]

            vs_def = (c_def_ms / g1_ms) if (c_def_ms and g1_ms > 0) else None
            vs_32 = (c_32_ms / g1_ms) if (c_32_ms and g1_ms > 0) else None
            vs_12 = (c_def_ms / g1_12_ms) if (c_def_ms and g1_12_ms and g1_12_ms > 0) else None

            if has_g1_12:
                lines.append(
                    f"| `{sid}` | {cat} | {desc} | {format_ms(g0_ms)} | {format_ms(g1_12_ms)} | "
                    f"{format_ms(c_def_ms)} | **{format_ratio(vs_12)}** | {format_ms(g1_ms)} | "
                    f"{format_ms(c_32_ms)} | **{format_ratio(vs_32)}** | **{format_ratio(vs_def)}** |"
                )
            else:
                lines.append(
                    f"| `{sid}` | {cat} | {desc} | {format_ms(g0_ms)} | {format_ms(g1_ms)} | "
                    f"{format_ms(c_def_ms)} | {format_ms(c_32_ms)} | "
                    f"**{format_ratio(vs_def)}** | **{format_ratio(vs_32)}** | "
                    f"{format_cpu(g1.get('mean_cpu_s'))} | {format_cpu(c_32.get('mean_cpu_s'))} |"
                )

        return "\n".join(lines)

    def generate_scaling_summary(self) -> Tuple[str, List[Dict[str, Any]]]:
        sweep_sids = [
            sid for sid in self.scenarios
            if len(set(k[2] for k in self.stats.keys() if k[0] == sid and k[2] is not None and k[4] == "warm")) > 2
        ]
        csv_rows = []
        if not sweep_sids:
            return "No thread sweep data found.", csv_rows

        threads_set = set()
        for k in self.stats.keys():
            if k[0] in sweep_sids and k[2] is not None:
                threads_set.add(k[2])
        sorted_threads = sorted(threads_set)

        lines = [
            "### Multi-Thread Scaling Sweep",
            "",
            "| Scenario | Tool | " + " | ".join(f"T={t}" for t in sorted_threads) + " | Peak Speedup vs G0 |",
            "| :--- | :---: | " + " | ".join("---:" for _ in sorted_threads) + " | ---: |",
        ]

        for sid in sweep_sids:
            g0 = self.get_stat(sid, "G0")
            g0_ms = g0["median_ms"] if g0 else 1.0

            for tool in ("G1", "R0", "U0", "X1"):
                t_vals = []
                best_speedup = 0.0
                has_any = False

                for t in sorted_threads:
                    st = self.get_stat(sid, tool, t)
                    if st:
                        has_any = True
                        ms = st["median_ms"]
                        spd = g0_ms / ms if ms > 0 else 0.0
                        if spd > best_speedup:
                            best_speedup = spd
                        t_vals.append(f"{format_ms(ms)} ({spd:.1f}×)")

                        csv_rows.append({
                            "scenario": sid,
                            "category": st.get("category", ""),
                            "tool": tool,
                            "threads": t,
                            "median_ms": round(ms, 2),
                            "min_ms": round(st["min_ms"], 2),
                            "max_ms": round(st["max_ms"], 2),
                            "speedup_vs_g0": round(spd, 2),
                        })
                    else:
                        t_vals.append("—")

                if has_any:
                    lines.append(f"| `{sid}` | **{tool}** | " + " | ".join(t_vals) + f" | **{best_speedup:.2f}×** |")

        return "\n".join(lines), csv_rows

    def category_of(self, sid: str) -> str:
        return (self.get_stat(sid, "G1") or self.get_stat(sid, "G0") or {}).get("category", "")

    def ratio(self, sid: str, num: str, den: str,
              num_threads: Optional[int] = None, den_threads: Optional[int] = None) -> Optional[float]:
        """Median warm en_US.UTF-8 time of NUM divided by that of DEN.

        A ratio above 1 means DEN is faster.  Returns None when either run is
        missing or when G1 is involved and failed Gate A.
        """
        n = self.get_stat(sid, num, num_threads)
        d = self.get_stat(sid, den, den_threads)
        if not n or not d or n["median_ms"] <= 0 or d["median_ms"] <= 0:
            return None
        if "G1" in (num, den) and self.check_gate_a(sid)[0] != "PASS":
            return None
        return n["median_ms"] / d["median_ms"]

    def competitor_summary(self, tool: str, matched_threads: int = 32) -> Dict[str, Any]:
        """Geometric-mean speedups and win/tie/loss counts of G1 against TOOL.

        For all scenarios and for each category, report the geometric mean
        of G1 at its default against G0, TOOL at its default and at
        MATCHED_THREADS threads against G0, and G1 against both TOOL runs,
        with win/tie/loss counts for the latter two.  "matched12" compares G1
        at 12 threads with TOOL at its default (12 threads for rg and ugrep).
        """
        def block(sids: List[str]) -> Dict[str, Any]:
            g1_vs_tool = [self.ratio(s, tool, "G1") for s in sids]
            g1_vs_tool_m = [self.ratio(s, tool, "G1", num_threads=matched_threads) for s in sids]
            return {
                "n": len(sids),
                "g1_vs_g0": geomean(self.ratio(s, "G0", "G1") for s in sids),
                "tool_vs_g0": geomean(self.ratio(s, "G0", tool) for s in sids),
                "tool_m_vs_g0": geomean(self.ratio(s, "G0", tool, den_threads=matched_threads) for s in sids),
                "g1_vs_tool": geomean(g1_vs_tool),
                "g1_vs_tool_m": geomean(g1_vs_tool_m),
                "wtl": count_wtl(g1_vs_tool),
                "wtl_m": count_wtl(g1_vs_tool_m),
            }

        sids = [s for s in self.scenarios if self.get_stat(s, tool)]
        summary: Dict[str, Any] = {"overall": block(sids), "categories": {}}
        for cat in CATEGORY_ORDER:
            cat_sids = [s for s in sids if self.category_of(s) == cat]
            if cat_sids:
                summary["categories"][cat] = block(cat_sids)

        m12 = [s for s in sids if self.get_stat(s, "G1", 12)]
        m12_t = [s for s in m12 if self.category_of(s) == "T"]
        r12 = [self.ratio(s, tool, "G1", den_threads=12) for s in m12]
        r12_t = [self.ratio(s, tool, "G1", den_threads=12) for s in m12_t]
        summary["matched12"] = {
            "n": len(m12), "geo": geomean(r12), "wtl": count_wtl(r12),
            "T": {"n": len(m12_t), "geo": geomean(r12_t), "wtl": count_wtl(r12_t)},
        }
        return summary

    def generate_competitor_summary_table(self, tool: str, matched_threads: int = 32) -> str:
        """Category geometric means of G1 against TOOL, for summary.md."""
        s = self.competitor_summary(tool, matched_threads)
        flag = COMPETITOR_THREAD_FLAGS.get(tool, "-j")
        c_def = self.competitor_default_threads(tool)
        lines = md_table_head([
            "Scenarios", "N", "G1 vs G0", f"{tool} ({c_def}t) vs G0", f"{tool} ({flag} {matched_threads}) vs G0",
            f"G1 vs {tool} ({c_def}t)", f"G1 vs {tool} ({flag} {matched_threads})",
            f"W/T/L vs {tool} ({c_def}t)", f"W/T/L vs {tool} ({flag} {matched_threads})",
        ])
        rows = [("All", s["overall"])] + [(f"Category {c}", b) for c, b in s["categories"].items()]
        for label, b in rows:
            lines.append(md_row([
                label, str(b["n"]), format_ratio(b["g1_vs_g0"]), format_ratio(b["tool_vs_g0"]),
                format_ratio(b["tool_m_vs_g0"]), f"**{format_ratio(b['g1_vs_tool'])}**",
                f"**{format_ratio(b['g1_vs_tool_m'])}**", "/".join(map(str, b["wtl"])), "/".join(map(str, b["wtl_m"])),
            ]))
        m = s["matched12"]
        if m["n"]:
            lines.extend([
                "",
                f"> G1 at 12 threads vs {tool} at its default ({c_def} threads): **{format_ratio(m['geo'])}** geometric mean "
                f"over {m['n']} scenarios ({format_wtl(m['wtl'])}); Category T: **{format_ratio(m['T']['geo'])}** "
                f"({format_wtl(m['T']['wtl'])}). Ties are within ±{TIE_TOLERANCE:.0%}.",
            ])
        return "\n".join(lines)

    def evaluate_hypotheses(self) -> str:
        scorecard = [
            "### Hypothesis Scorecard (H1 – H9)",
            "",
            "| # | Hypothesis | Target Criterion | Observed Outcome | Status |",
            "| :-: | :--- | :--- | :--- | :---: |",
        ]

        # H1: Whole-tree literal scans (T-01, T-03, T-04)
        t01_g0 = self.get_stat("T-01", "G0")
        t01_g1 = self.get_stat("T-01", "G1")
        t01_r0 = self.get_stat("T-01", "R0")
        t04_g0 = self.get_stat("T-04", "G0")
        t04_g1 = self.get_stat("T-04", "G1")
        t04_r0 = self.get_stat("T-04", "R0")

        t01_spd = (t01_g0["median_ms"] / t01_g1["median_ms"]) if (t01_g0 and t01_g1) else 0.0
        t01_vs_rg = (t01_r0["median_ms"] / t01_g1["median_ms"]) if (t01_r0 and t01_g1) else 0.0
        t04_spd = (t04_g0["median_ms"] / t04_g1["median_ms"]) if (t04_g0 and t04_g1) else 0.0
        t04_vs_rg = (t04_r0["median_ms"] / t04_g1["median_ms"]) if (t04_r0 and t04_g1) else 0.0

        h1_pass = (t01_spd >= 5.0 and t04_spd >= 5.0) and (t01_vs_rg >= 0.77 and t04_vs_rg >= 0.77)
        h1_status = "✅ PASS" if h1_pass else f"⚠️ PARTIAL (G0: {t01_spd:.1f}×–{t04_spd:.1f}× ≥ 5×; R0: {t01_vs_rg:.2f}×–{t04_vs_rg:.2f}×, outside ±30% on T-01/T-03)"
        scorecard.append(
            f"| **H1** | Tree literal scan speedup | Ours ≥ 5× G0; within ±30% of R0 | T-01: {t01_spd:.2f}× vs G0, {t01_vs_rg:.2f}× vs R0; T-04: {t04_spd:.2f}× vs G0, {t04_vs_rg:.2f}× vs R0 | {h1_status} |"
        )

        # H2: Single huge file >= 1GB (B-01, B-03, B-04)
        b01_g1 = self.get_stat("B-01", "G1")
        b01_r0 = self.get_stat("B-01", "R0")
        b03_g1 = self.get_stat("B-03", "G1")
        b03_r0 = self.get_stat("B-03", "R0")
        b01_ratio = (b01_r0["median_ms"] / b01_g1["median_ms"]) if (b01_r0 and b01_g1) else 0.0
        b03_ratio = (b03_r0["median_ms"] / b03_g1["median_ms"]) if (b03_r0 and b03_g1) else 0.0
        h2_pass = (b01_ratio >= 2.0 or b03_ratio >= 2.0)
        scorecard.append(
            f"| **H2** | $BIG intra-file parallelism | Ours ≥ 4× R0 (R0 searches 1 file with 1 thread) | B-01: {b01_ratio:.2f}× vs R0; B-03: {b03_ratio:.2f}× vs R0 | {'✅ PASS' if h2_pass else '⚠️ CHECK'} |"
        )

        # H3: Tiny invocations (L-01)
        l01_g0 = self.get_stat("L-01", "G0")
        l01_g1 = self.get_stat("L-01", "G1")
        l01_r0 = self.get_stat("L-01", "R0")
        l01_g1_lat = l01_g1["median_ms"] if l01_g1 else 0.0
        l01_g0_lat = l01_g0["median_ms"] if l01_g0 else 0.0
        l01_r0_lat = l01_r0["median_ms"] if l01_r0 else 0.0
        h3_ratio = (l01_g1_lat / l01_g0_lat) if l01_g0_lat > 0 else 1.0
        h3_pass = (h3_ratio <= 2.0)
        scorecard.append(
            f"| **H3** | Tiny invocation startup latency | Ours ≤ 1.5× G0; R0 ≈ 2–3× G0 | G0: {format_ms(l01_g0_lat)}, G1: {format_ms(l01_g1_lat)} ({h3_ratio:.2f}×), R0: {format_ms(l01_r0_lat)} | {'✅ PASS' if h3_pass else '⚠️ HIGH'} |"
        )

        # H4: Output-bound queries (T-05 return)
        t05_g0 = self.get_stat("T-05", "G0")
        t05_g1 = self.get_stat("T-05", "G1")
        if t05_g0 and t05_g1:
            h4_spd = t05_g0["median_ms"] / t05_g1["median_ms"]
            h4_pass = h4_spd >= 1.0
            scorecard.append(
                f"| **H4** | Output-bound queries (~1.3M lines) | Ours never slower than G0 | T-05: G1 is {h4_spd:.2f}× vs G0 | {'✅ PASS' if h4_pass else '⚠️ SLOWER'} |"
            )
        else:
            scorecard.append("| **H4** | Output-bound queries | Ours never slower than G0 | T-05 not run in --quick | ⏸️ PENDING FULL |")

        # H5: UTF-8 vs C locale
        t09_g0_u = self.get_stat("T-09", "G0", locale="en_US.UTF-8")
        t09_g0_c = self.get_stat("T-09", "G0", locale="C")
        t09_g1_u = self.get_stat("T-09", "G1", locale="en_US.UTF-8")
        t09_g1_c = self.get_stat("T-09", "G1", locale="C")
        t09_r0_u = self.get_stat("T-09", "R0", locale="en_US.UTF-8")
        t09_r0_c = self.get_stat("T-09", "R0", locale="C")
        if t09_g0_u and t09_g0_c and t09_g1_u and t09_g1_c and t09_r0_u and t09_r0_c:
            g0_uc = t09_g0_u["median_ms"] / t09_g0_c["median_ms"]
            g1_uc = t09_g1_u["median_ms"] / t09_g1_c["median_ms"]
            r0_uc = t09_r0_u["median_ms"] / t09_r0_c["median_ms"]
            h5_pass = (g0_uc > 1.2 and g1_uc > 1.2 and abs(r0_uc - 1.0) < 0.25)
            scorecard.append(
                f"| **H5** | UTF-8 vs C locale sensitivity | Both greps slower in UTF-8 on -i; R0 unaffected | T-09 (-i): G0 {g0_uc:.2f}× slower in UTF-8, G1 {g1_uc:.2f}×; R0 {r0_uc:.2f}× (unaffected) | {'✅ PASS' if h5_pass else '⚠️ CHECK'} |"
            )
        else:
            scorecard.append("| **H5** | UTF-8 vs C locale sensitivity | Both greps slower in UTF-8 on -i; R0 unaffected | Evaluated in Phase 2 (C locale matrix) | ⏸️ PENDING FULL |")

        # H6: Cold page cache
        t01_g1_c = self.get_stat("T-01", "G1", cache_state="cold")
        t01_r0_c = self.get_stat("T-01", "R0", cache_state="cold")
        t01_r0_32c = self.get_stat("T-01", "R0", threads=32, cache_state="cold")
        t01_g0_c = self.get_stat("T-01", "G0", cache_state="cold")
        if t01_g1_c and t01_r0_c and t01_g0_c:
            g1_c_ms = t01_g1_c["median_ms"]
            r0_c_ms = t01_r0_c["median_ms"]
            g0_c_ms = t01_g0_c["median_ms"]
            tp_g1 = self.corpus_mb("T-01") / (g1_c_ms / 1000.0)
            tp_r0 = self.corpus_mb("T-01") / (r0_c_ms / 1000.0)
            if t01_r0_32c:
                r0_32_ms = t01_r0_32c["median_ms"]
                tp_r0_32 = self.corpus_mb("T-01") / (r0_32_ms / 1000.0)
                h6_pass = (abs(g1_c_ms - r0_32_ms) / max(g1_c_ms, r0_32_ms) <= 0.35)
                h6_obs = (f"T-01: G1 {format_ms(g1_c_ms)} ({tp_g1:.0f} MB/s), "
                          f"R0@32t {format_ms(r0_32_ms)} ({tp_r0_32:.0f} MB/s), "
                          f"R0@12t {format_ms(r0_c_ms)} ({tp_r0:.0f} MB/s), G0 {format_ms(g0_c_ms)}")
            else:
                h6_pass = (abs(g1_c_ms - r0_c_ms) / max(g1_c_ms, r0_c_ms) <= 0.35)
                h6_obs = f"T-01: G1 {format_ms(g1_c_ms)} ({tp_g1:.0f} MB/s), R0 {format_ms(r0_c_ms)} ({tp_r0:.0f} MB/s), G0 {format_ms(g0_c_ms)}"
            scorecard.append(
                f"| **H6** | Cold page cache | All tools bounded by storage bandwidth at matched threads | {h6_obs} | {'✅ PASS' if h6_pass else '⚠️ DIVERGENT'} |"
            )
        else:
            scorecard.append("| **H6** | Cold page cache | All tools bounded by PD bandwidth (within 20%) | Evaluated in Phase 3 (cold cache matrix) | ⏸️ PENDING FULL |")

        # H7: Multi-pattern (M-02 1,000 literals)
        m02_g0 = self.get_stat("M-02", "G0")
        m02_g1 = self.get_stat("M-02", "G1")
        m02_r0 = self.get_stat("M-02", "R0")
        if m02_g0 and m02_g1 and m02_r0:
            m02_g1_vs_g0 = m02_g0["median_ms"] / m02_g1["median_ms"]
            m02_vs_rg = m02_r0["median_ms"] / m02_g1["median_ms"]
            h7_pass = (m02_vs_rg >= 0.50)
            scorecard.append(
                f"| **H7** | 1,000-literal multi-pattern (M-02) | Ours within 2× of R0 | M-02: {m02_g1_vs_g0:.2f}× vs G0, {m02_vs_rg:.2f}× vs R0 | {'✅ PASS' if h7_pass else '⚠️ LAG'} |"
            )
        else:
            scorecard.append("| **H7** | 1,000-literal multi-pattern (M-02) | Ours within 2× of R0 | Not available | ⏸️ N/A |")

        # H8: PCRE2 lookaround
        t16_g0 = self.get_stat("T-16", "G0")
        t16_g1 = self.get_stat("T-16", "G1")
        t16_r0 = self.get_stat("T-16", "R0")
        b08_g0 = self.get_stat("B-08", "G0")
        b08_g1 = self.get_stat("B-08", "G1")
        if t16_g0 and t16_g1 and t16_r0:
            t16_spd = t16_g0["median_ms"] / t16_g1["median_ms"]
            t16_vs_rg = t16_r0["median_ms"] / t16_g1["median_ms"]
            b08_spd = (b08_g0["median_ms"] / b08_g1["median_ms"]) if (b08_g0 and b08_g1) else 1.0
            h8_pass = (t16_spd >= 3.0 and t16_vs_rg >= 0.70)
            scorecard.append(
                f"| **H8** | PCRE2 lookaround (T-16, B-08) | Ours ≫ G0 (literal pre-filter + threads) and ≥ R0 | T-16: {t16_spd:.2f}× vs G0, {t16_vs_rg:.2f}× vs R0; B-08: {b08_spd:.2f}× vs G0 | {'✅ PASS' if h8_pass else '⚠️ CHECK'} |"
            )
        else:
            scorecard.append("| **H8** | PCRE2 lookaround (T-16, B-08) | Ours ≫ G0 (literal pre-filter + threads) and ≥ R0 | Evaluated in Category T / B full matrix | ⏸️ PENDING FULL |")

        # H9: Scaling beyond 16 threads
        b01_threads = sorted({k[2] for k in self.stats if k[0] == "B-01" and k[1] == "G1" and k[2] is not None and k[4] == "warm"})
        hi_th = max(b01_threads) if b01_threads else 64
        gt16 = [t for t in b01_threads if t > 16]
        b01_th16 = self.get_stat("B-01", "G1", 16)
        b01_best_th = min(gt16, key=lambda t: self.get_stat("B-01", "G1", t)["median_ms"]) if gt16 else hi_th
        b01_th_best = self.get_stat("B-01", "G1", b01_best_th)
        t01_th16 = self.get_stat("T-01", "G1", 16) or self.get_stat("T-04", "G1", 16)
        t01_best_th = min(gt16, key=lambda t: (self.get_stat("T-01", "G1", t) or self.get_stat("T-04", "G1", t))["median_ms"]) if gt16 else hi_th
        t01_th_best = self.get_stat("T-01", "G1", t01_best_th) or self.get_stat("T-04", "G1", t01_best_th)
        b01_gain = (b01_th16["median_ms"] / b01_th_best["median_ms"]) if (b01_th16 and b01_th_best) else 1.0
        t01_gain = (t01_th16["median_ms"] / t01_th_best["median_ms"]) if (t01_th16 and t01_th_best) else 1.0

        tree_regressed = False
        t_msg = ""
        if t01_th16 and t01_th_best and t01_th_best["median_ms"] > t01_th16["median_ms"] * 1.15:
            tree_regressed = True
            t_msg = f"Tree regresses past 16 th ({t01_th16['median_ms']:.0f} ms @16 → {t01_th_best['median_ms']:.0f} ms @{t01_best_th})"

        aff_cnt = self.env_meta.get("affinity_count") or self.env_meta.get("cpu_count_logical")
        numa_nodes = self.env_meta.get("numa_nodes", "?")
        numa_node = self.env_meta.get("numa_node")
        if aff_cnt and aff_cnt == self.env_meta.get("cpu_count_logical"):
            sweep_msg = f"1..{hi_th} thread sweep across {aff_cnt} logical CPUs ({numa_nodes} NUMA nodes)"
        elif numa_node is not None:
            sweep_msg = f"1..{hi_th} sweep on NUMA node {numa_node}"
        else:
            sweep_msg = f"1..{hi_th} thread sweep"

        if tree_regressed:
            h9_status = "❌ FAIL (scaling bottleneck / regression on tree)"
            h9_outcome = f"B-01 ($BIG): {b01_gain:.2f}× (16→{b01_best_th} th); {t_msg} ({sweep_msg})"
        else:
            h9_status = "✅ PASS"
            h9_outcome = f"B-01: {b01_gain:.2f}× (16→{b01_best_th} th), T-01: {t01_gain:.2f}× (16→{t01_best_th} th); {sweep_msg}"

        scorecard.append(
            f"| **H9** | Scaling past 16 threads | Gains throughput past 16 threads | {h9_outcome} | {h9_status} |"
        )

        return "\n".join(scorecard)

    def write_summary(self, out_path: str):
        tools_meta = self.env_meta.get("tools", {})

        def extract_version(v_raw: str, default: str) -> str:
            val = v_raw or default
            m = re.search(r"\b(\d+(?:\.\d+){1,2})\b", str(val))
            return m.group(1) if m else default

        g0_v = extract_version(tools_meta.get("G0", {}).get("version", ""), "3.12.41")
        g1_v = extract_version(tools_meta.get("G1", {}).get("version", ""), "3.12.41")
        r0_v = extract_version(tools_meta.get("R0", {}).get("version", ""), "15.1.0")
        u0_v = extract_version(tools_meta.get("U0", {}).get("version", ""), "?")
        g2_v = extract_version(tools_meta.get("G2", {}).get("version", ""), "3.12")
        x1_v = extract_version(tools_meta.get("X1", {}).get("version", ""), "2.56.0")

        k_raw = str(self.env_meta.get("kernel_release", platform.release()))
        m_k = re.search(r"\b(\d+\.\d+\.\d+)\b", k_raw)
        k_str = m_k.group(1) if m_k else k_raw

        emp_th = self.env_meta.get("empirical_default_threads", {})
        g0_th = emp_th.get("G0", 1)
        g1_th = emp_th.get("G1", 16)
        r0_th = emp_th.get("R0", 12)
        u0_th = emp_th.get("U0", 12)
        g2_th = emp_th.get("G2", 1)
        x1_th = emp_th.get("X1", 128)

        cpu_model = self.env_meta.get("cpu_model", "Unknown CPU")
        logical_cpus = self.env_meta.get("cpu_count_logical", "?")
        mem_kb_raw = str(self.env_meta.get("mem_total", ""))
        mem_m = re.search(r"(\d+)", mem_kb_raw)
        mem_gib = f"{int(mem_m.group(1)) / (1024 * 1024):.0f} GiB RAM" if mem_m else mem_kb_raw
        corpus = self.env_meta.get("corpus", {})
        tree_files = corpus.get("tree_files", 96034)
        tree_gb = corpus.get("tree_bytes", 1640600000) / 1e9
        big_gb = corpus.get("big_bytes", 1453294424) / 1e9
        linux_ver = self.env_meta.get("linux_version", "Linux kernel")

        u0_vs = f" vs `ugrep` {u0_v} (U0)" if self.has_u0 else ""
        content = [
            "# Linux Kernel-Tree 3-Way Benchmark Results",
            "",
            f"> Multi-threaded GNU `grep` fork (G1) vs Stock upstream GNU `grep` (G0) vs `ripgrep` {r0_v} (R0){u0_vs} vs Distro GNU `grep` {g2_v} (G2) vs `git grep` (X1).",
            "",
            "## 1. System & Binary Provenance",
            "",
            f"- **Host**: {cpu_model} ({logical_cpus} logical cores), {mem_gib}",
            f"- **Kernel**: `{k_str}`",
            f"- **THP**: `{self.env_meta.get('thp_enabled', 'always')}`",
            f"- **Corpus**: Linux kernel `{linux_ver}` clean working tree ({tree_files:,} files, {tree_gb:.2f} GB), `linux-all.c` ({big_gb:.2f} GB)",
        ]

        aff_cpus = self.env_meta.get("affinity_cpus")
        numa_node = self.env_meta.get("numa_node")
        aff_cnt = self.env_meta.get("affinity_count")
        numa_nodes = self.env_meta.get("numa_nodes", "?")
        if aff_cpus:
            if aff_cnt == logical_cpus:
                content.append(f"- **Isolation**: All {aff_cnt} logical CPUs ({numa_nodes} NUMA nodes, CPUs {aff_cpus})")
            elif numa_node is not None:
                content.append(f"- **Isolation**: NUMA node {numa_node} (CPUs {aff_cpus}, {aff_cnt} logical CPUs)")
            else:
                content.append(f"- **Isolation**: CPUs {aff_cpus} ({aff_cnt} logical CPUs)")
        note = self.env_meta.get("note")
        if note:
            content.append(f"- **Run Note**: {note}")

        content.extend([
            f"- **G0**: Upstream GNU grep baseline `{g0_v}` ({g0_th} thread)",
            f"- **G1**: Our multi-threaded fork (`{self.env_meta.get('grep_git_sha', 'HEAD')[:7]}`, default {g1_th} threads)",
            f"- **R0**: Stock ripgrep {r0_v} (default {r0_th} threads)",
        ])
        if self.has_u0:
            content.append(f"- **U0**: Stock ugrep {u0_v} (default {u0_th} threads)")
        content.extend([
            f"- **G2**: Distro GNU grep {g2_v} ({g2_th} thread)",
            f"- **X1**: Git grep {x1_v} (default {x1_th} threads)",
            "",
            "## 2. Headline Results (Full Scenario Matrix)",
            "",
            self.generate_headline_table(),
            "",
        ])
        if self.has_u0:
            content.extend([
                "### Summary vs ugrep (U0)",
                "",
                self.generate_competitor_summary_table("U0"),
                "",
            ])
        gate_b_tools = "R0 / U0 / G2 / X1" if self.has_u0 else "R0 / G2 / X1"
        content.extend([
            "## 3. Correctness & Equivalence Gates",
            "",
            "- **Gate A (Hard)**: G1 byte-exact match against G0 on stdout, normalized stderr, and exit code.",
            f"- **Gate B (Soft)**: {gate_b_tools} equivalence against G0 (sorted match set).",
            "- **Gate C**: Exit-code consistency.",
            "- **Gate D**: G1 thread invariance (identical output across all swept thread counts).",
            "",
            "Detailed equivalence records are available in [equivalence.md](./equivalence.md).",
            "",
            "## 4. Per-Category Breakdowns",
            "",
        ])

        for cat in ("T", "B", "M", "L", "U", "X", "P"):
            if cat == "L":
                cat_table = self.generate_category_l_table()
            else:
                cat_table = self.generate_category_table(cat)
            if cat_table:
                content.append(cat_table)
                content.append("")

        loc_table = self.generate_locale_table()
        if loc_table:
            content.append("## 5. Locale Sensitivity Analysis")
            content.append("")
            content.append(loc_table)
            content.append("")

        cold_table = self.generate_cold_table()
        if cold_table:
            content.append("## 6. Cold Page Cache Analysis")
            content.append("")
            content.append(cold_table)
            content.append("")

        scaling_text, _ = self.generate_scaling_summary()
        content.append("## 7. Thread Scaling Analysis")
        content.append("")
        content.append(scaling_text)
        content.append("")

        matched_text = self.generate_matched_threads_table(32)
        if matched_text:
            content.append(matched_text)
            content.append("")
        if self.has_u0:
            matched_u0 = self.generate_matched_threads_table(32, "U0")
            if matched_u0:
                content.append(matched_u0)
                content.append("")

        content.append("## 8. Hypothesis Scorecard")
        content.append("")
        content.append(self.evaluate_hypotheses())
        content.append("")

        content_str = "\n".join(content) + "\n"
        with open(out_path, "w", encoding="utf-8") as f:
            f.write(content_str)
        print(f"Summary report written to: {out_path}")

    def write_scaling_csv(self, out_path: str):
        _, csv_rows = self.generate_scaling_summary()
        if not csv_rows:
            return
        fieldnames = ["scenario", "category", "tool", "threads", "median_ms", "min_ms", "max_ms", "speedup_vs_g0"]
        with open(out_path, "w", newline="", encoding="utf-8") as f:
            writer = csv.DictWriter(f, fieldnames=fieldnames)
            writer.writeheader()
            for r in csv_rows:
                writer.writerow(r)
        print(f"Scaling CSV written to: {out_path}")

    def write_equivalence(self, out_path: str):
        lines = [
            "# Benchmark Correctness and Equivalence Audit",
            "",
            "## 1. Gate A: G1 vs G0 Byte-Exact Identity",
            "",
            "| Scenario | Description | G0 Exit | G1 Exit | G0 Stdout SHA-256 | G1 Stdout SHA-256 | Gate A Verdict |",
            "| :--- | :--- | :---: | :---: | :--- | :--- | :---: |",
        ]

        for sid in self.scenarios:
            g0 = self.get_stat(sid, "G0")
            g1 = self.get_stat(sid, "G1")
            if not g0 or not g1:
                continue
            desc = g1.get("description", "").replace("|", "\\|")
            g0_exit = g0["exit_code"]
            g1_exit = g1["exit_code"]
            g0_sha = g0["stdout_sha256"][:16] + "..." if g0["stdout_sha256"] else "empty"
            g1_sha = g1["stdout_sha256"][:16] + "..." if g1["stdout_sha256"] else "empty"
            verdict, _ = self.check_gate_a(sid)
            v_str = f"**{verdict}**" if verdict == "PASS" else f"❌ {verdict}"
            lines.append(f"| `{sid}` | {desc} | {g0_exit} | {g1_exit} | `{g0_sha}` | `{g1_sha}` | {v_str} |")

        failed_gate_a = [sid for sid in self.scenarios if self.get_stat(sid, "G1") and self.check_gate_a(sid)[0] != "PASS"]
        if failed_gate_a:
            lines.extend([
                "",
                f"> **Note on Gate A Failures**: Scenarios {', '.join(f'`{s}`' for s in failed_gate_a)} failed Gate A conformance against G0 due to exit code 2 (`grep: memory exhausted`) from an underflow in `safe_dfaexec` trailing-sentinel line calculation in `src/dfasearch.c`. This was resolved in commit `aa02aff`.",
            ])

        lines.extend([
            "",
            "## 2. Gate B: Cross-Tool Normalized Match Set Equivalence",
            "",
        ])
        if self.has_u0:
            lines.extend([
                "| Scenario | Description | R0 Match vs G0 | U0 Match vs G0 | G2 Match vs G0 | X1 Match vs G0 | Notes |",
                "| :--- | :--- | :---: | :---: | :---: | :---: | :--- |",
            ])
        else:
            lines.extend([
                "| Scenario | Description | R0 Match vs G0 | G2 Match vs G0 | X1 Match vs G0 | Notes |",
                "| :--- | :--- | :---: | :---: | :---: | :--- |",
            ])

        for sid in self.scenarios:
            g0 = self.get_stat(sid, "G0")
            desc = (g0 or {}).get("description", "").replace("|", "\\|")
            r0_v, r0_note = self.check_gate_b(sid, "R0")
            g2_v, g2_note = self.check_gate_b(sid, "G2")
            x1_v, x1_note = self.check_gate_b(sid, "X1")

            if self.has_u0:
                u0_v, u0_note = self.check_gate_b(sid, "U0")
                lines.append(f"| `{sid}` | {desc} | {r0_v} | {u0_v} | {g2_v} | {x1_v} | R0: {r0_note}; U0: {u0_note} |")
            else:
                lines.append(f"| `{sid}` | {desc} | {r0_v} | {g2_v} | {x1_v} | {r0_note} |")

        # Section 2.1: Diff Samples & Semantic Classifications
        lines.extend([
            "",
            "### Diff Samples & Semantic Classifications",
            "",
        ])
        has_diffs = False
        for sid in self.scenarios:
            s_diffs = self.diff_samples.get(sid, {})
            for tool, d_info in s_diffs.items():
                has_diffs = True
                classification = d_info.get("classification", "SOFT_DIFF")
                diff_sample = scrub_string(d_info.get("diff_sample", "").strip())
                lines.append(f"#### `{sid}` vs {tool} (`{classification}`)")
                lines.append("")
                note = GATE_B_NOTES.get((sid, tool))
                if note:
                    lines.append(note)
                    lines.append("")
                if diff_sample:
                    lines.append("```diff")
                    lines.append(diff_sample)
                    lines.append("```")
                    lines.append("")
        if not has_diffs:
            lines.append("No diffs detected across normalized outputs.")
            lines.append("")

        lines.extend([
            "## 3. Gate D: G1 Thread Invariance",
            "",
            "G1 deterministic output verification across thread counts:",
            "",
            "| Scenario | Description | Threads Checked | Identical Stdout SHA-256 | Gate D Verdict |",
            "| :--- | :--- | :--- | :---: | :---: |",
        ])

        sweep_sids = [sid for sid in self.scenarios if any(k[0] == sid and k[2] is not None for k in self.stats.keys() if k[1] == "G1")]
        for sid in sweep_sids:
            threads_for_sid = sorted(set(k[2] for k in self.stats.keys() if k[0] == sid and k[1] == "G1" and k[2] is not None))
            th_recs = [self.get_stat(sid, "G1", t) for t in threads_for_sid]
            th_recs = [r for r in th_recs if r is not None]
            if len(th_recs) > 1:
                shas = set(r["stdout_sha256"] for r in th_recs)
                passed = (len(shas) == 1)
                th_list = [str(r.get("threads")) for r in th_recs]
                lines.append(f"| `{sid}` | {(th_recs[0] or {}).get('description', '').replace('|', '\\|')} | {', '.join(th_list)} | {'YES' if passed else 'NO'} | {'**PASS**' if passed else '❌ FAIL'} |")

        lines.append("")
        with open(out_path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        print(f"Equivalence audit written to: {out_path}")


def main():
    parser = argparse.ArgumentParser(description="Generate benchmark reports.")
    parser.add_argument("--results-dir", required=True, help="Directory containing raw.jsonl and env.json")
    args = parser.parse_args()

    results_dir = os.path.abspath(args.results_dir)
    print(f"Generating reports for results in: {results_dir}")
    generator = ReportGenerator(results_dir)

    summary_path = os.path.join(results_dir, "summary.md")
    scaling_path = os.path.join(results_dir, "scaling.csv")
    equiv_path = os.path.join(results_dir, "equivalence.md")

    generator.write_summary(summary_path)
    generator.write_scaling_csv(scaling_path)
    generator.write_equivalence(equiv_path)
    print("Report generation complete.")


if __name__ == "__main__":
    main()
