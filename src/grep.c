/* grep.c - main driver file for grep.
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
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <uchar.h>

#include "system.h"
#include "argmatch.h"
#include "c-ctype.h"
#include "c-stack.h"
#include "chunksearch.h"
#include "die.h"
#include "exitfail.h"
#include "filesearch.h"
#include "grep-test-hooks.h"
#include "intprops.h"
#include "lookahead.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "parallel.h"
#include "pattern.h"
#include "sc-version.h"
#include <search.h>
#include "stream.h"
#include "version-etc.h"
#include "walk.h"
#include "xalloc.h"
#include "xbinary-io.h"
#include "xstrtol.h"

/* Short options.  */
static char const short_options[] =
"0123456789A:B:C:D:EFGHIPTUVX:abcd:e:f:hiLlm:noqRrsvwxyZz";

/* Non-boolean long options that have no corresponding short equivalents.  */
enum
{
  BINARY_FILES_OPTION = CHAR_MAX + 1,
  COLOR_OPTION,
  EXCLUDE_DIRECTORY_OPTION,
  EXCLUDE_OPTION,
  EXCLUDE_FROM_OPTION,
  GROUP_SEPARATOR_OPTION,
  INCLUDE_OPTION,
  LINE_BUFFERED_OPTION,
  LABEL_OPTION,
  NO_IGNORE_CASE_OPTION
};

/* Long options equivalences. */
static struct option const long_options[] =
{
  {"basic-regexp",    no_argument, nullptr, 'G'},
  {"extended-regexp", no_argument, nullptr, 'E'},
  {"fixed-regexp",    no_argument, nullptr, 'F'},
  {"fixed-strings",   no_argument, nullptr, 'F'},
  {"perl-regexp",     no_argument, nullptr, 'P'},
  {"after-context", required_argument, nullptr, 'A'},
  {"before-context", required_argument, nullptr, 'B'},
  {"binary-files", required_argument, nullptr, BINARY_FILES_OPTION},
  {"byte-offset", no_argument, nullptr, 'b'},
  {"context", required_argument, nullptr, 'C'},
  {"color", optional_argument, nullptr, COLOR_OPTION},
  {"colour", optional_argument, nullptr, COLOR_OPTION},
  {"count", no_argument, nullptr, 'c'},
  {"devices", required_argument, nullptr, 'D'},
  {"directories", required_argument, nullptr, 'd'},
  {"exclude", required_argument, nullptr, EXCLUDE_OPTION},
  {"exclude-from", required_argument, nullptr, EXCLUDE_FROM_OPTION},
  {"exclude-dir", required_argument, nullptr, EXCLUDE_DIRECTORY_OPTION},
  {"file", required_argument, nullptr, 'f'},
  {"files-with-matches", no_argument, nullptr, 'l'},
  {"files-without-match", no_argument, nullptr, 'L'},
  {"group-separator", required_argument, nullptr, GROUP_SEPARATOR_OPTION},
  {"help", no_argument, &show_help, 1},
  {"include", required_argument, nullptr, INCLUDE_OPTION},
  {"ignore-case", no_argument, nullptr, 'i'},
  {"no-ignore-case", no_argument, nullptr, NO_IGNORE_CASE_OPTION},
  {"initial-tab", no_argument, nullptr, 'T'},
  {"label", required_argument, nullptr, LABEL_OPTION},
  {"line-buffered", no_argument, nullptr, LINE_BUFFERED_OPTION},
  {"line-number", no_argument, nullptr, 'n'},
  {"line-regexp", no_argument, nullptr, 'x'},
  {"max-count", required_argument, nullptr, 'm'},

  {"no-filename", no_argument, nullptr, 'h'},
  {"no-group-separator", no_argument, nullptr, GROUP_SEPARATOR_OPTION},
  {"no-messages", no_argument, nullptr, 's'},
  {"null", no_argument, nullptr, 'Z'},
  {"null-data", no_argument, nullptr, 'z'},
  {"only-matching", no_argument, nullptr, 'o'},
  {"quiet", no_argument, nullptr, 'q'},
  {"recursive", no_argument, nullptr, 'r'},
  {"dereference-recursive", no_argument, nullptr, 'R'},
  {"regexp", required_argument, nullptr, 'e'},
  {"invert-match", no_argument, nullptr, 'v'},
  {"silent", no_argument, nullptr, 'q'},
  {"text", no_argument, nullptr, 'a'},
  {"binary", no_argument, nullptr, 'U'},
  {"version", no_argument, nullptr, 'V'},
  {"with-filename", no_argument, nullptr, 'H'},
  {"word-regexp", no_argument, nullptr, 'w'},
  {nullptr, 0, nullptr, 0}
};

