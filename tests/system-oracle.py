# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Black-box tests. Run with: python3 tests/system-oracle.py /path/to/grep

Build expected answers from the input, never from the serial implementation.
The same tests can therefore be checked independently against upstream grep.
For a standalone build without PCRE, set PCRE_WORKS=0.
"""

from contextlib import nullcontext
import ctypes
import ctypes.util
import itertools
import locale
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import tempfile
import threading
import unittest


def literal_matches(line, keys, mode):
    """Brute-force leftmost, longest, non-overlapping literal matches."""
    icase = 'i' in mode
    text = line.lower() if icase else line
    folded = [k.lower() if icase else k for k in keys]
    pos = 0
    while pos < len(text):
        length = 0
        for key in folded:
            if not text.startswith(key, pos):
                continue
            if 'x' in mode and text != key:
                continue
            if 'w' in mode:
                end = pos + len(key)
                neighbors = (text[max(0, pos - 1):pos], text[end:end + 1])
                if any(c.isalnum() or c == b'_' for c in neighbors):
                    continue
            length = max(length, len(key))
        if length:
            yield pos, line[pos:pos + length]
        pos += length or 1


def regex_nbo(data, pattern):
    """Independent Python re oracle for single-byte -nbo output."""
    out = bytearray()
    offset = 0
    compiled = re.compile(pattern)
    for lineno, line in enumerate(data.split(b'\n'), 1):
        if lineno == data.count(b'\n') + 1 and line == b'':
            break
        for match in compiled.finditer(line):
            out += b'%d:%d:%s\n' % (lineno, offset + match.start(),
                                    match.group(0))
        offset += len(line) + 1
    return bytes(out)


def make_clean_lines(count, width=64, char=b'.'):
    """Return COUNT newline-terminated ASCII filler lines of WIDTH bytes."""
    return (char * (width - 1) + b'\n') * count


def _load_libc_wctype():
    """Return (towupper, towlower) callables from libc, or (None, None)."""
    libc = None
    try:
        libc = ctypes.CDLL(None)
        tu, tl = libc.towupper, libc.towlower
    except (OSError, AttributeError):
        name = ctypes.util.find_library('c')
        if not name:
            return None, None
        try:
            libc = ctypes.CDLL(name)
            tu, tl = libc.towupper, libc.towlower
        except (OSError, AttributeError):
            return None, None
    for fn in (tu, tl):
        fn.argtypes = [ctypes.c_uint32]
        fn.restype = ctypes.c_uint32
    return tu, tl


def case_fold_group(cp, toupper_fn, tolower_fn):
    """Return code points case-equivalent to CP under toupper/tolower."""
    uc = toupper_fn(cp)
    lc = tolower_fn(uc)
    group = {cp, uc}
    if toupper_fn(lc) == uc:
        group.add(lc)
    for extra in (0x0131, 0x017f):
        if toupper_fn(extra) == uc:
            group.add(extra)
    return group


def libc_case_fold_table(lang, chars):
    """Query libc case equivalence classes for CHARS under locale LANG."""
    tu, tl = _load_libc_wctype()
    if tu is None:
        return None
    saved = locale.setlocale(locale.LC_CTYPE)
    try:
        locale.setlocale(locale.LC_CTYPE, lang)
        if tu(ord('a')) != ord('A') or tl(ord('A')) != ord('a'):
            return None
        return {ch: case_fold_group(ord(ch), tu, tl) for ch in chars}
    except locale.Error:
        return None
    finally:
        locale.setlocale(locale.LC_CTYPE, saved)


class GrepSystem(unittest.TestCase):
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

    def test_literals(self):
        # Exhaust all short records, including empty records, word boundaries,
        # overlapping hits and case variants. End without a newline.
        lines = [bytes(chars) for n in range(6)
                 for chars in itertools.product(b'aAb_-', repeat=n)]
        lines.extend([b'abaaba', b'__ABA--ab-a', b'\xffba\0a\r', b'AbA'])
        Path('words').write_bytes(b'\n'.join(lines))
        keys = [b'a', b'aba', b'ab', b'ba', b'ab', b'bab']
        Path('patterns').write_bytes(b'\n'.join(keys))
        for mode in ('', 'i', 'w', 'iw', 'x', 'ix'):
            expected = bytearray()
            offset = 0
            for number, line in enumerate(lines, 1):
                for pos, match in literal_matches(line, keys, mode):
                    expected += b'%d:%d:%s\n' % (number, offset + pos, match)
                offset += len(line) + 1
            self.check(['-aFnbo' + mode, '-f', 'patterns', 'words'], expected)

    def test_stdin_patterns(self):
        Path('table').write_bytes(b'no\nred\n\nblue\na\0b\nred tail\nlast')
        args = ['-f', '-', 'table']
        # Zero patterns differ from one empty pattern. -o suppresses the
        # empty matches but must still return success for selected lines.
        self.check(['-aFn', *args], b'', 1, pipe=b'')
        self.check(['-aFxn', *args], b'3:\n', pipe=b'\n')
        self.check(['-aFno', *args], b'', pipe=b'\n')
        self.check(['-aFn', '-e', 'blue', *args],
                   b'2:red\n4:blue\n5:a\0b\n6:red tail\n7:last\n',
                   pipe=b'red\na\0b\nlast')

    def test_backreferences(self):
        # An anchored back-reference selects exactly two equal nonempty halves.
        words = [bytes(chars) for n in range(9)
                 for chars in itertools.product(b'ab', repeat=n)]
        words.append(b'abababababab')
        data = b'\n'.join(words)
        expected = b''.join(b'%d:%s\n' % (n, word)
                            for n, word in enumerate(words, 1)
                            if word and word == word[:len(word)//2] * 2)
        for engine, regex in [('-G', r'^\([ab]\{1,\}\)\1$'),
                              ('-E', r'^([ab]+)\1$')]:
            self.check([engine, '-n', regex], expected, pipe=data)
        if HAVE_PCRE:
            self.check(['-Pn', r'^([ab]+)\1$'], expected, pipe=data)

    def test_utf8(self):
        # -b counts bytes, -w checks neighboring characters and -i must
        # print the original spelling. Do not silently fall back to C.
        lang = self.require_utf8()
        data = 'id\néID id_ id\nx id\nidé\n猫:id.\nID'.encode()
        self.check(['-Finbow', 'id'],
                   b'1:0:id\n2:12:id\n3:17:id\n5:29:id\n6:33:ID\n',
                   pipe=data, lang=lang)
        if HAVE_PCRE:
            self.check(['-Pnbo', '(?<=id=)[0-9]+'],
                       b'1:3:17\n2:11:13\n2:17:42\n3:23:2\n',
                       pipe='id=17\nαid=13 id=42\nid=2'.encode(), lang=lang)

    def test_dense_numbered_matches(self):
        # A 20 MiB file has a 5120-entry density cap. Distribute hits evenly
        # across four bands, away from the split points. With two threads,
        # 5120 hits fill four exact multiples of the 256-entry reservation.
        # The 5121st forces a rescan. Also straddle the 4096 formatting cutoff.
        width = 64
        band = 5 * 1024 * 1024 // width
        data = bytearray(make_clean_lines(4 * band, width))
        limits = (4095, 4096, 4097, 5120, 5121)
        tags = b'ABCDE'
        hits = []
        for i in range(max(limits)):
            index = (i % 4) * band + 1 + (i // 4) * 61
            offset = index * width
            markers = bytes(tag for tag, limit in zip(tags, limits)
                            if i < limit)
            row = (markers + b' %05d' % i).ljust(width - 1, b'.') + b'\n'
            data[offset:offset+width] = row
            hits.append((index + 1, offset, row))
        Path('dense').write_bytes(data)
        hits.sort()
        for tag, limit in zip(tags, limits):
            expected = b''.join(b'%d:%d:' % (line, offset) + row
                                for line, offset, row in hits if tag in row)
            self.assertEqual(expected.count(b'\n'), limit)
            self.check(['-Fnb', chr(tag), 'dense'], expected, to_file=True)
        self.check(['-Fc', 'D', 'dense'], b'5120\n')
        self.check(['-Fvc', 'D', 'dense'], b'%d\n' % (4 * band - 5120))

    def test_record_boundaries(self):
        # Split the literal itself across read, tile, slice and chunk edges.
        # In each format the other delimiter is just data. Include adjacent
        # hits, an empty record and an unterminated record at EOF.
        for eol, other, flags in [(b'\n', b'\0', '-a'), (b'\0', b'\n', '-z')]:
            data = bytearray(eol)
            expected = bytearray()
            edges = (32768, 98304, 1048576, 2097152, 4194304)
            for n, edge in enumerate(edges, 2):
                data += b'.' * (edge - 3 - len(data)) + b'needle' + other
                data += b'needleneedle' + eol
                for offset in (edge - 3, edge + 4, edge + 10):
                    expected += b'log\0%d:%d:needle' % (n, offset) + eol
            data += b'needle'
            expected += b'log\0%d:%d:needle' % (n + 1, len(data) - 6) + eol
            Path('log').write_bytes(data)
            args = [flags, '-FHnboZ', '--label=log', 'needle']
            self.check(args + ['log'], expected)
            self.check(args, expected, pipe=data)
            with open('log', 'rb', buffering=0) as stream:
                self.check(args, expected, stdin=stream, stop=len(data))

    def test_context_groups(self):
        # The two middle matches share a context record at the chunk split.
        # Adjacent windows merge; a gap of one emits exactly one separator.
        for eol, flags in [(b'\n', []), (b'\0', ['-z'])]:
            pad = b'.' * (1024 * 1024 - 1)
            rows = b'0 X 2 3 4 X 6 X 8 9 X b'.split()
            data = eol.join([pad, *rows, pad]) + eol
            Path('groups').write_bytes(data)
            first = eol.join([b'2-0', b'3:X', b'4-2', b''])
            rest = eol.join([b'6-4', b'7:X', b'8-6', b'9:X', b'10-8',
                             b'11-9', b'12:X', b'13-b', b''])
            args = flags + ['-nC1', 'X', 'groups']
            self.check(['--group-separator=@', *args], first + b'@\n' + rest)
            self.check(['--no-group-separator', *args], first + rest)

    def test_resume(self):
        # -m must leave seekable stdin just after the selected record, not
        # after the context or the last read. Repeated '-' consumes it again.
        for eol, flags in [(b'\n', []), (b'\0', ['-z'])]:
            prefix = b'ignored' + eol
            records = [b'miss', b'HIT1', b'HIT2', b'miss', b'last']
            Path('input').write_bytes(prefix + eol.join(records))
            args = flags + ['-Hnb', '--label=fd', '-m1', '-A2',
                            '--group-separator=::', 'HIT']
            first = eol.join([b'fd:2:5:HIT1', b'fd-3-10-HIT2',
                              b'fd-4-15-miss', b''])
            second = eol.join([b'fd:1:0:HIT2', b'fd-2-5-miss',
                               b'fd-3-10-last', b''])
            with open('input', 'rb', buffering=0) as stream:
                self.check(args, first, stdin=stream, start=len(prefix),
                           stop=len(prefix) + 10)
                self.check(args + ['-', '-'], first + b'::\n' + second,
                           stdin=stream, start=len(prefix),
                           stop=len(prefix) + 15)

    def test_operand_order(self):
        # Exercise both sides of the 16- and 64-operand dispatch thresholds.
        # NUL framing must preserve even newlines and repeated names verbatim.
        names = ['-flag', 'a\nb', 'x:y', 'a b', 'tab\t', '*', 'empty']
        names += [f'file-{i}' for i in range(56)]
        first_hit = {}
        for i, name in enumerate(names):
            if name == 'empty':
                data = b''
            elif i % 3:
                first_hit[name] = b'hit %d\n' % i
                data = b'skip\n' + first_hit[name] + b'hit again'
            else:
                data = b'miss\n'
            Path(name).write_bytes(data)
        names += ['a\nb', '-flag']
        for size in (15, 16, 63, 64, 65):
            files = names[:size]
            matched = [f for f in files if f in first_hit]
            others = [f for f in files if f not in first_hit]
            self.check(['-HnbZ', '-m1', '--', 'hit', *files],
                       b''.join(f.encode() + b'\0' + b'2:5:' + first_hit[f]
                                for f in matched))
            self.check(['-lZ', '--', 'hit', *files],
                       b''.join(f.encode() + b'\0' for f in matched))
            self.check(['-LZ', '--', 'hit', *files],
                       b''.join(f.encode() + b'\0' for f in others))

    def test_recursive_selection(self):
        for name in ['logs/a.log', 'logs/sub/a.log', 'logs/sub/b\nc.log',
                     'logs/sub/no.log', 'logs/sub/file.txt',
                     'logs/skipdir/b.log']:
            path = Path(name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'hit\n')
        Path('logs/alias.log').symlink_to('a.log')
        args = ['-lZ', '--include=*.log', '--exclude=no.log',
                '--exclude-dir=skipdir', 'hit', 'logs']
        names = b'logs/a.log\0logs/sub/a.log\0logs/sub/b\nc.log\0'
        self.check(['-r', *args], names, unordered_names=True)
        self.check(['-R', *args], names + b'logs/alias.log\0',
                   unordered_names=True)

    def test_error_precedence(self):
        Path('yes').write_bytes(b'hit\n')
        Path('no').write_bytes(b'miss\n')
        # Trigger the file walker, with errors before and after the match.
        files = ['no'] * 15 + ['missing', 'yes', 'absent']
        before = b'grep: missing: No such file or directory\n'
        after = b'grep: absent: No such file or directory\n'
        self.check(['hit', *files], b'yes:hit\n', 2, before + after)
        self.check(['-s', 'hit', *files], b'yes:hit\n', 2)
        self.check(['-q', 'hit', *files], b'', 0, before)
        self.check(['-q', 'hit', *files[:16]], b'', 2, before)
        self.check(['-q', 'hit', 'yes', *files], b'')
        self.check(['-c', 'hit', 'no'], b'0\n', 1)
        self.check(['-LZ', 'hit', 'no'], b'no\0', 1)

    def test_empty_and_tiny_inputs(self):
        fixtures = {
            'empty': b'',
            'nl': b'\n',
            'one': b'a',
            'one_nl': b'a\n',
            'nul': b'\0',
            'one_nul': b'a\0',
        }
        for name, data in fixtures.items():
            Path(name).write_bytes(data)

        self.check(['-f', '/dev/null', 'one_nl'], b'', 1)
        self.check(['-f', '/dev/null', '-L', 'one_nl'], b'one_nl\n', 1)
        self.check(['', 'empty'], b'', 1)
        self.check(['-c', '', 'empty'], b'0\n', 1)
        self.check(['-vc', '', 'empty'], b'', 1)
        self.check(['-l', '', 'empty'], b'', 1)
        self.check(['-L', '', 'empty'], b'empty\n', 1)
        self.check(['-q', '', 'empty'], b'', 1)
        self.check(['-v', '', 'empty'], b'', 1)

        self.check(['', 'nl'], b'\n', 0)
        self.check(['-o', '', 'nl'], b'', 0)
        self.check(['-c', '', 'nl'], b'1\n', 0)
        self.check(['-vc', '', 'nl'], b'', 1)
        self.check(['-l', '', 'nl'], b'nl\n', 0)
        self.check(['-L', '', 'nl'], b'', 0)
        self.check(['-nb', '', 'nl'], b'1:0:\n', 0)
        self.check(['', 'one'], b'a\n', 0)
        self.check(['-nb', 'a', 'one'], b'1:0:a\n', 0)
        self.check(['-v', 'a', 'one'], b'', 1)
        self.check(['-c', 'a', 'one_nl'], b'1\n', 0)
        self.check(['-z', '', 'nul'], b'\0', 0)
        self.check(['-zo', '', 'nul'], b'', 0)
        self.check(['-zc', '', 'nul'], b'1\n', 0)
        self.check(['-znb', 'a', 'one_nul'], b'1:0:a\0', 0)

        for name in ('empty', 'nl', 'one'):
            data = fixtures[name]
            want = data if data == b'\n' else b''
            rc = 0 if data else 1
            self.check(['-o', ''], b'', rc, pipe=data)
            self.check(['-c', ''], b'1\n' if data else b'0\n', rc, pipe=data)
            with open(name, 'rb', buffering=0) as stream:
                if name == 'nl':
                    self.check([''], want, rc, stdin=stream, stop=len(data))
                elif name == 'empty':
                    self.check([''], b'', 1, stdin=stream, stop=0)

    def test_single_byte_count_fast_path(self):
        lines = []
        target = b'Z'
        # Exercise every offset around 32B/64B AVX2 lanes plus multiple hits.
        for length in range(131):
            buf = bytearray(b'.' * length)
            for pos in (0, 1, 30, 31, 32, 33, 62, 63, 64, 65):
                if pos < length and (length + pos) % 7 == 0:
                    buf[pos:pos + 1] = target
            if length > 0 and length % 11 == 0:
                buf[-1:] = target
            if length % 13 == 0 and length > 4:
                buf[1:2] = target
                buf[-2:-1] = target
            lines.append(bytes(buf))
        lines.append(b'')
        tail_hit = b'x' * 70 + b'Z'
        tail_miss = b'x' * 70
        for suffix, tail in (('hit', tail_hit), ('miss', tail_miss)):
            data = b'\n'.join(lines) + b'\n' + tail
            fname = f'sb_{suffix}'
            Path(fname).write_bytes(data)
            total = len(lines) + 1
            matched = sum(1 for row in [*lines, tail] if target in row)
            self.check(['-Fc', 'Z', fname], b'%d\n' % matched)
            self.check(['-Fvc', 'Z', fname], b'%d\n' % (total - matched))
            self.check(['-Hc', 'Z', fname], b'%s:%d\n' % (fname.encode(),
                                                           matched))
            self.check(['-Hvc', 'Z', fname], b'%s:%d\n' % (fname.encode(),
                                                            total - matched))
            self.check(['-Fc', 'Z'], b'%d\n' % matched, pipe=data)
            with open(fname, 'rb', buffering=0) as stream:
                self.check(['-Fvc', 'Z'], b'%d\n' % (total - matched),
                           stdin=stream, stop=len(data))

        # Large file (> 2.5 MiB) crossing CHUNK_FILE_MIN and 64B strides.
        nlines = 42000
        width = 65
        big = bytearray(make_clean_lines(nlines, width))
        big_hits = 0
        for i in range(nlines):
            if i % 17 == 0 or i in (0, nlines - 1):
                pos = (i * 13) % (width - 1)
                off = i * width + pos
                big[off:off + 1] = target
                big_hits += 1
        for name, payload, tot, hits in (
            ('sb_big', bytes(big), nlines, big_hits),
            ('sb_big_nonl', bytes(big) + b'aZ', nlines + 1, big_hits + 1),
        ):
            Path(name).write_bytes(payload)
            self.check(['-Fc', 'Z', name], b'%d\n' % hits)
            self.check(['-Fvc', 'Z', name], b'%d\n' % (tot - hits))
            self.check(['-Hc', 'Z', name],
                       b'%s:%d\n' % (name.encode(), hits))
            self.check(['-Fc', 'Z'], b'%d\n' % hits, pipe=payload)

    def test_multi_pattern_engines(self):
        # Cover BM-SIMD-pair (1), Teddy (2, 32), Dense AC no-qgram (33, min=3),
        # Dense AC qgram (33, min=4), and Dense AC 65 (min=8, shared prefixes).
        sets = [
            ('bm1', [b'abCde']),
            ('teddy2', [b'ab', b'cd']),
            ('teddy32', [b't%02d' % i for i in range(32)]),
            ('ac33_m3', [b'a%02d' % i for i in range(33)]),
            ('ac33_m4', [b'q%02dx' % i for i in range(33)]),
            ('ac65_m8', [b'pref%02da0' % i for i in range(60)]
             + [b'pref00a0tail', b'pref00a1', b'PREFIX99',
                b'overlap12', b'rlap1234']),
        ]
        # Corpus with hits at offsets 0..65, near EOF (< 32 B), mixed case,
        # prefix near-misses, overlaps, and high-bit bytes (qf_fold path).
        rows = [
            b'abCde abcde ABCDE xabCdex',
            b'ab cd abcd _ab_ -cd- aB Cd',
            b't00 t15 T31 t32 t00t31 __t07__',
            b'a00 a16 A32 a33 a00a32',
            b'q00x q17X Q32x q32y q00xq32x',
            b'pref00a0tail pref00a1 prefix99 pref59a0 overlap1234',
            b'\x80pref00a0\xff q05x \xfe\x80abCde\xff t03 a20',
            b'no match here \x80\x81\xff near pref00a',
            b'x' * 31 + b'abCde' + b'y' * 31 + b'q10x' + b'z' * 32 + b't01',
            b'tail abCde',
            b'abCde',
            b'cd',
            b't31',
            b'a32',
            b'q32x',
            b'pref59a0',
        ]
        corpus = b'\n'.join(rows)
        Path('kw_corpus').write_bytes(corpus)

        for label, keys in sets:
            pfile = f'kw_{label}.pat'
            Path(pfile).write_bytes(b'\n'.join(keys))
            for mode in ('', 'i', 'w', 'x'):
                exp = bytearray()
                off = 0
                for lineno, row in enumerate(rows, 1):
                    for pos, match in literal_matches(row, keys, mode):
                        exp += b'%d:%d:%s\n' % (lineno, off + pos, match)
                    off += len(row) + 1
                with self.subTest(engine=label, mode=mode):
                    self.check(['-aFnbo' + mode, '-f', pfile, 'kw_corpus'],
                               bytes(exp), 0 if exp else 1)

        # Large (> 2.5 MiB) chunked file exercising Dense AC + 4-byte q-gram.
        pfile = 'kw_ac33_m4.pat'
        keys = dict(sets)['ac33_m4']
        big_lines = [b'.' * 63] * 42000
        big_lines[5] = b'start q00x mid q32x end'
        big_lines[21000] = b'chunk q15x q01x'
        big_lines[41995] = b'tail q31x'
        big_data = b'\n'.join(big_lines) + b'\n'
        Path('kw_big').write_bytes(big_data)
        exp = bytearray()
        off = 0
        for lineno, row in enumerate(big_lines, 1):
            for pos, match in literal_matches(row, keys, ''):
                exp += b'%d:%d:%s\n' % (lineno, off + pos, match)
            off += len(row) + 1
        self.check(['-aFnbo', '-f', pfile, 'kw_big'], bytes(exp))

    def test_binary_and_nul_modes(self):
        Path('b_early').write_bytes(b'hit1\n\0\nhit2\n')
        Path('b_nomatch').write_bytes(b'abc\0def\n')
        filler = make_clean_lines(36864, 64)  # 2.25 MiB (> 2 MiB on all pages)
        Path('big_early_nul').write_bytes(
            b'x' * 4096 + b'\0\n' + filler + b'hit_after\n')
        Path('big_late_nul').write_bytes(
            b'hit_before\n' + filler + b'\0\nhit_after\n')
        Path('big_late_only').write_bytes(filler + b'\0\nhit_after\n')
        Path('big_clean').write_bytes(filler + b'hit_after\n')

        msg = lambda name: b'grep: %s: binary file matches\n' % name.encode()
        self.check(['hit', 'b_early'], b'', 0, msg('b_early'))
        self.check(['-c', 'hit', 'b_early'], b'2\n', 0)
        self.check(['-l', 'hit', 'b_early'], b'b_early\n', 0)
        self.check(['-L', 'hit', 'b_early'], b'', 0)
        self.check(['-I', 'hit', 'b_early'], b'', 1)
        self.check(['-I', '-L', 'hit', 'b_early'], b'b_early\n', 1)
        self.check(['-I', '-c', 'hit', 'b_early'], b'0\n', 1)
        self.check(['-a', 'hit', 'b_early'], b'hit1\nhit2\n', 0)
        self.check(['-q', 'hit', 'b_early'], b'', 0)
        self.check(['hit', 'b_nomatch'], b'', 1)
        self.check(['-a', '-I', 'hit', 'b_early'], b'', 1)
        self.check(['-I', '-a', 'hit', 'b_early'], b'hit1\nhit2\n', 0)
        self.check(['-I', '--binary-files=binary', 'hit', 'b_early'],
                   b'', 0, msg('b_early'))
        self.check(['--binary-files=text', '-I', 'hit', 'b_early'], b'', 1)

        # Large files triggering CHUNK_FALLBACK, CHUNK_NUL_SEQUENTIAL,
        # CHUNK_NUL_RESEARCH, CHUNK_QUIET_PROBE, and QUIET_MMAP.
        self.check(['hit_after', 'big_early_nul'],
                   b'', 0, msg('big_early_nul'))
        self.check(['-q', 'hit_after', 'big_early_nul'], b'', 0)
        self.check(['-c', 'hit_after', 'big_early_nul'], b'1\n', 0)
        self.check(['-I', 'hit_after', 'big_early_nul'], b'', 1)
        self.check(['-a', 'hit_after', 'big_early_nul'], b'hit_after\n', 0)

        self.check(['hit', 'big_late_nul'],
                   b'hit_before\n', 0, msg('big_late_nul'))
        self.check(['-n', 'hit', 'big_late_nul'],
                   b'1:hit_before\n', 0, msg('big_late_nul'))
        self.check(['-c', 'hit', 'big_late_nul'], b'2\n', 0)
        self.check(['-l', 'hit', 'big_late_nul'], b'big_late_nul\n', 0)
        self.check(['-L', 'hit', 'big_late_nul'], b'', 0)
        self.check(['-I', 'hit', 'big_late_nul'], b'hit_before\n', 1)
        self.check(['-q', 'hit_after', 'big_late_nul'], b'', 0)
        self.check(['-a', 'hit', 'big_late_nul'],
                   b'hit_before\nhit_after\n', 0)

        self.check(['hit_after', 'big_late_only'],
                   b'', 0, msg('big_late_only'))
        self.check(['-I', 'hit_after', 'big_late_only'], b'', 1)
        self.check(['-q', 'hit_after', 'big_clean'], b'', 0)

        # WALK_BIN_SCAN inside recursive traversal.
        os.makedirs('bindir')
        Path('bindir/small').write_bytes(b'nope\n')
        Path('bindir/big_early_nul').write_bytes(
            Path('big_early_nul').read_bytes())
        self.check(['-r', '-q', 'hit_after', 'bindir'], b'', 0)

    def test_invalid_utf8_and_encoding_errors(self):
        lang = self.require_utf8()
        Path('bad_u8').write_bytes(b'ok hit\nbad \xff\xfe hit\n')
        Path('bad_u8_only').write_bytes(b'bad \xff\xfe hit\n')
        msg = lambda name: b'grep: %s: binary file matches\n' % name.encode()

        self.check(['hit', 'bad_u8'], b'ok hit\n', 0, msg('bad_u8'), lang=lang)
        self.check(['hit', 'bad_u8_only'], b'', 0, msg('bad_u8_only'),
                   lang=lang)
        self.check(['-a', 'hit', 'bad_u8_only'], b'bad \xff\xfe hit\n', 0,
                   lang=lang)
        self.check(['-I', 'hit', 'bad_u8_only'], b'', 0, lang=lang)
        self.check(['-I', 'hit', 'bad_u8'], b'ok hit\n', 0, lang=lang)
        self.check(['-c', 'hit', 'bad_u8_only'], b'1\n', 0, lang=lang)

        # Large file (> 2.2 MiB) forcing CHUNK_ENC_SEQUENTIAL with -C1.
        clean_n = 35000
        big = (b'ok hit\n' + make_clean_lines(clean_n, 64)
               + b'ctx_before\nbad \xff\xfe hit\nctx_after\n'
               + make_clean_lines(100, 64))
        Path('big_bad_u8').write_bytes(big)
        self.check(['-n', 'hit', 'big_bad_u8'], b'1:ok hit\n', 0,
                   msg('big_bad_u8'), lang=lang)
        # Trailing context after an omitted encoding-error line is suppressed
        # because prpending stops on the encoding error line.
        exp_ctx = (b'1:ok hit\n2-' + b'.' * 63 + b'\n--\n'
                   + b'%d-ctx_before\n' % (clean_n + 2))
        self.check(['-nC1', 'hit', 'big_bad_u8'], exp_ctx, 0,
                   msg('big_bad_u8'), lang=lang)

    def test_utf8_case_quirks_and_multibyte(self):
        lang = self.require_utf8()
        dotless = '\u0131'.encode()  # \xc4\xb1
        long_s = '\u017f'.encode()   # \xc5\xbf
        # Place quirk bytes at exact offsets straddling the 32B AVX2 stride.
        rows = []
        exp_i = bytearray()
        exp_s = bytearray()
        off = 0
        for pos in (0, 30, 31, 32, 33, 62, 63, 64):
            row = b'.' * pos + dotless + b' ' + long_s + b'.'
            rows.append(row)
            exp_i += b'%d:%d:%s\n' % (len(rows), off + pos, dotless)
            exp_s += b'%d:%d:%s\n' % (len(rows), off + pos + 3, long_s)
            off += len(row) + 1
        data = b'\n'.join(rows) + b'\n'
        Path('u8q').write_bytes(data)
        self.check(['-Finbo', 'i', 'u8q'], bytes(exp_i), lang=lang)
        self.check(['-Finbo', 's', 'u8q'], bytes(exp_s), lang=lang)
        self.check(['-Fi', '--no-ignore-case', 'I', 'u8q'], b'', 1, lang=lang)

        # -w, -x, and ERE/BRE alternation promotion with quirks.
        wx = (b'a ' + dotless + b' b ' + long_s + b'\n'
              + dotless + b'\n' + long_s + b'\n'
              + b'x' + dotless + b'y\n')
        self.check(['-Fiwo', 'i'], dotless + b'\n' + dotless + b'\n',
                   pipe=wx, lang=lang)
        self.check(['-Fix', 's'], long_s + b'\n', pipe=wx, lang=lang)
        self.check(['-Eio', 'i|s'],
                   dotless + b'\n' + long_s + b'\n'
                   + dotless + b'\n' + long_s + b'\n' + dotless + b'\n',
                   pipe=wx, lang=lang)
        self.check(['-Gio', r'i\|s'],
                   dotless + b'\n' + long_s + b'\n'
                   + dotless + b'\n' + long_s + b'\n' + dotless + b'\n',
                   pipe=wx, lang=lang)

        # Non-ASCII case folding across -F, -E, and -G.
        folded_in = 'é É Ω ω Ü ü\n'.encode()
        for pat, want in (('é', 'é\nÉ\n'), ('Ω', 'Ω\nω\n'), ('ü', 'Ü\nü\n')):
            for eng in ('-F', '-E', '-G'):
                self.check([eng, '-io', pat], want.encode(),
                           pipe=folded_in, lang=lang)

        # Chunked (> 2.2 MiB) UTF-8 quirk search across 2 MiB boundary.
        filler = make_clean_lines(36864, 64)
        mid = len(filler)
        big_u8 = (dotless + b' head\n' + filler + b'end ' + long_s + b'\n')
        Path('big_u8q').write_bytes(big_u8)
        self.check(['-Finbo', 'i', 'big_u8q'],
                   b'1:0:' + dotless + b'\n', lang=lang)
        self.check(['-Finbo', 's', 'big_u8q'],
                   b'%d:%d:%s\n' % (36866, mid + 12, long_s), lang=lang)

        # Optional locale checks (run only when installed on host).
        tr_loc = self.pick_locale(('tr_TR.UTF-8', 'tr_TR.utf8'))
        if tr_loc:
            tr_chars = ('I', '\u0131', 'i', '\u0130', 'S', 's', '\u017f')
            table = libc_case_fold_table(tr_loc, tr_chars)
            if sys.platform.startswith(('linux', 'darwin')):
                self.assertIsNotNone(table)
            if table is not None:
                tr_in = ' '.join(tr_chars).encode() + b'\n'
                exp_for = lambda cps: b''.join(
                    c.encode() + b'\n' for c in tr_chars if ord(c) in cps)
                for pat in ('I', '\u0131', 'i', '\u0130'):
                    for eng in ('-F', '-E', '-G'):
                        self.check([eng, '-io', pat], exp_for(table[pat]),
                                   pipe=tr_in, lang=tr_loc)
                want_is = exp_for(table['i'] | table['s'])
                self.check(['-Eio', 'i|s'], want_is, pipe=tr_in, lang=tr_loc)
                self.check(['-Gio', r'i\|s'], want_is, pipe=tr_in, lang=tr_loc)
                tr_w_in = tr_in[:-1] + b' xIx xix x\xc4\xb1x x\xc4\xb0x\n'
                for pat in ('I', 'i'):
                    self.check(['-Fiwo', pat], exp_for(table[pat]),
                               pipe=tr_w_in, lang=tr_loc)
                tr_offsets = []
                pos = 0
                for ch in tr_chars:
                    raw = ch.encode()
                    tr_offsets.append((ch, pos, raw))
                    pos += len(raw) + 1
                big_tr = tr_in + filler + tr_in
                Path('big_tr').write_bytes(big_tr)
                tail_base = len(tr_in) + len(filler)
                for pat in ('I', 'i'):
                    cps = table[pat]
                    exp_big = bytearray()
                    for lineno, base in ((1, 0), (36866, tail_base)):
                        for ch, off, raw in tr_offsets:
                            if ord(ch) in cps:
                                exp_big += b'%d:%d:%s\n' % (lineno,
                                                            base + off, raw)
                    self.check(['-Finbo', pat, 'big_tr'], bytes(exp_big),
                               lang=tr_loc)
        gb_loc = self.pick_locale(('zh_CN.GB18030', 'zh_CN.gb18030'))
        if gb_loc:
            self.check(['-Fn', 'A'], b'2:A\n', pipe=b'\x81A\nA\n', lang=gb_loc)
        jp_loc = self.pick_locale(('ja_JP.eucJP', 'ja_JP.eucjp',
                                   'ja_JP.EUC-JP'))
        if jp_loc:
            jp_data = 'あA\nいB\n'.encode('euc_jp')
            self.check(['-Fn', 'A'], '1:あA\n'.encode('euc_jp'),
                       pipe=jp_data, lang=jp_loc)
            self.check(['-En', 'A|B'], '1:あA\n2:いB\n'.encode('euc_jp'),
                       pipe=jp_data, lang=jp_loc)

    def test_case_fold_oracle_variants(self):
        chars = ('I', '\u0131', 'i', '\u0130', 'S', 's', '\u017f')

        def render(group):
            return b''.join(c.encode() + b'\n' for c in chars
                            if ord(c) in group)

        def make_case_fn(mapping):
            return lambda cp: mapping.get(cp, cp)

        # glibc Turkic tr_TR.UTF-8: dotted/dotless I stay separate.
        turk_up = make_case_fn({ord('i'): 0x0130, 0x0131: ord('I'),
                                ord('s'): ord('S'), 0x017f: ord('S')})
        turk_lo = make_case_fn({ord('I'): 0x0131, 0x0130: ord('i'),
                                ord('S'): ord('s')})
        self.assertEqual(render(case_fold_group(ord('I'), turk_up, turk_lo)),
                         b'I\n\xc4\xb1\n')
        self.assertEqual(render(case_fold_group(0x0131, turk_up, turk_lo)),
                         b'I\n\xc4\xb1\n')
        self.assertEqual(render(case_fold_group(ord('i'), turk_up, turk_lo)),
                         b'i\n\xc4\xb0\n')
        self.assertEqual(render(case_fold_group(0x0130, turk_up, turk_lo)),
                         b'i\n\xc4\xb0\n')
        self.assertEqual(render(case_fold_group(ord('s'), turk_up, turk_lo)),
                         b'S\ns\n\xc5\xbf\n')

        # macOS BSD non-Turkic tr_TR.UTF-8 / standard UTF-8 (both 0x0130
        # towlower behaviors: -> 'i' and -> 0x0130).
        for d_lower in (ord('i'), 0x0130):
            u8_up = make_case_fn({ord('i'): ord('I'), 0x0131: ord('I'),
                                  ord('s'): ord('S'), 0x017f: ord('S')})
            u8_lo = make_case_fn({ord('I'): ord('i'), 0x0130: d_lower,
                                  ord('S'): ord('s')})
            with self.subTest(towlower_0130=hex(d_lower)):
                for ch in ('I', '\u0131', 'i'):
                    grp = case_fold_group(ord(ch), u8_up, u8_lo)
                    self.assertEqual(render(grp), b'I\n\xc4\xb1\ni\n')
                grp_d = case_fold_group(0x0130, u8_up, u8_lo)
                self.assertEqual(render(grp_d), b'\xc4\xb0\n')
                grp_s = case_fold_group(ord('s'), u8_up, u8_lo)
                self.assertEqual(render(grp_s), b'S\ns\n\xc5\xbf\n')

        # POSIX C locale: ASCII-only folding.
        c_up = make_case_fn({ord('i'): ord('I'), ord('s'): ord('S')})
        c_lo = make_case_fn({ord('I'): ord('i'), ord('S'): ord('s')})
        self.assertEqual(render(case_fold_group(ord('I'), c_up, c_lo)),
                         b'I\ni\n')
        self.assertEqual(render(case_fold_group(ord('i'), c_up, c_lo)),
                         b'I\ni\n')
        self.assertEqual(render(case_fold_group(0x0131, c_up, c_lo)),
                         b'\xc4\xb1\n')
        self.assertEqual(render(case_fold_group(0x0130, c_up, c_lo)),
                         b'\xc4\xb0\n')
        self.assertEqual(render(case_fold_group(ord('s'), c_up, c_lo)),
                         b'S\ns\n')
        self.assertEqual(render(case_fold_group(0x017f, c_up, c_lo)),
                         b'\xc5\xbf\n')

        # Live libc probes must restore LC_CTYPE cleanly and match C & UTF-8.
        before = locale.setlocale(locale.LC_CTYPE)
        c_tbl = libc_case_fold_table('C', chars)
        self.assertEqual(locale.setlocale(locale.LC_CTYPE), before)
        u8_loc = self.require_utf8()
        self.assertEqual(locale.setlocale(locale.LC_CTYPE), before)
        u8_tbl = libc_case_fold_table(u8_loc, chars)
        self.assertEqual(locale.setlocale(locale.LC_CTYPE), before)
        if sys.platform.startswith(('linux', 'darwin')):
            self.assertIsNotNone(c_tbl)
            self.assertIsNotNone(u8_tbl)
        if c_tbl is not None:
            self.assertEqual(c_tbl['I'], {ord('I'), ord('i')})
            self.assertEqual(c_tbl['\u0131'], {0x0131})
            self.assertEqual(c_tbl['\u0130'], {0x0130})
        if u8_tbl is not None:
            self.assertEqual(u8_tbl['i'], {ord('I'), ord('i'), 0x0131})
            self.assertEqual(u8_tbl['\u0130'], {0x0130})
            self.assertEqual(u8_tbl['s'], {ord('S'), ord('s'), 0x017f})

    def test_regex_engines_and_prefilters(self):
        # Escaped metacharacters promoted to literals in -G and -E.
        lit = b'a.b*c^d$e[f]\nother\n'
        self.check(['-Gnbo', r'a\.b\*c\^d\$e\[f\]'],
                   b'1:0:a.b*c^d$e[f]\n', pipe=lit)
        self.check(['-Enbo', r'a\.b\*c\^d\$e\[f\]'],
                   b'1:0:a.b*c^d$e[f]\n', pipe=lit)

        # 35-branch alternation crossing Teddy (32) -> Dense AC (33+).
        branches = [f'k{i:02d}' for i in range(35)]
        alt_data = b'k00 miss k17 k34 k99\n'
        exp_alt = b'1:0:k00\n1:9:k17\n1:13:k34\n'
        self.check(['-Enbo', '|'.join(branches)], exp_alt, pipe=alt_data)
        self.check(['-Gnbo', r'\|'.join(branches)], exp_alt, pipe=alt_data)

        # Non-pure multi-branch regexes verified against Python re oracle.
        rx_data = (b'foo123 barxy abaz |baz abef cdef gh fx fox fxx '
                   b'123 zzz\nmiss\n12 ab\n')
        ere_bre = [
            (r'foo[0-9]+|bar[a-z]{2,3}|[a|b]baz',
             r'foo[0-9]\{1,\}\|bar[a-z]\{2,3\}\|[a|b]baz'),
            (r'(ab|cd)ef|gh', r'\(ab\|cd\)ef\|gh'),
            (r'fo?x|cd', r'fo\?x\|cd'),
            (r'[[:digit:]]{3}|zzz', r'[[:digit:]]\{3\}\|zzz'),
        ]
        py_pats = [
            rb'foo[0-9]+|bar[a-z]{2,3}|[a|b]baz',
            rb'(ab|cd)ef|gh',
            rb'fo?x|cd',
            rb'[0-9]{3}|zzz',
        ]
        for (ere, bre), py_pat in zip(ere_bre, py_pats):
            want = regex_nbo(rx_data, py_pat)
            self.check(['-Enbo', ere], want, pipe=rx_data)
            self.check(['-Gnbo', bre], want, pipe=rx_data)

        # Backreference prefilter edge cases.
        br_data = b'\nfoo\naa\nabba\nab-ab\nabc-abc\nXYZ\n'
        self.check(['-En', r'(a*)\1'], b'1:\n2:foo\n3:aa\n4:abba\n'
                   b'5:ab-ab\n6:abc-abc\n7:XYZ\n', pipe=br_data)
        self.check(['-En', r'(a?)\1'], b'1:\n2:foo\n3:aa\n4:abba\n'
                   b'5:ab-ab\n6:abc-abc\n7:XYZ\n', pipe=br_data)
        self.check(['-En', r'([ab])([cd])\2\1'], b'', 1, pipe=br_data)
        self.check(['-En', r'([ab])([cd])\2\1'], b'1:adda\n',
                   pipe=b'adda\nabba\n')
        self.check(['-En', r'([ab]{2,3})-\1'], b'5:ab-ab\n', pipe=br_data)
        self.check(['-Eni', '-e', r'([ab]+)\1', '-e', 'xyz'],
                   b'3:aa\n4:abba\n7:XYZ\n', pipe=br_data)
        self.check(['-Enwo', r'([ab]+)\1'], b'3:aa\n',
                   pipe=b'xaa\nxyz\naa\nabba\nab-ab\n')
        self.check(['-Enx', r'([ab]+)\1'], b'3:aa\n', pipe=br_data)
        self.check(['-Env', r'([ab]+)\1'],
                   b'1:\n2:foo\n5:ab-ab\n6:abc-abc\n7:XYZ\n', pipe=br_data)

        # Anchors and zero-width matches.
        zw = b'\naa\nb\n'
        Path('zw').write_bytes(zw)
        self.check(['-nbo', '^', 'zw'], b'')
        self.check(['-nbo', '$', 'zw'], b'')
        self.check(['-nbo', '^$', 'zw'], b'')
        self.check(['-nbo', 'a*', 'zw'], b'2:1:aa\n')
        self.check(['-c', '^$', 'zw'], b'1\n')
        self.check(['-vc', '^$', 'zw'], b'2\n')
        self.check(['-E', '-nbo', r'\b', 'zw'], b'')

        # Leading \- stripping in regex mode only, and unmatched ')' with -x.
        self.check(['-G', '-x', r'\-x'], b'-x\n', pipe=b'-x\n\\-x\n')
        self.check(['-F', '-x', r'\-x'], b'\\-x\n', pipe=b'-x\n\\-x\n')
        self.check(['-E', '-x', 'a)'], b'a)\n', pipe=b'a)\nb\n')

    def test_pcre2_edges(self):
        if not HAVE_PCRE:
            self.skipTest('built without PCRE2')
        lang = self.require_utf8()
        # Non-ASCII bytes at exact offsets across 32B AVX2 stride of
        # is_all_ascii() mixed with pure ASCII lines.
        lines = [b'alpha foo123bar 42']
        for pos in (0, 31, 32, 33, 63, 64):
            for ch in ('é', '猫'):
                lines.append(b'a' * pos + ch.encode() + b' foo123bar 99')
        lines.append(b'ALPHA foobar baz')
        data = b'\n'.join(lines) + b'\n'
        Path('p_u8').write_bytes(data)
        self.check(['-P', '-c', r'\w+', 'p_u8'], b'%d\n' % len(lines),
                   lang=lang)
        self.check(['-P', '-c', r'\d+', 'p_u8'],
                   b'%d\n' % (len(lines) - 1), lang=lang)
        self.check(['-P', '-o', r'(?i)alpha'], b'alpha\nALPHA\n',
                   pipe=data, lang=lang)
        self.check(['-P', '-o', r'foo(?=bar)'], b'foo\n', pipe=data, lang=lang)
        self.check(['-P', '-o', r'foo(?!bar)'], b'foo\n' * (len(lines) - 1),
                   pipe=data, lang=lang)
        self.check(['-P', '-o', r'(?<=foo)bar'], b'bar\n', pipe=data, lang=lang)
        self.check(['-P', '-o', r'(?<!foo)bar'], b'bar\n' * (len(lines) - 1),
                   pipe=data, lang=lang)
        self.check(['-P', '-c', r'\p{L}+', 'p_u8'], b'%d\n' % len(lines),
                   lang=lang)

        # must_kwset prefilter traps.
        self.check(['-P', 'foo(*ACCEPT)bar_baz'], b'foo\n', pipe=b'foo\n',
                   lang=lang)
        self.check(['-P', 'a|bcdef'], b'a\nbcdef\n',
                   pipe=b'a\nxyz\nbcdef\n', lang=lang)

        # Chunked (> 2.2 MiB) PCRE2 mixing ASCII & non-ASCII, plus -v -c & -C1.
        filler = make_clean_lines(36864, 64)
        big_p = ('hit1 α\n'.encode() + filler + b'ctx_a\nhit2\nctx_b\n'
                 + make_clean_lines(100, 64))
        Path('big_p').write_bytes(big_p)
        self.check(['-P', '-vc', r'hit\d', 'big_p'], b'36966\n', lang=lang)
        exp_ctx = ('1:hit1 α\n'.encode() + b'2-' + b'.' * 63 + b'\n--\n'
                   b'36866-ctx_a\n36867:hit2\n36868-ctx_b\n')
        self.check(['-P', '-nC1', r'hit\d', 'big_p'], exp_ctx, lang=lang)

        # Invalid UTF-8 under PCRE2.
        Path('p_bad').write_bytes(b'ok hit\nbad \xff\xfe hit\n')
        self.check(['-P', 'hit', 'p_bad'], b'ok hit\n', 0,
                   b'grep: p_bad: binary file matches\n', lang=lang)
        self.check(['-P', '-a', 'hit', 'p_bad'], b'ok hit\nbad \xff\xfe hit\n',
                   0, lang=lang)

    def test_color_and_grep_colors(self):
        Path('col').write_bytes(b'a\nhit hit\nb\n')
        self.check(['--color=always', 'hit', 'col'],
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K '
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K\n')
        self.check(['--color=never', 'hit', 'col'], b'hit hit\n')
        self.check(['--color=auto', 'hit', 'col'], b'hit hit\n')

        spec = 'ne:ms=31:fn=34:ln=33:bn=32:se=36'
        exp = (b'\x1b[34mcol\x1b[m\x1b[36m-\x1b[m\x1b[33m1\x1b[m\x1b[36m-\x1b[m'
               b'\x1b[32m0\x1b[m\x1b[36m-\x1b[ma\n'
               b'\x1b[34mcol\x1b[m\x1b[36m:\x1b[m\x1b[33m2\x1b[m\x1b[36m:\x1b[m'
               b'\x1b[32m2\x1b[m\x1b[36m:\x1b[m'
               b'\x1b[31mhit\x1b[m \x1b[31mhit\x1b[m\n'
               b'\x1b[34mcol\x1b[m\x1b[36m-\x1b[m\x1b[33m3\x1b[m\x1b[36m-\x1b[m'
               b'\x1b[32m10\x1b[m\x1b[36m-\x1b[mb\n')
        self.check(['--color=always', '-HnbC1', 'hit', 'col'], exp,
                   env_extra={'GREP_COLORS': spec})
        # Chunked (> 2.2 MiB) color output.
        filler = make_clean_lines(36864, 64)
        Path('col_big').write_bytes(filler + b'hit\n')
        big_exp = (b'\x1b[34mcol_big\x1b[m\x1b[36m-\x1b[m'
                   b'\x1b[33m36864\x1b[m\x1b[36m-\x1b[m'
                   b'\x1b[32m%d\x1b[m\x1b[36m-\x1b[m' % (36863 * 64)
                   + b'.' * 63 + b'\n'
                   + b'\x1b[34mcol_big\x1b[m\x1b[36m:\x1b[m'
                   b'\x1b[33m36865\x1b[m\x1b[36m:\x1b[m'
                   b'\x1b[32m%d\x1b[m\x1b[36m:\x1b[m' % (36864 * 64)
                   + b'\x1b[31mhit\x1b[m\n')
        self.check(['--color=always', '-HnbC1', 'hit', 'col_big'], big_exp,
                   env_extra={'GREP_COLORS': spec})
        self.check(['--color=always', '-HnbC1', 'hit'],
                   big_exp.replace(b'col_big', b'(standard input)'),
                   pipe=filler + b'hit\n', env_extra={'GREP_COLORS': spec})

        # rv with -v -C1.
        self.check(['--color=always', '-v', '-C1', 'miss'],
                   b'\x1b[33ma\x1b[m\n'
                   b'\x1b[32m\x1b[01;31mmiss\x1b[m\n'
                   b'\x1b[33mb\x1b[m\n',
                   pipe=b'a\nmiss\nb\n',
                   env_extra={'GREP_COLORS': 'rv:sl=32:cx=33:ne'})

        # --color=always -o including zero-width a*.
        self.check(['--color=always', '-o', 'hit'],
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K\n'
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K\n',
                   pipe=b'hit hit\n')
        self.check(['--color=always', '-nb', 'a*'],
                   b'\x1b[32m\x1b[K1\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[K'
                   b'\x1b[32m\x1b[K0\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[K\n'
                   b'\x1b[32m\x1b[K2\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[K'
                   b'\x1b[32m\x1b[K1\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[K'
                   b'\x1b[01;31m\x1b[Kaa\x1b[m\x1b[K\n'
                   b'\x1b[32m\x1b[K3\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[K'
                   b'\x1b[32m\x1b[K4\x1b[m\x1b[K\x1b[36m\x1b[K:\x1b[m\x1b[Kb\n',
                   pipe=b'\naa\nb\n')

        # Legacy GREP_COLOR deprecation warning and override by GREP_COLORS.
        self.check(['--color=always', 'hit'],
                   b'\x1b[32m\x1b[Khit\x1b[m\x1b[K\n', 0,
                   b"grep: warning: GREP_COLOR='32' is deprecated;"
                   b" use GREP_COLORS='mt=32'\n",
                   pipe=b'hit\n', env_extra={'GREP_COLOR': '32'})
        self.check(['--color=always', 'hit'],
                   b'\x1b[35m\x1b[Khit\x1b[m\x1b[K\n',
                   pipe=b'hit\n',
                   env_extra={'GREP_COLOR': '32', 'GREP_COLORS': 'mt=35'})

    def test_initial_tab_and_filename_flags(self):
        Path('t1').write_bytes(b'\nhit\n')
        Path('t2').write_bytes(b'1\n2\n3\n4\n5\n6\n7\n8\n9\n10 hit\n')
        Path('t3').write_bytes(b'hit\n')
        self.check(['-Tn', '', 't1'], b'1:\n2:\thit\n')
        self.check(['-THnb', 'hit', 't2', 't3'],
                   b't2:10:18:\t10 hit\nt3:1:0:\thit\n')
        filler = make_clean_lines(36864, 64)
        big_t = filler + b'hit\n'
        Path('t_big').write_bytes(big_t)
        width = len(str(len(big_t)))
        self.check(['-Tnb', 'hit', 't_big'],
                   b'%*d:%*d:\thit\n' % (width, 36865, width, len(filler)))

        # -H/-h last-wins, single vs multi file, -r on file vs dir, implicit .
        self.check(['-H', '-h', 'hit', 't2', 't3'], b'10 hit\nhit\n')
        self.check(['-h', '-H', 'hit', 't3'], b't3:hit\n')
        self.check(['-r', 'hit', 't3'], b'hit\n')
        os.makedirs('rroot/sub')
        Path('rroot/sub/f').write_bytes(b'hit\n')
        self.check(['-r', 'hit', 'sub'], b'sub/f:hit\n',
                   cwd=str(Path('rroot').resolve()))
        self.check(['-r', 'hit'], b'sub/f:hit\n',
                   cwd=str(Path('rroot').resolve()))

        # -y synonym for -i and --no-ignore-case precedence.
        self.check(['-y', 'hit'], b'HIT\n', pipe=b'HIT\n')
        self.check(['-i', '--no-ignore-case', 'hit'], b'', 1, pipe=b'HIT\n')
        self.check(['--no-ignore-case', '-i', 'hit'], b'HIT\n', pipe=b'HIT\n')

    def test_context_advanced(self):
        Path('ctx').write_bytes(b'1\nX2\n3\n4\nX5\nX6\n7\n8\n9\nX10\n')
        self.check(['-n', '-C0', 'X', 'ctx'],
                   b'2:X2\n--\n5:X5\n6:X6\n--\n10:X10\n')
        self.check(['-n', '-2', 'X5', 'ctx'],
                   b'3-3\n4-4\n5:X5\n6-X6\n7-7\n')
        self.check(['-n', '-C2', '-A0', 'X5', 'ctx'], b'3-3\n4-4\n5:X5\n')
        self.check(['-n', '-B3', '-C1', 'X5', 'ctx'],
                   b'2-X2\n3-3\n4-4\n5:X5\n6-X6\n')
        self.check(['-n', '-v', '-C1', 'X', 'ctx'],
                   b'1:1\n2-X2\n3:3\n4:4\n5-X5\n6-X6\n'
                   b'7:7\n8:8\n9:9\n10-X10\n')
        self.check(['-n', '-B3', 'X2', 'ctx'], b'1-1\n2:X2\n')

        Path('nonl').write_bytes(b'a\nX2\nb')
        self.check(['-n', '-A3', 'X2', 'nonl'], b'2:X2\n3-b\n')

        Path('m1').write_bytes(b'hit\n')
        Path('m2').write_bytes(b'miss\n')
        Path('m3').write_bytes(b'hit\n')
        self.check(['-n', '-C1', 'hit', 'm1', 'm3'],
                   b'm1:1:hit\n--\nm3:1:hit\n')
        self.check(['-n', '-C0', 'hit', 'm1', 'm2', 'm3'],
                   b'm1:1:hit\n--\nm3:1:hit\n')

        # -m1 -B1 -A2 prints a trailing match with '-' rather than ':'.
        Path('mctx').write_bytes(b'p\nHIT1\nHIT2\nend\n')
        self.check(['-n', '-m1', '-B1', '-A2', 'HIT', 'mctx'],
                   b'1-p\n2:HIT1\n3-HIT2\n4-end\n')

        # Counting/listing/quiet modes suppress context lines and separators.
        self.check(['-c', '-C2', 'X', 'ctx'], b'4\n')
        self.check(['-l', '-C2', 'X', 'ctx'], b'ctx\n')
        self.check(['-L', '-C2', 'X', 'ctx'], b'', 0)
        self.check(['-q', '-C2', 'X', 'ctx'], b'', 0)

        # Large (> 2.2 MiB) chunked -C0 and -v -C1.
        filler = make_clean_lines(36864, 64)
        big_ctx = b'X1\n' + filler + b'X2\n'
        Path('big_ctx').write_bytes(big_ctx)
        self.check(['-n', '-C0', 'X', 'big_ctx'], b'1:X1\n--\n36866:X2\n')
        self.check(['-n', '-v', '-C1', '-F', '.', 'big_ctx'],
                   b'1:X1\n2-' + b'.' * 63 + b'\n--\n'
                   b'36865-' + b'.' * 63 + b'\n36866:X2\n')

    def test_max_count_zero_and_limits(self):
        Path('yes').write_bytes(b'hit\n')
        Path('multi').write_bytes(b'h1 hit hit\nh2\nh3\n')
        Path('f1').write_bytes(b'hit a\nhit b\nhit c\n')
        Path('f2').write_bytes(b'hit d\nhit e\n')
        Path('f3').write_bytes(b'miss\nhit f\nhit g\nhit h\n')

        for args in (['-m0', 'hit', 'yes'], ['-m0', '-c', 'hit', 'yes'],
                     ['-m0', '-l', 'hit', 'yes'], ['-m0', '-q', 'hit', 'yes'],
                     ['-m0', 'hit', 'missing']):
            self.check(args, b'', 1)
        self.check(['-m0', '-L', 'hit', 'yes'], b'yes\n', 1)
        self.check(['-m0', '-L', 'hit', 'missing'], b'', 2,
                   b'grep: missing: No such file or directory\n')

        self.check(['-m2', 'hit', 'f1', 'f2', 'f3'],
                   b'f1:hit a\nf1:hit b\nf2:hit d\nf2:hit e\n'
                   b'f3:hit f\nf3:hit g\n')
        self.check(['-m1', '-o', 'hit', 'multi'], b'hit\nhit\n')
        self.check(['-m2', '-c', 'hit', 'f1'], b'2\n')
        self.check(['-m2', '-v', 'hit', 'f3'], b'miss\n', 0)
        self.check(['-m2', '-v', 'nope', 'f1'], b'hit a\nhit b\n')

    def test_first_match_far_into_large_file(self):
        """With -m, threads look ahead in files of 64 MiB or more."""
        hit, last = 900000, 1100000             # line numbers; 67 MiB
        line = b'.....NEEDLE' + b'.' * 52 + b'\n'
        data = bytearray(make_clean_lines(last))
        for number in (hit, hit + 1, last):
            data[(number - 1) * 64:number * 64] = line
        Path('far').write_bytes(data)
        start = (hit - 1) * 64
        for option in ('-F', '-E', '-i', '-w'):
            self.check([option, '-m1', 'NEEDLE', 'far'], line)
        self.check(['-nbm1', 'NEEDLE', 'far'],
                   b'%d:%d:' % (hit, start) + line)
        self.check(['-nm2', 'NEEDLE', 'far'],
                   b'%d:%s%d:%s' % (hit, line, hit + 1, line))
        self.check(['-obHm1', 'NEEDLE', 'far'],
                   b'far:%d:NEEDLE\n' % (start + 5))
        self.check(['-m1', 'NEEDLES', 'far'], b'', 1)

        # Only the last line matches, and it lacks its newline.
        data = bytearray(make_clean_lines(last))
        data[(last - 1) * 64:] = line[:-1]
        Path('far').write_bytes(data)
        self.check(['-nm1', 'NEEDLE', 'far'], b'%d:' % last + line)

        # A null byte in an earlier line makes the file binary.
        data[start] = 0
        Path('far').write_bytes(data)
        self.check(['-nm1', 'NEEDLE', 'far'], b'', 0,
                   b'grep: far: binary file matches\n')
        self.check(['-anm1', 'NEEDLE', 'far'], b'%d:' % last + line)

    def test_directory_device_and_symlink_edges(self):
        os.makedirs('d/sub')
        Path('d/sub/f').write_bytes(b'hit\n')
        Path('d/dangling').symlink_to('no_such_target')
        Path('yes').write_bytes(b'hit\n')
        self.check(['-d', 'read', 'hit', 'd'], b'', 2,
                   b'grep: d: Is a directory\n')
        self.check(['-d', 'skip', 'hit', 'd'], b'', 1)
        self.check(['-d', 'skip', 'hit', 'd', 'yes'], b'yes:hit\n', 0)
        self.check(['-r', '-d', 'skip', 'hit', 'd'], b'', 1)
        self.check(['-d', 'skip', '-r', 'hit', 'd'], b'd/sub/f:hit\n', 0)
        self.check(['-R', '-r', 'hit', 'd'], b'd/sub/f:hit\n', 2,
                   b'grep: d/dangling: No such file or directory\n')
        self.check(['-r', 'hit', 'd'], b'd/sub/f:hit\n', 0)

        os.makedirs('loopdir')
        Path('loopdir/ok').write_bytes(b'hit\n')
        Path('loopdir/self').symlink_to('.')
        self.check(['-R', 'hit', 'loopdir'], b'loopdir/ok:hit\n', 0,
                   b'grep: loopdir/self: warning: recursive directory loop\n')
        self.check(['-R', '-s', 'hit', 'loopdir'], b'loopdir/ok:hit\n', 0)

        # Unreadable file and directory (skip if running as root).
        if os.geteuid() != 0:
            Path('secret').write_bytes(b'hit\n')
            self.addCleanup(os.chmod, 'secret', 0o644)
            os.chmod('secret', 0)
            os.makedirs('locked')
            self.addCleanup(os.chmod, 'locked', 0o755)
            os.chmod('locked', 0)
            self.check(['hit', 'secret'], b'', 2,
                       b'grep: secret: Permission denied\n')
            self.check(['-s', 'hit', 'secret'], b'', 2)
            self.check(['-q', 'hit', 'yes', 'secret'], b'', 0)
            self.check(['-r', 'hit', 'locked'], b'', 2,
                       b'grep: locked: Permission denied\n')

        # FIFO behavior with -D skip and -D read.
        os.makedirs('fdir')
        Path('fdir/ok').write_bytes(b'hit\n')
        os.mkfifo('fdir/pipe')
        self.check(['-D', 'skip', 'hit', 'fdir/pipe'], b'', 1)
        self.check(['-r', 'hit', 'fdir'], b'fdir/ok:hit\n', 0)
        for threads in (1, 2, 4, None):
            def feed():
                with open('fdir/pipe', 'wb') as wf:
                    wf.write(b'fifo hit\nmiss\n')
            thr = threading.Thread(target=feed)
            thr.start()
            try:
                self.check(['-D', 'read', 'hit', 'fdir/pipe'], b'fifo hit\n',
                           threads_list=(threads,))
            finally:
                thr.join(timeout=5)
                self.assertFalse(thr.is_alive())

        # Verify -r -D read output independent of directory order.
        for threads in (1, 2, 4, None):
            def feed_r():
                with open('fdir/pipe', 'wb') as wf:
                    wf.write(b'fifo hit\nmiss\n')
            thr = threading.Thread(target=feed_r)
            thr.start()
            try:
                res = subprocess.run(
                    ['grep', '-r', '-D', 'read', 'hit', 'fdir'],
                    executable=GREP, env=self.base_env('C', threads),
                    capture_output=True, timeout=15)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertEqual(res.stderr, b'')
                self.assertCountEqual(
                    res.stdout.splitlines(True),
                    [b'fdir/ok:hit\n', b'fdir/pipe:fifo hit\n'])
            finally:
                thr.join(timeout=5)
                self.assertFalse(thr.is_alive())

        # --exclude-from (file and stdin) plus > 16 --include overflow.
        os.makedirs('inc')
        for ext in ('c', 'h', 'e00', 'e17', 'txt'):
            Path(f'inc/a.{ext}').write_bytes(b'hit\n')
        Path('excl.list').write_bytes(b'*.txt\n*.e00\n')
        self.check(['-rlZ', '--exclude-from=excl.list', 'hit', 'inc'],
                   b'inc/a.c\0inc/a.h\0inc/a.e17\0', unordered_names=True)
        self.check(['-rlZ', '--exclude-from=-', 'hit', 'inc'],
                   b'inc/a.c\0inc/a.h\0inc/a.e17\0',
                   pipe=b'*.txt\n*.e00\n', unordered_names=True)
        self.check(['-rlZ', '--include=*.c', '--include=*.h', 'hit', 'inc'],
                   b'inc/a.c\0inc/a.h\0', unordered_names=True)
        many_inc = [f'--include=*.e{i:02d}' for i in range(18)]
        self.check(['-rlZ', *many_inc, 'hit', 'inc'],
                   b'inc/a.e00\0inc/a.e17\0', unordered_names=True)

    def test_io_output_and_streaming_edges(self):
        # SAME_INODE detection (direct, symlink, and inside -r tree).
        Path('self_link').symlink_to('self.txt')
        for mode, rc, want, err in (
            ([], 2, b'hit\nhit\n',
             b'grep: self.txt: input file is also the output\n'),
            (['-m1'], 0, b'hit\nhit\nhit\n', b''),
            (['-c'], 0, b'hit\nhit\n2\n', b''),
            (['-l'], 0, b'hit\nhit\nself.txt\n', b''),
        ):
            for threads in (1, 2, 4, None):
                Path('self.txt').write_bytes(b'hit\nhit\n')
                with open('self.txt', 'ab') as out:
                    res = subprocess.run(
                        ['grep', *mode, 'hit', 'self.txt'], executable=GREP,
                        env=self.base_env('C', threads), stdout=out,
                        stderr=subprocess.PIPE, timeout=60)
                self.assertEqual(res.returncode, rc, res.stderr)
                self.assertEqual(res.stderr, err)
                self.assertEqual(Path('self.txt').read_bytes(), want)

        for threads in (1, 2, 4, None):
            Path('self.txt').write_bytes(b'hit\n')
            with open('self.txt', 'ab') as out:
                res = subprocess.run(
                    ['grep', 'hit', 'self_link'], executable=GREP,
                    env=self.base_env('C', threads), stdout=out,
                    stderr=subprocess.PIPE, timeout=60)
            self.assertEqual(res.returncode, 2)
            self.assertEqual(
                res.stderr,
                b'grep: self_link: input file is also the output\n')

        # /dev/null input & stdout fast paths.
        Path('yes').write_bytes(b'hit\n')
        Path('no').write_bytes(b'miss\n')
        filler = make_clean_lines(36864, 64)
        Path('big_io').write_bytes(filler + b'hit\n')
        os.makedirs('iotree')
        Path('iotree/a').write_bytes(b'hit\n')
        self.check(['hit', '/dev/null'], b'', 1)
        self.check(['hit', 'yes'], b'', 0, to_devnull=True)
        self.check(['hit', 'no'], b'', 1, to_devnull=True)
        self.check(['hit', 'missing'], b'', 2,
                   b'grep: missing: No such file or directory\n',
                   to_devnull=True)
        self.check(['-q', 'hit', 'yes'], b'', 0, to_devnull=True)
        self.check(['hit', 'big_io'], b'', 0, to_devnull=True)
        self.check(['-r', 'hit', 'iotree'], b'', 0, to_devnull=True)

        # /dev/full write errors.
        full_ok = False
        if os.path.exists('/dev/full'):
            try:
                with open('/dev/full', 'wb'):
                    full_ok = True
            except OSError:
                pass
        if full_ok:
            for args, pipe, rc in (
                (['hit', 'yes'], None, 2),
                (['hit', 'no'], None, 1),
                (['hit', 'big_io'], None, 2),
                (['hit'], b'hit\n', 2),
                (['-r', 'hit', 'iotree'], None, 2),
            ):
                for threads in (1, 2, 4, None):
                    with open('/dev/full', 'wb') as out:
                        res = subprocess.run(
                            ['grep', *args], executable=GREP,
                            env=self.base_env('C', threads), input=pipe,
                            stdout=out, stderr=subprocess.PIPE, timeout=60)
                    self.assertEqual(res.returncode, rc, res.stderr)
                    if rc == 2:
                        self.assertTrue(res.stderr)
                    else:
                        self.assertEqual(res.stderr, b'')

        # Closed stdout.
        self.check_closed_stdout(['hit', 'yes'], 2, expect_stderr=True)
        self.check_closed_stdout(['hit', 'no'], 1, expect_stderr=False)
        self.check_closed_stdout(['hit', 'big_io'], 2, expect_stderr=True)
        self.check_closed_stdout(['hit'], 2, pipe=b'hit\n', expect_stderr=True)
        self.check_closed_stdout(['-r', 'hit', 'iotree'], 2,
                                 expect_stderr=True)

        # --line-buffered on an interactive open pipe.
        for threads in (1, 4):
            rfd, wfd = os.pipe()
            proc = subprocess.Popen(
                ['grep', '--line-buffered', 'hit'], executable=GREP,
                env=self.base_env('C', threads), stdin=rfd,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            os.close(rfd)
            try:
                os.write(wfd, b'hit 1\n')
                ready, _, _ = select.select([proc.stdout], [], [], 5.0)
                self.assertTrue(ready, 'line 1 stalled')
                self.assertEqual(proc.stdout.readline(), b'hit 1\n')
                os.write(wfd, b'hit 2\n')
                ready, _, _ = select.select([proc.stdout], [], [], 5.0)
                self.assertTrue(ready, 'line 2 stalled')
                self.assertEqual(proc.stdout.readline(), b'hit 2\n')
            finally:
                os.close(wfd)
            self.assertEqual(proc.wait(timeout=5.0), 0)
            self.assertEqual(proc.stderr.read(), b'')
            proc.stdout.close()
            proc.stderr.close()

        # Giant single line (> 1.5 MiB, exceeding SLICE_BUF_SIZE = 1 MiB).
        pad = b'x' * 800000
        base_giant = b'HIT' + pad + b'HIT' + pad + b'HIT'
        for name, data in (('g_nl', base_giant + b'\n'),
                           ('g_nonl', base_giant)):
            Path(name).write_bytes(data)
            want = (b'g:1:0:HIT\n'
                    b'g:1:%d:HIT\n' % (3 + len(pad))
                    + b'g:1:%d:HIT\n' % (6 + 2 * len(pad)))
            args = ['-FHnbo', '--label=g', 'HIT']
            self.check(args + [name], want.replace(b'g:', name.encode() + b':'))
            self.check(args, want, pipe=data)
            with open(name, 'rb', buffering=0) as stream:
                self.check(args, want, stdin=stream, stop=len(data))

    def test_invalid_cli_and_env_edges(self):
        Path('a').write_bytes(b'hit\n')
        Path('bad.pat').write_bytes(b'ok\n[unclosed\n')
        cases = [
            (['-E', '[unclosed', 'a'], 2, b'Unmatched'),
            (['-G', r'\(unclosed', 'a'], 2, b'Unmatched'),
            (['-f', 'bad.pat', 'a'], 2, b'bad.pat:2:'),
            (['-f', 'no_such_pat', 'a'], 2, b'No such file'),
            (['-m', 'abc', 'hit', 'a'], 2, b'invalid max count'),
            (['-A', '-1', 'hit', 'a'], 2, b'invalid context'),
            (['-d', 'bogus', 'hit', 'a'], 2, b'--directories'),
            (['--color=bogus', 'hit', 'a'], 2, b'--color'),
            (['-u', 'hit', 'a'], 2, b'invalid option'),
            (['-D', 'bogus', 'hit', 'a'], 2, b'unknown devices'),
            (['--binary-files=bogus', 'hit', 'a'], 2, b'binary-files'),
            (['-E', '-F', 'hit', 'a'], 2, b'conflicting matchers'),
            (['--no-such-flag', 'hit', 'a'], 2, b'unrecognized option'),
        ]
        for args, rc, substr in cases:
            self.check(args, b'', rc, threads_list=(1,), stderr_substr=substr)

        # GREP_THREADS edge values.
        files = []
        for i in range(18):
            fn = f'env_{i:02d}'
            Path(fn).write_bytes(b'hit\n' if i % 5 == 0 else b'miss\n')
            files.append(fn)
        want = b''.join(f'{fn}:hit\n'.encode() for i, fn in enumerate(files)
                        if i % 5 == 0)
        for val in ('', '0', '-5', 'abc', '1', '32', '999'):
            self.check(['hit', 'a'], b'hit\n', threads_list=(None,),
                       env_extra={'GREP_THREADS': val})
            self.check(['hit', *files], want, threads_list=(None,),
                       env_extra={'GREP_THREADS': val})
            self.check(['nope', 'a'], b'', 1, threads_list=(None,),
                       env_extra={'GREP_THREADS': val})


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit('usage: system-oracle.py /path/to/grep [unittest options]')
    GREP = os.path.abspath(sys.argv.pop(1))
    if not os.path.isfile(GREP) or not os.access(GREP, os.X_OK):
        sys.exit(f'not an executable file: {GREP}')
    # A broken -P probe must not silently disable the PCRE tests in make check.
    if 'CONFIG_HEADER' in os.environ:
        config = Path(os.environ['CONFIG_HEADER']).read_bytes().splitlines()
        HAVE_PCRE = b'#define HAVE_LIBPCRE 1' in config
    else:
        HAVE_PCRE = os.environ.get('PCRE_WORKS', '1') == '1'
    unittest.main(verbosity=2)
