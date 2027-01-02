# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# Copying and distribution of this file, with or without modification,
# are permitted in any medium without royalty provided the copyright
# notice and this notice are preserved.

"""Modular black-box system oracle test package for grep."""

from .test_cli_options import TestCliOptions
from .test_core_literals import TestCoreLiterals
from .test_io_cli import TestIoCli
from .test_output_context import TestOutputContext
from .test_regex_backref import TestRegexBackref
from .test_regex_pcre2 import TestRegexPcre2
from .test_regex_posix import TestRegexPosix
from .test_stream_and_chunked import TestStreamAndChunked
from .test_unicode_binary import TestUnicodeBinary

__all__ = [
    'TestCliOptions',
    'TestCoreLiterals',
    'TestIoCli',
    'TestOutputContext',
    'TestRegexBackref',
    'TestRegexPcre2',
    'TestRegexPosix',
    'TestStreamAndChunked',
    'TestUnicodeBinary',
]
