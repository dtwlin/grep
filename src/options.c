/* Invocation options, configuration state, and file filters of grep.
   Copyright 1992, 1997-2002, 2004-2026 Free Software Foundation, Inc.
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

#include <config.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include "system.h"
#include "c-strcase.h"
#include "die.h"
#include "dirname.h"
#include "exclude.h"
#include "grep-tunables.h"
#include "options.h"
#include <search.h>

bool match_icase;
bool match_words;
bool match_lines;
char eolbyte;
struct localeinfo localeinfo;

static char const SEP_STR_GROUP[] = "--";
struct stat out_stat;
int show_help;
bool show_version;
bool suppress_errors;
int color_option;
bool only_matching;
bool align_tabs;
char const *group_separator = SEP_STR_GROUP;
bool omit_dot_slash;
enum directories_type directories = READ_DIRECTORIES;
int fts_options = basic_fts_options | FTS_COMFOLLOW | FTS_PHYSICAL;
enum devices_type devices = READ_COMMAND_LINE_DEVICES;
enum binary_files_type binary_files;
enum list_files_type list_files;
int out_file;
int filename_mask;
bool initial_out_quiet;
bool out_invert;
bool out_line;
bool out_byte;
intmax_t out_before;
intmax_t out_after;
bool count_matches;
intmax_t max_count;
bool line_buffered;
char *label;
bool initial_done_on_match;
bool exit_on_match;
bool dev_null_output;
bool possibly_tty;
bool binary;
bool stdin_is_closed;
idx_t pagesize;
bool skip_empty_lines;
bool patterns_have_nul;
bool single_byte_count_ok;
unsigned char single_byte_count_target;
int pool_target;
int configured_threads;
int walk_max_workers;

static struct exclude *excluded_patterns[2];
static struct exclude *excluded_directory_patterns[2];

struct simple_include
{
  char const *suffix;
  size_t len;
};
static struct simple_include simple_includes[16];
static size_t num_simple_includes;
static bool use_simple_includes;

void
options_init_excludes (void)
{
  use_simple_includes = true;
  num_simple_includes = 0;
}

void
options_finalize_excludes (void)
{
  if (num_simple_includes == 0)
    use_simple_includes = false;
}

/* Return the add_exclude options suitable for excluding a file name.
   If COMMAND_LINE, it is a command-line file name.  */
static int
exclude_options (bool command_line)
{
  return EXCLUDE_WILDCARDS | (command_line ? 0 : EXCLUDE_ANCHORED);
}

bool
walk_file_skipped (char const *name, unsigned short namelen)
{
  if (use_simple_includes)
    {
      for (size_t i = 0; i < num_simple_includes; i++)
        {
          if (namelen >= simple_includes[i].len
              && memcmp (name + namelen - simple_includes[i].len,
                         simple_includes[i].suffix, simple_includes[i].len) == 0)
            return false;
        }
      return true;
    }
  return skipped_file (name, false, false);
}

/* Return true if the file with NAME should be skipped.
   If COMMAND_LINE, it is a command-line argument.
   If IS_DIR, it is a directory.  */
bool
skipped_file (char const *name, bool command_line, bool is_dir)
{
  struct exclude **pats;
  if (! is_dir)
    pats = excluded_patterns;
  else if (directories == SKIP_DIRECTORIES)
    return true;
  else if (command_line && omit_dot_slash)
    return false;
  else
    pats = excluded_directory_patterns;
  return pats[command_line] && excluded_file_name (pats[command_line], name);
}


void
add_file_exclude_pattern (bool is_include, char const *arg)
{
  if (!is_include)
    use_simple_includes = false;
  else if (use_simple_includes)
    {
      if (arg[0] == '*' && arg[1] == '.'
          && strpbrk (arg + 1, "*?[\\]") == nullptr
          && num_simple_includes < 16)
        {
          simple_includes[num_simple_includes++] = (struct simple_include) {
            arg + 1, strlen (arg + 1)
          };
        }
      else
        use_simple_includes = false;
    }

  for (int cmd = 0; cmd < 2; cmd++)
    {
      if (!excluded_patterns[cmd])
        excluded_patterns[cmd] = new_exclude ();
      add_exclude (excluded_patterns[cmd], arg,
                   ((is_include ? EXCLUDE_INCLUDE : 0)
                    | exclude_options (cmd)));
    }
}

static void
add_exclude_both (struct exclude *ex, char const *pattern, int options)
{
  add_exclude (ex, pattern, options);
  add_exclude (excluded_patterns[1], pattern,
               exclude_options (1) | EXCLUDE_ALLOC);
}

