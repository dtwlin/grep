/* Invocation options, configuration state, and file filters of grep.
   Copyright (C) 2026 David Lin <dtwlin@gmail.com>

   This program is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.  */

#ifndef GREP_OPTIONS_H
#define GREP_OPTIONS_H 1

#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "fts_.h"
#include "grep.h"
#include "idx.h"

struct localeinfo;

/* A cast to TYPE of VAL.  Use this when TYPE is a pointer type, VAL
   is properly aligned for TYPE, and the compiler's -Wcast-align cannot
   infer the alignment and would otherwise complain about the cast.  */
#if 4 < __GNUC__ + (6 <= __GNUC_MINOR__) || defined __clang__
# define CAST_ALIGNED(type, val)                           \
    ({ __typeof__ (val) val_ = val;                        \
       _Pragma ("GCC diagnostic push")                     \
       _Pragma ("GCC diagnostic ignored \"-Wcast-align\"") \
       (type) val_;                                        \
       _Pragma ("GCC diagnostic pop")                      \
    })
#else
# define CAST_ALIGNED(type, val) ((type) (val))
#endif

/* Return VAL aligned to the next multiple of ALIGNMENT.  VAL can be
   an integer or a pointer.  Both args must be free of side effects.  */
#define ALIGN_TO(val, alignment) \
  ((uintptr_t) (val) % (alignment) == 0 \
   ? (val) \
   : (val) + ((alignment) - (uintptr_t) (val) % (alignment)))

/* An unsigned type suitable for fast matching.  */
typedef uintmax_t uword;
enum { uword_size = sizeof (uword) };

enum { SEP_CHAR_SELECTED = ':' };
enum { SEP_CHAR_REJECTED = '-' };

/* Keep these in sync with the 'matchers' table in matcher.c.  */
enum { G_MATCHER_INDEX = 0, E_MATCHER_INDEX = 1, F_MATCHER_INDEX = 2 };

enum { GOOD_READSIZE_MIN = 96 * 1024 };

enum directories_type
  {
    READ_DIRECTORIES = 2,
    RECURSE_DIRECTORIES,
    SKIP_DIRECTORIES
  };

enum { basic_fts_options = FTS_CWDFD | FTS_NOSTAT | FTS_TIGHT_CYCLE_CHECK };

enum devices_type
  {
    READ_COMMAND_LINE_DEVICES,
    READ_DEVICES,
    SKIP_DEVICES
  };

enum binary_files_type
  {
    BINARY_BINARY_FILES,
    TEXT_BINARY_FILES,
    WITHOUT_MATCH_BINARY_FILES
  };

enum list_files_type
  {
    LISTFILES_NONE,
    LISTFILES_MATCHING,
    LISTFILES_NONMATCHING
  };

extern struct localeinfo localeinfo;
extern struct stat out_stat;
extern int show_help;
extern bool show_version;
extern bool suppress_errors;
extern int color_option;
extern bool only_matching;
extern bool align_tabs;
extern char const *group_separator;
extern bool omit_dot_slash;
extern enum directories_type directories;
extern int fts_options;
extern enum devices_type devices;
extern enum binary_files_type binary_files;
extern enum list_files_type list_files;
extern int out_file;
extern int filename_mask;
extern bool initial_out_quiet;
extern bool out_invert;
extern bool out_line;
extern bool out_byte;
extern intmax_t out_before;
extern intmax_t out_after;
extern bool count_matches;
extern intmax_t max_count;
extern bool line_buffered;
extern char *label;
extern bool initial_done_on_match;
extern bool exit_on_match;
extern bool dev_null_output;
extern bool possibly_tty;
extern bool binary;
extern bool stdin_is_closed;
extern idx_t pagesize;
extern bool skip_empty_lines;
extern bool patterns_have_nul;
extern bool single_byte_count_ok;
extern unsigned char single_byte_count_target;
extern int pool_target;
extern int configured_threads;
extern int walk_max_workers;

extern void options_init_excludes (void);
extern void options_finalize_excludes (void);
extern void add_file_exclude_pattern (bool is_include, char const *arg);
extern void add_exclude_from_file (char const *filename);
extern void add_dir_exclude_pattern (char *arg);
extern bool skipped_file (char const *name, bool command_line, bool is_dir);
extern bool walk_file_skipped (char const *name, unsigned short namelen);

extern bool is_device_mode (mode_t m) _GL_ATTRIBUTE_CONST;
extern bool skip_devices (bool command_line) _GL_ATTRIBUTE_PURE;
extern bool usable_st_size (struct stat const *st) _GL_ATTRIBUTE_PURE;
extern bool rlimit_as_limited (void);
extern bool can_chunk_reg_file (struct stat const *st) _GL_ATTRIBUTE_PURE;
extern void parse_color_option (char const *arg);
extern bool configure_output_and_context_modes (intmax_t default_context,
                                                bool *out_quiet_out,
                                                bool *done_on_match_out);

#endif /* GREP_OPTIONS_H */
