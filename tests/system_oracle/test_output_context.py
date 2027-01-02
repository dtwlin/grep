# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Output formatting, color, context, -m limits, and 64+ MiB lookahead."""

import os
from pathlib import Path

from .harness import GrepTestCase
from .oracles import make_clean_lines


class TestOutputContext(GrepTestCase):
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

        # Extreme regex shapes on the same 67 MiB lookahead file.
        wide_far = '|'.join(
            [f'miss{i:02d}[0-9]+' for i in range(25)]
            + [r'NEE[A-Z]{3}']
            + [f'miss{i:02d}[0-9]+' for i in range(25, 50)])
        self.check(['-Enm1', wide_far, 'far'], b'%d:' % hit + line)
        self.check(['-Enm1', 'NEE.*DLE', 'far'], b'%d:' % hit + line)
        self.check(['-Enm1', r'([A-Z])\1D', 'far'], b'%d:' % hit + line)
        self.check(['-Enm1', r'([A-Z])\1Z', 'far'], b'', 1)
        long_far = '|'.join(
            [f'nomatch_branch_{i:03d}_[0-9]+' for i in range(180)]
            + [r'NEE[A-Z]{3}'])
        self.assertGreater(len(long_far), 4096)
        self.check(['-Enm1', long_far, 'far'], b'%d:' % hit + line)
        if self.have_pcre:
            self.check(['-Pobm1', r'(?<=\.\.\.)NEE(?=DLE)', 'far'],
                       b'%d:NEE\n' % (start + 5))
            self.check(['-Pobm1', r'NEE\KDLE', 'far'],
                       b'%d:DLE\n' % (start + 8))
            self.check(['-Pm1', r'(?<!NEE)DLE', 'far'], b'', 1)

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
        self.check(['-Inm1', '-E', r'NEE[A-Z]{3}', 'far'], b'', 1)
        self.check(['-anm1', '-E', r'([A-Z])\1D', 'far'], b'%d:' % last + line)

        # Lookahead boundary edges on the same 67 MiB file:
        # 1) Match in block 0 (< 4 MiB LOOK_PREFIX) + exact 1 MiB block edge
        #    + >128 KiB clean line (exceeding LOOK_BUFSIZE) before match.
        edge_data = bytearray(make_clean_lines(last))
        # Place a 150 KiB single clean line at ~10 MiB before the match.
        long_off = 160000 * 64
        long_lines = 2400  # 2400 * 64 = 153600 bytes (> 128 KiB)
        edge_data[long_off:long_off + long_lines * 64] = (
            b'.' * (long_lines * 64 - 1) + b'\n')
        # Place matches at 3 distant blocks after the long line.
        m_idxs = (320000, 600000, 900000)
        for idx in m_idxs:
            edge_data[idx * 64:(idx + 1) * 64] = line
        Path('far').write_bytes(edge_data)
        # Replacing long_lines lines by 1 long line reduces later line numbers
        # by (long_lines - 1).
        shift = long_lines - 1
        m1_l = m_idxs[0] + 1 - shift
        m1_o = m_idxs[0] * 64
        self.check(['-nbm1', 'NEEDLE', 'far'],
                   b'%d:%d:' % (m1_l, m1_o) + line)
        exp_m3 = b''.join(
            b'%d:%d:' % (idx + 1 - shift, idx * 64) + line for idx in m_idxs)
        self.check(['-nbm3', 'NEEDLE', 'far'], exp_m3)

        # Match straddling an exact 1 MiB LOOK_BLOCK boundary past 4 MiB.
        blk_data = bytearray(make_clean_lines(last))
        blk_edge = 6 * 1024 * 1024  # 6 MiB = LOOK_PREFIX + 2 * LOOK_BLOCK
        blk_idx = blk_edge // 64 - 1
        blk_line = b'.' * 59 + b'NEEDLE\n'  # 66 bytes? Keep 64B line ending
        blk_data[blk_idx * 64:(blk_idx + 1) * 64] = (
            b'.' * 57 + b'NEEDLE\n')
        Path('far').write_bytes(blk_data)
        self.check(['-nbm1', 'NEEDLE', 'far'],
                   b'%d:%d:' % (blk_idx + 1, blk_idx * 64)
                   + b'.' * 57 + b'NEEDLE\n')

        # Non-lookahead modes on 67 MiB file (-v, -C1, empty pattern, block 0).
        self.check(['-nm1', '-v', 'NEEDLE', 'far'],
                   b'1:' + b'.' * 63 + b'\n')
        self.check(['-nm1', '-C1', 'NEEDLE', 'far'],
                   b'%d-' % blk_idx + b'.' * 63 + b'\n'
                   + b'%d:' % (blk_idx + 1) + b'.' * 57 + b'NEEDLE\n'
                   + b'%d-' % (blk_idx + 2) + b'.' * 63 + b'\n')
        self.check(['-nm1', '', 'far'], b'1:' + b'.' * 63 + b'\n')
        blk_data[0:64] = line
        Path('far').write_bytes(blk_data)
        self.check(['-nm1', 'NEEDLE', 'far'], b'1:' + line)

        # PCRE2 match-limit error AFTER the -m1 match must be ignored, while
        # a match-limit error BEFORE the match must fail with exit 2.
        if self.have_pcre:
            p_pat = r'(*LIMIT_MATCH=50)(a+)+b'
            ok_row = b'aaaab'.ljust(63, b'.') + b'\n'
            bad_row = (b'a' * 25 + b'xb').ljust(63, b'.') + b'\n'
            p_data = bytearray(make_clean_lines(last))
            ok_idx, bad_idx = 300000, 850000
            p_data[ok_idx * 64:(ok_idx + 1) * 64] = ok_row
            p_data[bad_idx * 64:(bad_idx + 1) * 64] = bad_row
            Path('far').write_bytes(p_data)
            self.check(['-Pnm1', p_pat, 'far'],
                       b'%d:%s' % (ok_idx + 1, ok_row))
            # Swap: fatal line before the match must diagnose limit error.
            p_data[ok_idx * 64:(ok_idx + 1) * 64] = bad_row
            p_data[bad_idx * 64:(bad_idx + 1) * 64] = ok_row
            Path('far').write_bytes(p_data)
            self.check(['-Pnm1', p_pat, 'far'], b'', 2, stderr_substr=b'limit')

    def test_grep_colors_capabilities_and_parser_edges(self):
        # Distinct ms/mc and sl/cx colors under -v -C1.
        self.check(['--color=always', '-v', '-C1', 'hit'],
                   b'\x1b[32ma\x1b[m\n'
                   b'\x1b[33m\x1b[34mhit\x1b[m\n'
                   b'\x1b[32mb\x1b[m\n',
                   pipe=b'a\nhit\nb\n',
                   env_extra={'GREP_COLORS': 'ne:ms=31:mc=34:sl=32:cx=33'})

        # mt sets both ms & mc; subsequent ms overrides only ms.
        self.check(['--color=always', 'hit'],
                   b'\x1b[35mhit\x1b[m\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': 'ne:mt=36:ms=35'})
        self.check(['--color=always', '-v', '-C1', 'hit'],
                   b'a\n\x1b[36mhit\x1b[m\nb\n', pipe=b'a\nhit\nb\n',
                   env_extra={'GREP_COLORS': 'ne:mt=36:ms=35'})

        # Empty capability values suppress coloring completely.
        self.check(['--color=always', '-Hnb', 'hit'],
                   b'(standard input):1:0:hit\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': 'ne:ms=:fn=:ln=:bn=:se='})

        # Unknown cap is ignored; malformed cap stops parsing further caps.
        self.check(['--color=always', 'hit'],
                   b'\x1b[33mhit\x1b[m\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': 'ne:zz=99:ms=33'})
        self.check(['--color=always', '-H', 'hit'],
                   b'\x1b[35m(standard input)\x1b[m\x1b[36m:\x1b[m'
                   b'\x1b[31mhit\x1b[m\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': 'ne:ms=31:bad=abc:fn=34'})
        self.check(['--color=always', 'hit'],
                   b'\x1b[01;31mhit\x1b[m\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': 'ne:rv=1:ms=31'})
        self.check(['--color=always', 'hit'],
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K\n', pipe=b'hit\n',
                   env_extra={'GREP_COLORS': '=31:ms=32'})

        # Invalid legacy GREP_COLOR is silently ignored without warning.
        self.check(['--color=always', 'hit'],
                   b'\x1b[01;31m\x1b[Khit\x1b[m\x1b[K\n', pipe=b'hit\n',
                   env_extra={'GREP_COLOR': 'abc'})

        # --color=always with -Hc, -l, -L, and -z.
        self.check(['--color=always', '-Hc', 'hit'],
                   b'\x1b[34m(standard input)\x1b[m\x1b[36m:\x1b[m1\n',
                   pipe=b'hit\n', env_extra={'GREP_COLORS': 'ne:fn=34:se=36'})
        self.check(['--color=always', '-l', 'hit'],
                   b'\x1b[34m(standard input)\x1b[m\n',
                   pipe=b'hit\n', env_extra={'GREP_COLORS': 'ne:fn=34'})
        self.check(['--color=always', '-L', 'nope'],
                   b'\x1b[34m(standard input)\x1b[m\n', 1,
                   pipe=b'hit\n', env_extra={'GREP_COLORS': 'ne:fn=34'})
        self.check(['--color=always', '-z', 'hit'],
                   b'\x1b[31mhit\x1b[m\0', pipe=b'hit\0miss\0',
                   env_extra={'GREP_COLORS': 'ne:ms=31'})

    def test_context_asymmetric_only_matching_and_tabs(self):
        data = b'1\n2\n3\nHIT\n5\n6\n7\n8\nHIT2\n10\n'
        self.check(['-A2', 'HIT', ], b'HIT\n5\n6\n--\nHIT2\n10\n', pipe=data)
        self.check(['-B2', 'HIT'], b'2\n3\nHIT\n--\n7\n8\nHIT2\n', pipe=data)
        self.check(['-B1', '-A3', 'HIT2'], b'8\nHIT2\n10\n', pipe=data)
        self.check(['-B3', '-A1', 'HIT'],
                   b'1\n2\n3\nHIT\n5\n6\n7\n8\nHIT2\n10\n', pipe=data)

        # --group-separator='' prints a blank line; -z keeps '\n' on separator.
        self.check(['-C0', '--group-separator=', 'HIT'],
                   b'HIT\n\nHIT2\n', pipe=data)
        self.check(['-z', '-C0', '--group-separator=SEP', 'HIT'],
                   b'HIT\0SEP\nHIT2\0', pipe=b'a\0HIT\0b\0HIT2\0c\0')

        # -o with -C1 suppresses context; -o -v prints nothing with proper rc.
        self.check(['-o', '-C1', 'hit'], b'hit\n', pipe=b'a\nhit\nb\n')
        self.check(['-o', '-v', 'hit'], b'', 0, pipe=b'a\nhit\nb\n')
        self.check(['-o', '-v', 'hit'], b'', 1, pipe=b'hit\nhit\n')

        # -o overlapping leftmost-longest, UTF-8 byte offsets, -m1 multi-hit.
        self.check(['-bo', 'aba'], b'0:aba\n', pipe=b'ababa\n')
        lang = self.require_utf8()
        self.check(['-bo', 'a'], b'2:a\n6:a\n',
                   pipe='αa猫a\n'.encode(), lang=lang)
        self.check(['-m1', '-o', 'x'], b'x\n' * 5, pipe=b'x x x x x\nx\n')

        # Combined -HnbTZC1 --color=always.
        Path('combo').write_bytes(b'p\nhit\nq\n')
        spec = 'ne:ms=31:fn=34:ln=33:bn=32:se=36'
        self.check(['-HnbTZC1', '--color=always', 'hit', 'combo'],
                   b'\x1b[34mcombo\x1b[m\0\x1b[33m1\x1b[m\x1b[36m-\x1b[m'
                   b'\x1b[32m0\x1b[m\x1b[36m-\x1b[m\tp\n'
                   b'\x1b[34mcombo\x1b[m\0\x1b[33m2\x1b[m\x1b[36m:\x1b[m'
                   b'\x1b[32m2\x1b[m\x1b[36m:\x1b[m\t\x1b[31mhit\x1b[m\n'
                   b'\x1b[34mcombo\x1b[m\0\x1b[33m3\x1b[m\x1b[36m-\x1b[m'
                   b'\x1b[32m6\x1b[m\x1b[36m-\x1b[m\tq\n',
                   env_extra={'GREP_COLORS': spec})

        # -T on pipe (INTMAX_MAX 19-char width on 64-bit) and varied filenames.
        self.check(['-Tn', 'hit'], b'%19d:\thit\n' % 1, pipe=b'hit\n')
        self.check(['-TnC1', 'hit', 'combo'],
                   b'1-\tp\n2:\thit\n3-\tq\n')
        for flen in (1, 7, 8, 9, 15, 16):
            fn = 'f' * flen
            Path(fn).write_bytes(b'hit\n')
            self.check(['-TH', 'hit', fn], f'{fn}:\thit\n'.encode())

    def test_crlf_color_tail_chunk_piece_context_and_repeated_files(self):
        # print_line_tail closes sl/cx SGR before '\r\n' (CRLF).
        self.check(['--color=always', 'hit'],
                   b'\x1b[32mpre \x1b[31mhit\x1b[m\x1b[32m post\x1b[m\r\n',
                   pipe=b'pre hit post\r\n',
                   env_extra={'GREP_COLORS': 'ne:sl=32:ms=31'})
        # On POSIX, '\r' is not stripped before '$'.
        for eng in ('-E', '-G'):
            self.check([eng, 'foo$'], b'foo\n', pipe=b'foo\r\nfoo\n')
        if self.have_pcre:
            self.check(['-P', 'foo$'], b'foo\n', pipe=b'foo\r\nfoo\n')
            self.check(['-P', r'foo\r$'], b'foo\r\n', pipe=b'foo\r\nfoo\n')
            self.check(['-zPo', r'(*CRLF)(?m)^a$'], b'a\0',
                       pipe=b'a\r\nb\r\n\0')

        # -n -B5 -A5 straddling 32 KiB CHUNK_PIECE boundaries in >2.2 MiB file.
        nlines = 36864
        lines = [b'L%05d' % i + b'.' * 57 + b'\n' for i in range(nlines)]
        # Put matches right on 32K, 64K, and 96K byte offsets (lines 512, 1024).
        for idx in (512, 1024, 18432):
            lines[idx] = (b'M%05d' % idx).ljust(63, b'.') + b'\n'
        Path('piece_ctx').write_bytes(b''.join(lines))
        exp = bytearray()
        for g_i, idx in enumerate((512, 1024, 18432)):
            if g_i > 0:
                exp += b'--\n'
            for k in range(idx - 5, idx + 6):
                sep = b':' if k == idx else b'-'
                exp += b'%d%s%s' % (k + 1, sep, lines[k])
        self.check(['-Fn', '-B5', '-A5', 'M', 'piece_ctx'], bytes(exp))

        # -v -m2 -C1: inverted max-count with context.
        Path('vmctx').write_bytes(b'hit1\nkeep1\nhit2\nkeep2\nhit3\nkeep3\n')
        self.check(['-vn', '-m2', '-C1', 'hit', 'vmctx'],
                   b'1-hit1\n2:keep1\n3-hit2\n4:keep2\n5-hit3\n')

        # Repeated identical file operands emit each copy and '--' between.
        Path('rep').write_bytes(b'hit\n')
        Path('rep_no').write_bytes(b'miss\n')
        self.check(['-n', 'hit', 'rep', 'rep'], b'rep:1:hit\nrep:1:hit\n')
        self.check(['-c', 'hit', 'rep', 'rep'], b'rep:1\nrep:1\n')
        self.check(['-l', 'hit', 'rep', 'rep'], b'rep\nrep\n')
        self.check(['-L', 'hit', 'rep_no', 'rep_no'], b'rep_no\nrep_no\n', 1)
        self.check(['-C1', 'hit', 'rep', 'rep'],
                   b'rep:hit\n--\nrep:hit\n')

        # Stdin '-' with --label across -l, -L, -Hc, -lZ.
        self.check(['-l', '--label=myin', 'hit', '-'], b'myin\n',
                   pipe=b'hit\n')
        self.check(['-L', '--label=myin', 'nope', '-'], b'myin\n', 1,
                   pipe=b'hit\n')
        self.check(['-Hc', '--label=myin', 'hit', '-'], b'myin:1\n',
                   pipe=b'hit\n')
        self.check(['-lZ', '--label=myin', 'hit', '-'], b'myin\0',
                   pipe=b'hit\n')
