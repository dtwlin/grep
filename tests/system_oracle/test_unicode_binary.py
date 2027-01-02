# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""UTF-8, multibyte locales, case-folding quirks, invalid UTF-8, and binary."""

import locale
import os
from pathlib import Path
import sys

from .harness import GrepTestCase
from .oracles import case_fold_group, libc_case_fold_table, make_clean_lines


class TestUnicodeBinary(GrepTestCase):
    def test_utf8_basics_and_emoji(self):
        # -b counts bytes, -w checks neighboring characters and -i must
        # print the original spelling. Do not silently fall back to C.
        lang = self.require_utf8()
        data = 'id\néID id_ id\nx id\nidé\n猫:id.\nID'.encode()
        self.check(['-Finbow', 'id'],
                   b'1:0:id\n2:12:id\n3:17:id\n5:29:id\n6:33:ID\n',
                   pipe=data, lang=lang)
        if self.have_pcre:
            self.check(['-Pnbo', '(?<=id=)[0-9]+'],
                       b'1:3:17\n2:11:13\n2:17:42\n3:23:2\n',
                       pipe='id=17\nαid=13 id=42\nid=2'.encode(), lang=lang)

        # 4-byte astral/emoji UTF-8 and invalid UTF-8 under -E/-G/-P.
        emj = '😀a🚀\n😀x🚀\n😀a-😀a\n😀a-😀b\n'.encode()
        emj_all = ('1:😀a🚀\n2:😀x🚀\n'
                   '3:😀a-😀a\n4:😀a-😀b\n').encode()
        self.check(['-Fn', '😀'], emj_all, pipe=emj, lang=lang)
        self.check(['-En', '^...$'], '1:😀a🚀\n2:😀x🚀\n'.encode(),
                   pipe=emj, lang=lang)
        self.check(['-Enbo', '[😀🚀]'],
                   '1:0:😀\n1:5:🚀\n2:10:😀\n2:15:🚀\n'.encode(),
                   pipe='😀a🚀\n😀x🚀\n'.encode(), lang=lang)
        self.check(['-En', '😀.*🚀'], '1:😀a🚀\n2:😀x🚀\n'.encode(),
                   pipe=emj, lang=lang)
        self.check(['-En', r'(😀.)-\1'], '3:😀a-😀a\n'.encode(),
                   pipe=emj, lang=lang)
        if self.have_pcre:
            self.check(['-Po', r'\p{So}+'], '😀\n🚀\n'.encode(),
                       pipe='😀a🚀\n'.encode(), lang=lang)
        inv = b'a\xffb\nfoo \xff bar\ncaf\xc3\xa9\n\xc3\n\xe2\x82\n'
        self.check(['-En', 'a.b|café'], '3:café\n'.encode(),
                   pipe=inv, lang=lang)
        self.check(['-En', 'foo|bar'], b'', 0,
                   b'grep: (standard input): binary file matches\n',
                   pipe=inv, lang=lang)
        self.check(['-aEn', 'foo|bar'], b'2:foo \xff bar\n',
                   pipe=inv, lang=lang)
        self.check(['-aGn', r'foo\|bar'], b'2:foo \xff bar\n',
                   pipe=inv, lang=lang)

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
        fold_cases = (('é', 'é\nÉ\n'), ('Ω', 'Ω\nω\n'),
                      ('ü', 'Ü\nü\n'))
        for pat, want in fold_cases:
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

    def test_multibyte_scripts_and_deep_quirk_edges(self):
        lang = self.require_utf8()
        # Cyrillic, Greek, and Latin-Extended case folding across -F/-E/-G.
        scripts = ('Д д Я я Α α Ω ω '
                   'À à Ç ç Ñ ñ Ö ö Ž ž\n').encode()
        pairs = (('д', 'Д\nд\n'), ('я', 'Я\nя\n'), ('α', 'Α\nα\n'),
                 ('ç', 'Ç\nç\n'), ('ñ', 'Ñ\nñ\n'), ('ž', 'Ž\nž\n'))
        for pat, want in pairs:
            for eng in ('-F', '-E', '-G'):
                self.check([eng, '-io', pat], want.encode(),
                           pipe=scripts, lang=lang)

        # Multiple quirks per line, >1 KiB line growing quirk_cap, no-EOL, -z.
        dotless = '\u0131'.encode()
        long_s = '\u017f'.encode()
        multi = dotless + b' ' + dotless + b' ' + long_s + b' ' + long_s
        self.check(['-Finbo', 'i'],
                   b'1:0:' + dotless + b'\n1:3:' + dotless + b'\n',
                   pipe=multi, lang=lang)
        self.check(['-Fi', '--color=always', 'i'],
                   b'\x1b[01;31m\x1b[K' + dotless + b'\x1b[m\x1b[K '
                   b'\x1b[01;31m\x1b[K' + dotless + b'\x1b[m\x1b[K '
                   + long_s + b' ' + long_s + b'\n',
                   pipe=multi + b'\n', lang=lang)
        long_q = b'a' * 1200 + dotless + b'b' * 1200 + long_s
        self.check(['-Finbo', 'i'], b'1:1200:' + dotless + b'\n',
                   pipe=long_q, lang=lang)
        self.check(['-Finbo', 's'], b'1:2402:' + long_s + b'\n',
                   pipe=long_q, lang=lang)
        self.check(['-zFinbo', 'i'], b'2:5:' + dotless + b'\0',
                   pipe=b'xxxx\0' + dotless + b'yy\0', lang=lang)
        w_quirk = (b'x' + dotless + b'x ' + dotless + b' '
                   + long_s + b'bar foo' + long_s + b' ' + long_s + b'\n')
        self.check(['-Fiwo', 'i'], dotless + b'\n', pipe=w_quirk, lang=lang)
        self.check(['-Fiwo', 's'], long_s + b'\n', pipe=w_quirk, lang=lang)

        # >3.3 MiB pipe with UTF-8 quirks across STDIN_ROUTE_SLICE.
        filler = make_clean_lines(18432, 64)
        q_pipe = (dotless + b'\n' + filler + long_s + b'\n'
                  + filler + dotless + b'\n')
        self.check(['-Fin', 'i'],
                   b'1:' + dotless + b'\n%d:' % (1 + 18432 + 1 + 18432 + 1)
                   + dotless + b'\n', pipe=q_pipe, lang=lang)
        self.check(['-Fin', 's'], b'%d:' % (1 + 18432 + 1) + long_s + b'\n',
                   pipe=q_pipe, lang=lang)

        # UTF-8 punctuation & symbols as non-word boundaries under -w.
        punct_in = ('—word— ·word· 。word。 😀word😀 _word_\n'
                    '—café— 😀café😀 xcaféx\n').encode()
        for eng in ('-F', '-E', '-G'):
            self.check([eng, '-wo', 'word'], b'word\n' * 4,
                       pipe=punct_in, lang=lang)
            self.check([eng, '-wo', 'café'], 'café\ncafé\n'.encode(),
                       pipe=punct_in, lang=lang)
        if self.have_pcre:
            self.check(['-Pwo', 'word'], b'word\n' * 4,
                       pipe=punct_in, lang=lang)
            self.check(['-Pwo', 'café'], 'café\ncafé\n'.encode(),
                       pipe=punct_in, lang=lang)

    def test_malformed_utf8_sequences_and_binary_precedence(self):
        lang = self.require_utf8()
        # Overlong, UTF-16 surrogate, >U+10FFFF, lone continuation, truncated.
        bad_seqs = [
            b'\xc0\xaf',
            b'\xe0\x80\xaf',
            b'\xed\xa0\x80',
            b'\xf4\x90\x80\x80',
            b'\x80',
            b'\xbf',
            b'\xc3',
            b'\xe2\x82',
            b'\xf0\x9f\x98',
        ]
        lines = [b'hit ' + seq for seq in bad_seqs]
        bad_data = b'\n'.join(lines) + b'\n'
        Path('mal_u8').write_bytes(bad_data)
        msg = b'grep: mal_u8: binary file matches\n'

        engines = ['-F', '-E', '-G'] + (['-P'] if self.have_pcre else [])
        for eng in engines:
            self.check([eng, 'hit', 'mal_u8'], b'', 0, msg, lang=lang)
            self.check([eng, '-a', 'hit', 'mal_u8'], bad_data, 0, lang=lang)
            self.check([eng, '-c', 'hit', 'mal_u8'],
                       b'%d\n' % len(bad_seqs), 0, lang=lang)
            self.check([eng, '-l', 'hit', 'mal_u8'], b'mal_u8\n', 0, lang=lang)
            self.check([eng, '-L', 'hit', 'mal_u8'], b'', 0, lang=lang)
            self.check([eng, '-q', 'hit', 'mal_u8'], b'', 0, lang=lang)

        # --binary-files last-option-wins precedence on NUL & pipe inputs.
        nul_data = b'hit\0tail\n'
        Path('nul_prec').write_bytes(nul_data)
        nmsg = b'grep: nul_prec: binary file matches\n'
        pmsg = b'grep: (standard input): binary file matches\n'
        self.check(['-I', '--binary-files=text', 'hit', 'nul_prec'],
                   nul_data)
        self.check(['-a', '--binary-files=without-match', 'hit', 'nul_prec'],
                   b'', 1)
        self.check(['-I', '--binary-files=binary', 'hit', 'nul_prec'],
                   b'', 0, nmsg)
        self.check(['-I', '--binary-files=text', 'hit'], nul_data,
                   pipe=nul_data)
        self.check(['-a', '--binary-files=binary', 'hit'], b'', 0, pmsg,
                   pipe=nul_data)
        self.check(['-U', 'hit'], b'hit\n', pipe=b'hit\n')

    def test_titlecase_infloop_guards_and_pattern_encoding(self):
        lang = self.require_utf8()
        # Unicode titlecase folding (U+01C4/01C5/01C6) when supported by libc.
        tchars = ('\u01c4', '\u01c5', '\u01c6')
        ttbl = libc_case_fold_table(lang, tchars)
        if ttbl is not None and 0x01c4 in ttbl['\u01c5']:
            tin = '\n'.join(tchars).encode() + b'\n'
            for eng in ('-F', '-E', '-G'):
                self.check([eng, '-i', '\u01c6'], tin, pipe=tin, lang=lang)

        # Infloop guards: empty/non-word -Fw and -o '.' on invalid UTF-8.
        self.check(['-Fwo', ''], b'', 1, pipe=b'a\nb\n')
        self.check(['-Fwo', ''], b'', 0, pipe=b'a\n\nb\n')
        self.check(['-Fwo', '-'], b'-\n-\n-\n', pipe=b'a-b\n---\n')
        inv = b'\xff\xfe\xc3\xe2\x82a\n'
        self.check(['-aEo', '.'], b'a\n', pipe=inv, lang=lang)
        if self.have_pcre:
            self.check(['-aPo', '.'], b'a\n', pipe=inv, lang=lang)

        # Invalid UTF-8 byte in -F pattern forces -F -> -G fallback cleanly.
        Path('inv_pat').write_bytes(b'\xff\n')
        self.check(['-aF', '-f', 'inv_pat'], b'x\xffy\n',
                   pipe=b'x\xffy\nplain\n', lang=lang)
        Path('lead_c3').write_bytes(b'\xc3\n')
        self.check(['-aF', '-f', 'lead_c3'], 'café\n'.encode(),
                   pipe='café\nplain\n'.encode(), lang=lang)

        # -Fiwxo and -Fiwx --color=always with UTF-8 quirk char 'i' match
        # upstream GNU grep's -G fallback framing verbatim.
        dotless = '\u0131'.encode()
        self.check(['-Fiwxo', 'i'], dotless + b'\n\n',
                   pipe=dotless + b'\nx' + dotless + b'\n', lang=lang)
        self.check(['-Fiwx', '--color=always', 'i'],
                   b'\x1b[01;31m\x1b[K' + dotless + b'\n\x1b[m\x1b[K',
                   pipe=dotless + b'\nx' + dotless + b'\n', lang=lang)

        # -w across multiple files must not read across file buffer ends.
        Path('wm1').write_bytes(b'word')
        Path('wm2').write_bytes(b'word')
        self.check(['-Fw', 'word', 'wm1', 'wm2'], b'wm1:word\nwm2:word\n')
        self.check(['-Fw', 'word', 'wm1', 'wm2'], b'wm1:word\nwm2:word\n',
                   lang=lang)