/* Define flags declared in grep.h. */

/* How to handle directories.  */
static char const *const directories_args[] =
{
  "read", "recurse", "skip", nullptr
};
static enum directories_type const directories_types[] =
{
  READ_DIRECTORIES, RECURSE_DIRECTORIES, SKIP_DIRECTORIES
};
ARGMATCH_VERIFY (directories_args, directories_types);


/* Convert STR to a nonnegative integer, storing the result in *OUT.
   STR must be a valid context length argument; report an error if it
   isn't.  Silently ceiling *OUT at the maximum value, as that is
   practically equivalent to infinity for grep's purposes.  */
static void
context_length_arg (char const *str, intmax_t *out)
{
  switch (xstrtoimax (str, nullptr, 10, out, ""))
    {
    case LONGINT_OK:
    case LONGINT_OVERFLOW:
      if (0 <= *out)
        break;
      FALLTHROUGH;
    default:
      die (EXIT_TROUBLE, 0, "%s: %s", str,
           _("invalid context length argument"));
    }
}

_Noreturn void usage (int);
void
usage (int status)
{
  if (status != 0)
    {
      fprintf (stderr, _("Usage: %s [OPTION]... PATTERNS [FILE]...\n"),
               getprogname ());
      fprintf (stderr, _("Try '%s --help' for more information.\n"),
               getprogname ());
    }
  else
    {
      printf (_("Usage: %s [OPTION]... PATTERNS [FILE]...\n"), getprogname ());
      printf (_("Search for PATTERNS in each FILE.\n"));
      printf (_("\
Example: %s -i 'hello world' menu.h main.c\n\
PATTERNS can contain multiple patterns separated by newlines.\n\
\n\
Pattern selection and interpretation:\n"), getprogname ());
      printf (_("\
  -E, --extended-regexp     PATTERNS are extended regular expressions\n\
  -F, --fixed-strings       PATTERNS are strings\n\
  -G, --basic-regexp        PATTERNS are basic regular expressions\n\
  -P, --perl-regexp         PATTERNS are Perl regular expressions\n"));
  /* -X is deliberately undocumented.  */
      printf (_("\
  -e, --regexp=PATTERNS     use PATTERNS for matching\n\
  -f, --file=FILE           take PATTERNS from FILE\n\
  -i, --ignore-case         ignore case distinctions in patterns and data\n\
      --no-ignore-case      do not ignore case distinctions (default)\n\
  -w, --word-regexp         match only whole words\n\
  -x, --line-regexp         match only whole lines\n\
  -z, --null-data           a data line ends in 0 byte, not newline\n"));
      printf (_("\
\n\
Miscellaneous:\n\
  -s, --no-messages         suppress error messages\n\
  -v, --invert-match        select non-matching lines\n\
  -V, --version             display version information and exit\n\
      --help                display this help text and exit\n"));
      printf (_("\
\n\
Output control:\n\
  -m, --max-count=NUM       stop after NUM selected lines\n\
  -b, --byte-offset         print the byte offset with output lines\n\
  -n, --line-number         print line number with output lines\n\
      --line-buffered       flush output on every line\n\
  -H, --with-filename       print file name with output lines\n\
  -h, --no-filename         suppress the file name prefix on output\n\
      --label=LABEL         use LABEL as the standard input file name prefix\n\
"));
      printf (_("\
  -o, --only-matching       show only nonempty parts of lines that match\n\
  -q, --quiet, --silent     suppress all normal output\n\
      --binary-files=TYPE   assume that binary files are TYPE;\n\
                            TYPE is 'binary', 'text', or 'without-match'\n\
  -a, --text                equivalent to --binary-files=text\n\
"));
      printf (_("\
  -I                        equivalent to --binary-files=without-match\n\
  -d, --directories=ACTION  how to handle directories;\n\
                            ACTION is 'read', 'recurse', or 'skip'\n\
  -D, --devices=ACTION      how to handle devices, FIFOs and sockets;\n\
                            ACTION is 'read' or 'skip'\n\
  -r, --recursive           like --directories=recurse\n\
  -R, --dereference-recursive  likewise, but follow all symlinks\n\
"));
      printf (_("\
      --include=GLOB        search only files that match GLOB (a file pattern)"
                "\n\
      --exclude=GLOB        skip files that match GLOB\n\
      --exclude-from=FILE   skip files that match any file pattern from FILE\n\
      --exclude-dir=GLOB    skip directories that match GLOB\n\
"));
      printf (_("\
  -L, --files-without-match  print only names of FILEs with no selected lines\n\
  -l, --files-with-matches  print only names of FILEs with selected lines\n\
  -c, --count               print only a count of selected lines per FILE\n\
  -T, --initial-tab         make tabs line up (if needed)\n\
  -Z, --null                print 0 byte after FILE name\n"));
      printf (_("\
\n\
Context control:\n\
  -B, --before-context=NUM  print NUM lines of leading context\n\
  -A, --after-context=NUM   print NUM lines of trailing context\n\
  -C, --context=NUM         print NUM lines of output context\n\
"));
      printf (_("\
  -NUM                      same as --context=NUM\n\
      --group-separator=SEP  print SEP on line between matches with context\n\
      --no-group-separator  do not print separator for matches with context\n\
      --color[=WHEN],\n\
      --colour[=WHEN]       use markers to highlight the matching strings;\n\
                            WHEN is 'always', 'never', or 'auto'\n\
  -U, --binary              do not strip CR characters at EOL (MSDOS/Windows)\n\
\n"));
      printf (_("\
When FILE is '-', read standard input.  If no FILE is given, read standard\n\
input, but with -r, recursively search the working directory instead.  With\n\
fewer than two FILEs, assume -h.  Exit status is 0 if any line is selected,\n\
1 otherwise; if any error occurs and -q is not given, the exit status is 2.\n"
                ));
      emit_bug_reporting_address ();
    }
  exit (status);
}

