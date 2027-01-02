# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Subprocess test harness and shared assertions for grep oracle tests."""

from contextlib import nullcontext
import locale
import os
import subprocess
import sys
import tempfile
import unittest

GREP = None
HAVE_PCRE = True


def configure(grep_path, have_pcre):
    """Configure the target grep binary path and PCRE availability."""
    global GREP, HAVE_PCRE
    GREP = grep_path
    HAVE_PCRE = have_pcre


class GrepTestCase(unittest.TestCase):
    """Base TestCase with temp working dir and multi-thread check helpers."""

    @property
    def grep(self):
        return GREP

    @property
    def have_pcre(self):
        return HAVE_PCRE

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(work.name)

    def pick_locale(self, candidates):
        """Select the first available LC_CTYPE locale without mutating it."""
        saved = locale.setlocale(locale.LC_CTYPE)
        try:
            for lang in candidates:
                try:
                    locale.setlocale(locale.LC_CTYPE, lang)
                    return lang
                except locale.Error:
                    continue
            return None
        finally:
            locale.setlocale(locale.LC_CTYPE, saved)

    def require_utf8(self):
        lang = self.pick_locale(('C.UTF-8', 'en_US.UTF-8', 'en_US.utf8'))
        if lang is None:
            self.skipTest('no UTF-8 locale')
        return lang

    def require_pcre(self):
        if not HAVE_PCRE:
            self.skipTest('built without PCRE2')

    def base_env(self, lang='C', threads=None, env_extra=None):
        env = dict(os.environ, LC_ALL=lang)
        env.pop('GREP_THREADS', None)
        env.pop('GREP_COLORS', None)
        env.pop('GREP_COLOR', None)
        if threads is not None:
            env['GREP_THREADS'] = str(threads)
        if env_extra:
            env.update(env_extra)
        return env

    def check(self, args, output, status=0, error=b'', *, pipe=None,
              stdin=None, start=0, stop=None, unordered_names=False,
              to_file=False, to_devnull=False, lang='C', env_extra=None,
              cwd=None, threads_list=(1, 2, 4, None), stderr_substr=None):
        """Check each invocation, including silent failures and extra output."""
        source = 'pipe' if pipe is not None else getattr(stdin, 'name', None)
        if to_devnull:
            self.assertEqual(output, b'')
        for threads in threads_list:
            env = self.base_env(lang, threads, env_extra)
            with self.subTest(args=args, threads=threads, stdin=source):
                if stdin is not None:
                    stdin.seek(start)
                if to_devnull:
                    dest = open(os.devnull, 'wb')
                elif to_file:
                    dest = tempfile.TemporaryFile()
                else:
                    dest = nullcontext()
                with dest as out:
                    # subprocess supplies its own timeout (no require_timeout_).
                    result = subprocess.run(
                        ['grep', *args], executable=GREP, env=env, cwd=cwd,
                        input=pipe, stdin=stdin, stdout=out or subprocess.PIPE,
                        stderr=subprocess.PIPE, timeout=60)
                    if to_devnull:
                        got = b''
                    elif to_file:
                        out.seek(0)
                        got = out.read()
                    else:
                        got = result.stdout
                self.assertEqual(result.returncode, status, result.stderr[:400])
                if stderr_substr is not None:
                    self.assertTrue(result.stderr, 'expected non-empty stderr')
                    self.assertIn(stderr_substr, result.stderr)
                else:
                    self.assertEqual(result.stderr, error)
                if unordered_names:
                    # Directory enumeration order is filesystem-dependent.
                    # Keep duplicates and require the final NUL, too.
                    self.assertTrue(got.endswith(b'\0'))
                    self.assertCountEqual(got.split(b'\0'), output.split(b'\0'))
                elif got != output:
                    pos = next((i for i, (a, b) in enumerate(zip(got, output))
                                if a != b), min(len(got), len(output)))
                    self.fail(f'stdout differs at byte {pos}: '
                              f'got {got[pos:pos+60]!r} ({len(got)} bytes), '
                              f'want {output[pos:pos+60]!r} '
                              f'({len(output)} bytes)')
                if stop is not None:
                    self.assertEqual(stdin.tell(), stop, 'stdin position')

    def check_unordered_lines(self, args, expected_lines, *, status=0,
                              error=b'', lang='C', env_extra=None,
                              threads_list=(1, 2, 4, None)):
        """Check grep output lines independent of directory traversal order."""
        for threads in threads_list:
            env = self.base_env(lang, threads, env_extra)
            with self.subTest(args=args, threads=threads):
                res = subprocess.run(
                    ['grep', *args], executable=GREP, env=env,
                    capture_output=True, timeout=60)
                self.assertEqual(res.returncode, status, res.stderr[:400])
                self.assertEqual(res.stderr, error)
                self.assertCountEqual(res.stdout.splitlines(True),
                                      expected_lines)

    def check_closed_stdout(self, args, status, *, pipe=None,
                            expect_stderr=True):
        """Run grep with fd 1 closed via an exec trampoline."""
        code = ('import os, sys; os.close(1); '
                'os.execv(sys.argv[1], ["grep", *sys.argv[2:]])')
        for threads in (1, 2, 4, None):
            env = self.base_env('C', threads)
            with self.subTest(closed_stdout=True, args=args, threads=threads):
                # subprocess supplies its own timeout (no require_timeout_).
                res = subprocess.run(
                    [sys.executable, '-c', code, GREP, *args],
                    env=env, input=pipe, capture_output=True, timeout=60)
                self.assertEqual(res.returncode, status, res.stderr[:400])
                if expect_stderr:
                    self.assertTrue(res.stderr, 'expected write error')
                else:
                    self.assertEqual(res.stderr, b'')

    def check_closed_stdin(self, args, output, status=0, *,
                           expect_stderr=False, stderr_substr=None,
                           threads_list=(1, 2, 4, None)):
        """Run grep with fd 0 closed via an exec trampoline."""
        code = ('import os, sys; os.close(0); '
                'os.execv(sys.argv[1], ["grep", *sys.argv[2:]])')
        for threads in threads_list:
            env = self.base_env('C', threads)
            with self.subTest(closed_stdin=True, args=args, threads=threads):
                res = subprocess.run(
                    [sys.executable, '-c', code, GREP, *args],
                    env=env, capture_output=True, timeout=60)
                self.assertEqual(res.returncode, status, res.stderr[:400])
                self.assertEqual(res.stdout, output)
                if stderr_substr is not None:
                    self.assertIn(stderr_substr, res.stderr)
                elif expect_stderr:
                    self.assertTrue(res.stderr, 'expected stdin error')
                else:
                    self.assertEqual(res.stderr, b'')
