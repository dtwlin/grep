# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""CLI flags, long aliases, option precedence, filters, and resource limits."""

import os
from pathlib import Path
import resource
import subprocess

from .harness import GrepTestCase
from .oracles import make_clean_lines


class TestCliOptions(GrepTestCase):
    def test_version_help_no_args_and_terminator(self):
        for flag in ('-V', '--version'):
            res = subprocess.run(
                ['grep', flag], executable=self.grep,
                env=self.base_env('C', 1), capture_output=True, timeout=30)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, b'')
            self.assertIn(b'GNU grep', res.stdout)
            self.assertIn(b'Mike Haertel', res.stdout)

        res = subprocess.run(
            ['grep', '--help'], executable=self.grep,
            env=self.base_env('C', 1), capture_output=True, timeout=30)
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertEqual(res.stderr, b'')
        self.assertIn(b'Usage:', res.stdout)
        self.assertIn(b'--extended-regexp', res.stdout)

        self.check([], b'', 2, threads_list=(1,), stderr_substr=b'Usage:')

        # '--' ends option parsing for patterns and filenames starting with '-'.
        Path('-dash').write_bytes(b'-foo\n-e\nbar\n')
        self.check(['--', '-foo', '-dash'], b'-foo\n')
        self.check(['-F', '--', '-e', '-dash'], b'-e\n')
        self.check(['-e', '-foo', '--', '-dash'], b'-foo\n')

    def test_all_long_option_aliases(self):
        Path('f').write_bytes(b'pre\nHit 1\npost\nmiss\n')
        Path('f2').write_bytes(b'miss\n')
        Path('pat').write_bytes(b'Hit\n')
        os.makedirs('sub')
        Path('sub/a').write_bytes(b'Hit\n')
        Path('sub/lnk').symlink_to('a')

        self.check(['--basic-regexp', r'Hit [0-9]\{1\}', 'f'], b'Hit 1\n')
        self.check(['--extended-regexp', 'Hit [0-9]+', 'f'], b'Hit 1\n')
        self.check(['--fixed-strings', 'Hit 1', 'f'], b'Hit 1\n')
        self.check(['--fixed-regexp', 'Hit 1', 'f'], b'Hit 1\n')
        if self.have_pcre:
            self.check(['--perl-regexp', r'Hit \d+', 'f'], b'Hit 1\n')

        self.check(['--before-context=1', '--after-context=1', 'Hit', 'f'],
                   b'pre\nHit 1\npost\n')
        self.check(['--context=1', 'Hit', 'f'], b'pre\nHit 1\npost\n')
        self.check(['--line-number', '--byte-offset', '--with-filename',
                    'Hit', 'f'], b'f:2:4:Hit 1\n')
        self.check(['--no-filename', 'Hit', 'f', 'f2'], b'Hit 1\n')
        self.check(['--only-matching', 'Hit', 'f'], b'Hit\n')
        self.check(['--count', 'Hit', 'f'], b'1\n')
        self.check(['--files-with-matches', 'Hit', 'f', 'f2'], b'f\n')
        self.check(['--files-without-match', 'Hit', 'f', 'f2'], b'f2\n')
        self.check(['--invert-match', 'Hit', 'f'], b'pre\npost\nmiss\n')
        self.check(['--ignore-case', 'hit 1', 'f'], b'Hit 1\n')
        self.check(['--ignore-case', '--no-ignore-case', 'hit 1', 'f'], b'', 1)
        self.check(['--word-regexp', 'Hit', 'f'], b'Hit 1\n')
        self.check(['--line-regexp', 'Hit 1', 'f'], b'Hit 1\n')
        self.check(['--null', '-l', 'Hit', 'f'], b'f\0')
        self.check(['--null-data', 'a', ], b'a\0', pipe=b'a\0b\0')
        self.check(['--initial-tab', '-n', 'Hit', 'f'], b' 2:\tHit 1\n')
        self.check(['--quiet', 'Hit', 'f'], b'', 0)
        self.check(['--silent', 'Hit', 'f'], b'', 0)
        self.check(['--text', 'Hit', 'f'], b'Hit 1\n')
        self.check(['--binary', 'Hit', 'f'], b'Hit 1\n')
        self.check(['--no-messages', 'Hit', 'no_such_file'], b'', 2)
        self.check(['--recursive', 'Hit', 'sub'], b'sub/a:Hit\n')
        self.check(['--dereference-recursive', '-lZ', 'Hit', 'sub'],
                   b'sub/a\0sub/lnk\0', unordered_names=True)
        self.check(['--regexp=Hit', 'f'], b'Hit 1\n')
        self.check(['--file=pat', 'f'], b'Hit 1\n')
        self.check(['--label=lbl', '-H', 'Hit'], b'lbl:Hit\n', pipe=b'Hit\n')
        self.check(['--binary-files=text', 'hit'], b'hit\0\n', pipe=b'hit\0\n')
        self.check(['--binary-files=without-match', 'hit'], b'', 1,
                   pipe=b'hit\0\n')

        # --color / --colour aliases and case-insensitive values.
        colored = b'\x1b[01;31m\x1b[KHit\x1b[m\x1b[K 1\n'
        for val in ('always', 'ALWAYS', 'yes', 'Yes', 'force', 'FORCE'):
            self.check([f'--color={val}', 'Hit', 'f'], colored)
        self.check(['--colour=always', 'Hit', 'f'], colored)
        for val in ('never', 'NEVER', 'no', 'No', 'none', 'NONE',
                    'auto', 'AUTO', 'tty', 'TTY', 'if-tty', 'If-Tty'):
            self.check([f'--color={val}', 'Hit', 'f'], b'Hit 1\n')
        self.check(['--color', 'Hit', 'f'], b'Hit 1\n')

    def test_matcher_conflicts_duplicates_and_x_flag(self):
        Path('f').write_bytes(b'a+b\naab\n')
        # Duplicate identical matcher flags are allowed.
        self.check(['-E', '-E', 'a+b', 'f'], b'aab\n')
        self.check(['-F', '-F', 'a+b', 'f'], b'a+b\n')
        self.check(['-G', '-G', 'a+b', 'f'], b'a+b\n')
        if self.have_pcre:
            self.check(['-P', '-P', 'a+b', 'f'], b'aab\n')

        # All conflicting matcher pairs fail with exit 2.
        pairs = [('-E', '-F'), ('-E', '-G'), ('-F', '-G')]
        if self.have_pcre:
            pairs += [('-E', '-P'), ('-F', '-P'), ('-G', '-P')]
        for a, b in pairs:
            self.check([a, b, 'a', 'f'], b'', 2, threads_list=(1,),
                       stderr_substr=b'conflicting matchers')

        # Undocumented -X matcher selector.
        self.check(['-X', 'egrep', 'a+b', 'f'], b'aab\n')
        self.check(['-X', 'fgrep', 'a+b', 'f'], b'a+b\n')
        self.check(['-X', 'grep', 'a+b', 'f'], b'a+b\n')
        if self.have_pcre:
            self.check(['-X', 'perl', 'a+b', 'f'], b'aab\n')
        self.check(['-X', 'bogus', 'a', 'f'], b'', 2, threads_list=(1,),
                   stderr_substr=b'invalid matcher')
        self.check(['-X', 'egrep', '-X', 'fgrep', 'a', 'f'], b'', 2,
                   threads_list=(1,), stderr_substr=b'conflicting matchers')

    def test_quiet_list_count_precedence_matrix(self):
        Path('yes').write_bytes(b'hit1\nhit2\n')
        Path('no').write_bytes(b'miss\n')

        # -q overrides -l, -L, -c; -l/-L override -c; last of -l/-L wins.
        cases = [
            (['-l', '-c'], b'yes\n', 0),
            (['-c', '-l'], b'yes\n', 0),
            (['-L', '-c'], b'no\n', 0),
            (['-c', '-L'], b'no\n', 0),
            (['-l', '-L'], b'no\n', 0),
            (['-L', '-l'], b'yes\n', 0),
            (['-q', '-l'], b'', 0),
            (['-l', '-q'], b'', 0),
            (['-q', '-L'], b'', 0),
            (['-L', '-q'], b'', 0),
            (['-q', '-c'], b'', 0),
            (['-c', '-q'], b'', 0),
        ]
        for flags, want, rc in cases:
            self.check([*flags, 'hit', 'yes', 'no'], want, rc)

        # Single non-matching file checks exit code and -L vs -l vs -q.
        self.check(['-L', '-c', 'hit', 'no'], b'no\n', 1)
        self.check(['-l', '-c', 'hit', 'no'], b'', 1)
        self.check(['-q', '-L', 'hit', 'no'], b'', 1)
        self.check(['-q', '-c', 'hit', 'no'], b'', 1)

    def test_max_count_and_digit_context_parsing(self):
        Path('f').write_bytes(b'1\n2\nhit1\n4\nhit2\n6\nhit3\n8\n')
        Path('no').write_bytes(b'miss\n')

        # Negative and overflowing -m values mean unlimited matches.
        self.check(['-m', '-1', 'hit', 'f'], b'hit1\nhit2\nhit3\n')
        self.check(['-m', '-999', 'hit', 'f'], b'hit1\nhit2\nhit3\n')
        self.check(['-m', '999999999999999999999999999999', 'hit', 'f'],
                   b'hit1\nhit2\nhit3\n')
        self.check(['-m0', '-v', 'hit', 'f'], b'', 1)
        self.check(['-m0', '-C1', 'hit', 'f'], b'', 1)
        self.check(['-m1', '-c', 'hit', 'f'], b'1\n')
        self.check(['-m1', '-l', 'hit', 'f'], b'f\n')
        self.check(['-m1', '-L', 'hit', 'f'], b'', 0)
        self.check(['-m1', '-L', 'hit', 'no'], b'no\n', 1)
        self.check(['-m1', '-q', 'hit', 'f'], b'', 0)

        # Digit context options: -0, leading zeros, multi-digit, overflow.
        self.check(['-0', 'hit1', 'f'], b'hit1\n')
        self.check(['-000000000002', 'hit1', 'f'], b'1\n2\nhit1\n4\nhit2\n')
        self.check(['-1', '-2', 'hit1', 'f'], b'1\n2\nhit1\n4\nhit2\n')
        self.check(['-12', 'hit1', 'f'],
                   b'1\n2\nhit1\n4\nhit2\n6\nhit3\n8\n')
        self.check(['-C', '999999999999999999999999999999', 'hit1', 'f'],
                   b'1\n2\nhit1\n4\nhit2\n6\nhit3\n8\n')
        self.check(['-' + '9' * 40, 'hit1', 'f'], b'', 2, threads_list=(1,),
                   stderr_substr=b'...')
        self.check(['-B', '-1', 'hit1', 'f'], b'', 2, threads_list=(1,),
                   stderr_substr=b'invalid context')
        self.check(['-C', '-1', 'hit1', 'f'], b'', 2, threads_list=(1,),
                   stderr_substr=b'invalid context')

    def test_exclude_include_and_dir_filters(self):
        os.makedirs('flt/skip')
        os.makedirs('flt/keep')
        for fn in ('flt/a1.txt', 'flt/a2.txt', 'flt/b1.txt',
                   'flt/keep/ok.c', 'flt/keep/skip_me.c', 'flt/skip/no.c'):
            Path(fn).write_bytes(b'hit\n')

        # Non-simple wildcard --include ('?' and '[...]') disables fast path.
        self.check(['-rlZ', '--include=a?.txt', 'hit', 'flt'],
                   b'flt/a1.txt\0flt/a2.txt\0', unordered_names=True)
        self.check(['-rlZ', '--include=[ab]1.txt', 'hit', 'flt'],
                   b'flt/a1.txt\0flt/b1.txt\0', unordered_names=True)

        # Mixed --include and --exclude, plus --exclude-dir with trailing '/'.
        self.check(['-rlZ', '--include=*.c', '--exclude=skip_*.c',
                    '--exclude-dir=skip/', 'hit', 'flt'],
                   b'flt/keep/ok.c\0', unordered_names=True)

        # Command-line file operands respect --exclude and --include.
        self.check(['-lZ', '--exclude=*.txt', 'hit',
                    'flt/a1.txt', 'flt/keep/ok.c'], b'flt/keep/ok.c\0')
        self.check(['-lZ', '--include=*.c', 'hit',
                    'flt/a1.txt', 'flt/keep/ok.c'], b'flt/keep/ok.c\0')

        # --exclude-dir skips explicit dir operand, but implicit '.' stays.
        self.check(['-r', '--exclude-dir=flt', 'hit', 'flt'], b'', 1)
        self.check(['-rlZ', '--exclude-dir=.', '--exclude-dir=skip', 'hit'],
                   b'a1.txt\0a2.txt\0b1.txt\0keep/ok.c\0keep/skip_me.c\0',
                   cwd=str(Path('flt').resolve()), unordered_names=True)

        # Missing --exclude-from file fails with exit 2.
        self.check(['-r', '--exclude-from=no_such_excl', 'hit', 'flt'],
                   b'', 2, threads_list=(1,), stderr_substr=b'No such file')

    def test_closed_stdin_and_rlimit_nofile(self):
        Path('small').write_bytes(b'hit\n')
        big = make_clean_lines(36864, 64) + b'hit\n'
        Path('big_cs').write_bytes(big)
        os.makedirs('csdir')
        Path('csdir/a').write_bytes(b'hit\n')

        # Searching files or dirs with fd 0 closed must succeed cleanly.
        self.check_closed_stdin(['hit', 'small'], b'hit\n')
        self.check_closed_stdin(['hit', 'big_cs'], b'hit\n')
        self.check_closed_stdin(['-r', 'hit', 'csdir'], b'csdir/a:hit\n')

        # Searching stdin with fd 0 closed must fail with exit 2.
        self.check_closed_stdin(['hit'], b'', 2, expect_stderr=True)
        self.check_closed_stdin(['hit', '-'], b'', 2, expect_stderr=True)

        # Low RLIMIT_NOFILE must throttle workers without hitting EMFILE.
        os.makedirs('fdlim')
        expected = []
        for d in range(10):
            sub = Path(f'fdlim/d{d}')
            sub.mkdir()
            for i in range(6):
                fn = sub / f'f{i}'
                fn.write_bytes(b'hit\n')
                expected.append(f'fdlim/d{d}/f{i}:hit\n'.encode())
        soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
        target_fd = min(soft, 24)
        for threads in (1, 4, 16, None):
            def lower_nofile():
                resource.setrlimit(resource.RLIMIT_NOFILE, (target_fd, hard))
            res = subprocess.run(
                ['grep', '-r', 'hit', 'fdlim'], executable=self.grep,
                env=self.base_env('C', threads), capture_output=True,
                preexec_fn=lower_nofile, timeout=30)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, b'')
            self.assertCountEqual(res.stdout.splitlines(True), expected)

    def test_exit_status_error_matrix_locales_and_many_e(self):
        Path('yes').write_bytes(b'hit\n')
        Path('no').write_bytes(b'miss\n')
        err_miss = b'grep: missing: No such file or directory\n'

        # Exit-code 0/1/2 matrix with missing files across -q, -s, -l, -L, -c.
        self.check(['-q', 'hit', 'yes', 'missing'], b'', 0)
        self.check(['-q', 'hit', 'missing', 'yes'], b'', 0, err_miss)
        self.check(['-q', 'hit', 'missing', 'no'], b'', 2, err_miss)
        self.check(['-qs', 'hit', 'missing', 'no'], b'', 2)
        self.check(['-s', 'hit', 'yes', 'missing'], b'yes:hit\n', 2)
        self.check(['-L', 'hit', 'yes', 'missing'], b'', 2, err_miss)
        self.check(['-L', 'hit', 'no', 'missing'], b'no\n', 2, err_miss)
        self.check(['-l', 'hit', 'yes', 'missing'], b'yes\n', 2, err_miss)
        self.check(['-c', 'hit', 'yes', 'missing'], b'yes:1\n', 2, err_miss)
        self.check(['-E', '[unclosed', 'missing'], b'', 2, threads_list=(1,),
                   stderr_substr=b'Unmatched')

        # Split locale env (LANG without LC_ALL; LC_CTYPE + LC_COLLATE).
        lang = self.require_utf8()
        u8_line = 'café\nCAFÉ\n'.encode()
        for env_patch in ({'LANG': lang},
                          {'LC_CTYPE': lang, 'LC_COLLATE': 'C'}):
            env = dict(os.environ)
            for k in ('LC_ALL', 'LANG', 'LC_CTYPE', 'LC_COLLATE',
                      'GREP_THREADS'):
                env.pop(k, None)
            env.update(env_patch)
            res = subprocess.run(
                ['grep', '-Fi', 'café'], executable=self.grep, env=env,
                input=u8_line, capture_output=True, timeout=30)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, b'')
            self.assertEqual(res.stdout, u8_line)

        # 120 -e arguments on the command line across -F, -E, -G, plus -e ''.
        e_flags = []
        for i in range(120):
            e_flags += ['-e', f'tok_{i:03d}']
        e_in = b'tok_000\nmiss\ntok_060\ntok_119\n'
        for eng in ('-F', '-E', '-G'):
            self.check([eng, *e_flags], b'tok_000\ntok_060\ntok_119\n',
                       pipe=e_in)
        self.check(['-F', '-e', 'nope', '-e', ''], e_in, pipe=e_in)
