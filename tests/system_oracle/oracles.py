# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Pure reference oracles and fixture builders independent of grep."""

import ctypes
import ctypes.util
import locale
import re
from typing import NamedTuple


class ChunkedDoc(NamedTuple):
    """Concatenated multi-chunk document with exact line and byte marks."""
    data: bytes
    total_lines: int
    marks: dict


def make_clean_lines(count, width=64, char=b'.'):
    """Return COUNT newline-terminated ASCII filler lines of WIDTH bytes."""
    return (char * (width - 1) + b'\n') * count


def build_chunked_file(parts):
    """Join (mark_name_or_None, bytes) parts and track 1-based line & offset."""
    buf = bytearray()
    marks = {}
    lineno = 1
    offset = 0
    for name, chunk in parts:
        if name is not None:
            marks[name] = (lineno, offset)
        buf += chunk
        lineno += chunk.count(b'\n')
        offset += len(chunk)
    total = 0 if not buf else (lineno - 1 if buf.endswith(b'\n') else lineno)
    return ChunkedDoc(bytes(buf), total, marks)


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


def _load_libc_wctype():
    """Return (towupper, towlower) callables from libc, or (None, None)."""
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
