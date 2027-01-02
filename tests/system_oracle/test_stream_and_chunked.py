# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Multi-slice pipe streaming, chunked file modes, boundaries, sparse files."""

import os
from pathlib import Path

from .harness import GrepTestCase
from .oracles import build_chunked_file, make_clean_lines


class TestStreamAndChunked(GrepTestCase):
    def test_large_pipe_stream_slicer_modes(self):
        # >3.3 MiB pipe crossing 3+ 1 MiB SLICE_BUF_SIZE slices.
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('h1', b'hit_alpha_1\n'),
            (None, filler),
            ('h2', b'hit_alpha_2\n'),
            (None, filler),
            ('h3', b'hit_alpha_3\n'),
            (None, filler),
            ('h4', b'hit_alpha_4\n'),
        ])
        h2_l, h2_o = doc.marks['h2']
        h3_l, h3_o = doc.marks['h3']
        h4_l, h4_o = doc.marks['h4']

        all_lines = b'hit_alpha_1\nhit_alpha_2\nhit_alpha_3\nhit_alpha_4\n'
        all_n = (b'1:hit_alpha_1\n%d:hit_alpha_2\n'
                 b'%d:hit_alpha_3\n%d:hit_alpha_4\n' % (h2_l, h3_l, h4_l))
        all_b = (b'0:hit_alpha_1\n%d:hit_alpha_2\n'
                 b'%d:hit_alpha_3\n%d:hit_alpha_4\n' % (h2_o, h3_o, h4_o))
        all_nb = (b'1:0:hit_alpha_1\n%d:%d:hit_alpha_2\n'
                  b'%d:%d:hit_alpha_3\n%d:%d:hit_alpha_4\n'
                  % (h2_l, h2_o, h3_l, h3_o, h4_l, h4_o))
        all_nbo = (b'1:0:hit_alpha\n%d:%d:hit_alpha\n'
                   b'%d:%d:hit_alpha\n%d:%d:hit_alpha\n'
                   % (h2_l, h2_o, h3_l, h3_o, h4_l, h4_o))

        self.check(['-F', 'hit_alpha'], all_lines, pipe=doc.data)
        self.check(['-Fn', 'hit_alpha'], all_n, pipe=doc.data)
        self.check(['-Fb', 'hit_alpha'], all_b, pipe=doc.data)
        self.check(['-Fnb', 'hit_alpha'], all_nb, pipe=doc.data)
        self.check(['-Fnbo', 'hit_alpha'], all_nbo, pipe=doc.data)
        self.check(['-FH', '--label=p', 'hit_alpha'],
                   b''.join(b'p:' + l + b'\n'
                            for l in all_lines.splitlines()),
                   pipe=doc.data)
        self.check(['-Fc', 'hit_alpha'], b'4\n', pipe=doc.data)
        self.check(['-Fvc', 'hit_alpha'],
                   b'%d\n' % (doc.total_lines - 4), pipe=doc.data)
        self.check(['-Fl', 'hit_alpha'], b'(standard input)\n', pipe=doc.data)
        self.check(['-FL', 'hit_alpha'], b'', 0, pipe=doc.data)
        self.check(['-FL', 'no_such_tok'], b'(standard input)\n', 1,
                   pipe=doc.data)
        self.check(['-Fq', 'hit_alpha'], b'', 0, pipe=doc.data)
        self.check(['-Fm1', 'hit_alpha'], b'hit_alpha_1\n', pipe=doc.data)
        self.check(['-FnC1', 'hit_alpha_2'],
                   b'%d-' % (h2_l - 1) + b'.' * 63 + b'\n'
                   + b'%d:hit_alpha_2\n' % h2_l
                   + b'%d-' % (h2_l + 1) + b'.' * 63 + b'\n',
                   pipe=doc.data)
        self.check(['-Enb', r'hit_alpha_[0-9]+'], all_nb, pipe=doc.data)
        if self.have_pcre:
            self.check(['-Pnb', r'hit_alpha_\d+'], all_nb, pipe=doc.data)

        # >3.3 MiB -z NUL-delimited pipe across multiple slices.
        zfiller = (b'.' * 63 + b'\0') * 18432
        z_head = b'zhit1\0'
        z_mid = b'zhit2\0'
        z_tail = b'zhit3\0'
        zpipe = z_head + zfiller + z_mid + zfiller + z_tail
        zm_l = 1 + 18432 + 1
        zm_o = len(z_head) + len(zfiller)
        zt_l = zm_l + 18432 + 1
        zt_o = zm_o + len(z_mid) + len(zfiller)
        self.check(['-zFnb', 'zhit'],
                   b'1:0:zhit1\0%d:%d:zhit2\0%d:%d:zhit3\0'
                   % (zm_l, zm_o, zt_l, zt_o), pipe=zpipe)
        self.check(['-zFc', 'zhit'], b'3\n', pipe=zpipe)
        self.check(['-zFvc', 'zhit'], b'%d\n' % (2 * 18432), pipe=zpipe)

    def test_large_pipe_binary_nul_and_encoding_errors(self):
        filler = make_clean_lines(18432, 64)
        bin_msg = b'grep: (standard input): binary file matches\n'

        # NUL in slice 0 (early).
        early = b'x' * 4096 + b'\0\n' + filler + b'hit_late\n'
        self.check(['hit_late'], b'', 0, bin_msg, pipe=early)
        self.check(['-c', 'hit_late'], b'1\n', pipe=early)
        self.check(['-l', 'hit_late'], b'(standard input)\n', pipe=early)
        self.check(['-I', 'hit_late'], b'', 1, pipe=early)
        self.check(['-a', 'hit_late'], b'hit_late\n', pipe=early)

        # NUL in slice 1 AFTER a clean match in slice 0.
        mid_nul = b'hit_1\n' + filler + b'\0\nhit_2\n' + filler + b'hit_3\n'
        self.check(['-n', 'hit_'], b'1:hit_1\n', 0, bin_msg, pipe=mid_nul)
        self.check(['-c', 'hit_'], b'3\n', pipe=mid_nul)
        self.check(['-a', '-n', 'hit_'],
                   b'1:hit_1\n%d:hit_2\n%d:hit_3\n'
                   % (1 + 18432 + 2, 1 + 18432 + 2 + 18432 + 1), pipe=mid_nul)
        self.check(['-q', 'hit_2'], b'', 0, pipe=mid_nul)

        # Trailing NUL at the very last byte of pipe without trailing newline
        # (exercises stream_commit_binary synthetic_eol handling).
        trail_nul = filler + b'hit_eof\0'
        self.check(['hit_eof'], b'', 0, bin_msg, pipe=trail_nul)
        self.check(['-c', 'hit_eof'], b'1\n', pipe=trail_nul)
        self.check(['-a', 'hit_eof'], b'hit_eof\0\n', pipe=trail_nul)

        # Invalid UTF-8 on matching line in slice 1 after clean hit in slice 0.
        lang = self.require_utf8()
        bad_pipe = b'ok hit\n' + filler + b'bad \xff\xfe hit\n' + filler
        self.check(['-n', 'hit'], b'1:ok hit\n', 0, bin_msg,
                   pipe=bad_pipe, lang=lang)
        self.check(['-an', 'hit'],
                   b'1:ok hit\n%d:bad \xff\xfe hit\n' % (1 + 18432 + 1),
                   pipe=bad_pipe, lang=lang)

    def test_large_pipe_giant_line_mid_stream_and_pcre_fatal(self):
        filler = make_clean_lines(18432, 64)
        pad = b'x' * 800000
        giant = b'HIT' + pad + b'HIT' + pad + b'HIT\n'
        doc = build_chunked_file([
            ('h1', b'HIT\n'),
            (None, filler),
            ('g', giant),
            (None, filler),
            ('h2', b'HIT\n'),
        ])
        gl, go = doc.marks['g']
        h2l, h2o = doc.marks['h2']
        want_nbo = (b'1:0:HIT\n'
                    b'%d:%d:HIT\n%d:%d:HIT\n%d:%d:HIT\n'
                    % (gl, go, gl, go + 3 + len(pad),
                       gl, go + 6 + 2 * len(pad))
                    + b'%d:%d:HIT\n' % (h2l, h2o))
        self.check(['-Fnbo', 'HIT'], want_nbo, pipe=doc.data)
        self.check(['-Fc', 'HIT'], b'3\n', pipe=doc.data)
        self.check(['-Fvc', 'HIT'], b'%d\n' % (doc.total_lines - 3),
                   pipe=doc.data)

        if self.have_pcre:
            # PCRE2 limit error in slice 1 without earlier match -> exit 2.
            bad_line = b'a' * 25 + b'xb\n'
            pat = r'(*LIMIT_MATCH=50)(a+)+b'
            self.check(['-P', pat], b'', 2, pipe=filler + bad_line,
                       stderr_substr=b'limit')
            # Earlier binary match in slice 0 stops before slice 1 fatal error.
            bin_early = b'\0aaaab\n' + filler + bad_line
            self.check(['-P', pat], b'', 0,
                       b'grep: (standard input): binary file matches\n',
                       pipe=bin_early)

    def test_seekable_stdin_chunk_and_interleaved_operands(self):
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('h1', b'hit_1\n'),
            (None, filler),
            ('h2', b'hit_2\n'),
            (None, filler),
            ('h3', b'hit_3\n'),
        ])
        Path('big_s').write_bytes(doc.data)
        h2_l, h2_o = doc.marks['h2']
        h3_l, h3_o = doc.marks['h3']
        want_nb = (b'1:0:hit_1\n%d:%d:hit_2\n%d:%d:hit_3\n'
                   % (h2_l, h2_o, h3_l, h3_o))

        # Seekable regular file at offset 0 -> STDIN_ROUTE_CHUNK.
        with open('big_s', 'rb', buffering=0) as stream:
            self.check(['-Fnb', 'hit_'], want_nb, stdin=stream,
                       stop=len(doc.data))
            self.check(['-Fc', 'hit_'], b'3\n', stdin=stream,
                       stop=len(doc.data))
            self.check(['-Fvc', 'hit_'], b'%d\n' % (doc.total_lines - 3),
                       stdin=stream, stop=len(doc.data))
            self.check(['-FH', '--label=std', 'hit_'],
                       b'std:hit_1\nstd:hit_2\nstd:hit_3\n',
                       stdin=stream, stop=len(doc.data))

            # Non-zero start offset -> STDIN_ROUTE_QUEUE, offsets from start.
            skip = len(b'hit_1\n')
            self.check(['-Fnb', 'hit_'],
                       b'%d:%d:hit_2\n%d:%d:hit_3\n'
                       % (h2_l - 1, h2_o - skip, h3_l - 1, h3_o - skip),
                       stdin=stream, start=skip, stop=len(doc.data))

        # Interleaved '-' with regular and >2.2 MiB chunked files.
        Path('f1').write_bytes(b'hit_f1\n')
        Path('f2').write_bytes(b'hit_f2\n')
        self.check(['-Fn', 'hit_', 'f1', '-', 'f2'],
                   b'f1:1:hit_f1\n(standard input):1:hit_pipe\nf2:1:hit_f2\n',
                   pipe=b'hit_pipe\n')
        self.check(['-Fn', 'hit_', 'big_s', '-', 'f2'],
                   b'big_s:1:hit_1\nbig_s:%d:hit_2\nbig_s:%d:hit_3\n'
                   b'(standard input):1:hit_pipe\nf2:1:hit_f2\n'
                   % (h2_l, h3_l), pipe=b'hit_pipe\n')
        # Second '-' on a pipe sees EOF cleanly.
        self.check(['-Fn', 'hit_', '-', '-'],
                   b'(standard input):1:hit_pipe\n', pipe=b'hit_pipe\n')

    def test_chunked_file_modes_and_chunk_boundary_regexes(self):
        # >2.2 MiB file lacking trailing newline (matching & non-matching EOF).
        filler = make_clean_lines(36864, 64)
        for name, tail, extra_hits in (('nonl_hit', b'hit_eof', 1),
                                       ('nonl_miss', b'miss_eof', 0)):
            data = b'hit_top\n' + filler + tail
            Path(name).write_bytes(data)
            tot = 1 + 36864 + 1
            hits = 1 + extra_hits
            self.check(['-Fc', 'hit_', name], b'%d\n' % hits)
            self.check(['-Fvc', 'hit_', name], b'%d\n' % (tot - hits))
            exp_n = b'1:hit_top\n' + (b'%d:hit_eof\n' % tot
                                      if extra_hits else b'')
            self.check(['-Fn', 'hit_', name], exp_n)
            self.check(['-En', 'hit_[a-z]+', name], exp_n)
            if self.have_pcre:
                self.check(['-Pn', r'hit_\w+', name], exp_n)

        # >2.2 MiB inverted matching (-v) across -n, -b, -C, -l, -L, -q.
        inv_doc = build_chunked_file([
            ('k1', b'KEEP_1\n'),
            (None, make_clean_lines(36864, 64, char=b'x')),
            ('k2', b'KEEP_2\n'),
        ])
        Path('big_inv').write_bytes(inv_doc.data)
        k2_l, k2_o = inv_doc.marks['k2']
        self.check(['-Fvn', 'x', 'big_inv'],
                   b'1:KEEP_1\n%d:KEEP_2\n' % k2_l)
        self.check(['-Fvnb', 'x', 'big_inv'],
                   b'1:0:KEEP_1\n%d:%d:KEEP_2\n' % (k2_l, k2_o))
        self.check(['-FvA1', '-n', 'x', 'big_inv'],
                   b'1:KEEP_1\n2-' + b'x' * 63 + b'\n--\n%d:KEEP_2\n' % k2_l)
        self.check(['-FvB1', '-n', 'x', 'big_inv'],
                   b'1:KEEP_1\n--\n%d-' % (k2_l - 1) + b'x' * 63 + b'\n'
                   + b'%d:KEEP_2\n' % k2_l)
        self.check(['-Fvl', 'x', 'big_inv'], b'big_inv\n')
        self.check(['-FvL', 'x', 'big_inv'], b'', 0)
        self.check(['-Fvq', 'x', 'big_inv'], b'', 0)
        self.check(['-Fl', 'no_hit', 'big_inv'], b'', 1)
        self.check(['-FL', 'no_hit', 'big_inv'], b'big_inv\n', 1)

        # >2.2 MiB -z NUL-delimited regular file across -F, -E, -P.
        zfiller = (b'.' * 63 + b'\0') * 36864
        zbig = b'ztop\0' + zfiller + b'zend\0'
        Path('big_z').write_bytes(zbig)
        ze_l = 1 + 36864 + 1
        ze_o = 5 + len(zfiller)
        self.check(['-zFnb', 'z', 'big_z'],
                   b'1:0:ztop\0%d:%d:zend\0' % (ze_l, ze_o))
        self.check(['-zFc', 'z', 'big_z'], b'2\n')
        self.check(['-zFvc', 'z', 'big_z'], b'36864\n')
        self.check(['-zEn', 'z(top|end)', 'big_z'],
                   b'1:ztop\0%d:zend\0' % ze_l)
        if self.have_pcre:
            self.check(['-zPn', r'z(?:top|end)', 'big_z'],
                       b'1:ztop\0%d:zend\0' % ze_l)

        # Regex, backref, UTF-8, and PCRE2 matches straddling 1 MiB & 2 MiB.
        lang = self.require_utf8()
        buf = bytearray()
        want_m2 = bytearray()
        want_br = bytearray()
        want_u8 = bytearray()
        want_rec = bytearray()
        lineno = 1
        for edge in (1048576, 2097152, 4194304):
            pad_len = edge - 6 - len(buf)
            lines_pad = pad_len // 64
            buf += make_clean_lines(lines_pad, 64)
            lineno += lines_pad
            rem = edge - 6 - len(buf)
            if rem > 0:
                buf += b'.' * (rem - 1) + b'\n'
                lineno += 1
            # Line straddles EDGE inside 'alpha...beta', 'abcd-abcd', '猫',
            # and '(a(b))'.
            row = ('alpha_' + 'abcd-abcd' + '_猫_' + '(a(b))' + '_beta\n'
                   ).encode()
            row_off = len(buf)
            buf += row
            want_m2 += b'%d:%d:%s' % (lineno, row_off, row)
            want_br += b'%d:%d:abcd-abcd\n' % (lineno, row_off + 6)
            want_u8 += ('%d:%d:猫\n' % (lineno, row_off + 16)).encode()
            want_rec += b'%d:%d:(a(b))\n' % (lineno, row_off + 20)
            lineno += 1
        buf += make_clean_lines(64, 64)
        Path('straddle').write_bytes(bytes(buf))
        self.check(['-Enb', 'alpha.*beta', 'straddle'], bytes(want_m2),
                   lang=lang)
        self.check(['-Enbo', r'([a-z]{4})-\1', 'straddle'], bytes(want_br),
                   lang=lang)
        self.check(['-Fnbo', '猫', 'straddle'], bytes(want_u8), lang=lang)
        if self.have_pcre:
            self.check(['-Pnbo', r'\((?:[^()]++|(?R))*\)', 'straddle'],
                       bytes(want_rec), lang=lang)

    def test_sparse_file_holes_and_skip_nuls(self):
        hole = 4 * 1024 * 1024
        # Sparse file with 4 MiB hole between '\n'-terminated lines.
        with open('sparse_nl', 'wb') as f:
            f.write(b'head\n')
            f.seek(hole)
            f.write(b'\ntail\n')
        msg = b'grep: sparse_nl: binary file matches\n'
        self.check(['tail', 'sparse_nl'], b'', 0, msg)
        self.check(['-I', 'tail', 'sparse_nl'], b'', 1)
        self.check(['-a', 'tail', 'sparse_nl'], b'tail\n')
        self.check(['-q', 'tail', 'sparse_nl'], b'', 0)
        self.check(['-c', 'tail', 'sparse_nl'], b'1\n')
        self.check(['-l', 'tail', 'sparse_nl'], b'sparse_nl\n')
        self.check(['-L', 'tail', 'sparse_nl'], b'', 0)

        # Sparse file with -z (NUL line endings): SEEK_DATA skips hole zeros
        # and must keep 1-based record numbers and byte offsets exact.
        with open('sparse_z', 'wb') as f:
            f.write(b'head\0')
            f.seek(hole)
            f.write(b'tail\0')
        # 5 bytes written ('head\0'), followed by (hole - 5) zero bytes =
        # (hole - 4) NUL terminators before 'tail', so 'tail' is line hole - 3.
        tail_lineno = hole - 3
        self.check(['-zFnb', 'tail', 'sparse_z'],
                   b'%d:%d:tail\0' % (tail_lineno, hole))
        self.check(['-zFc', 'tail', 'sparse_z'], b'1\n')
        self.check(['-zFnb', 'head', 'sparse_z'], b'1:0:head\0')

    def test_skip_nuls_record_boundaries_offsets_and_context(self):
        # 1 MiB sparse file (< CHUNK_FILE_MIN) exercises fillbuf SEEK_DATA:
        # byte offset (-b) and line number (-n) must stay exact.
        hole1 = 1024 * 1024
        with open('sparse_1m', 'wb') as f:
            f.write(b'head\0')
            f.seek(hole1)
            f.write(b'tail\0')
        self.check(['-zFnb', 'tail', 'sparse_1m'],
                   b'%d:%d:tail\0' % (hole1 - 3, hole1))

        # Pipe with 256 KiB of NULs (no SEEK_DATA, all_zeros loop): exact -nb.
        zpipe = b'head\0' + b'\0' * (256 * 1024) + b'tail\0'
        zoff = 5 + 256 * 1024
        self.check(['-zFnb', 'tail'],
                   b'%d:%d:tail\0' % (zoff - 3, zoff), pipe=zpipe)

        # Exact 96 KiB-multiple NUL run after a partial record ('abc') must
        # NOT concatenate 'abc' with 'def' across the NUL run.
        rs = 98304
        split_z = b'x' * (rs - 4) + b'\0abc' + b'\0' * (2 * rs) + b'def\0'
        Path('split_z').write_bytes(split_z)
        self.check(['-zF', 'abcdef', 'split_z'], b'', 1)
        self.check(['-zF', 'abc', 'split_z'], b'abc\0')
        def_off = rs + 2 * rs
        self.check(['-zFnb', 'def', 'split_z'],
                   b'%d:%d:def\0' % (1 + 2 * rs + 1, def_off))

        # Same split-record invariant in binary -Fc mode (nul_zapper = '\n').
        split_bin = (b'\0' + b'x' * (rs - 5) + b'\nabc'
                     + b'\0' * (2 * rs) + b'def\n')
        Path('split_bin').write_bytes(split_bin)
        self.check(['-Fc', 'abcdef', 'split_bin'], b'0\n', 1)
        self.check(['-Fc', 'abc', 'split_bin'], b'1\n')
        self.check(['-Fc', 'def', 'split_bin'], b'1\n')

        # -z context (-B, -A, -C0) must preserve empty NUL context records
        # and emit group separators across 192 KiB NUL runs.
        Path('ctx_zb').write_bytes(b'\0' * (2 * rs) + b'def\0')
        self.check(['-zF', '-B2', 'def', 'ctx_zb'], b'\0\0def\0')
        Path('ctx_za').write_bytes(
            b'x' * (rs - 4) + b'hit\0' + b'\0' * (2 * rs) + b'def\0')
        self.check(['-zF', '-A2', 'hit', 'ctx_za'],
                   b'x' * (rs - 4) + b'hit\0\0\0')
        Path('ctx_zc').write_bytes(
            b'hit1\0' + b'\0' * (2 * rs) + b'hit2\0')
        self.check(['-zF', '-C0', 'hit', 'ctx_zc'], b'hit1\0--\nhit2\0')

    def test_exact_page_readsize_and_chunk_min_boundaries(self):
        # Exact page, 64K, and 96K GOOD_READSIZE_MIN boundaries (with/without
        # trailing newline) plus defer_nulls (< 96 KiB) checks.
        for size in (1, 4095, 4096, 4097, 65535, 65536, 65537,
                     98303, 98304, 98305):
            for trailing_nl in (True, False):
                if size < 6:
                    payload = b'Z' if not trailing_nl else b'\n'
                    want_n = b'1:0:Z\n' if not trailing_nl else b''
                    rc = 0 if not trailing_nl else 1
                else:
                    body = (b'a' * (size - 4 - int(trailing_nl))
                            + b'\nHIT' + (b'\n' if trailing_nl else b''))
                    payload = body
                    want_n = b'2:%d:HIT\n' % (size - 3 - int(trailing_nl))
                    rc = 0
                fn = f'sz_{size}_{int(trailing_nl)}'
                Path(fn).write_bytes(payload)
                pat = 'Z' if size < 6 else 'HIT'
                self.check(['-Fnb', pat, fn], want_n, rc,
                           threads_list=(1, 4))

        # Small (< 96 KiB) defer_nulls path with match at line 101 and late NUL.
        dn_pre = make_clean_lines(100, 64)
        dn_clean = dn_pre + b'NEEDLE\n' + make_clean_lines(50, 64)
        Path('dn_clean').write_bytes(dn_clean)
        self.check(['-Fnb', 'NEEDLE', 'dn_clean'],
                   b'101:%d:NEEDLE\n' % len(dn_pre))
        self.check(['-FnC1', 'NEEDLE', 'dn_clean'],
                   b'100-' + b'.' * 63 + b'\n101:NEEDLE\n'
                   b'102-' + b'.' * 63 + b'\n')
        self.check(['-Fl', 'NEEDLE', 'dn_clean'], b'dn_clean\n')
        self.check(['-Fq', 'NEEDLE', 'dn_clean'], b'', 0)
        Path('dn_nul').write_bytes(dn_clean + b'\0late\n')
        self.check(['-Fn', 'NEEDLE', 'dn_nul'], b'', 0,
                   b'grep: dn_nul: binary file matches\n')
        self.check(['-FI', 'NEEDLE', 'dn_nul'], b'', 1)

        # Exact CHUNK_FILE_MIN boundaries: 2 MiB - 1, 2 MiB (exact page-aligned
        # without trailing '\n' testing guard-page sentinel write!), 2 MiB + 1.
        for size in (2097151, 2097152, 2097153):
            for trailing_nl in (False, True):
                end_tok = b'\nEND' + (b'\n' if trailing_nl else b'')
                top = b'TOP\n'
                mid_pad_lines = (size - len(top) - len(end_tok)) // 64
                mid_pad = make_clean_lines(mid_pad_lines, 64)
                rem = size - len(top) - len(mid_pad) - len(end_tok)
                fill = b'.' * rem
                data = top + mid_pad + fill + end_tok
                self.assertEqual(len(data), size)
                fn = f'cm_{size}_{int(trailing_nl)}'
                Path(fn).write_bytes(data)
                end_line = 1 + mid_pad_lines + 1 + 1
                end_off = size - len(end_tok) + 1
                self.check(['-Fnb', '-e', 'TOP', '-e', 'END', fn],
                           b'1:0:TOP\n%d:%d:END\n' % (end_line, end_off))
                self.check(['-Fc', 'END', fn], b'1\n')

    def test_large_17mib_serial_mmap_flush_and_walk_bin_scan(self):
        # 17 MiB file of matching lines exceeds grep_mmap_serial's 16 MiB
        # output buffer flush threshold and RETAINED_MMAP_MIN (16 MiB).
        nlines = 280000  # 280000 * 64 = 17.09 MiB
        row = b'H' + b'.' * 62 + b'\n'
        data = row * nlines
        Path('big17').write_bytes(data)
        self.check(['-Fc', 'H', 'big17'], b'%d\n' % nlines)
        self.check(['-F', 'H', 'big17'], data, to_file=True,
                   threads_list=(1, 4))

        # Late NUL past 16.5 MiB triggers grep_mmap_serial fallback after
        # filling the 16 MiB output buffer. Put it right after 270336 * 64
        # (= 176 * 96 KiB = 132 * 128 KiB), exact on 4K/16K/64K pages.
        nul17 = bytearray(data)
        pre_lines = 270336
        nul17[pre_lines * 64 + 10] = 0
        Path('big17_nul').write_bytes(bytes(nul17))
        self.check(['-Fc', 'H', 'big17_nul'], b'%d\n' % nlines)
        self.check(['-Fq', 'H', 'big17_nul'], b'', 0)
        self.check(['-F', 'H', 'big17_nul'], row * pre_lines, 0,
                   b'grep: big17_nul: binary file matches\n',
                   to_file=True, threads_list=(1, 4))
        self.check(['-FI', 'H', 'big17_nul'], row * pre_lines, 1,
                   to_file=True, threads_list=(1, 4))

        # 17 MiB binary file inside a directory triggers WALK_BIN_SCAN
        # (WALK_BIN_SCAN_MIN = 16 MiB) under -r -q.
        os.makedirs('wbdir')
        wb = bytearray(make_clean_lines(nlines, 64))
        wb[1024] = 0
        wb[-64:] = b'TAIL_NEEDLE'.ljust(63, b'.') + b'\n'
        Path('wbdir/bin17').write_bytes(bytes(wb))
        Path('wbdir/small').write_bytes(b'miss\n')
        self.check(['-rq', '-F', 'TAIL_NEEDLE', 'wbdir'], b'', 0)
        self.check(['-rq', '-F', 'NO_SUCH_TOK', 'wbdir'], b'', 1)
