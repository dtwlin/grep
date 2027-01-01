/* Buffered stdout/stderr, SGR colors, diagnostics, and per-task TLS state.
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

#ifndef GREP_OUTPUT_H
#define GREP_OUTPUT_H 1

#include <error.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "idx.h"
#include "system.h"

struct membuf
{
  char *data;
  size_t len;
  size_t cap;
};

/* A diagnostic captured while buffering.  It is stored in a membuf as
   this header followed by LEN bytes of text, and must be written to
   stderr after OUTPOS bytes of the same task's buffered output.
   AFTER_SEP tells whether it was issued after the point where a group
   separator decided by the committer would be output (see TASK_SEP).  */
struct errrec
{
  size_t outpos;
  size_t len;
  bool after_sep;
};

/* Thread-local state of the task that the current thread searches.
   Each entry declares a variable of its own.  Do not group them into
   a struct: the addresses of the output buffers escape, and GCC would
   then reload every field of the struct after each byte stored to an
   output buffer.  X (TYPE, NAME, RESET): task_reset executes RESET,
   and GREP_TLS_KEEP lets a task inherit the value.  The variables of
   GREP_TASK_TLS_SAVED are also saved and restored around a nested
   search; see struct search_tls_state.  */
#define GREP_TLS_KEEP ((void) 0)
#define GREP_TASK_TLS_SAVED(X)                                              \
  X (char const *, filename, GREP_TLS_KEEP)                                 \
  X (char const *, cached_filename_ptr, cached_filename_ptr = nullptr)      \
  X (size_t, cached_filename_len, GREP_TLS_KEEP)                            \
  X (char *, bufbeg, GREP_TLS_KEEP)                                         \
  X (char *, buflim, GREP_TLS_KEEP)                                         \
  X (intmax_t, totalcc, totalcc = 0)                                        \
  X (intmax_t, totalnl, GREP_TLS_KEEP)                                      \
  X (char const *, lastnl, lastnl = nullptr)                                \
  X (char *, lastout, lastout = nullptr)                                    \
  X (intmax_t, outleft, outleft = max_count)                                \
  X (intmax_t, pending, pending = 0)                                        \
  X (bool, buffering_enabled, GREP_TLS_KEEP)                                \
  X (bool, defer_fatal_errors, GREP_TLS_KEEP)                               \
  X (char *, tls_fatal_msg,                                                 \
     (free (tls_fatal_msg), tls_fatal_msg = nullptr))                       \
  X (bool, out_quiet, out_quiet = initial_out_quiet)                        \
  X (bool, done_on_match, done_on_match = initial_done_on_match)            \
  X (bool, encoding_error_output, GREP_TLS_KEEP)                            \
  X (int, offset_width, GREP_TLS_KEEP)                                      \
  X (bool, file_used, file_used = false)                                    \
  X (bool, task_had_prtext, task_had_prtext = false)                        \
  X (bool, task_had_prline, task_had_prline = false)                        \
  X (bool, task_sep, task_sep = false)                                      \
  X (bool, task_quiet_exit, task_quiet_exit = false)                        \
  X (bool, tls_errseen, tls_errseen = false)                                \
  X (struct membuf, tls_out, membuf_reset (&tls_out))                       \
  X (struct membuf, tls_err, membuf_reset (&tls_err))                       \
  X (struct membuf, tls_big, membuf_reset (&tls_big))
#define GREP_TASK_TLS_UNSAVED(X)                                            \
  X (bool, tls_deferred, tls_deferred = false)                              \
  X (bool, search_post_grep, search_post_grep = false)                      \
  X (intmax_t, search_post_count, search_post_count = 0)

#define GREP_TLS_EXTERN(type, name, reset) extern _Thread_local type name;
GREP_TASK_TLS_SAVED (GREP_TLS_EXTERN)
GREP_TASK_TLS_UNSAVED (GREP_TLS_EXTERN)
#undef GREP_TLS_EXTERN

typedef char const *(*filename_resolver_fn) (void);

extern _Thread_local bool tls_may_defer;
extern _Thread_local filename_resolver_fn tls_filename_resolver;

extern bool exact_stdout;
extern int stdout_errno;
extern _Atomic bool skip_clean_up_stdout;
extern bool global_used;
extern bool errseen;
extern bool overall_status;

extern char const *selected_match_color;
extern char const *context_match_color;
extern char const *line_num_color;
extern char const *byte_num_color;
extern char const *selected_line_color;
extern char const *context_line_color;

/* Saved thread-local search and buffering state when a thread
   temporarily switches to a nested search or stream-slice commit.  */
struct search_tls_state
{
#define GREP_TLS_FIELD(type, name, reset) type name;
  GREP_TASK_TLS_SAVED (GREP_TLS_FIELD)
#undef GREP_TLS_FIELD
};

static inline void
save_search_tls (struct search_tls_state *s)
{
#define GREP_TLS_SAVE(type, name, reset) s->name = name;
  GREP_TASK_TLS_SAVED (GREP_TLS_SAVE)
#undef GREP_TLS_SAVE
}

static inline void
restore_search_tls (struct search_tls_state const *s)
{
#define GREP_TLS_RESTORE(type, name, reset) name = s->name;
  GREP_TASK_TLS_SAVED (GREP_TLS_RESTORE)
#undef GREP_TLS_RESTORE
}

extern void membuf_init (struct membuf *mb, size_t initial_cap);
extern void membuf_reset (struct membuf *mb);
extern void membuf_free (struct membuf *mb);

extern void putchar_errno (int c);
extern void fwrite_errno (void const *ptr, idx_t size, idx_t nmemb);
extern void fflush_errno (void);

extern void pr_sgr_start (char const *s);
extern void pr_sgr_end (char const *s);
extern void pr_sgr_start_if (char const *s);
extern void pr_sgr_end_if (char const *s);
extern void setup_color_options (void);

extern char *format_message_l (char *buf, size_t bufsize,
                               char const *fmt, ...)
  _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (3, 4);
extern char *diagnostic_text (int errnum, char const *msg, size_t *lenp);
extern void errrec_add (struct membuf *mb, size_t outpos, bool after_sep,
                        char const *text, size_t len);
extern void task_error_buffered (int errnum, char const *fmt, ...)
  _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (2, 3);
extern void suppressible_error (int errnum);
extern void clean_up_stdout (void);
extern _Noreturn void die_write_error (void);

#define task_error(errnum, ...) \
  do { \
    if (buffering_enabled) \
      task_error_buffered ((errnum), __VA_ARGS__); \
    else \
      error (0, (errnum), __VA_ARGS__); \
  } while (0)

extern void print_group_separator (void);
extern bool need_group_separator (bool had_prtext, bool sep)
  _GL_ATTRIBUTE_PURE;
extern void commit_output (char const *out, size_t outlen, char const *err,
                           size_t errlen, size_t const *big, size_t nbig,
                           bool sep, bool had_prline);
extern void task_reset (void);

extern int compute_offset_width (struct stat const *st) _GL_ATTRIBUTE_PURE;
extern void print_filename (void);
extern void print_sep (char sep);
extern void print_offset (intmax_t pos, char const *color);
extern void print_file_count (intmax_t count);
extern void print_listed_file (bool status);

#endif /* GREP_OUTPUT_H */
