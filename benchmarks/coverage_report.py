#!/usr/bin/env python3
# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 3, or (at your option)
# any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""Aggregate gcov line and branch coverage across grep binaries.

Runs ``gcov --json-format --branch-probabilities --stdout`` over the
``.gcno`` objects in ``src/`` and ``lib/`` of a coverage build tree and
produces both:

- **Merged Union**: lossless union of line and branch hits across all
  built binaries (``grep``, ``grep-hooks``, ``grep-shrunk``, and all
  C unit-test harnesses), excluding ``src/*-test.c`` from totals.
- **Release-Only**: coverage from the installed ``src/grep`` objects
  plus ``lib/kwset.c`` and ``lib/dfa.c`` only.
"""

import argparse
import concurrent.futures
import glob
import json
import os
import re
import subprocess
import sys

TRACKED_FILES = [
    'src/grep.c',
    'src/options.c',
    'src/pattern.c',
    'src/output.c',
    'src/matcher.c',
    'src/filesearch.c',
    'src/parallel.c',
    'src/chunksearch.c',
    'src/lookahead.c',
    'src/stream.c',
    'src/walk.c',
    'src/grep-test-hooks.c',
    'src/kwsearch.c',
    'src/dfasearch.c',
    'src/dfa-prefilter.c',
    'src/dfa-prefilter.h',
    'src/pcresearch.c',
    'src/searchutils.c',
    'src/regex-lex.h',
    'lib/kwset.c',
    'lib/dfa.c',
]

TRACKED_SET = set(TRACKED_FILES)

# Basenames of release src/grep and libgreputils objects.
RELEASE_SRC_GCNOS = {
    'chunksearch.gcno',
    'dfa-prefilter.gcno',
    'dfasearch.gcno',
    'filesearch.gcno',
    'grep.gcno',
    'kwsearch.gcno',
    'lookahead.gcno',
    'matcher.gcno',
    'options.gcno',
    'output.gcno',
    'parallel.gcno',
    'pattern.gcno',
    'pcresearch.gcno',
    'searchutils.gcno',
    'stream.gcno',
    'walk.gcno',
}

RELEASE_LIB_GCNOS = {
    'libgreputils_a-dfa.gcno',
    'libgreputils_a-kwset.gcno',
    'dfa.gcno',
    'kwset.gcno',
}

# Calibrated Merged-Union minimum (line_pct, branch_pct) floors per
# variant (~2%+ GCC-version headroom below verified post-suite numbers).
THRESHOLDS = {
    'avx2': {
        'total': (94.3, 87.9),
        'files': {
            'src/grep.c': (97.0, 91.5),
            'src/options.c': (96.5, 89.5),
            'src/pattern.c': (95.5, 88.5),
            'src/output.c': (92.5, 87.5),
            'src/matcher.c': (95.5, 81.5),
            'src/filesearch.c': (94.0, 88.0),
            'src/parallel.c': (91.0, 82.0),
            'src/chunksearch.c': (92.0, 85.0),
            'src/lookahead.c': (96.0, 94.0),
            'src/stream.c': (93.0, 83.0),
            'src/walk.c': (96.0, 89.0),
            'src/grep-test-hooks.c': (90.0, 78.0),
            'src/kwsearch.c': (97.5, 91.0),
            'src/dfasearch.c': (96.0, 89.5),
            'src/dfa-prefilter.c': (97.5, 87.0),
            'src/dfa-prefilter.h': (97.0, 90.0),
            'src/pcresearch.c': (94.0, 88.0),
            'src/searchutils.c': (97.0, 94.0),
            'src/regex-lex.h': (97.0, 90.0),
            'lib/kwset.c': (95.5, 90.5),
            'lib/dfa.c': (90.5, 84.0),
        },
    },
    'swar': {
        'total': (94.2, 87.8),
        'files': {
            'src/grep.c': (97.0, 91.5),
            'src/options.c': (96.5, 89.5),
            'src/pattern.c': (95.5, 88.5),
            'src/output.c': (92.5, 87.5),
            'src/matcher.c': (95.5, 81.5),
            'src/filesearch.c': (93.5, 87.5),
            'src/parallel.c': (91.0, 82.0),
            'src/chunksearch.c': (92.0, 84.5),
            'src/lookahead.c': (96.0, 94.0),
            'src/stream.c': (93.0, 83.0),
            'src/walk.c': (96.0, 89.0),
            'src/grep-test-hooks.c': (90.0, 78.0),
            'src/kwsearch.c': (97.5, 91.0),
            'src/dfasearch.c': (96.0, 89.0),
            'src/dfa-prefilter.c': (97.5, 87.0),
            'src/dfa-prefilter.h': (97.0, 90.0),
            'src/pcresearch.c': (94.0, 88.0),
            'src/searchutils.c': (97.0, 94.0),
            'src/regex-lex.h': (97.0, 90.0),
            'lib/kwset.c': (95.5, 90.0),
            'lib/dfa.c': (90.5, 84.0),
        },
    },
}


def canonical_tracked(cwd, raw_file):
    """Map gcov's FILE path to a tracked relative path, or None."""
    norm = os.path.normpath(os.path.join(cwd, raw_file))
    parts = norm.replace('\\', '/').split('/')
    if len(parts) >= 2:
        cand = parts[-2] + '/' + parts[-1]
        if cand in TRACKED_SET:
            return cand, norm
    return None, norm


def run_gcov_one(gcov_cmd, obj_dir, gcno_name):
    """Run gcov JSON extraction on a single .gcno file."""
    cmd = [
        gcov_cmd,
        '--json-format',
        '--branch-probabilities',
        '--stdout',
        gcno_name,
    ]
    res = subprocess.run(
        cmd,
        cwd=obj_dir,
        capture_output=True,
        text=True,
        check=False,
    )
    if res.returncode != 0 or not res.stdout.strip():
        raise RuntimeError(
            f'gcov failed for {obj_dir}/{gcno_name} '
            f'(rc={res.returncode}): {res.stderr.strip()}'
        )
    return json.loads(res.stdout)


def minimal_period(sig):
    """Return smallest period p >= 2 dividing len(sig), or len(sig)."""
    n = len(sig)
    for p in range(2, n // 2 + 1):
        if n % p == 0 and sig == sig[:p] * (n // p):
            return p
    return n


class FileCov:
    """Losslessly merged line, branch, and function hits for one file."""

    def __init__(self):
        self.lines = {}
        self.branches = {}
        self.branch_sigs = {}
        self.functions = {}
        self.source_path = None

    def _merge_branches(self, lno, brs, fold_new):
        counts = [int(br.get('count', 0)) for br in brs]
        sig = tuple(bool(br.get('fallthrough', False)) for br in brs)
        cur = self.branches.get(lno)
        if cur is None:
            if fold_new and len(sig) >= 4:
                p = minimal_period(sig)
                if p < len(sig):
                    folded = [0] * p
                    for i, c in enumerate(counts):
                        folded[i % p] += c
                    counts = folded
                    sig = sig[:p]
            self.branches[lno] = counts
            self.branch_sigs[lno] = sig
            return

        csig = self.branch_sigs[lno]
        k = len(cur)
        n = len(counts)
        if n == k:
            for i, c in enumerate(counts):
                cur[i] += c
        elif n > k and n % k == 0 and sig == csig * (n // k):
            for i, c in enumerate(counts):
                cur[i % k] += c
        elif k > n and k % n == 0 and csig == sig * (k // n):
            folded = [0] * n
            for i, c in enumerate(cur):
                folded[i % n] += c
            for i, c in enumerate(counts):
                folded[i] += c
            self.branches[lno] = folded
            self.branch_sigs[lno] = sig
        else:
            if k < n:
                cur.extend([0] * (n - k))
                self.branch_sigs[lno] = sig
            for i, c in enumerate(counts):
                cur[i] += c

    def merge(self, fe, src_path, is_unit_test=False):
        if self.source_path is None and os.path.isfile(src_path):
            self.source_path = src_path
        for ln in fe.get('lines', []):
            lno = int(ln['line_number'])
            cnt = int(ln.get('count', 0))
            seen_before = lno in self.lines
            self.lines[lno] = self.lines.get(lno, 0) + cnt
            brs = ln.get('branches') or []
            if brs:
                self._merge_branches(lno, brs, is_unit_test and seen_before)
        for fn in fe.get('functions', []):
            name = fn.get('name', '')
            if name == 'grep_main':
                name = 'main'
            sl = int(fn.get('start_line', 0))
            el = int(fn.get('end_line', sl))
            key = (sl, el)
            ec = int(fn.get('execution_count', 0))
            blks = int(fn.get('blocks', 0))
            bexe = int(fn.get('blocks_executed', 0))
            prev = self.functions.get(key)
            if prev is None:
                self.functions[key] = [name, ec, bexe, blks]
            else:
                if name == 'main':
                    prev[0] = 'main'
                prev[1] += ec
                if bexe > prev[2]:
                    prev[2] = bexe
                if blks > prev[3]:
                    prev[3] = blks

    def stats(self):
        ltot = len(self.lines)
        lhit = sum(1 for c in self.lines.values() if c > 0)
        btot = sum(len(v) for v in self.branches.values())
        bhit = sum(1 for v in self.branches.values() for c in v if c > 0)
        ftot = len(self.functions)
        fhit = sum(1 for v in self.functions.values() if v[1] > 0)
        lpct = (100.0 * lhit / ltot) if ltot else None
        bpct = (100.0 * bhit / btot) if btot else None
        return {
            'lines_hit': lhit,
            'lines_total': ltot,
            'line_pct': lpct,
            'branches_hit': bhit,
            'branches_total': btot,
            'branch_pct': bpct,
            'funcs_hit': fhit,
            'funcs_total': ftot,
        }


def collect_gcnos(build_dir):
    """Return list of (obj_dir, gcno_name, is_release) tuples."""
    items = []
    src_dir = os.path.join(build_dir, 'src')
    lib_dir = os.path.join(build_dir, 'lib')
    if os.path.isdir(src_dir):
        for p in sorted(glob.glob(os.path.join(src_dir, '*.gcno'))):
            bn = os.path.basename(p)
            items.append((src_dir, bn, bn in RELEASE_SRC_GCNOS))
    if os.path.isdir(lib_dir):
        for p in sorted(glob.glob(os.path.join(lib_dir, '*.gcno'))):
            bn = os.path.basename(p)
            if bn in RELEASE_LIB_GCNOS:
                items.append((lib_dir, bn, True))
    return items


def aggregate(build_dir, gcov_cmd, jobs):
    """Collect Merged Union and Release-Only FileCov maps."""
    items = collect_gcnos(build_dir)
    if not items:
        raise RuntimeError(f'No .gcno files found under {build_dir}/src or lib')

    union = {f: FileCov() for f in TRACKED_FILES}
    release = {f: FileCov() for f in TRACKED_FILES}

    def worker(item):
        obj_dir, bn, is_rel = item
        return is_rel, bn, run_gcov_one(gcov_cmd, obj_dir, bn)

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        results = list(ex.map(worker, items))

    # Merge release objects first so canonical branch counts/signatures
    # are established before folding inlined unit-test branches.
    ordered = (
        [r for r in results if r[0]]
        + [r for r in results if not r[0]]
    )
    for is_rel, bn, data in ordered:
        is_ut = bn.endswith('-test.gcno')
        cwd = data.get('current_working_directory', '')
        for fe in data.get('files', []):
            key, norm = canonical_tracked(cwd, fe.get('file', ''))
            if key is None:
                continue
            union[key].merge(fe, norm, is_unit_test=is_ut)
            if is_rel:
                release[key].merge(fe, norm, is_unit_test=False)

    return union, release


def compute_totals(cov_map):
    """Compute overall line, branch, and function totals."""
    lhit = ltot = bhit = btot = fhit = ftot = 0
    per_file = {}
    for f in TRACKED_FILES:
        st = cov_map[f].stats()
        per_file[f] = st
        lhit += st['lines_hit']
        ltot += st['lines_total']
        bhit += st['branches_hit']
        btot += st['branches_total']
        fhit += st['funcs_hit']
        ftot += st['funcs_total']
    return per_file, {
        'lines_hit': lhit,
        'lines_total': ltot,
        'line_pct': (100.0 * lhit / ltot) if ltot else 0.0,
        'branches_hit': bhit,
        'branches_total': btot,
        'branch_pct': (100.0 * bhit / btot) if btot else 0.0,
        'funcs_hit': fhit,
        'funcs_total': ftot,
    }


def locate_dfa_sentinel_lines(dfa_cov, build_dir):
    """Dynamically locate the fork's EOL sentinel avoidance lines in dfa.c."""
    candidates = []
    if dfa_cov.source_path:
        candidates.append(dfa_cov.source_path)
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    candidates.append(os.path.join(build_dir, 'lib', 'dfa.c'))
    candidates.append(os.path.join(repo_root, 'lib', 'dfa.c'))

    src_path = None
    for c in candidates:
        if os.path.isfile(c):
            src_path = c
            break
    if not src_path:
        return None, 'could not locate lib/dfa.c source file'

    with open(src_path, encoding='utf-8', errors='replace') as fh:
        src_lines = fh.readlines()

    found = {}
    if_pat = re.compile(r'^\s*if\s*\(\s*saved_end\s*!=\s*eol\s*\)\s*$')
    set_pat = re.compile(r'^\s*\*end\s*=\s*eol\s*;\s*$')
    rst_pat = re.compile(r'^\s*\*end\s*=\s*saved_end\s*;\s*$')

    for i in range(len(src_lines) - 1):
        if if_pat.match(src_lines[i]):
            nxt = src_lines[i + 1]
            if set_pat.match(nxt):
                found['set_if'] = i + 1
                found['set_body'] = i + 2
            elif rst_pat.match(nxt):
                found['restore_if'] = i + 1
                found['restore_body'] = i + 2

    if len(found) != 4:
        return None, f'missing expected sentinel guard pattern in {src_path}'

    report = {}
    for tag, lno in found.items():
        report[tag] = {
            'line': lno,
            'count': dfa_cov.lines.get(lno, 0),
            'branches': list(dfa_cov.branches.get(lno, [])),
        }
    return report, None


def check_thresholds(variant, union_pf, union_tot, dfa_cov, build_dir, bump):
    """Return list of failure strings for --check-thresholds."""
    cfg = THRESHOLDS[variant]
    errs = []

    min_tl, min_tb = cfg['total']
    min_tl += bump
    min_tb += bump
    if union_tot['line_pct'] < min_tl:
        errs.append(
            f"TOTAL line coverage {union_tot['line_pct']:.2f}% "
            f"< floor {min_tl:.2f}%"
        )
    if union_tot['branch_pct'] < min_tb:
        errs.append(
            f"TOTAL branch coverage {union_tot['branch_pct']:.2f}% "
            f"< floor {min_tb:.2f}%"
        )

    for fname, (fl, fb) in cfg['files'].items():
        st = union_pf.get(fname)
        if not st or st['lines_total'] == 0:
            errs.append(f'{fname}: no coverage data collected')
            continue
        if st['line_pct'] < fl + bump:
            errs.append(
                f"{fname} line {st['line_pct']:.2f}% < floor {fl + bump:.2f}%"
            )
        if st['branch_pct'] is not None and st['branch_pct'] < fb + bump:
            errs.append(
                f"{fname} branch {st['branch_pct']:.2f}% "
                f"< floor {fb + bump:.2f}%"
            )

    sent, err = locate_dfa_sentinel_lines(dfa_cov, build_dir)
    if err:
        errs.append(f'lib/dfa.c sentinel check: {err}')
    else:
        for tag in ('set_body', 'restore_body'):
            info = sent[tag]
            if info['count'] <= 0:
                errs.append(
                    f"lib/dfa.c:{info['line']} ({tag}) has 0 hits"
                )
        for tag in ('set_if', 'restore_if'):
            info = sent[tag]
            brs = info['branches']
            if len(brs) >= 2 and any(c <= 0 for c in brs):
                errs.append(
                    f"lib/dfa.c:{info['line']} ({tag}) untaken branch: {brs}"
                )

    return errs, sent


def fmt_pct(pct):
    return 'N/A' if pct is None else f'{pct:6.2f}%'


def format_markdown(variant, u_pf, u_tot, r_pf, r_tot, sent, errs=None):
    """Build a GitHub-Flavored Markdown coverage summary."""
    out = [
        f'### Coverage Summary (`{variant}`)',
        '',
        '| File | Union Line % | Union Branch % '
        '| Release Line % | Release Branch % |',
        '| --- | ---: | ---: | ---: | ---: |',
    ]
    for f in TRACKED_FILES:
        u = u_pf[f]
        r = r_pf[f]
        out.append(
            f"| `{f}` | {fmt_pct(u['line_pct']).strip()} "
            f"({u['lines_hit']}/{u['lines_total']}) "
            f"| {fmt_pct(u['branch_pct']).strip()} "
            f"({u['branches_hit']}/{u['branches_total']}) "
            f"| {fmt_pct(r['line_pct']).strip()} "
            f"| {fmt_pct(r['branch_pct']).strip()} |"
        )
    out.append(
        f"| **TOTAL** | **{u_tot['line_pct']:.2f}%** "
        f"({u_tot['lines_hit']}/{u_tot['lines_total']}) "
        f"| **{u_tot['branch_pct']:.2f}%** "
        f"({u_tot['branches_hit']}/{u_tot['branches_total']}) "
        f"| **{r_tot['line_pct']:.2f}%** "
        f"| **{r_tot['branch_pct']:.2f}%** |"
    )
    if sent:
        sb = sent['set_body']
        rb = sent['restore_body']
        out.append('')
        out.append(
            f"Fork `lib/dfa.c` sentinel hits: "
            f"L{sb['line']}={sb['count']}, L{rb['line']}={rb['count']}. "
            f"Functions covered: {u_tot['funcs_hit']}/{u_tot['funcs_total']}."
        )
    if errs is not None:
        if errs:
            out.append('')
            out.append('**Threshold check: FAILED**')
            for e in errs:
                out.append(f'- {e}')
        else:
            out.append('')
            out.append('**Threshold check: PASSED**')
    out.append('')
    return '\n'.join(out)


def print_table(variant, u_pf, u_tot, r_pf, r_tot, sent):
    """Print aligned text table to stdout."""
    print(f'=== Coverage Report (variant={variant}) ===')
    hdr = (
        f"{'File':24s} {'U-Line':>8s} {'U-Br':>8s} "
        f"{'R-Line':>8s} {'R-Br':>8s}   U-Counts"
    )
    print(hdr)
    print('-' * len(hdr))
    for f in TRACKED_FILES:
        u = u_pf[f]
        r = r_pf[f]
        print(
            f"{f:24s} {fmt_pct(u['line_pct']):>8s} "
            f"{fmt_pct(u['branch_pct']):>8s} "
            f"{fmt_pct(r['line_pct']):>8s} {fmt_pct(r['branch_pct']):>8s}   "
            f"L:{u['lines_hit']}/{u['lines_total']} "
            f"B:{u['branches_hit']}/{u['branches_total']}"
        )
    print('-' * len(hdr))
    print(
        f"{'TOTAL':24s} {fmt_pct(u_tot['line_pct']):>8s} "
        f"{fmt_pct(u_tot['branch_pct']):>8s} "
        f"{fmt_pct(r_tot['line_pct']):>8s} {fmt_pct(r_tot['branch_pct']):>8s}  "
        f" L:{u_tot['lines_hit']}/{u_tot['lines_total']} "
        f"B:{u_tot['branches_hit']}/{u_tot['branches_total']}"
    )
    if sent:
        si = sent['set_if']
        sb = sent['set_body']
        ri = sent['restore_if']
        rb = sent['restore_body']
        print(
            f"lib/dfa.c sentinel: L{si['line']} br={si['branches']} "
            f"L{sb['line']}={sb['count']} | "
            f"L{ri['line']} br={ri['branches']} L{rb['line']}={rb['count']}"
        )


def print_uncovered(union):
    """Print uncovered functions and lines summary per file."""
    print('\n=== Uncovered Functions & Summary ===')
    for f in TRACKED_FILES:
        cov = union[f]
        uncov_fns = sorted(
            (sl, name)
            for (sl, _el), (name, ec, _be, _bt) in cov.functions.items()
            if ec == 0
        )
        uncov_lines = sorted(
            ln for ln, c in cov.lines.items() if c == 0
        )
        if not uncov_fns and not uncov_lines:
            continue
        print(f'{f}: {len(uncov_fns)} uncov funcs, '
              f'{len(uncov_lines)} uncov lines')
        if uncov_fns:
            fn_list = ', '.join(f'{nm}:{ln}' for ln, nm in uncov_fns[:15])
            if len(uncov_fns) > 15:
                fn_list += f', ... (+{len(uncov_fns) - 15})'
            print(f'  funcs: {fn_list}')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--build-dir', default='.',
                    help='Coverage build directory (default: .)')
    ap.add_argument('--gcov', default='gcov',
                    help='gcov executable (default: gcov)')
    ap.add_argument('--variant', choices=('avx2', 'swar'), default='avx2',
                    help='Build variant for threshold checks (default: avx2)')
    ap.add_argument('--check-thresholds', action='store_true',
                    help='Fail if coverage falls below variant floors')
    ap.add_argument('--threshold-bump', type=float, default=0.0,
                    help='Add offset to floors (e.g. for negative tests)')
    ap.add_argument('--summary-file',
                    help='Append Markdown summary table to PATH')
    ap.add_argument('--json-out',
                    help='Write machine-readable JSON report to PATH')
    ap.add_argument('--list-uncovered', action='store_true',
                    help='List remaining uncovered functions per file')
    ap.add_argument('--jobs', type=int, default=min(8, os.cpu_count() or 1),
                    help='Parallel gcov worker threads')
    args = ap.parse_args()

    union, release = aggregate(args.build_dir, args.gcov, args.jobs)
    u_pf, u_tot = compute_totals(union)
    r_pf, r_tot = compute_totals(release)
    sent, sent_err = locate_dfa_sentinel_lines(union['lib/dfa.c'],
                                               args.build_dir)

    errs = None
    if args.check_thresholds:
        errs, _ = check_thresholds(
            args.variant, u_pf, u_tot, union['lib/dfa.c'],
            args.build_dir, args.threshold_bump,
        )

    print_table(args.variant, u_pf, u_tot, r_pf, r_tot, sent)
    if args.list_uncovered:
        print_uncovered(union)

    if args.summary_file:
        md = format_markdown(
            args.variant, u_pf, u_tot, r_pf, r_tot, sent, errs=errs,
        )
        with open(args.summary_file, 'a', encoding='utf-8') as fh:
            fh.write(md)

    if args.json_out:
        payload = {
            'variant': args.variant,
            'union': {'files': u_pf, 'total': u_tot},
            'release': {'files': r_pf, 'total': r_tot},
            'dfa_sentinel': sent,
            'dfa_sentinel_error': sent_err,
            'threshold_errors': errs,
        }
        with open(args.json_out, 'w', encoding='utf-8') as fh:
            json.dump(payload, fh, indent=2, sort_keys=True)
            fh.write('\n')

    if errs is not None:
        if errs:
            print('\nTHRESHOLD CHECK FAILED:', file=sys.stderr)
            for e in errs:
                print(f'  - {e}', file=sys.stderr)
            return 1
        print('\nTHRESHOLD CHECK PASSED.')

    return 0


if __name__ == '__main__':
    sys.exit(main())
