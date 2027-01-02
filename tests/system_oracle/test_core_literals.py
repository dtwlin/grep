# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Core literal, multi-pattern engine, boundary, and fast-path tests."""

import itertools
from pathlib import Path

from .harness import GrepTestCase
from .oracles import literal_matches, make_clean_lines


class TestCoreLiterals(GrepTestCase):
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
            data[offset:offset + width] = row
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

    def test_single_byte_count_guards_and_pipe(self):
        # Single-byte -c fast path must respect -i, -w, -x, high-bit, -z.
        lang = self.require_utf8()
        data = b'a\nA\nxa\nax\na a\n\n\n' + b'x' * 5000 + b'a\n'
        self.check(['-Fc', 'a'], b'5\n', pipe=data)
        self.check(['-Fic', 'a'], b'6\n', pipe=data)
        self.check(['-Fwc', 'a'], b'2\n', pipe=data)
        self.check(['-Fxc', 'a'], b'1\n', pipe=data)
        self.check(['-Fixc', 'a'], b'2\n', pipe=data)
        self.check(['-Fvc', 'a'], b'3\n', pipe=data)
        self.check(['-Fivc', 'a'], b'2\n', pipe=data)

        # UTF-8 -Fic on 'i' and 's' must count U+0131 and U+017F.
        u8_c = ('i\nI\n\u0131\ns\nS\n\u017f\nx\n').encode()
        self.check(['-Fic', 'i'], b'3\n', pipe=u8_c, lang=lang)
        self.check(['-Fic', 's'], b'3\n', pipe=u8_c, lang=lang)
        self.check(['-Fivc', 'i'], b'4\n', pipe=u8_c, lang=lang)

        # High-bit single byte in C locale and -z newline matching.
        hi = b'a\x80b\nc\xffd\ne\n\x80\xff\n'
        Path('p80.pat').write_bytes(b'\x80\n')
        Path('pff.pat').write_bytes(b'\xff\n')
        self.check(['-aFc', '-f', 'p80.pat'], b'2\n', pipe=hi)
        self.check(['-aFvc', '-f', 'pff.pat'], b'2\n', pipe=hi)
        self.check(['-zEc', '[[:space:]]'], b'2\n', pipe=b'a\nb\0cd\0e\nf\0')

        # >2.5 MiB pipe single-byte -Fc / -Fvc across STDIN_ROUTE_SLICE.
        nlines = 42000
        big = bytearray(make_clean_lines(nlines, 65))
        hits = 0
        for i in range(0, nlines, 19):
            big[i * 65 + (i % 64)] = ord('Z')
            hits += 1
        payload = bytes(big)
        self.check(['-Fc', 'Z'], b'%d\n' % hits, pipe=payload)
        self.check(['-Fvc', 'Z'], b'%d\n' % (nlines - hits), pipe=payload)

    def test_kwset_thresholds_shorter_word_retry_and_large_patterns(self):
        # Shorter-match -w retry: 'ab-c' fails -w in 'ab-cx', must fall back
        # to shorter matching prefix 'ab' (both C and UTF-8, with/without -i).
        lang = self.require_utf8()
        Path('short.pat').write_bytes(b'ab\nab-c\nab-c-d\n')
        retry_in = b'ab-cx AB-CX xab-c ab-c ab-c-dx\n'
        self.check(['-Fnbo', '-w', '-f', 'short.pat'],
                   b'1:0:ab\n1:18:ab-c\n1:23:ab-c\n', pipe=retry_in)
        self.check(['-Fnbo', '-w', '-f', 'short.pat'],
                   b'1:0:ab\n1:18:ab-c\n1:23:ab-c\n', pipe=retry_in, lang=lang)
        self.check(['-Fnbo', '-iw', '-f', 'short.pat'],
                   b'1:0:ab\n1:6:AB\n1:18:ab-c\n1:23:ab-c\n', pipe=retry_in)
        self.check(['-Fnbo', '-iw', '-f', 'short.pat'],
                   b'1:0:ab\n1:6:AB\n1:18:ab-c\n1:23:ab-c\n',
                   pipe=retry_in, lang=lang)

        # Pattern lengths from 1 byte up to 4096 bytes.
        p4k = b'L' + b'm' * 4094 + b'R'
        long_in = b'miss\npre' + p4k + b'post\n' + p4k[:-1] + b'X\n'
        Path('p4k.pat').write_bytes(p4k)
        self.check(['-Fno', '-f', 'p4k.pat'], b'2:' + p4k + b'\n', pipe=long_in)

        # Duplicate patterns, trailing blank line, and NUL inside -f pattern.
        Path('dup.pat').write_bytes(b'needle\n' * 100)
        self.check(['-Fno', '-f', 'dup.pat'], b'1:needle\n',
                   pipe=b'needle\nother\n')
        Path('blank_tail.pat').write_bytes(b'needle\n\n')
        self.check(['-Fn', '-f', 'blank_tail.pat'], b'1:needle\n2:other\n',
                   pipe=b'needle\nother\n')
        Path('nul.pat').write_bytes(b'a\0b\n')
        self.check(['-aFn', '-f', 'nul.pat'], b'2:a\0b\n',
                   pipe=b'axb\na\0b\n')

        # 500-pattern set of mixed lengths across small, >2.2 MiB file & pipe.
        pats = [f'p{i:03d}_' + 'x' * (i % 15) for i in range(500)]
        Path('p500.pat').write_text('\n'.join(pats) + '\n')
        filler = make_clean_lines(18432, 64)
        big500 = (pats[0].encode() + b'\n' + filler
                  + pats[250].encode() + b'\n' + filler
                  + pats[499].encode() + b'\n')
        Path('big500').write_bytes(big500)
        want500 = (f'1:{pats[0]}\n{18434}:{pats[250]}\n'
                   f'{36867}:{pats[499]}\n').encode()
        self.check(['-Fn', '-f', 'p500.pat', 'big500'], want500)
        self.check(['-Fn', '-f', 'p500.pat'], want500, pipe=big500)
        self.check(['-Fc', '-f', 'p500.pat', 'big500'], b'3\n')
        self.check(['-Fvc', '-f', 'p500.pat', 'big500'], b'36864\n')

    def test_dense_regex_and_context_chunk_cap(self):
        # >4100 matches in a >2.2 MiB file straddling CHUNK_MATCH_SERIAL_MAX
        # (4096) for both -E Pass-1 caching and -F -C1 CHUNK_CONTEXT.
        nlines = 38000
        width = 64
        buf = bytearray(make_clean_lines(nlines, width))
        exp_e = bytearray()
        for i in range(0, nlines, 9):
            row = (b'hit_%05d' % i).ljust(width - 1, b'.') + b'\n'
            off = i * width
            buf[off:off + width] = row
            exp_e += b'%d:%d:%s' % (i + 1, off, row)
        Path('dense_re').write_bytes(bytes(buf))
        self.assertGreater(exp_e.count(b'\n'), 4096)
        self.check(['-Enb', r'hit_[0-9]{5}', 'dense_re'], bytes(exp_e),
                   to_file=True)
        self.check(['-Ec', r'hit_[0-9]{5}', 'dense_re'],
                   b'%d\n' % exp_e.count(b'\n'))
        # -C1 with sparse hits on same file exercises CHUNK_CONTEXT formatting.
        self.check(['-FnC1', 'hit_00000', 'dense_re'],
                   b'1:hit_00000' + b'.' * 54 + b'\n2-' + b'.' * 63 + b'\n')