void
add_exclude_from_file (char const *filename)
{
  use_simple_includes = false;
  for (int cmd = 0; cmd < 2; cmd++)
    if (!excluded_patterns[cmd])
      excluded_patterns[cmd] = new_exclude ();
  if (add_exclude_file (add_exclude_both, excluded_patterns[0],
                        filename, exclude_options (0), '\n')
      != 0)
    die (EXIT_TROUBLE, errno, "%s", filename);
}

void
add_dir_exclude_pattern (char *arg)
{
  strip_trailing_slashes (arg);
  for (int cmd = 0; cmd < 2; cmd++)
    {
      if (!excluded_directory_patterns[cmd])
        excluded_directory_patterns[cmd] = new_exclude ();
      add_exclude (excluded_directory_patterns[cmd], arg,
                   exclude_options (cmd));
    }
}

bool _GL_ATTRIBUTE_CONST
is_device_mode (mode_t m)
{
  return S_ISCHR (m) || S_ISBLK (m) || S_ISSOCK (m) || S_ISFIFO (m);
}

bool _GL_ATTRIBUTE_PURE
skip_devices (bool command_line)
{
  return (devices == SKIP_DEVICES
          || ((devices == READ_COMMAND_LINE_DEVICES) & !command_line));
}

/* Return if ST->st_size is defined.  Assume the file is not a
   symbolic link.  */
bool _GL_ATTRIBUTE_PURE
usable_st_size (struct stat const *st)
{
  return (S_ISREG (st->st_mode) && 0 <= st->st_size) || S_TYPEISSHM (st) || S_TYPEISTMO (st);
}

bool
rlimit_as_limited (void)
{
#ifdef RLIMIT_AS
  struct rlimit aslim;
  return (getrlimit (RLIMIT_AS, &aslim) == 0
          && aslim.rlim_cur != RLIM_INFINITY
          && aslim.rlim_cur < (rlim_t) 4 * 1024 * 1024 * 1024);
#else
  return false;
#endif
}

/* Whether a regular file of status *ST can be searched in chunks.  */
bool _GL_ATTRIBUTE_PURE
can_chunk_reg_file (struct stat const *st)
{
  return (S_ISREG (st->st_mode) && CHUNK_FILE_MIN <= st->st_size
          && (!out_invert || (out_before < 0 && out_after < 0))
          && (eolbyte || !patterns_have_nul)
          && max_count == INTMAX_MAX);
}

void
parse_color_option (char const *arg)
{
  if (!arg)
    {
      color_option = 2;
      return;
    }
  if (!c_strcasecmp (arg, "always")
      || !c_strcasecmp (arg, "yes")
      || !c_strcasecmp (arg, "force"))
    color_option = 1;
  else if (!c_strcasecmp (arg, "never")
           || !c_strcasecmp (arg, "no")
           || !c_strcasecmp (arg, "none"))
    color_option = 0;
  else if (!c_strcasecmp (arg, "auto")
           || !c_strcasecmp (arg, "tty")
           || !c_strcasecmp (arg, "if-tty"))
    color_option = 2;
  else
    die (EXIT_TROUBLE, 0, _("unknown --color argument"));
}

bool
configure_output_and_context_modes (intmax_t default_context,
                                    bool *out_quiet_out,
                                    bool *done_on_match_out)
{
  possibly_tty = false;
  struct stat tmp_stat;
  if (! exit_on_match && fstat (STDOUT_FILENO, &tmp_stat) == 0)
    {
      if (S_ISREG (tmp_stat.st_mode))
        out_stat = tmp_stat;
      else if (S_ISCHR (tmp_stat.st_mode))
        {
          struct stat null_stat;
          if (stat ("/dev/null", &null_stat) == 0
              && SAME_INODE (tmp_stat, null_stat))
            dev_null_output = true;
          else
            possibly_tty = true;
        }
    }

  /* POSIX says -c, -l and -q are mutually exclusive.  In this
     implementation, -q overrides -l and -L, which in turn override -c.  */
  if (exit_on_match | dev_null_output)
    list_files = LISTFILES_NONE;
  if ((exit_on_match | dev_null_output) || list_files != LISTFILES_NONE)
    {
      count_matches = false;
      if (max_count == INTMAX_MAX)
        *done_on_match_out = true;
    }
  *out_quiet_out = count_matches | *done_on_match_out | exit_on_match;

  /* If grep might read its own output, commit output exactly; see
     EXACT_STDOUT.  Otherwise grepdesc refuses to read the output.  */
  bool exact = (S_ISREG (out_stat.st_mode)
                && (*out_quiet_out || list_files != LISTFILES_NONE
                    || max_count <= 1));

  if (out_after < 0)
    out_after = default_context;
  if (out_before < 0)
    out_before = default_context;
  return exact;
}