/* Get the next non-digit option from ARGC and ARGV.
   Return -1 if there are no more options.
   Process any digit options that were encountered on the way,
   and store the resulting integer into *DEFAULT_CONTEXT.  */
static int
get_nondigit_option (int argc, char *const *argv, intmax_t *default_context)
{
  static int prev_digit_optind = -1;
  int this_digit_optind;
  bool was_digit;
  char buf[INT_BUFSIZE_BOUND (intmax_t) + 4];
  char *p = buf;
  int opt;

  was_digit = false;
  this_digit_optind = optind;
  while (true)
    {
      opt = getopt_long (argc, (char **) argv, short_options,
                         long_options, nullptr);
      if (! c_isdigit (opt))
        break;

      if (prev_digit_optind != this_digit_optind || !was_digit)
        {
          /* Reset to start another context length argument.  */
          p = buf;
        }
      else
        {
          /* Suppress trivial leading zeros, to avoid incorrect
             diagnostic on strings like 00000000000.  */
          p -= buf[0] == '0';
        }

      if (p == buf + sizeof buf - 4)
        {
          /* Too many digits.  Append "..." to make context_length_arg
             complain about "X...", where X contains the digits seen
             so far.  */
          strcpy (p, "...");
          p += 3;
          break;
        }
      *p++ = opt;

      was_digit = true;
      prev_digit_optind = this_digit_optind;
      this_digit_optind = optind;
    }
  if (p != buf)
    {
      *p = '\0';
      context_length_arg (buf, default_context);
    }

  return opt;
}

/* How several threads can search standard input.  */
enum stdin_route { STDIN_ROUTE_QUEUE, STDIN_ROUTE_CHUNK, STDIN_ROUTE_SLICE };

/* Return how several threads can search standard input, and store its
   status in *ST if fstat succeeds.  Callers check POOL_TARGET.  */
static enum stdin_route
classify_stdin_route (struct stat *st)
{
  if (stdin_is_closed || isatty (STDIN_FILENO)
      || fstat (STDIN_FILENO, st) != 0)
    return STDIN_ROUTE_QUEUE;
  if (S_ISREG (st->st_mode))
    return (can_chunk_reg_file (st) && !SAME_INODE (*st, out_stat)
            && lseek (STDIN_FILENO, 0, SEEK_CUR) == 0
            && list_files == LISTFILES_NONE && !exit_on_match
            ? STDIN_ROUTE_CHUNK : STDIN_ROUTE_QUEUE);
  return (out_before < 0 && out_after < 0 && max_count == INTMAX_MAX
          && !initial_done_on_match && !line_buffered && !possibly_tty
          && (eolbyte || !patterns_have_nul)
          && binary_files != WITHOUT_MATCH_BINARY_FILES
          ? STDIN_ROUTE_SLICE : STDIN_ROUTE_QUEUE);
}

