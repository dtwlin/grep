# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Backreference semantics, prefilter traps, deep nesting, and long regexes."""

import itertools
from pathlib import Path

from .harness import GrepTestCase
from .oracles import build_chunked_file, make_clean_lines


class TestRegexBackref(GrepTestCase):
    def test_anchored_equal_halves(self):
        # An anchored back-reference selects exactly two equal nonempty halves.
        words = [bytes(chars) for n in range(9)
                 for chars in itertools.product(b'ab', repeat=n)]
        words.append(b'abababababab')
        data = b'\n'.join(words)
        expected = b''.join(b'%d:%s\n' % (n, word)
                            for n, word in enumerate(words, 1)
                            if word and word == word[:len(word) // 2] * 2)
        for engine, regex in [('-G', r'^\([ab]\{1,\}\)\1$'),
                              ('-E', r'^([ab]+)\1$')]:
            self.check([engine, '-n', regex], expected, pipe=data)
        if self.have_pcre:
            self.check(['-Pn', r'^([ab]+)\1$'], expected, pipe=data)

    def test_backref_prefilter_basics(self):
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

    def test_separators_and_quantifiers_on_backref(self):
        # Backreference separator lengths 0, 1, 4, 8, and 12 (> sep_len cap 8).
        for sep_len in (0, 1, 4, 8, 12):
            sep = '-' * sep_len
            data = f'ab{sep}ab\nab{sep}ac\nab{sep}-ab\nab\n'.encode()
            self.check(['-En', rf'([a-z]{{2}}){sep}\1'],
                       f'1:ab{sep}ab\n'.encode(), pipe=data)
            self.check(['-Gn', rf'\([a-z]\{{2\}}\){sep}\1'],
                       f'1:ab{sep}ab\n'.encode(), pipe=data)

        # Quantifiers on \1 itself (optional \1 must not be filtered out).
        q_data = (b'abc-\nabc-abc\nabc\nabcabc\n'
                  b'abcabcabc\nabcabcabcabc\nab\n')
        for ere, bre, want in (
            (r'([a-z]{3})-\1?', r'\([a-z]\{3\}\)-\1\?',
             b'1:abc-\n2:abc-abc\n'),
            (r'([a-z]{3})\1*', r'\([a-z]\{3\}\)\1*',
             b'1:abc-\n2:abc-abc\n3:abc\n4:abcabc\n'
             b'5:abcabcabc\n6:abcabcabcabc\n'),
            (r'([a-z]{3})\1{0,2}', r'\([a-z]\{3\}\)\1\{0,2\}',
             b'1:abc-\n2:abc-abc\n3:abc\n4:abcabc\n'
             b'5:abcabcabc\n6:abcabcabcabc\n'),
            (r'([a-z]{3})\1+', r'\([a-z]\{3\}\)\1\+',
             b'4:abcabc\n5:abcabcabc\n6:abcabcabcabc\n'),
            (r'([a-z]{3})\1{2}', r'\([a-z]\{3\}\)\1\{2\}',
             b'5:abcabcabc\n6:abcabcabcabc\n'),
        ):
            self.check(['-En', ere], want, pipe=q_data)
            self.check(['-Gn', bre], want, pipe=q_data)
        self.check(['-Eo', r'([a-z]{3})\1{2,3}'],
                   b'abcabcabc\nabcabcabcabc\n', pipe=q_data)

    def test_group_contents_nine_groups_and_false_alarms(self):
        # Anchors, dots, and UTF-8 inside group 1.
        self.check(['-E', r'(\b[a-z]{2,}\b) \1\b'], b'the the\n',
                   pipe=b'the the\nthe them\nothe the\na a\n')
        self.check(['-E', r'(\<[a-z]{2,}\>)-\1\>'], b'ab-ab\n',
                   pipe=b'ab-ab\nab-abc\nxab-ab\n')
        self.check(['-E', r'(..)-\1'], b'a1-a1\n', pipe=b'a1-a1\na1-a2\na-a\n')
        lang = self.require_utf8()
        self.check(['-E', r'(α[a-z])-\1'], 'αx-αx\n'.encode(),
                   pipe='αx-αx\nαx-αy\n'.encode(), lang=lang)
        self.check(['-E', r'(猫.)-\1'], '猫a-猫a\n'.encode(),
                   pipe='猫a-猫a\n猫a-猫b\n'.encode(), lang=lang)
        self.check(['-Ei', r'([α-ω]{2})-\1'], 'ΑΒ-αβ\n'.encode(),
                   pipe='ΑΒ-αβ\nΑΒ-αγ\n'.encode(), lang=lang)

        # Nested groups, alternation in group, all 9 backrefs, and -i.
        self.check(['-E', r'((a)(b))\1\2\3'], b'ababab\n',
                   pipe=b'ababab\nababba\n')
        nine_ere = r'(a)(b)(c)(d)(e)(f)(g)(h)(i)\9\8\7\6\5\4\3\2\1'
        nine_bre = (r'\(a\)\(b\)\(c\)\(d\)\(e\)\(f\)\(g\)\(h\)\(i\)'
                    r'\9\8\7\6\5\4\3\2\1')
        nine_in = b'abcdefghiihgfedcba\nabcdefghiihgfedcbx\n'
        self.check(['-E', nine_ere], b'abcdefghiihgfedcba\n', pipe=nine_in)
        self.check(['-G', nine_bre], b'abcdefghiihgfedcba\n', pipe=nine_in)
        self.check(['-E', r'(foo|bar)-\1'], b'foo-foo\nbar-bar\n',
                   pipe=b'foo-foo\nbar-bar\nfoo-bar\nbar-foo\n')
        self.check(['-E', r'^([a-z]+)([0-9]+)-\2-\1$'], b'ab12-12-ab\n',
                   pipe=b'ab12-12-ab\nab12-21-ab\nab12-12-ba\n')
        self.check(['-Ei', r'^([a-z]+)-\1$'], b'AbC-aBc\n',
                   pipe=b'AbC-aBc\nAbC-aBd\n')
        self.check(['-Gi', r'^\([a-z]\+\)-\1$'], b'AbC-aBc\n',
                   pipe=b'AbC-aBc\nAbC-aBd\n')

        # False-alarm backrefs ([\1], \\1, and \\\1 after a group).
        for eng in ('-E', '-G'):
            self.check([eng, '-o', r'[\1]'], b'\\\n1\n', pipe=b'\\\n1\na\n')
            self.check([eng, r'\\1'], b'\\1\n', pipe=b'\\1\n1\n')
        self.check(['-E', r'(a)\\\1'], b'a\\a\n', pipe=b'a\\a\na\\b\na1\n')
        self.check(['-G', r'\(a\)\\\1'], b'a\\a\n', pipe=b'a\\a\na\\b\na1\n')

    def test_chunked_deep_nesting_and_long_pattern(self):
        # Chunked (>2.2 MiB) mixed -e backref + regex, deep nesting, >4 KiB.
        filler = make_clean_lines(18432, 64)
        doc = build_chunked_file([
            ('head', b'xy-xy\n'),
            (None, filler),
            (None, b'miss xy-xz\n'),
            ('needle', b'NEEDLE_42\n'),
            ('zz', b'ZZ-ZZ\n'),
            (None, filler),
            ('tail', b'deep_hit long_hit_199\n'),
        ])
        Path('big_br').write_bytes(doc.data)
        m_needle_l, m_needle_o = doc.marks['needle']
        m_zz_l = doc.marks['zz'][0]
        tail_l = doc.marks['tail'][0]
        self.check(['-Enb', '-e', r'([a-z]{2})-\1', '-e', r'NEEDLE_[0-9]+',
                    'big_br'],
                   b'1:0:xy-xy\n%d:%d:NEEDLE_42\n' % (m_needle_l, m_needle_o))
        self.check(['-Eni', '-e', r'([a-z]{2})-\1', '-e', r'NEEDLE_[0-9]+',
                    'big_br'],
                   b'1:xy-xy\n%d:NEEDLE_42\n%d:ZZ-ZZ\n' % (m_needle_l, m_zz_l))
        self.check(['-Eno', r'([a-z]{2})-\1', 'big_br'], b'1:xy-xy\n')
        self.check(['-Enw', r'([a-z]{2})-\1', 'big_br'], b'1:xy-xy\n')
        self.check(['-Enx', r'([a-z]{2})-\1', 'big_br'], b'1:xy-xy\n')
        self.check(['-Env', '-c', r'([a-z]{2})-\1', 'big_br'],
                   b'%d\n' % (doc.total_lines - 1))
        self.check(['-EnC1', r'([a-z]{2})-\1', 'big_br'],
                   b'1:xy-xy\n2-' + b'.' * 63 + b'\n')

        deep_dfa = '(' * 250 + 'deep_hit' + ')' * 250
        self.check(['-Eno', deep_dfa, 'big_br'], b'%d:deep_hit\n' % tail_l)
        deep_br = '(' * 40 + 'xy' + ')' * 40 + r'-\1'
        self.check(['-Eno', deep_br, 'big_br'], b'1:xy-xy\n')
        long_ere = '|'.join(f'long_hit_{i:03d}[a-z0-9]*' for i in range(250))
        self.assertGreater(len(long_ere), 4096)
        self.check(['-Eno', long_ere, 'big_br'], b'%d:long_hit_199\n' % tail_l)

    def test_backref_unmatched_empty_multiline_and_giant_line(self):
        # Unmatched optional group fails backref; empty matched group succeeds.
        for eng, pat_opt, pat_emp in (
            ('-E', r'^(a)?b\1$', r'^(a*)b\1$'),
            ('-G', r'^\(a\)\?b\1$', r'^\(a*\)b\1$'),
        ):
            self.check([eng, pat_opt], b'aba\n', pipe=b'b\nab\naba\n')
            self.check([eng, pat_emp], b'b\naba\naabaa\n',
                       pipe=b'b\nab\naba\naabaa\naaba\n')
        if self.have_pcre:
            self.check(['-P', r'^(a)?b\1$'], b'aba\n', pipe=b'b\nab\naba\n')
            self.check(['-P', r'^(a*)b\1$'], b'b\naba\naabaa\n',
                       pipe=b'b\nab\naba\naabaa\naaba\n')

        # Nested group inside alternation referenced by \2.
        self.check(['-E', r'^(a|(b))c\2$'], b'bcb\n', pipe=b'ac\nbc\nbcb\n')
        self.check(['-G', r'^\(a\|\(b\)\)c\2$'], b'bcb\n',
                   pipe=b'ac\nbc\nbcb\n')

        # Multiline backreference inside -z NUL-delimited records.
        zbr = b'ab\ncd-ab\ncd\0ab\ncd-ab\nxy\0'
        self.check(['-zE', r'([a-z]+.[a-z]+)-\1'], b'ab\ncd-ab\ncd\0',
                   pipe=zbr)

        # Dual-literal prefix/suffix combined with a backreference.
        self.check(['-E', r'prefix.*([a-z]{3})-\1.*suffix'],
                   b'prefix_abc-abc_suffix\n',
                   pipe=b'prefix_abc-abc_suffix\nprefix_abc-abd_suffix\n'
                        b'suffix_abc-abc_prefix\n')

        # Giant single line (>1.5 MiB) with backreference (file and pipe).
        pad = b'x' * 800000
        g_br = b'ab-ab ' + pad + b' cd-ce ' + pad + b' ef-ef\n'
        Path('g_br').write_bytes(g_br)
        off2 = len(b'ab-ab ') + len(pad) + len(b' cd-ce ') + len(pad) + 1
        want = b'1:0:ab-ab\n1:%d:ef-ef\n' % off2
        self.check(['-Enbo', r'([a-z]{2})-\1', 'g_br'], want)
        self.check(['-Enbo', r'([a-z]{2})-\1'], want, pipe=g_br)

    def test_triple_nested_and_wx_wrapper_backrefs(self):
        # Triple backreference and nested inner-group backreference.
        tri_in = b'axaxa\naxaxb\nb-b-b\n'
        nest_in = b'aaaa\naab\n'
        engines = [
            ('-E', r'([a-z]).*\1.*\1', r'((a)\2)\1'),
            ('-G', r'\([a-z]\).*\1.*\1', r'\(\(a\)\2\)\1'),
        ]
        if self.have_pcre:
            engines.append(('-P', r'([a-z]).*\1.*\1', r'((a)\2)\1'))
        for eng, tri_pat, nest_pat in engines:
            self.check([eng, tri_pat], b'axaxa\nb-b-b\n', pipe=tri_in)
            self.check([eng, nest_pat], b'aaaa\n', pipe=nest_in)

        # -w and -x wrappers must NOT shift capture group numbering for \1.
        wx_in = b'abab\nxabab\nababx\n abab \nabac\n'
        wx_engines = [('-E', r'([a-z]{2})\1'), ('-G', r'\([a-z]\{2\}\)\1')]
        if self.have_pcre:
            wx_engines.append(('-P', r'([a-z]{2})\1'))
        for eng, pat in wx_engines:
            self.check([eng, '-w', pat], b'abab\n abab \n', pipe=wx_in)
            self.check([eng, '-x', pat], b'abab\n', pipe=wx_in)
