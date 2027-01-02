# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""I/O, streaming, directory traversal, error precedence, and CLI validation."""

import os
from pathlib import Path
import select
import subprocess
import threading

from .harness import GrepTestCase
from .oracles import make_clean_lines


class TestIoCli(GrepTestCase):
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

    def test_recursive_selection_and_regex_walk(self):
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

        # Parallel -r walk reusing compiled extreme regexes across 24 files.
        os.makedirs('rtree/a/b')
        os.makedirs('rtree/c')
        exp_alt, exp_m2, exp_br, exp_rec = [], [], [], []
        for i in range(24):
            sub = 'rtree/a/b' if i % 3 == 0 else (
                'rtree/c' if i % 3 == 1 else 'rtree')
            fn = f'{sub}/f_{i:02d}.txt'
            lines = [b'noise line']
            if i % 4 == 0:
                lines.append(f'r{i:03d}99'.encode())
                exp_alt.append(f'{fn}:r{i:03d}99\n'.encode())
            if i % 5 == 0:
                lines.append(b'alpha_mid_beta')
                exp_m2.append(f'{fn}:alpha_mid_beta\n'.encode())
            if i % 6 == 0:
                lines.append(b'xy-xy')
                exp_br.append(f'{fn}:xy-xy\n'.encode())
            if i % 7 == 0:
                lines.append(b'pre (a(b)) post')
                exp_rec.append(f'{fn}:(a(b))\n'.encode())
            Path(fn).write_bytes(b'\n'.join(lines) + b'\n')
        r_alt = '|'.join(f'r{i:03d}[0-9]+' for i in range(120))
        self.check_unordered_lines(['-rE', r_alt, 'rtree'], exp_alt)
        self.check_unordered_lines(['-rE', 'alpha.*beta', 'rtree'], exp_m2)
        self.check_unordered_lines(['-rE', r'([a-z]{2})-\1', 'rtree'], exp_br)
        if self.have_pcre:
            rec = r'\((?:[^()]++|(?R))*\)'
            self.check_unordered_lines(['-rPo', rec, 'rtree'], exp_rec)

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
                self.check_unordered_lines(
                    ['-r', '-D', 'read', 'hit', 'fdir'],
                    [b'fdir/ok:hit\n', b'fdir/pipe:fifo hit\n'],
                    threads_list=(threads,))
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

    def test_same_inode_and_special_files(self):
        # SAME_INODE detection (direct and symlink).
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
                        ['grep', *mode, 'hit', 'self.txt'],
                        executable=self.grep, env=self.base_env('C', threads),
                        stdout=out, stderr=subprocess.PIPE, timeout=60)
                self.assertEqual(res.returncode, rc, res.stderr)
                self.assertEqual(res.stderr, err)
                self.assertEqual(Path('self.txt').read_bytes(), want)

        for threads in (1, 2, 4, None):
            Path('self.txt').write_bytes(b'hit\n')
            with open('self.txt', 'ab') as out:
                res = subprocess.run(
                    ['grep', 'hit', 'self_link'], executable=self.grep,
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
                            ['grep', *args], executable=self.grep,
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

    def test_line_buffered_and_giant_line(self):
        # --line-buffered on an interactive open pipe.
        for threads in (1, 4):
            rfd, wfd = os.pipe()
            proc = subprocess.Popen(
                ['grep', '--line-buffered', 'hit'], executable=self.grep,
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

    def test_deep_wide_multidir_symlinks_and_hardlinks(self):
        # 25-level deeply nested directory tree.
        deep = Path('deep')
        for i in range(25):
            deep = deep / f'd{i:02d}'
        deep.mkdir(parents=True)
        leaf = deep / 'hit.txt'
        leaf.write_bytes(b'hit\n')
        self.check(['-r', 'hit', 'deep'], f'{leaf}:hit\n'.encode())
        self.check(['-R', 'hit', 'deep'], f'{leaf}:hit\n'.encode())

        # Wide directory with 120 files crossing WALK_BATCH=32 several times.
        os.makedirs('wide')
        exp_all, exp_n, exp_l, exp_L, exp_c = [], [], [], [], []
        for i in range(120):
            fn = f'wide/w_{i:03d}.txt'
            if i % 3 == 0:
                Path(fn).write_bytes(b'pre\nhit\nhit2\npost\n')
                exp_all.extend([f'{fn}:hit\n'.encode(),
                                f'{fn}:hit2\n'.encode()])
                exp_n.extend([f'{fn}:2:hit\n'.encode(),
                              f'{fn}:3:hit2\n'.encode()])
                exp_l.append(f'{fn}\n'.encode())
                exp_c.append(f'{fn}:2\n'.encode())
            else:
                Path(fn).write_bytes(b'miss\n')
                exp_L.append(f'{fn}\n'.encode())
                exp_c.append(f'{fn}:0\n'.encode())
        self.check_unordered_lines(['-r', 'hit', 'wide'], exp_all)
        self.check_unordered_lines(['-rn', 'hit', 'wide'], exp_n)
        self.check_unordered_lines(['-rl', 'hit', 'wide'], exp_l)
        self.check_unordered_lines(['-rL', 'hit', 'wide'], exp_L)
        self.check_unordered_lines(['-rc', 'hit', 'wide'], exp_c)
        self.check_unordered_lines(
            ['-rm1', 'hit', 'wide'],
            [f'wide/w_{i:03d}.txt:hit\n'.encode() for i in range(0, 120, 3)])
        self.check(['-rq', 'hit', 'wide'], b'', 0)

        # Multiple directory operands and mixed file + directory operands.
        os.makedirs('dirA')
        os.makedirs('dirB')
        os.makedirs('emptydir')
        Path('dirA/a').write_bytes(b'hit a\n')
        Path('dirB/b').write_bytes(b'hit b\n')
        Path('top_f').write_bytes(b'hit top\n')
        self.check(['-r', 'hit', 'emptydir'], b'', 1)
        self.check(['-r', 'hit', 'dirA', 'dirB'],
                   b'dirA/a:hit a\ndirB/b:hit b\n')
        self.check(['-r', 'hit', 'top_f', 'dirA', 'dirB'],
                   b'top_f:hit top\ndirA/a:hit a\ndirB/b:hit b\n')

        # Top-level symlink dir follows under -r (FTS_COMFOLLOW), nested does
        # not; -R follows both.
        os.makedirs('real_dir/inner')
        Path('real_dir/a').write_bytes(b'hit_a\n')
        Path('real_dir/inner/b').write_bytes(b'hit_b\n')
        Path('real_dir/link_in').symlink_to('inner')
        Path('top_link').symlink_to('real_dir')
        self.check_unordered_lines(
            ['-r', 'hit_', 'top_link'],
            [b'top_link/a:hit_a\n', b'top_link/inner/b:hit_b\n'])
        self.check_unordered_lines(
            ['-R', 'hit_', 'top_link'],
            [b'top_link/a:hit_a\n', b'top_link/inner/b:hit_b\n',
             b'top_link/link_in/b:hit_b\n'])

        # Mutual symlink cycle (cyc_a <-> cyc_b) under -R.
        os.makedirs('cyc/a')
        os.makedirs('cyc/b')
        Path('cyc/a/ok').write_bytes(b'hit_a\n')
        Path('cyc/b/ok').write_bytes(b'hit_b\n')
        Path('cyc/a/to_b').symlink_to('../b')
        Path('cyc/b/to_a').symlink_to('../a')
        for threads in (1, 2, 4, None):
            res = subprocess.run(
                ['grep', '-Rs', 'hit_', 'cyc/a'], executable=self.grep,
                env=self.base_env('C', threads), capture_output=True,
                timeout=30)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, b'')
            self.assertCountEqual(
                res.stdout.splitlines(True),
                [b'cyc/a/ok:hit_a\n', b'cyc/a/to_b/ok:hit_b\n'])

        # Hard links and special/UTF-8 filenames in directory walk.
        lang = self.require_utf8()
        os.makedirs('special')
        Path('special/orig').write_bytes(b'hit\n')
        os.link('special/orig', 'special/hard')
        weird = ['space name', 'tab\tname', 'colon:name', 'glob*[a]?',
                 'café.txt', '日本語.txt']
        exp_sp = [b'special/orig:hit\n', b'special/hard:hit\n']
        for name in weird:
            Path(f'special/{name}').write_bytes(b'hit\n')
            exp_sp.append(f'special/{name}:hit\n'.encode())
        self.check_unordered_lines(['-r', 'hit', 'special'], exp_sp, lang=lang)

    def test_same_inode_recursive_chunked_stdin_and_devnull(self):
        # SAME_INODE inside -r walk, on >2.2 MiB chunked file, and on stdin.
        os.makedirs('sdir')
        Path('sdir/ok').write_bytes(b'hit ok\n')
        for threads in (1, 2, 4, None):
            Path('sdir/out.txt').write_bytes(b'hit out\n')
            with open('sdir/out.txt', 'ab') as out:
                res = subprocess.run(
                    ['grep', '-r', 'hit', 'sdir'], executable=self.grep,
                    env=self.base_env('C', threads), stdout=out,
                    stderr=subprocess.PIPE, timeout=60)
            self.assertEqual(res.returncode, 2)
            self.assertEqual(
                res.stderr,
                b'grep: sdir/out.txt: input file is also the output\n')

        big_self = make_clean_lines(36864, 64) + b'hit\n'
        for threads in (1, 2, 4, None):
            Path('big_self').write_bytes(big_self)
            with open('big_self', 'ab') as out:
                res = subprocess.run(
                    ['grep', 'hit', 'big_self'], executable=self.grep,
                    env=self.base_env('C', threads), stdout=out,
                    stderr=subprocess.PIPE, timeout=60)
            self.assertEqual(res.returncode, 2)
            self.assertEqual(
                res.stderr,
                b'grep: big_self: input file is also the output\n')

        for threads in (1, 2, 4, None):
            Path('sin.txt').write_bytes(b'hit\n')
            with open('sin.txt', 'rb') as inp, open('sin.txt', 'ab') as out:
                res = subprocess.run(
                    ['grep', 'hit'], executable=self.grep,
                    env=self.base_env('C', threads), stdin=inp, stdout=out,
                    stderr=subprocess.PIPE, timeout=60)
            self.assertEqual(res.returncode, 2)
            self.assertIn(b'input file is also the output', res.stderr)

        # /dev/null across -D skip/read, -c, -l, -L, -q, -v, -vc.
        self.check(['-D', 'skip', 'hit', '/dev/null'], b'', 1)
        self.check(['-D', 'read', 'hit', '/dev/null'], b'', 1)
        self.check(['-c', 'hit', '/dev/null'], b'0\n', 1)
        self.check(['-l', 'hit', '/dev/null'], b'', 1)
        self.check(['-L', 'hit', '/dev/null'], b'/dev/null\n', 1)
        self.check(['-q', 'hit', '/dev/null'], b'', 1)
        self.check(['-v', 'hit', '/dev/null'], b'', 1)
        self.check(['-vc', 'hit', '/dev/null'], b'0\n', 1)

    def test_epipe_early_reader_close(self):
        # Closing stdout pipe after reading 1 line from a >3 MiB multi-match
        # file must terminate grep promptly without deadlocking workers.
        big = (b'hit line\n' * 400000)
        Path('big_epipe').write_bytes(big)
        for threads in (1, 2, 4, None):
            with self.subTest(threads=threads):
                proc = subprocess.Popen(
                    ['grep', '-F', 'hit', 'big_epipe'], executable=self.grep,
                    env=self.base_env('C', threads),
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                try:
                    self.assertEqual(proc.stdout.readline(), b'hit line\n')
                finally:
                    proc.stdout.close()
                rc = proc.wait(timeout=15)
                proc.stderr.close()
                self.assertNotEqual(rc, 0)