/* Return true if FILES will be handled solely by the walker (where the
   main thread participates, so only N - 1 pool workers are needed).  */
static bool
is_pure_walk_invocation (char *const *files, size_t nfiles, bool has_stdin)
{
  if (has_stdin)
    return false;
  if (directories != RECURSE_DIRECTORIES)
    return nfiles >= 16;
  for (char *const *f = files; *f; ++f)
    {
      struct stat st;
      if (stat (*f, &st) != 0 || !S_ISDIR (st.st_mode)
          || skipped_file (*f, true, true))
        return false;
    }
  return true;
}

static void
producer_run (char *const *files)
{
  size_t nfiles = 0;
  bool has_stdin = false;
  for (char *const *f = files; *f; ++f)
    {
      if (STREQ (*f, "-"))
        has_stdin = true;
      nfiles++;
    }
  if (is_pure_walk_invocation (files, nfiles, has_stdin))
    pool_target = configured_threads - 1;
  if (!has_stdin && nfiles >= 16 && configured_threads > 1
      && directories != RECURSE_DIRECTORIES)
    {
      GREP_TEST_ROUTE (WALK_FILES, files[0]);
      walk_run_cmd_files (files, nfiles);
      return;
    }

  for (char *const *f = files; *f; ++f)
    {
      if (STREQ (*f, "-"))
        {
          producer_flush_batch ();
          if (pool_started)
            rob_wait_all_committed ();
          struct stat st;
          switch (configured_threads > 1 ? classify_stdin_route (&st)
                  : STDIN_ROUTE_QUEUE)
            {
            case STDIN_ROUTE_CHUNK:
              GREP_TEST_ROUTE (STDIN_CHUNK, label);
              chunked_grep_fd (STDIN_FILENO, false, label ? label : _("(standard input)"), &st);
              rob_wait_all_committed ();
              break;
            case STDIN_ROUTE_SLICE:
              GREP_TEST_ROUTE (STDIN_SLICE, label);
              stream_slicer_stdin ();
              break;
            case STDIN_ROUTE_QUEUE:
              GREP_TEST_ROUTE (STDIN_QUEUE, label);
              producer_enqueue_stdin ();
              break;
            }
        }
      else
        {
          struct stat st;
          if (stat (*f, &st) == 0
              && !skipped_file (*f, true, S_ISDIR (st.st_mode) != 0))
            {
              if (S_ISDIR (st.st_mode) && directories == RECURSE_DIRECTORIES)
                {
                  char *const *f_end = f + 1;
                  while (*f_end)
                    {
                      struct stat st_next;
                      if (stat (*f_end, &st_next) == 0 && S_ISDIR (st_next.st_mode)
                          && !skipped_file (*f_end, true, true))
                        f_end++;
                      else
                        break;
                    }
                  GREP_TEST_ROUTE (WALK_DIRS, *f);
                  walk_run_dirs (f, f_end - f);
                  f = f_end - 1;
                }
              else if (configured_threads > 1 && can_chunk_reg_file (&st))
                {
                  GREP_TEST_ROUTE (FILE_CHUNK, *f);
                  chunked_grep_file (*f, &st);
                }
              else
                {
                  GREP_TEST_ROUTE (FILE_QUEUE, *f);
                  producer_enqueue_file (*f, true, true);
                }
            }
          else
            {
              GREP_TEST_ROUTE (FILE_QUEUE, *f);
              producer_enqueue_file (*f, true, true);
            }
        }
    }
  producer_flush_batch ();
}

static void
print_version_info (void)
{
  version_etc (stdout, getprogname (), PACKAGE_NAME, VERSION,
               (char *) nullptr);
  puts (_("Written by Mike Haertel and others; see\n"
          "<https://git.savannah.gnu.org/cgit/grep.git/tree/AUTHORS>."));
#if HAVE_LIBPCRE
  Pprint_version ();
#else
  putchar ('\n');
#endif
#if defined __AVX2__
  char const *simd = "AVX2";
#else
  char const *simd = "SWAR";
#endif
  int nthreads = get_num_threads ();
  printf (_("Supercharged grep %s (up to %d %s, %s)"
            " <https://github.com/dtwlin/grep>\n"),
          SUPERCHARGED_VERSION,
          nthreads, nthreads == 1 ? "thread" : "threads", simd);
}

