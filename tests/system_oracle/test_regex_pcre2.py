# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""PCRE2 (-P) feature, prefilter, UTF-8, limit, and large-input tests."""

from pathlib import Path

from .harness import GrepTestCase
from .oracles import build_chunked_file, make_clean_lines


class TestRegexPcre2(GrepTestCase):
    def setUp(self):
        self.require_pcre()
        super().setUp()

    def test_ascii_stride_lookarounds_and_invalid_utf8(self):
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
        doc = build_chunked_file([
            ('h1', 'hit1 α\n'.encode()),
            (None, make_clean_lines(36864, 64)),
            ('ca', b'ctx_a\n'),
            ('h2', b'hit2\n'),
            ('cb', b'ctx_b\n'),
            (None, make_clean_lines(100, 64)),
        ])
        Path('big_p').write_bytes(doc.data)
        h2_l = doc.marks['h2'][0]
        self.check(['-P', '-vc', r'hit\d', 'big_p'],
                   b'%d\n' % (doc.total_lines - 2), lang=lang)
        exp_ctx = ('1:hit1 α\n'.encode() + b'2-' + b'.' * 63 + b'\n--\n'
                   b'%d-ctx_a\n%d:hit2\n%d-ctx_b\n'
                   % (h2_l - 1, h2_l, h2_l + 1))
        self.check(['-P', '-nC1', r'hit\d', 'big_p'], exp_ctx, lang=lang)

        # Invalid UTF-8 under PCRE2.
        Path('p_bad').write_bytes(b'ok hit\nbad \xff\xfe hit\n')
        self.check(['-P', 'hit', 'p_bad'], b'ok hit\n', 0,
                   b'grep: p_bad: binary file matches\n', lang=lang)
        self.check(['-P', '-a', 'hit', 'p_bad'], b'ok hit\nbad \xff\xfe hit\n',
                   0, lang=lang)

    def test_atomic_possessive_and_recursion(self):
        # Atomic groups, possessive quantifiers, greedy vs lazy.
        self.check(['-P', r'(?>a+)a'], b'', 1, pipe=b'aaaa\n')
        self.check(['-P', r'(?>a+)b'], b'aaaab\n', pipe=b'aaaab\n')
        self.check(['-P', r'a++a'], b'', 1, pipe=b'aaaa\n')
        self.check(['-P', r'a++b'], b'aaaab\n', pipe=b'aaaab\n')
        self.check(['-Po', r'<.*?>'], b'<a>\n<b>\n<c>\n', pipe=b'<a><b><c>\n')
        self.check(['-Po', r'<.*>'], b'<a><b><c>\n', pipe=b'<a><b><c>\n')

        # Branch reset, conditional, named capture, relative backref, recursion.
        self.check(['-P', r'(?|(a)(b)|(c)(d))\1\2'], b'abab\ncdcd\n',
                   pipe=b'abab\ncdcd\nabcd\n')
        self.check(['-P', r'^(a)?b(?(1)c|d)$'], b'abc\nbd\n',
                   pipe=b'abc\nbd\nabd\nbc\n')
        self.check(['-P', r'(?<w>[a-z]+)=\k<w>'], b'foo=foo\n',
                   pipe=b'foo=foo\nfoo=bar\n')
        self.check(['-P', r'([a-z])([0-9])\g{-1}\g{-2}'], b'a55a\n',
                   pipe=b'a55a\na5a5\n')
        rec = r'\((?:[^()]++|(?R))*\)'
        self.check(['-Po', rec], b'(a(b(c))d)\n((1)(2))\n',
                   pipe=b'x (a(b(c))d) y ((1)(2)) z (unbalanced\n')
        deep_p = b'(' * 40 + b'ok' + b')' * 40
        self.check(['-Po', rec], deep_p + b'\n', pipe=b'pre ' + deep_p + b'\n')

    def test_match_reset_escapes_and_properties(self):
        lang = self.require_utf8()
        # \K match-start reset with -o, -b, --color=always, -x, and UTF-8.
        self.check(['-Pbo', r'key=\K[a-z]+'], b'4:alpha\n14:beta\n',
                   pipe=b'key=alpha key=beta\n')
        self.check(['-P', '--color=always', r'key=\K[a-z]+'],
                   b'key=\x1b[01;31m\x1b[Kalpha\x1b[m\x1b[K\n',
                   pipe=b'key=alpha\n')
        self.check(['-Pxo', r'key=\K[a-z]+'], b'alpha\n',
                   pipe=b'key=alpha\nkey=alpha!\n')
        u8_k = '鍵=αβ 鍵=猫\n'.encode()
        u8_k_off = len('鍵=αβ 鍵='.encode())
        self.check(['-Pbo', r'鍵=\K\p{L}+'],
                   ('4:αβ\n%d:猫\n' % u8_k_off).encode(),
                   pipe=u8_k, lang=lang)

        # \Q..\E, hex/octal escapes, \X graphemes, \R, Unicode properties.
        self.check(['-P', r'\Qa.b+c(d)[e]\E'], b'a.b+c(d)[e]\n',
                   pipe=b'a.b+c(d)[e]\naxb+c(d)[e]\n')
        self.check(['-P', r'\x41\x{00e9}\o{102}'], 'AéB\n'.encode(),
                   pipe='AéB\nAeB\n'.encode(), lang=lang)
        self.check(['-P', r'^\X$'], 'e\u0301\n'.encode(),
                   pipe='e\u0301\nab\n'.encode(), lang=lang)
        self.check(['-zPo', r'a\Rb'], b'a\r\nb\0a\nb\0',
                   pipe=b'a\r\nb\0a\nb\0axb\0')
        u8_props = 'Hello ΑΒΓ αβγ 漢字 123 ٤٥٦\n'.encode()
        for pat, want in (
            (r'\p{Lu}+', 'H\nΑΒΓ\n'),
            (r'\p{Ll}+', 'ello\nαβγ\n'),
            (r'\p{Nd}+', '123\n٤٥٦\n'),
            (r'\p{Greek}+', 'ΑΒΓ\nαβγ\n'),
            (r'\p{Han}+', '漢字\n'),
            (r'\P{ASCII}+', 'ΑΒΓ\nαβγ\n漢字\n٤٥٦\n'),
        ):
            self.check(['-Po', pat], want.encode(), pipe=u8_props, lang=lang)

    def test_modifiers_verbs_and_prefilter_traps(self):
        lang = self.require_utf8()
        # Inline modifiers, free-spacing, and -z (?s)/(?m).
        self.check(['-P', r'(?i:abc)(?-i:DEF)'], b'aBcDEF\n',
                   pipe=b'aBcDEF\nabcdef\n')
        self.check(['-Pi', r'(?i:abc)(?-i:DEF)'], b'aBcDEF\n',
                   pipe=b'aBcDEF\nabcdef\n')
        self.check(['-P', r'(?x) foo \  bar [0-9]+'], b'foo bar42\n',
                   pipe=b'foo bar42\nfoobar42\n')
        zml = b'first\nsecond\0third\nfourth\0'
        self.check(['-zP', r'(?s)first.*second'], b'first\nsecond\0',
                   pipe=zml)
        self.check(['-zPo', r'(?m)^second$'], b'second\0', pipe=zml)

        # Backtracking control verbs.
        self.check(['-Po', r'foo(*SKIP)(*FAIL)|[a-z]+'], b'bar\nbaz\n',
                   pipe=b'foo bar baz\n')
        self.check(['-P', r'a(*PRUNE)b|a'], b'ab\n', pipe=b'ac\nab\n')
        self.check(['-P', r'a(*COMMIT)b|c'], b'xc\n', pipe=b'ac\nxc\n')

        # find_must_literal traps (optional, alternation, lookaround, comment).
        for pat, data, want in (
            (r'(abc)?def', b'def\nabcdef\nxyz\n', b'def\nabcdef\n'),
            (r'(abc){0,2}def', b'def\nabcdef\nxyz\n', b'def\nabcdef\n'),
            (r'ab{0,2}c', b'ac\nabc\nabbc\nabbbc\n', b'ac\nabc\nabbc\n'),
            (r'(?:ab|cd)ef', b'abef\ncdef\nxxef\n', b'abef\ncdef\n'),
            (r'(?<!forbidden_literal)target',
             b'ok target\nforbidden_literaltarget\n', b'ok target\n'),
            (r'(?!forbidden_literal)target', b'target\n', b'target\n'),
            (r'(?<=prefix_must)target',
             b'prefix_musttarget\nother_target\n', b'prefix_musttarget\n'),
            (r'target(?=suffix_must)',
             b'targetsuffix_must\ntarget_only\n', b'targetsuffix_must\n'),
            (r'foo(?#long_comment_literal)bar', b'foobar\n', b'foobar\n'),
        ):
            self.check(['-P', pat], want, pipe=data, lang=lang)

    def test_utf8_boundaries_and_limits(self):
        lang = self.require_utf8()
        # pcre_pattern_ascii_safe boundaries in UTF-8.
        asc_u8 = 'café\nCAFÉ\nascii\nASCII\nαwordα\n word \n'.encode()
        self.check(['-Pi', 'café'], 'café\nCAFÉ\n'.encode(),
                   pipe=asc_u8, lang=lang)
        self.check(['-Pi', 'ascii'], b'ascii\nASCII\n',
                   pipe=asc_u8, lang=lang)
        self.check(['-Pw', 'word'], b' word \n', pipe=asc_u8, lang=lang)
        self.check(['-Px', 'café'], 'café\n'.encode(), pipe=asc_u8, lang=lang)
        self.check(['-P', r'(a)(b)(c)(d)(e)(f)(g)(h)(i)\9\8\7\6\5\4\3\2\1'],
                   b'abcdefghiihgfedcba\n',
                   pipe=b'abcdefghiihgfedcba\nabcdefghiihgfedcbx\n', lang=lang)
        self.check(['-Po', r'[[:alpha:]]+'], b'ascii\nASCII\n',
                   pipe=b'123 ascii 456 ASCII\n', lang=lang)

        # Variable-branch lookbehind, UTF-8 -i backref, \N/\h/\v, zero-width.
        self.check(['-Po', r'(?<=a|bc)d'], b'd\nd\n', pipe=b'ad\nbcd\nxd\n')
        self.check(['-Pi', r'(\p{L}+)-\1'], 'Αβ-αΒ\n'.encode(),
                   pipe='Αβ-αΒ\nΑβ-αγ\n'.encode(), lang=lang)
        self.check(['-zPo', r'(?s)a\Nb'], b'axb\0', pipe=b'a\nb\0axb\0')
        self.check(['-Po', r'\h+'], b' \t\n', pipe=b'a \tb\n')
        self.check(['-zPo', r'\v+'], b'\n\x0b\f\r\0', pipe=b'a\n\x0b\f\rb\0')
        self.check(['-Po', r'(?=foo)'], b'', pipe=b'foo\nbar\n')
        self.check(['-Pc', r'(?=foo)'], b'1\n', pipe=b'foo\nbar\n')

        # Match limit, multi-pattern error, and invalid PCRE2 syntax.
        self.check(['-P', r'(*LIMIT_MATCH=50)(a+)+b'], b'aaaab\n',
                   pipe=b'aaaab\n')
        self.check(['-P', r'(*LIMIT_MATCH=50)(a+)+b'], b'', 2,
                   pipe=b'a' * 25 + b'xb\n', threads_list=(1,),
                   stderr_substr=b'limit')
        Path('p_err').write_bytes(b'a\nb\n')
        self.check(['-P', '-e', 'a', '-e', 'b', 'p_err'], b'', 2,
                   threads_list=(1,), stderr_substr=b'single pattern')
        self.check(['-P', '(?<bad', 'p_err'], b'', 2, threads_list=(1,),
                   stderr_substr=b'grep:')
        self.check(['-P', '(*NO_SUCH_VERB)', 'p_err'], b'', 2,
                   threads_list=(1,), stderr_substr=b'grep:')

    def test_chunked_and_giant_line(self):
        lang = self.require_utf8()
        rec = r'\((?:[^()]++|(?R))*\)'
        # Chunked (>2.2 MiB) PCRE2 with lookaround, \K, recursion, *SKIP.
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('head',
             'id=α1 bad_target_1 target_1 (a(b)) skip_me keep1\n'.encode()),
            (None, filler),
            ('mid', b'id=m2 target_2 ((x)(y)) skip_me keep2\n'),
            (None, filler),
            ('tail', 'id=猫3 target_3 (z) skip_me keep3\n'.encode()),
        ])
        Path('big_px').write_bytes(doc.data)
        pm_l, pm_o = doc.marks['mid']
        pt_l, pt_o = doc.marks['tail']
        self.check(['-Pno', r'(?<!bad_)target(?=_[0-9]+)', 'big_px'],
                   b'1:target\n%d:target\n%d:target\n' % (pm_l, pt_l),
                   lang=lang)
        self.check(['-Pbo', r'id=\K[\p{L}0-9]+', 'big_px'],
                   ('3:α1\n%d:m2\n%d:猫3\n' % (pm_o + 3, pt_o + 3)).encode(),
                   lang=lang)
        self.check(['-Pno', rec, 'big_px'],
                   b'1:(a(b))\n%d:((x)(y))\n%d:(z)\n' % (pm_l, pt_l),
                   lang=lang)
        self.check(['-Pno', r'skip_me(*SKIP)(*FAIL)|keep[0-9]+', 'big_px'],
                   b'1:keep1\n%d:keep2\n%d:keep3\n' % (pm_l, pt_l), lang=lang)

        # Giant single line (>1.5 MiB) under PCRE2 (\K and recursion).
        pad = b'x' * 800000
        g_line = b'key=alpha ' + pad + b' (a(b)) ' + pad + b' key=omega\n'
        Path('g_pcre').write_bytes(g_line)
        k_want = (b'4:alpha\n%d:omega\n'
                  % (len(b'key=alpha ') + len(pad) + len(b' (a(b)) ')
                     + len(pad) + len(b' key=')))
        r_want = b'%d:(a(b))\n' % (len(b'key=alpha ') + len(pad) + 1)
        self.check(['-Pbo', r'key=\K[a-z]+', 'g_pcre'], k_want, lang=lang)
        self.check(['-Pbo', r'key=\K[a-z]+'], k_want, pipe=g_line, lang=lang)
        self.check(['-Pbo', rec, 'g_pcre'], r_want, lang=lang)
        self.check(['-Pbo', rec], r_want, pipe=g_line, lang=lang)

    def test_nojit_subroutines_and_advanced_constructs(self):
        lang = self.require_utf8()
        # (*NO_JIT) forces the PCRE2 interpreter path (parity with JIT).
        filler = make_clean_lines(18432, 64)
        nj_doc = build_chunked_file([
            ('h1', 'key=α1 (a(b))\n'.encode()),
            (None, filler),
            ('h2', b'key=b2 ((c))\n'),
            (None, filler),
        ])
        Path('big_nj').write_bytes(nj_doc.data)
        h2_l, h2_o = nj_doc.marks['h2']
        self.check(['-Pbo', r'(*NO_JIT)key=\K[\p{L}0-9]+', 'big_nj'],
                   ('4:α1\n%d:b2\n' % (h2_o + 4)).encode(), lang=lang)
        self.check(['-Pno', r'(*NO_JIT)\((?:[^()]++|(?R))*\)', 'big_nj'],
                   b'1:(a(b))\n%d:((c))\n' % h2_l, lang=lang)

        # Numbered subroutine (?1), named (?&name) + (?(DEFINE)...).
        self.check(['-Po', r'([0-9]+)-(?1)'], b'12-345\n',
                   pipe=b'x 12-345 y 12-ab\n')
        self.check(['-Po', r'(?(DEFINE)(?<num>[0-9]+))(?&num):(?&num)'],
                   b'10:20\n', pipe=b'a 10:20 b 10:xx\n')

        # Nested lookaround atomic idiom and zero-width lookbehind+lookahead.
        self.check(['-P', r'(?=(a+))\1b'], b'aaab\n', pipe=b'aaab\naaac\n')
        self.check(['-Pc', r'(?<=a)(?=b)'], b'1\n', pipe=b'ab\nac\nba\n')
        self.check(['-Po', r'(?<=a)(?=b)'], b'', pipe=b'ab\nac\n')
        self.check(['-Pn', r'(?<=a)(?=b)'], b'1:ab\n', pipe=b'ab\nac\n')

        # Full possessive (*+, ++, ?+, {2,4}+) vs lazy (*?, +?, ??, {2,4}?).
        self.check(['-P', r'a*+a'], b'', 1, pipe=b'aaa\n')
        self.check(['-P', r'a?+a'], b'', 1, pipe=b'a\n')
        self.check(['-P', r'a{2,4}+a'], b'', 1, pipe=b'aaaa\n')
        self.check(['-Po', r'a{2,4}?'], b'aa\naa\n', pipe=b'aaaa\n')
        self.check(['-Po', r'a+?b'], b'aab\nab\n', pipe=b'aab ab\n')
        self.check(['-Po', r'a??b'], b'ab\nb\n', pipe=b'ab b\n')

        # (?n) no-auto-capture, (?J) duplicate names, \A/\Z/\z, control chars.
        self.check(['-P', r'(?n)(a)(?<x>[0-9]+)=\k<x>'], b'a7=7\n',
                   pipe=b'a7=7\na7=8\n')
        self.check(['-P', r'(?J)(?:(?<x>a)|(?<x>b))-\k<x>'], b'a-a\nb-b\n',
                   pipe=b'a-a\nb-b\na-b\n')
        self.check(['-zP', r'\Afoo\Z'], b'foo\0foo\n\0',
                   pipe=b'foo\0foo\n\0xfoo\0')
        self.check(['-zP', r'\Afoo\z'], b'foo\0', pipe=b'foo\0foo\n\0')
        self.check(['-P', r'\t\r\f\e\cA'], b'\t\r\f\x1b\x01\n',
                   pipe=b'\t\r\f\x1b\x01\nother\n')

        # -w and -x combined with lookarounds and \K.
        self.check(['-Pw', r'(?<=-)foo(?=-)'], b'-foo-\n',
                   pipe=b'-foo-\n-foox-\n')
        self.check(['-Px', r'foo|bar'], b'foo\nbar\n',
                   pipe=b'foo\nbar\nfoox\nxbar\n')

    def test_c_locale_binary_and_chunked_fatal(self):
        # PCRE2 in single-byte C locale (non-UTF-8) with high-bit & NUL bytes.
        raw = b'pre \xff\xfe hit\nmiss \x80\x81\n'
        self.check(['-P', r'\xff\xfehit|\xff\xfe hit'],
                   b'pre \xff\xfe hit\n', pipe=raw, lang='C')
        self.check(['-aP', r'a\x00b'], b'a\x00b\n', pipe=b'a\x00b\naxb\n',
                   lang='C')
        self.check(['-zP', r'a\xffb'], b'a\xffb\0', pipe=b'a\xffb\0axb\0',
                   lang='C')

        # Chunked (>2.2 MiB) PCRE2 match-limit error in chunk 1 triggers
        # sequential fallback and exits 2; an earlier -q match exits 0.
        filler = make_clean_lines(36864, 64)
        bad = b'a' * 25 + b'xb\n'
        Path('p_fatal').write_bytes(filler + bad)
        Path('p_q_ok').write_bytes(b'aaaab\n' + filler + bad)
        pat = r'(*LIMIT_MATCH=50)(a+)+b'
        self.check(['-P', pat, 'p_fatal'], b'', 2, stderr_substr=b'limit')
        self.check(['-Pn', pat, 'p_fatal'], b'', 2, stderr_substr=b'limit')
        self.check(['-Pq', pat, 'p_q_ok'], b'', 0)
