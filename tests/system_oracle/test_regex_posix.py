# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""POSIX BRE (-G) and ERE (-E) regex engines, prefilters, and semantics."""

from pathlib import Path

from .harness import GrepTestCase
from .oracles import build_chunked_file, make_clean_lines, regex_nbo


class TestRegexPosix(GrepTestCase):
    def test_engines_and_prefilter_basics(self):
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

    def test_alternations_mixed_and_escaped(self):
        # Mixed Pass-1 exact literal and Pass-2 regex branches in -E and -G.
        mixed = b'exact_a\nfoo123\nbar_x\nmiss\nexact_b foo99\n'
        m_ere = r'exact_a|foo[0-9]+|exact_b|bar_[a-z]'
        m_bre = r'exact_a\|foo[0-9]\+\|exact_b\|bar_[a-z]'
        m_nbo = (b'1:0:exact_a\n2:8:foo123\n3:15:bar_x\n'
                 b'5:26:exact_b\n5:34:foo99\n')
        m_n = b'1:exact_a\n2:foo123\n3:bar_x\n5:exact_b foo99\n'
        for eng, pat in (('-E', m_ere), ('-G', m_bre)):
            self.check([eng, '-nbo', pat], m_nbo, pipe=mixed)
            self.check([eng, '-n', pat], m_n, pipe=mixed)
            self.check([eng, '-v', pat], b'miss\n', pipe=mixed)
            self.check([eng, '-c', pat], b'4\n', pipe=mixed)
            self.check([eng, '-x', pat], b'exact_a\nfoo123\nbar_x\n',
                       pipe=mixed)
            self.check([eng, '-w', pat], b'exact_a\nfoo123\nbar_x\n',
                       pipe=b'xexact_a\nexact_a\nfoo123x\nfoo123\n'
                            b'bar_x\nbar_xy\n')
            self.check([eng, '-i', pat], b'EXACT_A\nFOO7\nBAR_Z\n',
                       pipe=b'EXACT_A\nFOO7\nBAR_Z\nmiss\n')

        # Escaped metacharacters inside alternation branches.
        esc_lines = [b'a.b', b'a*b', b'a+b', b'a?b', b'a^b', b'a$b',
                     b'a[b', b'a\\b', b'a|b', b'(a)', b'a{2}']
        esc_data = b'\n'.join(esc_lines + [b'axb']) + b'\n'
        esc_exp = bytearray()
        off = 0
        for idx, line in enumerate(esc_lines, 1):
            esc_exp += b'%d:%d:%s\n' % (idx, off, line)
            off += len(line) + 1
        esc_ere = (r'a\.b|a\*b|a\+b|a\?b|a\^b|a\$b|'
                   r'a\[b|a\\b|a\|b|\(a\)|a\{2\}')
        esc_bre = (r'a\.b\|a\*b\|a+b\|a?b\|a\^b\|a\$b\|'
                   r'a\[b\|a\\b\|a|b\|(a)\|a{2}')
        self.check(['-Enbo', esc_ere], bytes(esc_exp), pipe=esc_data)
        self.check(['-Gnbo', esc_bre], bytes(esc_exp), pipe=esc_data)

        # Brackets containing '|', ']', '^', and POSIX classes in alternations.
        brk = b'x|y\nx]y\nx^y\nx5y\nfoo\nbar\nxzy\n'
        for ere, bre, want in (
            (r'x[|]y|foo', r'x[|]y\|foo', b'x|y\nfoo\n'),
            (r'x[]|]y|foo', r'x[]|]y\|foo', b'x|y\nx]y\nfoo\n'),
            (r'x[^]|z]y|foo', r'x[^]|z]y\|foo', b'x^y\nx5y\nfoo\n'),
            (r'x[[:digit:]|]y|bar', r'x[[:digit:]|]y\|bar',
             b'x|y\nx5y\nbar\n'),
        ):
            self.check(['-E', ere], want, pipe=brk)
            self.check(['-G', bre], want, pipe=brk)

    def test_alternations_optional_and_empty_branches(self):
        # 0-min quantifiers must not be misread as mandatory branch literals.
        opt = (b'fo\nfoo\nfooo\nba\nbar\nqu\nqux\ncd\nabcd\n'
               b'ab\na.b\na+b\na0b\nacb\n')
        for ere, bre, want in (
            (r'fooo?|zzz', r'fooo\?\|zzz', b'foo\nfooo\n'),
            (r'bar*|zzz', r'bar*\|zzz', b'ba\nbar\n'),
            (r'qux{0,2}|zzz', r'qux\{0,2\}\|zzz', b'qu\nqux\n'),
            (r'(ab){0}cd|zzz', r'\(ab\)\{0\}cd\|zzz', b'cd\nabcd\n'),
            (r'a\.?b|zzz', r'a\.\?b\|zzz', b'abcd\nab\na.b\n'),
            (r'a\+*b|zzz', r'a+*b\|zzz', b'abcd\nab\na+b\n'),
            (r'([a-z]+)?cd|zzz', r'\([a-z]\+\)\?cd\|zzz', b'cd\nabcd\n'),
            (r'a[0-9]*b|zzz', r'a[0-9]*b\|zzz', b'abcd\nab\na0b\n'),
        ):
            self.check(['-E', ere], want, pipe=opt)
            self.check(['-G', bre], want, pipe=opt)
        self.check(['-Ei', r'FOO|bar*'], b'foo\nBA\nBARR\n',
                   pipe=b'foo\nBA\nBARR\nmiss\n')

        # Leading, trailing, and double empty branches.
        emp = b'foo\nbar\n\n'
        for ere, bre in (('|foo', r'\|foo'), ('foo|', r'foo\|'),
                         ('foo||bar', r'foo\|\|bar')):
            self.check(['-Ec', ere], b'3\n', pipe=emp)
            self.check(['-Gc', bre], b'3\n', pipe=emp)
        self.check(['-Eo', 'foo|'], b'foo\n', pipe=emp)
        self.check(['-Eo', '|foo'], b'foo\n', pipe=emp)
        self.check(['-Go', r'foo\|'], b'foo\n', pipe=emp)

    def test_alternations_wide_utf8_and_nul(self):
        # Wide non-literal alternation (120 branches) on >2.2 MiB chunked file.
        w_ere = '|'.join(f'r{i:03d}[0-9]+' for i in range(120))
        w_bre = r'\|'.join(f'r{i:03d}[0-9]\\+' for i in range(120))
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('head', b'r000x r0007\n'),
            (None, filler),
            ('ctx_m1', b'ctx_m1\n'),
            ('mid', b'r059_ r05942\n'),
            ('ctx_m2', b'ctx_m2\n'),
            (None, filler),
            ('tail', b'r119 r11988\n'),
        ])
        Path('big_alt').write_bytes(doc.data)
        mid_l, mid_o = doc.marks['mid']
        tail_l, tail_o = doc.marks['tail']
        w_nbo = (b'1:6:r0007\n'
                 b'%d:%d:r05942\n' % (mid_l, mid_o + 6)
                 + b'%d:%d:r11988\n' % (tail_l, tail_o + 5))
        self.check(['-Enbo', w_ere, 'big_alt'], w_nbo)
        self.check(['-Gnbo', w_bre, 'big_alt'], w_nbo)
        self.check(['-Eni', w_ere], b'1:R0007\n2:R1198\n',
                   pipe=b'R0007\nR1198\nr059x\n')
        self.check(['-Env', '-c', w_ere, 'big_alt'],
                   b'%d\n' % (doc.total_lines - 3))
        w_ctx = (b'1:r000x r0007\n2-' + b'.' * 63 + b'\n--\n'
                 b'%d-ctx_m1\n%d:r059_ r05942\n%d-ctx_m2\n--\n'
                 % (mid_l - 1, mid_l, mid_l + 1)
                 + b'%d-' % (tail_l - 1) + b'.' * 63 + b'\n'
                 + b'%d:r119 r11988\n' % tail_l)
        self.check(['-EnC1', w_ere, 'big_alt'], w_ctx)

        # Multi-byte UTF-8 alternations (small + >2.2 MiB chunked).
        lang = self.require_utf8()
        u8_ere = 'αβγ|日本語|café[0-9]+|résumé'
        u8_bre = r'αβγ\|日本語\|café[0-9]\+\|résumé'
        u8_in = ('αβγ\n日本語\ncafé42\n'
                 'ΑΒΓ\nCAFÉ7\nRÉSUMÉ\nmiss\n').encode()
        u8_exact = '1:αβγ\n2:日本語\n3:café42\n'.encode()
        self.check(['-En', u8_ere], u8_exact, pipe=u8_in, lang=lang)
        self.check(['-Gn', u8_bre], u8_exact, pipe=u8_in, lang=lang)
        self.check(['-Eni', u8_ere],
                   u8_exact + '4:ΑΒΓ\n5:CAFÉ7\n6:RÉSUMÉ\n'.encode(),
                   pipe=u8_in, lang=lang)
        self.check(['-Enwo', u8_ere], '1:αβγ\n1:café42\n'.encode(),
                   pipe='xαβγ αβγ café42 café42x\n'.encode(), lang=lang)
        self.check(['-Enx', u8_ere], u8_exact, pipe=u8_in, lang=lang)
        u8_doc = build_chunked_file([
            ('head', 'αβγ\n'.encode()),
            (None, filler),
            ('mid', 'café99\n'.encode()),
            (None, filler),
            ('tail', '日本語\n'.encode()),
        ])
        Path('big_u8_alt').write_bytes(u8_doc.data)
        self.check(['-En', u8_ere, 'big_u8_alt'],
                   ('1:αβγ\n%d:café99\n%d:日本語\n'
                    % (u8_doc.marks['mid'][0], u8_doc.marks['tail'][0]))
                   .encode(), lang=lang)

        # -z NUL-delimited records with embedded newlines.
        zdata = b'alpha\nbeta\0gamma\ndelta\0miss\nline\0'
        self.check(['-zE', 'alpha.beta|gamma.delta'],
                   b'alpha\nbeta\0gamma\ndelta\0', pipe=zdata)
        self.check(['-zE', '^alpha.*beta$'], b'alpha\nbeta\0', pipe=zdata)
        self.check(['-zG', r'alpha.beta\|gamma.delta'],
                   b'alpha\nbeta\0gamma\ndelta\0', pipe=zdata)
        self.check(['-zEo', 'beta|gamma'], b'beta\0gamma\0', pipe=zdata)

    def test_secondary_must_dual_literal(self):
        # Secondary-must (must2) dual-literal prefilter cases.
        m2 = (b'alpha middle beta\nbeta middle alpha\nalpha only\n'
              b'beta only\nalphabeta\nalpha beta alpha beta\n')
        for eng in ('-E', '-G'):
            self.check([eng, '-n', 'alpha.*beta'],
                       b'1:alpha middle beta\n5:alphabeta\n'
                       b'6:alpha beta alpha beta\n', pipe=m2)
            self.check([eng, '-o', 'alpha.*beta'],
                       b'alpha middle beta\nalphabeta\n'
                       b'alpha beta alpha beta\n', pipe=m2)
            self.check([eng, '-v', 'alpha.*beta'],
                       b'beta middle alpha\nalpha only\nbeta only\n', pipe=m2)
        self.check(['-Ei', 'alpha.*beta'], b'ALPHA_BETA\n',
                   pipe=b'ALPHA_BETA\nBETA_ALPHA\n')
        self.check(['-Ew', 'alpha.*beta'], b'alpha beta\n',
                   pipe=b'xalpha beta\nalpha betax\nalpha beta\n')
        self.check(['-Ex', 'alpha.*beta'], b'alpha beta\n',
                   pipe=b'xalpha beta\nalpha beta\n')
        self.check(['-E', 'abab.*baba'], b'ababbaba\nababxbaba\n',
                   pipe=b'ababa\nababbaba\nababxbaba\nbabaabab\n')
        self.check(['-E', 'alpha[0-9]+beta.*gamma'], b'alpha42beta__gamma\n',
                   pipe=b'alpha42beta__gamma\nalpha_beta__gamma\n'
                        b'gamma alpha42beta\n')
        self.check(['-E', 'alpha[^x]*beta'], b'alpha123beta\n',
                   pipe=b'alpha123beta\nalpha1x2beta\n')

        # Chunked (>2.2 MiB) must2 with near-misses in every chunk.
        near = b'beta middle alpha\nalpha only\nbeta only\n'
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('h1', b'alpha_1_beta\n'),
            (None, near + filler),
            ('h2', b'alpha_2_beta\n'),
            (None, near + filler),
            ('h3', b'alpha_3_beta\n'),
        ])
        Path('big_m2').write_bytes(doc.data)
        self.check(['-En', 'alpha.*beta', 'big_m2'],
                   b'1:alpha_1_beta\n%d:alpha_2_beta\n%d:alpha_3_beta\n'
                   % (doc.marks['h2'][0], doc.marks['h3'][0]))

        # UTF-8 must2 with -i.
        lang = self.require_utf8()
        u8_m2 = 'αβ..γδ\nγδ..αβ\nΑΒ..ΓΔ\n'.encode()
        self.check(['-Ei', 'αβ.*γδ'], 'αβ..γδ\nΑΒ..ΓΔ\n'.encode(),
                   pipe=u8_m2, lang=lang)

    def test_posix_longest_vs_pcre2_first_and_quantifiers(self):
        # POSIX leftmost-longest (-E/-G) vs PCRE2 leftmost-first (-P).
        for data, ere, bre, posix_out, pcre_out in (
            (b'ab\n', 'a|ab', r'a\|ab', b'ab\n', b'a\n'),
            (b'foobar\n', 'foo|foobar', r'foo\|foobar',
             b'foobar\n', b'foo\n'),
            (b'abbc\n', '(ab|a)(b|bc)', r'\(ab\|a\)\(b\|bc\)',
             b'abbc\n', b'abb\n'),
        ):
            self.check(['-Eo', ere], posix_out, pipe=data)
            self.check(['-Go', bre], posix_out, pipe=data)
            if self.have_pcre:
                self.check(['-Po', ere], pcre_out, pipe=data)

        # Zero-repetition, nested-empty, and high-bound quantifiers.
        self.check(['-Eo', 'a{0}b'], b'b\nb\nb\n', pipe=b'b\nab\naab\n')
        self.check(['-Go', r'a\{0\}b'], b'b\nb\nb\n', pipe=b'b\nab\naab\n')
        self.check(['-Eo', '(foo){0}bar'], b'bar\nbar\n',
                   pipe=b'bar\nfoobar\n')
        self.check(['-Go', r'\(foo\)\{0\}bar'], b'bar\nbar\n',
                   pipe=b'bar\nfoobar\n')
        self.check(['-Eo', 'a{0,0}b'], b'b\nb\n', pipe=b'b\nab\n')
        self.check(['-Go', r'a\{0,0\}b'], b'b\nb\n', pipe=b'b\nab\n')
        for pat in ('(a*)*b', '(a?)*b', '(|a)+b'):
            self.check(['-En', pat], b'1:b\n2:ab\n3:aaab\n',
                       pipe=b'b\nab\naaab\nc\n')
        a200 = b'a' * 200
        a_in = b'a' * 199 + b'\n' + a200 + b'\n' + a200 + b'a\n'
        self.check(['-Eno', 'a{200}'], b'2:' + a200 + b'\n3:' + a200 + b'\n',
                   pipe=a_in)
        self.check(['-Gno', r'a\{200\}'], b'2:' + a200 + b'\n3:' + a200 + b'\n',
                   pipe=a_in)
        ab50 = b'ab' * 50
        ab_in = b'ab' * 49 + b'\n' + ab50 + b'\n'
        self.check(['-En', '(ab){50}'], b'2:' + ab50 + b'\n', pipe=ab_in)
        self.check(['-Gn', r'\(ab\)\{50\}'], b'2:' + ab50 + b'\n', pipe=ab_in)

    def test_posix_classes_brackets_and_gnu_escapes(self):
        # All 12 POSIX character classes across every non-NUL/non-LF ASCII byte.
        ascii_bytes = [c for c in range(1, 128) if c != 10]
        probe = bytes(ascii_bytes) + b'\n'
        classes = {
            'alnum': lambda c: chr(c).isalnum(),
            'alpha': lambda c: chr(c).isalpha(),
            'blank': lambda c: c in (0x09, 0x20),
            'cntrl': lambda c: c < 0x20 or c == 0x7f,
            'digit': lambda c: 0x30 <= c <= 0x39,
            'graph': lambda c: 0x21 <= c <= 0x7e,
            'lower': lambda c: 0x61 <= c <= 0x7a,
            'print': lambda c: 0x20 <= c <= 0x7e,
            'punct': lambda c: 0x21 <= c <= 0x7e and not chr(c).isalnum(),
            'space': lambda c: c in (0x09, 0x0b, 0x0c, 0x0d, 0x20),
            'upper': lambda c: 0x41 <= c <= 0x5a,
            'xdigit': lambda c: chr(c) in '0123456789abcdefABCDEF',
        }
        for cls, pred in classes.items():
            pos = b''.join(bytes([c, 10]) for c in ascii_bytes if pred(c))
            neg = b''.join(bytes([c, 10]) for c in ascii_bytes if not pred(c))
            self.check(['-Eo', f'[[:{cls}:]]'], pos, pipe=probe)
            self.check(['-Eo', f'[^[:{cls}:]]'], neg, pipe=probe)

        # Bracket corner syntax (leading ']', '-', literal '\', literal '^').
        bsyn = b']a-[\\^z\n'
        for pat, want in (
            ('[]a]', b']\na\n'),
            ('[^]a]', b'-\n[\n\\\n^\nz\n'),
            ('[-a]', b'a\n-\n'),
            ('[a-]', b'a\n-\n'),
            (r'[\]', b'\\\n'),
            ('[^^]', b']\na\n-\n[\n\\\nz\n'),
        ):
            self.check(['-Eo', pat], want, pipe=bsyn)
            self.check(['-Go', pat], want, pipe=bsyn)

        # GNU word, buffer, and whitespace escapes in C and UTF-8.
        gdata = b'foo bar_1 baz-2\n123\t\r!\n'
        self.check(['-Eo', r'\b[a-z]+\b'], b'foo\nbaz\n', pipe=gdata)
        self.check(['-Eo', r'\<foo\>'], b'foo\n', pipe=gdata)
        self.check(['-Eo', r'\Bbar\B'], b'bar\n',
                   pipe=b'xbarx bar xbar barx\n')
        for ere, bre, want in (
            (r'\w+', r'\w\+', b'foo\nbar_1\nbaz\n2\n123\n'),
            (r'\W+', r'\W\+', b' \n \n-\n\t\r!\n'),
            (r'\s+', r'\s\+', b' \n \n\t\r\n'),
            (r'\S+', r'\S\+', b'foo\nbar_1\nbaz-2\n123\n!\n'),
        ):
            self.check(['-Eo', ere], want, pipe=gdata)
            self.check(['-Go', bre], want, pipe=gdata)
        zbuf = b'aa\nbb\0cc\ndd\0'
        self.check(['-zE', r'\`aa'], b'aa\nbb\0', pipe=zbuf)
        self.check(['-zE', r'\`bb'], b'', 1, pipe=zbuf)
        self.check(['-zE', r"bb\'"], b'aa\nbb\0', pipe=zbuf)
        self.check(['-zE', r"aa\'"], b'', 1, pipe=zbuf)
        lang = self.require_utf8()
        self.check(['-Eo', r'\w+'], 'café\nαβ\n123\n'.encode(),
                   pipe='café αβ 123!\n'.encode(), lang=lang)

    def test_matcher_reductions_and_literal_promotion(self):
        # Matcher reductions (-F <-> -G/-E), literal promotion, UTF-8 -i.
        lang = self.require_utf8()
        w_in = 'word xword wordx αβ xαβ café caféx\n'.encode()
        for eng in ('-F', '-E', '-G'):
            self.check([eng, '-wo', 'word'], b'word\n', pipe=w_in, lang=lang)
            self.check([eng, '-wo', '-e', 'word', '-e', 'αβ', '-e', 'café'],
                       'word\nαβ\ncafé\n'.encode(), pipe=w_in, lang=lang)
            self.check([eng, '-e', 'word', '-e', ''], w_in, pipe=w_in)
            self.check([eng, '--color=always', '-w', 'word'],
                       b'\x1b[01;31m\x1b[Kword\x1b[m\x1b[K xword wordx '
                       + 'αβ xαβ café caféx\n'.encode(),
                       pipe=w_in, lang=lang)
        self.check(['-Ew', 'a)'], b'a)\n', pipe=b'a)\nxa)\n')
        fold_in = 'café\nCAFÉ\nΩmega\nωmega\nstraße\nSTRASSE\n'.encode()
        doc = build_chunked_file([
            ('head', fold_in),
            (None, make_clean_lines(36864, 64)),
            ('tail', fold_in),
        ])
        Path('big_fold').write_bytes(doc.data)
        tail_l = doc.marks['tail'][0] - 1
        for eng in ('-F', '-E', '-G'):
            self.check([eng, '-in', 'café', 'big_fold'],
                       ('1:café\n2:CAFÉ\n%d:café\n%d:CAFÉ\n'
                        % (tail_l + 1, tail_l + 2)).encode(), lang=lang)
            self.check([eng, '-in', 'ωmega', 'big_fold'],
                       ('3:Ωmega\n4:ωmega\n%d:Ωmega\n%d:ωmega\n'
                        % (tail_l + 3, tail_l + 4)).encode(), lang=lang)
            self.check([eng, '-in', 'straße', 'big_fold'],
                       ('5:straße\n%d:straße\n' % (tail_l + 5)).encode(),
                       lang=lang)

    def test_cox_dfa_precedence_bre_rules_and_pattern_files(self):
        # Linear-time DFA on NFA-exponential patterns (Cox benchmark).
        cox_ere = 'a?' * 25 + 'a' * 25
        cox_bre = r'a\?' * 25 + 'a' * 25
        a25 = b'a' * 25 + b'\n'
        cox_in = b'a' * 24 + b'\n' + a25
        self.check(['-E', cox_ere], a25, pipe=cox_in)
        self.check(['-G', cox_bre], a25, pipe=cox_in)
        self.check(['-E', '((a+)+)+b'], b'', 1, pipe=b'a' * 30 + b'c\n')
        self.check(['-E', '((a+)+)+b'], b'a' * 30 + b'b\n',
                   pipe=b'a' * 30 + b'b\n')

        # -x and -w operator-precedence wrapping around alternations/anchors.
        alt_in = b'foo\nbar\nfoox\nxbar\nfoo x\nx bar\n'
        for eng, pat in (('-E', 'foo|bar'), ('-G', r'foo\|bar')):
            self.check([eng, '-x', pat], b'foo\nbar\n', pipe=alt_in)
            self.check([eng, '-w', pat], b'foo\nbar\nfoo x\nx bar\n',
                       pipe=alt_in)
        self.check(['-Ew', '^foo|bar$'], b'foo\nbar\nfoo x\nx bar\n',
                   pipe=alt_in)
        if self.have_pcre:
            self.check(['-Px', 'foo|bar'], b'foo\nbar\n', pipe=alt_in)
            self.check(['-Pw', 'foo|bar'], b'foo\nbar\nfoo x\nx bar\n',
                       pipe=alt_in)

        # BRE positional literal rules for '^', '$', and '*'.
        self.check(['-G', 'a^b'], b'a^b\n', pipe=b'a^b\nab\n')
        self.check(['-G', 'a$b'], b'a$b\n', pipe=b'a$b\nab\n')
        self.check(['-G', '*a'], b'*a\nx*a\n', pipe=b'*a\nx*a\na\n')
        self.check(['-G', '^*a'], b'*a\n', pipe=b'*a\nx*a\n')
        self.check(['-G', r'\(*a\)'], b'*a\nx*a\n', pipe=b'*a\nx*a\na\n')
        self.check(['-G', r'foo\|*bar'], b'foo\n*bar\n',
                   pipe=b'foo\n*bar\nbar\n')

        # -f pattern files: 60 mixed regex+backref patterns, empty, blank line.
        pats = [f'pat_{i:02d}[0-9]+' for i in range(58)]
        pats += [r'([a-z]{2})=\1', r'alpha.*omega']
        Path('mix.pat').write_text('\n'.join(pats) + '\n')
        Path('empty.pat').write_bytes(b'')
        Path('blank.pat').write_bytes(b'\n')
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('p0', b'pat_007\n'),
            (None, filler),
            ('br', b'zz=zz\n'),
            (None, filler),
            ('m2', b'alpha---omega\n'),
            ('p57', b'pat_579\n'),
        ])
        Path('big_f').write_bytes(doc.data)
        self.check(['-En', '-f', 'mix.pat', 'big_f'],
                   b'1:pat_007\n%d:zz=zz\n%d:alpha---omega\n%d:pat_579\n'
                   % (doc.marks['br'][0], doc.marks['m2'][0],
                      doc.marks['p57'][0]))
        self.check(['-E', '-f', 'empty.pat'], b'', 1, pipe=b'abc\n')
        self.check(['-Ev', '-f', 'empty.pat'], b'abc\n', pipe=b'abc\n')
        self.check(['-E', '-f', 'blank.pat'], b'abc\ndef\n', pipe=b'abc\ndef\n')

    def test_bre_ere_duality_anchors_and_invalid_syntax(self):
        # Exact BRE vs ERE syntax duality on +, ?, |, (, ), and {1,2}.
        duality_in = b'a+b\naab\na?b\nb\na|b\na\n(a)\na{1,2}\n'
        for pat, ere_want, bre_want in (
            ('a+b', b'aab\n', b'a+b\n'),
            ('a?b', b'a+b\naab\na?b\nb\na|b\n', b'a?b\n'),
            ('a|b', b'a+b\naab\na?b\nb\na|b\na\n(a)\na{1,2}\n', b'a|b\n'),
            ('(a)', b'a+b\naab\na?b\na|b\na\n(a)\na{1,2}\n', b'(a)\n'),
            ('a{1,2}', b'a+b\naab\na?b\na|b\na\n(a)\na{1,2}\n', b'a{1,2}\n'),
        ):
            self.check(['-E', pat], ere_want, pipe=duality_in)
            self.check(['-G', pat], bre_want, pipe=duality_in)

        # Anchored alternations and anchors inside groups.
        anc_in = b'foo\nfoo x\nx foo\nbar\nx bar\nbar x\n'
        self.check(['-E', '^foo|bar$'], b'foo\nfoo x\nbar\nx bar\n',
                   pipe=anc_in)
        self.check(['-E', '(^foo|bar$)'], b'foo\nfoo x\nbar\nx bar\n',
                   pipe=anc_in)
        self.check(['-E', '^(foo|bar)$'], b'foo\nbar\n', pipe=anc_in)
        self.check(['-E', '^foo$|^bar$'], b'foo\nbar\n', pipe=anc_in)
        self.check(['-G', r'^foo\|bar$'], b'foo\nfoo x\nbar\nx bar\n',
                   pipe=anc_in)
        self.check(['-G', r'^\(foo\|bar\)$'], b'foo\nbar\n', pipe=anc_in)

        # Invalid regex syntax diagnostics (exit 2).
        Path('inv.txt').write_bytes(b'abc\n')
        for args in (
            ['-E', '[z-a]', 'inv.txt'],
            ['-G', '[z-a]', 'inv.txt'],
            ['-E', 'a{5,2}', 'inv.txt'],
            ['-G', r'a\{5,2\}', 'inv.txt'],
            ['-E', 'a{99999}', 'inv.txt'],
            ['-E', r'\9', 'inv.txt'],
            ['-G', r'\9', 'inv.txt'],
            ['-E', 'abc\\', 'inv.txt'],
            ['-G', 'abc\\', 'inv.txt'],
        ):
            self.check(args, b'', 2, threads_list=(1,), stderr_substr=b'grep:')

    def test_dfa_state_heavy_multiline_e_and_mixed_ef(self):
        # High-state-count DFA patterns on small and >2.2 MiB chunked input.
        filler = make_clean_lines(18432, 64)
        hit_line = b'zzzza' + b'0123456789abcde' + b'bzzzz\n'
        miss_line = b'zzzza' + b'0123456789abcd' + b'bzzzz\n'
        doc = build_chunked_file([
            ('h1', hit_line),
            (None, miss_line + filler),
            ('h2', hit_line),
            (None, filler),
        ])
        Path('dfa_heavy').write_bytes(doc.data)
        h2_l = doc.marks['h2'][0]
        for eng, pat in (('-E', '.*a.{15}b'), ('-G', r'.*a.\{15\}b')):
            self.check([eng, '-n', pat, 'dfa_heavy'],
                       b'1:%s%d:%s' % (hit_line, h2_l, hit_line))
        if self.have_pcre:
            self.check(['-Pn', '.*a.{15}b', 'dfa_heavy'],
                       b'1:%s%d:%s' % (hit_line, h2_l, hit_line))
        self.check(['-E', '((a|b)*c(d|e)+){2,4}'], b'acdbced\n',
                   pipe=b'acdbced\nacd\n')
        self.check(['-E', '^(ab|aba)*c$'], b'ababac\nabababc\n',
                   pipe=b'ababac\nabababc\nabbaac\n')

        # Embedded '\n' inside -e creates multiple patterns for -F/-G/-E,
        # while -P rejects multiple patterns with exit 2.
        ml_in = b'foo\nbar\nbaz\n'
        for eng in ('-F', '-G', '-E'):
            self.check([eng, '-e', 'foo\nbar'], b'foo\nbar\n', pipe=ml_in)
        if self.have_pcre:
            self.check(['-P', '-e', 'foo\nbar'], b'', 2, pipe=ml_in,
                       threads_list=(1,), stderr_substr=b'single pattern')

        # Mixed -e, -f file, and -f - (stdin patterns) combined.
        Path('p1.pat').write_bytes(b'alpha[0-9]+\n')
        Path('p2.pat').write_bytes(b'beta_[a-z]+\n')
        Path('tgt').write_bytes(b'alpha7\nbeta_z\ngamma9\ndelta\nmiss\n')
        self.check(['-En', '-e', 'gamma[0-9]', '-f', 'p1.pat', '-f', 'p2.pat',
                    '-f', '-', 'tgt'],
                   b'1:alpha7\n2:beta_z\n3:gamma9\n4:delta\n', pipe=b'delta\n')

    def test_pattern_dedup_stray_escapes_anchors_and_high_ranges(self):
        # pattern_file_name must report exact original file:line after dedup.
        Path('d1.pat').write_bytes(b'p1\np2\np3\n')
        Path('d2.pat').write_bytes(b'p1\np2\np4\np3\n[bad\n')
        Path('d3.pat').write_bytes(b'p1\np2\n')
        Path('target').write_bytes(b'p1\np4\n')
        self.check(['-E', '-f', 'd1.pat', '-f', 'd2.pat', '-f', 'd3.pat',
                    'target'], b'', 2, threads_list=(1,),
                   stderr_substr=b'd2.pat:5:')

        # 2000-pattern -f with 50% duplicates exercises pattern hash growth.
        big_pats = [f'h_{i % 1000:04d}' for i in range(2000)]
        Path('dup2k.pat').write_text('\n'.join(big_pats) + '\n')
        self.check(['-Fn', '-f', 'dup2k.pat'], b'1:h_0000\n3:h_0999\n',
                   pipe=b'h_0000\nmiss\nh_0999\n')

        # Stray backslash warning in -E/-G, literal in -F, and unmatched '\)'.
        for eng in ('-E', '-G'):
            self.check([eng, r'\a'], b'a\n', 0,
                       b'grep: warning: stray \\ before a\n',
                       pipe=b'a\nb\n', threads_list=(1, 4))
        self.check(['-F', r'\a'], b'\\a\n', pipe=b'a\n\\a\n')
        self.check(['-G', r'\)'], b'', 2, pipe=b')\n', threads_list=(1,),
                   stderr_substr=b'Unmatched')

        # Case-insensitive ranges, POSIX classes, and negated brackets.
        self.check(['-iEo', '[a-c]+'], b'aBc\n', pipe=b'1aBc2\n')
        self.check(['-iEo', '[[:upper:]]+'], b'aBc\n', pipe=b'1aBc2\n')
        self.check(['-iEo', '[[:lower:]]+'], b'AbC\n', pipe=b'1AbC2\n')
        self.check(['-iE', '[^a]'], b'b\n', pipe=b'a\nA\nb\n')
        self.check(['-iEo', r'\w+'], b'Ab_1\n', pipe=b' Ab_1!\n')

        # Repeated anchors and -z anchors NOT matching embedded '\n'.
        self.check(['-E', '^^a'], b'a\n', pipe=b'a\nba\n')
        self.check(['-E', 'a$$'], b'a\n', pipe=b'a\nab\n')
        self.check(['-E', '^^$$'], b'\n', pipe=b'\na\n')
        z_nl = b'foo\nbar\0bar\nfoo\0'
        for eng in ('-E', '-G'):
            self.check(['-z', eng, '^bar'], b'bar\nfoo\0', pipe=z_nl)
            self.check(['-z', eng, 'foo$'], b'bar\nfoo\0', pipe=z_nl)
        if self.have_pcre:
            self.check(['-zP', '^bar'], b'bar\nfoo\0', pipe=z_nl)
            self.check(['-zP', 'foo$'], b'bar\nfoo\0', pipe=z_nl)

        # High-bit unibyte bracket range [\x80-\xff]+ in C locale.
        Path('hi_e.pat').write_bytes(b'[\x80-\xff]+\n')
        Path('hi_g.pat').write_bytes(b'[\x80-\xff]\\+\n')
        hi_in = b'a\x80\xfe\xffb\nplain\n'
        self.check(['-aEo', '-f', 'hi_e.pat'], b'\x80\xfe\xff\n', pipe=hi_in)
        self.check(['-aGo', '-f', 'hi_g.pat'], b'\x80\xfe\xff\n', pipe=hi_in)
        if self.have_pcre:
            self.check(['-aPo', r'[\x80-\xff]+'], b'\x80\xfe\xff\n',
                       pipe=hi_in, lang='C')