/* Return how many threads fit in LIM bytes of memory, but at least one.
   Each worker thread reserves a stack, a read buffer, and a per-thread
   allocator arena (typically 64 MiB on 64-bit glibc).  */
static int
threads_within (rlim_t lim)
{
  return (lim == RLIM_INFINITY ? INT_MAX
          : MAX (1, MIN (INT_MAX, lim / (128 * 1024 * 1024))));
}

/* Return how many threads grep may use.  */
static int
usable_threads (void)
{
  int nthreads = get_num_threads ();
  struct rlimit lim;

  /* Each thread may hold a file open, so stay well within the limit
     on open files.  */
  if (getrlimit (RLIMIT_NOFILE, &lim) == 0 && lim.rlim_cur != RLIM_INFINITY)
    nthreads = MIN (nthreads, MAX (1, ((long) lim.rlim_cur - 16) / 2));

#ifdef RLIMIT_AS
  if (getrlimit (RLIMIT_AS, &lim) == 0)
    nthreads = MIN (nthreads, threads_within (lim.rlim_cur));
#endif
  if (getrlimit (RLIMIT_DATA, &lim) == 0)
    nthreads = MIN (nthreads, threads_within (lim.rlim_cur));
  return nthreads;
}

/* Whether threads may look ahead for a match in FILES, which this
   thread alone searches: skipping lines that match nothing and have no
   null byte must leave the output the same.  Without a maximum count,
   large files are searched in chunks instead.

   The lookahead also searches lines that serial grep would not get to.
   There, fixed strings can do no harm.  But with a back-reference, a line
   past the match could overflow a worker's stack.  And with -I, serial
   grep gives up at a null byte before it searches the lines that it read
   together with it, whereas the lookahead might fail or hang on them.

   Each worker compiles a regular expression again.  For a long one, this
   would take much time and memory, and for thousands of nested parentheses
   more stack than a worker has.  */
static bool
can_look_ahead (char *const *files)
{
  return (max_count < INTMAX_MAX
          && files[0] && !files[1] && !STREQ (*files, "-")
          && eolbyte && skip_empty_lines && !patterns_have_nul
          && !out_invert && out_before < 0 && out_after < 0
          && !exit_on_match && !count_matches
          && list_files == LISTFILES_NONE
          && (using_fgrep_matcher ()
              || (binary_files != WITHOUT_MATCH_BINARY_FILES
                  && matcher_pattern_bytes () <= 4096
                  && !matcher_has_backrefs ())));
}

/* A lookahead_fn that counts the usable threads first: that takes
   system calls, which a search that ends early should not pay for.  */
static bool
look_ahead_with_pool (int fd, struct stat const *st, off_t beg,
                      struct lookahead_result *res)
{
  int nthreads = usable_threads ();
  if (nthreads <= 1)
    return false;
  pool_target = nthreads;
  return look_ahead (fd, st, beg, res);
}

static int
compute_worker_threads (char *const *files)
{
  /* Look at standard input only if it is the only operand, and at most
     once at a single other operand.  */
  bool single_operand = files[0] && !files[1];
  bool is_single_stdin = single_operand && STREQ (*files, "-");
  bool can_parallelize_stdin = false;
  if (is_single_stdin)
    {
      /* If standard input cannot even be examined (e.g., it is closed),
         let single-threaded grep diagnose it.  STDIN_IS_CLOSED is not
         set yet; a closed standard input fails fstat here.  */
      struct stat in_st;
      can_parallelize_stdin = (classify_stdin_route (&in_st)
                               != STDIN_ROUTE_QUEUE);
    }
  bool is_single_large_file = false;
  bool is_dir_recurse = false;
  struct stat tmp_st;
  if (single_operand && !is_single_stdin && stat (*files, &tmp_st) == 0
      && !skipped_file (*files, true, S_ISDIR (tmp_st.st_mode) != 0))
    {
      is_single_large_file = can_chunk_reg_file (&tmp_st);
      is_dir_recurse = (directories == RECURSE_DIRECTORIES
                        && S_ISDIR (tmp_st.st_mode));
    }

  /* Search single-threaded if an operand is the output file that grep
     will read; directory traversals defer such a file instead.  */
  bool output_is_operand = false;
  if (exact_stdout)
    for (char *const *f = files; *f; f++)
      {
        struct stat st;
        if ((STREQ (*f, "-") ? fstat (STDIN_FILENO, &st) : stat (*f, &st)) == 0
            && S_ISREG (st.st_mode) && SAME_INODE (st, out_stat))
          output_is_operand = true;
      }

  /* A maximum count applies to each file separately, so files can be
     searched in parallel even then, but not in chunks.  */
  bool serial = (output_is_operand
                 || (max_count < INTMAX_MAX && single_operand
                     && !is_dir_recurse)
                 || (is_single_stdin && !can_parallelize_stdin)
                 || (single_operand && !is_single_stdin
                     && !is_single_large_file && !is_dir_recurse));

  /* Count the usable processors only if threads could help.  */
  return serial ? 1 : usable_threads ();
}


