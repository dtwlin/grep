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

import os
from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True
_TESTS_DIR = str(Path(__file__).resolve().parent)
if _TESTS_DIR not in sys.path:
    sys.path.insert(0, _TESTS_DIR)

import system_oracle
from system_oracle import harness


def _detect_pcre():
    # A broken -P probe must not silently disable the PCRE tests in make check.
    if 'CONFIG_HEADER' in os.environ:
        config = Path(os.environ['CONFIG_HEADER']).read_bytes().splitlines()
        return b'#define HAVE_LIBPCRE 1' in config
    return os.environ.get('PCRE_WORKS', '1') == '1'


def main():
    if len(sys.argv) < 2:
        sys.exit('usage: system-oracle.py /path/to/grep [unittest options]')
    grep_path = os.path.abspath(sys.argv.pop(1))
    if not os.path.isfile(grep_path) or not os.access(grep_path, os.X_OK):
        sys.exit(f'not an executable file: {grep_path}')
    harness.configure(grep_path, _detect_pcre())
    unittest.main(module=system_oracle, verbosity=2)


if __name__ == '__main__':
    main()