/* Parse command-line options from ARGC/ARGV, updating pattern buffers and
   mode flags.  */
static void
parse_grep_options (int argc, char **argv, char **keys_inout,
                    idx_t *keycc_inout, idx_t *keyalloc_inout,
                    int *matcher_inout, int *filename_option_inout,
                    int *last_recursive_inout, intmax_t *default_context_inout)
{
  int opt;
  int prev_optind;

  while (prev_optind = optind,
         (opt = get_nondigit_option (argc, argv, default_context_inout)) != -1)
    switch (opt)
      {
      case 'A':
        context_length_arg (optarg, &out_after);
        break;

      case 'B':
        context_length_arg (optarg, &out_before);
        break;

      case 'C':
        context_length_arg (optarg, default_context_inout);
        break;

      case 'D':
        if (STREQ (optarg, "read"))
          devices = READ_DEVICES;
        else if (STREQ (optarg, "skip"))
          devices = SKIP_DEVICES;
        else
          die (EXIT_TROUBLE, 0, _("unknown devices method"));
        break;

      case 'E':
        *matcher_inout = setmatcher ("egrep", *matcher_inout);
        break;

      case 'F':
        *matcher_inout = setmatcher ("fgrep", *matcher_inout);
        break;

      case 'P':
        *matcher_inout = setmatcher ("perl", *matcher_inout);
        break;

      case 'G':
        *matcher_inout = setmatcher ("grep", *matcher_inout);
        break;

      case 'X': /* undocumented on purpose */
        *matcher_inout = setmatcher (optarg, *matcher_inout);
        break;

      case 'H':
        *filename_option_inout = 1;
        break;

      case 'I':
        binary_files = WITHOUT_MATCH_BINARY_FILES;
        break;

      case 'T':
        align_tabs = true;
        break;

      case 'U':
        if (O_BINARY)
          binary = true;
        break;

      case 'V':
        show_version = true;
        break;

      case 'a':
        binary_files = TEXT_BINARY_FILES;
        break;

      case 'b':
        out_byte = true;
        break;

      case 'c':
        count_matches = true;
        break;

      case 'd':
        directories = XARGMATCH ("--directories", optarg,
                                 directories_args, directories_types);
        if (directories == RECURSE_DIRECTORIES)
          *last_recursive_inout = prev_optind;
        break;

      case 'e':
        append_pattern_option_e (keys_inout, keycc_inout, keyalloc_inout,
                                 optarg);
        break;

      case 'f':
        append_pattern_option_f (keys_inout, keycc_inout, keyalloc_inout,
                                 optarg);
        break;

      case 'h':
        *filename_option_inout = -1;
        break;

      case 'i':
      case 'y':
        match_icase = true;
        break;

      case NO_IGNORE_CASE_OPTION:
        match_icase = false;
        break;

      case 'L':
        list_files = LISTFILES_NONMATCHING;
        break;

      case 'l':
        list_files = LISTFILES_MATCHING;
        break;

      case 'm':
        switch (xstrtoimax (optarg, nullptr, 10, &max_count, ""))
          {
          case LONGINT_OK:
          case LONGINT_OVERFLOW:
            break;

          default:
            die (EXIT_TROUBLE, 0, _("invalid max count"));
          }
        if (max_count < 0)
          max_count = INTMAX_MAX;
        break;

      case 'n':
        out_line = true;
        break;

      case 'o':
        only_matching = true;
        break;

      case 'q':
        exit_on_match = true;
        break;

      case 'R':
        fts_options = basic_fts_options | FTS_LOGICAL;
        FALLTHROUGH;
      case 'r':
        directories = RECURSE_DIRECTORIES;
        *last_recursive_inout = prev_optind;
        break;

      case 's':
        suppress_errors = true;
        break;

      case 'v':
        out_invert = true;
        break;

      case 'w':
        wordinit ();
        match_words = true;
        break;

      case 'x':
        match_lines = true;
        break;

      case 'Z':
        filename_mask = 0;
        break;

      case 'z':
        eolbyte = '\0';
        break;

      case BINARY_FILES_OPTION:
        if (STREQ (optarg, "binary"))
          binary_files = BINARY_BINARY_FILES;
        else if (STREQ (optarg, "text"))
          binary_files = TEXT_BINARY_FILES;
        else if (STREQ (optarg, "without-match"))
          binary_files = WITHOUT_MATCH_BINARY_FILES;
        else
          die (EXIT_TROUBLE, 0, _("unknown binary-files type"));
        break;

      case COLOR_OPTION:
        parse_color_option (optarg);
        break;

      case EXCLUDE_OPTION:
      case INCLUDE_OPTION:
        add_file_exclude_pattern (opt == INCLUDE_OPTION, optarg);
        break;

      case EXCLUDE_FROM_OPTION:
        add_exclude_from_file (optarg);
        break;

      case EXCLUDE_DIRECTORY_OPTION:
        add_dir_exclude_pattern (optarg);
        break;

      case GROUP_SEPARATOR_OPTION:
        group_separator = optarg;
        break;

      case LINE_BUFFERED_OPTION:
        line_buffered = true;
        break;

      case LABEL_OPTION:
        label = optarg;
        break;

      case 0:
        /* long options */
        break;

      default:
        usage (EXIT_TROUBLE);
      }

  options_finalize_excludes ();
}


int
main (int argc, char **argv)
{
  char *keys = nullptr;
  idx_t keycc = 0, keyalloc = 0;
  int matcher = -1;
  int last_recursive = 0;
  intmax_t default_context = -1;
  int filename_option = 0;

  exit_failure = EXIT_TROUBLE;
  initialize_main (&argc, &argv);

  eolbyte = '\n';
  filename_mask = ~0;
  max_count = INTMAX_MAX;
  out_after = out_before = -1;
  only_matching = false;

  /* Internationalization. */
#if defined HAVE_SETLOCALE
  setlocale (LC_ALL, "");
#endif
#if defined ENABLE_NLS
  bindtextdomain (PACKAGE, LOCALEDIR);
  bindtextdomain ("gnulib", GNULIB_LOCALEDIR);
  textdomain (PACKAGE);
#endif

  init_localeinfo (&localeinfo);

  /* The mbrlen and mbrtowc replacements may cache facts about the
     locale when first called.  Call mbrlen now, so that worker threads
     do not race to fill in the cache.  */
  {
    mbstate_t mbs;
    mbszero (&mbs);
    mbrlen ("", 1, &mbs);
  }

  atexit (clean_up_stdout);
  c_stack_action (nullptr);
#ifdef GREP_TEST_HOOKS
  init_test_delays ();
  init_test_routes ();
  init_test_look_cached ();
  init_test_prefilter ();
#endif

  pattern_table_init ();
  options_init_excludes ();

  parse_grep_options (argc, argv, &keys, &keycc, &keyalloc, &matcher,
                      &filename_option, &last_recursive, &default_context);

  if (show_version)
    {
      print_version_info ();
      return EXIT_SUCCESS;
    }

  if (show_help)
    usage (EXIT_SUCCESS);

  if (keys)
    {
      if (keycc == 0)
        {
          /* No keys were specified (e.g. -f /dev/null).  Match nothing.  */
          out_invert ^= true;
          match_lines = match_words = false;
          keys[keycc++] = '\n';
        }
    }
  else if (optind < argc)
    {
      /* If a command-line regular expression operand starts with '\-',
         skip the '\'.  This suppresses a stray-backslash warning if a
         script uses the non-POSIX "grep '\-x'" to avoid treating
         '-x' as an option.  */
      char const *pat = argv[optind++];
      bool skip_bs = (matcher != F_MATCHER_INDEX
                      && pat[0] == '\\' && pat[1] == '-');

      /* Make a copy so that it can be reallocated or freed later.  */
      keys = xstrdup (pat + skip_bs);
      keycc = pattern_set_single (keys, strlen (keys));
    }
  else
    usage (EXIT_TROUBLE);

  /* Strip trailing newline from keys.  */
  keycc--;

  pattern_table_free ();

  exact_stdout = configure_output_and_context_modes (default_context,
                                                     &out_quiet,
                                                     &done_on_match);

  /* If it is easy to see that matching cannot succeed (e.g., 'grep -f
     /dev/null'), fail without reading the input.  */
  if ((max_count == 0
       || (keycc == 0 && out_invert && !match_lines && !match_words))
      && list_files != LISTFILES_NONMATCHING)
    return EXIT_FAILURE;

  setup_color_options ();
  initialize_unibyte_mask ();
  compile_matcher_and_patterns (matcher, keys, keycc);

  int num_operands = argc - optind;
  out_file = (filename_option == 0 && num_operands <= 1
              ? - (directories == RECURSE_DIRECTORIES)
              : 0 <= filename_option);

  if (binary)
    xset_binary_mode (STDOUT_FILENO, O_BINARY);

  /* Use a 128 KiB static BSS buffer when writing directly to a regular
     file.  configure_output_and_context_modes populates out_stat only
     when !exit_on_match && !possibly_tty && !dev_null_output.  */
  if (S_ISREG (out_stat.st_mode) && !exact_stdout && !line_buffered)
    {
      static char stdout_buf[128 * 1024];
      setvbuf (stdout, stdout_buf, _IOFBF, sizeof stdout_buf);
    }

  /* Prefer sysconf for page size, as getpagesize typically returns int.  */
#ifdef _SC_PAGESIZE
  long psize = sysconf (_SC_PAGESIZE);
#else
  long psize = getpagesize ();
#endif
  if (! (0 < psize && psize <= (IDX_MAX - uword_size) / 2))
    abort ();
  pagesize = psize;
  if (fts_options & FTS_LOGICAL && devices == READ_COMMAND_LINE_DEVICES)
    devices = READ_DEVICES;

  char *const *files;
  if (0 < num_operands)
    files = argv + optind;
  else if (directories == RECURSE_DIRECTORIES && 0 < last_recursive)
    {
      static char *const cwd_only[] = { (char *) ".", nullptr };
      files = cwd_only;
      omit_dot_slash = true;
    }
  else
    {
      static char *const stdin_only[] = { (char *) "-", nullptr };
      files = stdin_only;
    }

  if (out_file < 0)
    {
      struct stat st;
      if (files[0]
          && (STREQ (files[0], "-")
              ? fstat (STDIN_FILENO, &st)
              : stat (files[0], &st)) == 0)
        out_file = !!S_ISDIR (st.st_mode);
      else
        out_file = 0;
    }

  initial_out_quiet = out_quiet;
  initial_done_on_match = done_on_match;

  int nthreads = compute_worker_threads (files);
  configured_threads = nthreads;

  if (nthreads <= 1)
    {
      init_worker_buffer ();
      if (can_look_ahead (files))
        tls_lookahead = look_ahead_with_pool;
      bool status = true;
      do
        {
          GREP_TEST_ROUTE (SERIAL, *files);
          status &= grep_command_line_arg (*files++);
        }
      while (*files);

      if (!pool_started)
        {
          free_primary_compiled_pattern ();
          return errseen ? EXIT_TROUBLE : status;
        }
      overall_status = status;
    }
  else
    {
      stdin_is_closed = fcntl (STDIN_FILENO, F_GETFD) < 0 && errno == EBADF;
      if (stdin_is_closed)
        fcntl (-1, F_DUPFD_CLOEXEC, 0);
      pool_target = nthreads;
      walk_max_workers = nthreads - 1;
      producer_run (files);
    }
#ifndef __has_feature
# define __has_feature(x) 0
#endif
#if (defined GREP_ALLOW_FAST_EXIT && !defined GREP_TEST_HOOKS                 \
     && !defined __SANITIZE_ADDRESS__ && !defined __SANITIZE_THREAD__         \
     && !defined __SANITIZE_UNDEFINED__                                       \
     && !__has_feature (address_sanitizer)                                    \
     && !__has_feature (thread_sanitizer)                                     \
     && !__has_feature (memory_sanitizer)                                     \
     && !__has_feature (undefined_behavior_sanitizer))
  if (pool_flush_for_fast_exit ())
    {
      fflush (stderr);
      clean_up_stdout ();
      _exit (errseen ? EXIT_TROUBLE : overall_status);
    }
#endif
  finish_worker_pool ();
  stream_cleanup ();

  return errseen ? EXIT_TROUBLE : overall_status;
}
