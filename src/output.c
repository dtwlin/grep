/* Buffered stdout/stderr, SGR colors, diagnostics, and per-task TLS.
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
#include <signal.h>
#include <stdarg.h>
#include <stdckdint.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __GLIBC__
# include <stdio_ext.h>
#endif

#include "system.h"
#include "c-ctype.h"
#include "closeout.h"
#include "colorize.h"
#include "die.h"
#include "options.h"
#include "output.h"
#include <search.h>
#include "xalloc.h"

#define GREP_TLS_DEFINE(type, name, reset) _Thread_local type name;
GREP_TASK_TLS_SAVED (GREP_TLS_DEFINE)
GREP_TASK_TLS_UNSAVED (GREP_TLS_DEFINE)
#undef GREP_TLS_DEFINE

_Thread_local bool tls_may_defer;
_Thread_local filename_resolver_fn tls_filename_resolver;

bool exact_stdout;
enum { BIG_WRITE_MIN = 128 };
int stdout_errno;
_Atomic bool skip_clean_up_stdout;
static _Atomic bool write_error_dying;
bool global_used;
bool errseen;
bool overall_status = true;

/* The context and logic for choosing default --color screen attributes
   (foreground and background colors, etc.) are the following.
      -- There are eight basic colors available, each with its own
         nominal luminosity to the human eye and foreground/background
         codes (black [0 %, 30/40], blue [11 %, 34/44], red [30 %, 31/41],
         magenta [41 %, 35/45], green [59 %, 32/42], cyan [70 %, 36/46],
         yellow [89 %, 33/43], and white [100 %, 37/47]).
      -- Sometimes, white as a background is actually implemented using
         a shade of light gray, so that a foreground white can be visible
         on top of it (but most often not).
      -- Sometimes, black as a foreground is actually implemented using
         a shade of dark gray, so that it can be visible on top of a
         background black (but most often not).
      -- Sometimes, more colors are available, as extensions.
      -- Other attributes can be selected/deselected (bold [1/22],
         underline [4/24], standout/inverse [7/27], blink [5/25], and
         invisible/hidden [8/28]).  They are sometimes implemented by
         using colors instead of what their names imply; e.g., bold is
         often achieved by using brighter colors.  In practice, only bold
         is really available to us, underline sometimes being mapped by
         the terminal to some strange color choice, and standout best
         being left for use by downstream programs such as less(1).
      -- We cannot assume that any of the extensions or special features
         are available for the purpose of choosing defaults for everyone.
      -- The most prevalent default terminal backgrounds are pure black
         and pure white, and are not necessarily the same shades of
         those as if they were selected explicitly with SGR sequences.
         Some terminals use dark or light pictures as default background,
         but those are covered over by an explicit selection of background
         color with an SGR sequence; their users will appreciate their
         background pictures not be covered like this, if possible.
      -- Some uses of colors attributes is to make some output items
         more understated (e.g., context lines); this cannot be achieved
         by changing the background color.
      -- For these reasons, the grep color defaults should strive not
         to change the background color from its default, unless it's
         for a short item that should be highlighted, not understated.
      -- The grep foreground color defaults (without an explicitly set
         background) should provide enough contrast to be readable on any
         terminal with either a black (dark) or white (light) background.
         This only leaves red, magenta, green, and cyan (and their bold
         counterparts) and possibly bold blue.  */
/* The color strings used for matched text.
   The user can overwrite them using the GREP_COLORS environment variable.  */
const char *selected_match_color = "01;31";	/* bold red */
const char *context_match_color  = "01;31";	/* bold red */

/* Other colors.  Defaults look damn good.  */
static const char *filename_color = "35";	/* magenta */
const char *line_num_color = "32";	/* green */
const char *byte_num_color = "32";	/* green */
static const char *sep_color      = "36";	/* cyan */
const char *selected_line_color = "";	/* default color pair */
const char *context_line_color  = "";	/* default color pair */

/* Select Graphic Rendition (SGR, "\33[...m") strings.  */
/* Also Erase in Line (EL) to Right ("\33[K") by default.  */
/*    Why have EL to Right after SGR?
         -- The behavior of line-wrapping when at the bottom of the
            terminal screen and at the end of the current line is often
            such that a new line is introduced, entirely cleared with
            the current background color which may be different from the
            default one (see the boolean back_color_erase terminfo(5)
            capability), thus scrolling the display by one line.
            The end of this new line will stay in this background color
            even after reverting to the default background color with
            "\33[m', unless it is explicitly cleared again with "\33[K"
            (which is the behavior the user would instinctively expect
            from the whole thing).  There may be some unavoidable
            background-color flicker at the end of this new line because
            of this (when timing with the monitor's redraw is just right).
         -- The behavior of HT (tab, "\t") is usually the same as that of
            Cursor Forward Tabulation (CHT) with a default parameter
            of 1 ("\33[I"), i.e., it performs pure movement to the next
            tab stop, without any clearing of either content or screen
            attributes (including background color); try
               printf 'asdfqwerzxcv\rASDF\tZXCV\n'
            in a bash(1) shell to demonstrate this.  This is not what the
            user would instinctively expect of HT (but is ok for CHT).
            The instinctive behavior would include clearing the terminal
            cells that are skipped over by HT with blank cells in the
            current screen attributes, including background color;
            the boolean dest_tabs_magic_smso terminfo(5) capability
            indicates this saner behavior for HT, but only some rare
            terminals have it (although it also indicates a special
            glitch with standout mode in the Teleray terminal for which
            it was initially introduced).  The remedy is to add "\33K"
            after each SGR sequence, be it START (to fix the behavior
            of any HT after that before another SGR) or END (to fix the
            behavior of an HT in default background color that would
            follow a line-wrapping at the bottom of the screen in another
            background color, and to complement doing it after START).
            Piping grep's output through a pager such as less(1) avoids
            any HT problems since the pager performs tab expansion.

      Generic disadvantages of this remedy are:
         -- Some very rare terminals might support SGR but not EL (nobody
            will use "grep --color" on a terminal that does not support
            SGR in the first place).
         -- Having these extra control sequences might somewhat complicate
            the task of any program trying to parse "grep --color"
            output in order to extract structuring information from it.
      A specific disadvantage to doing it after SGR START is:
         -- Even more possible background color flicker (when timing
            with the monitor's redraw is just right), even when not at the
            bottom of the screen.
      There are no additional disadvantages specific to doing it after
      SGR END.

      It would be impractical for GNU grep to become a full-fledged
      terminal program linked against ncurses or the like, so it will
      not detect terminfo(5) capabilities.  */
static const char *sgr_start = "\33[%sm\33[K";
static const char *sgr_end   = "\33[m\33[K";

static void fputs_errno (char const *s);
static void printf_errno (char const *format, ...)
  _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (1, 2);

/* SGR utility functions.  */
void
pr_sgr_start (char const *s)
{
  if (*s)
    printf_errno (sgr_start, s);
}
void
pr_sgr_end (char const *s)
{
  if (*s)
    fputs_errno (sgr_end);
}
void
pr_sgr_start_if (char const *s)
{
  if (color_option)
    pr_sgr_start (s);
}
void
pr_sgr_end_if (char const *s)
{
  if (color_option)
    pr_sgr_end (s);
}

struct color_cap
  {
    const char *name;
    const char **var;
    void (*fct) (void);
  };

static void
color_cap_mt_fct (void)
{
  /* Our caller just set selected_match_color.  */
  context_match_color = selected_match_color;
}

static void
color_cap_rv_fct (void)
{
  /* By this point, it was 1 (or already -1).  */
  color_option = -1;  /* That's still != 0.  */
}

static void
color_cap_ne_fct (void)
{
  sgr_start = "\33[%sm";
  sgr_end   = "\33[m";
}

/* For GREP_COLORS.  */
static const struct color_cap color_dict[] =
  {
    { "mt", &selected_match_color, color_cap_mt_fct }, /* both ms/mc */
    { "ms", &selected_match_color, nullptr }, /* selected matched text */
    { "mc", &context_match_color,  nullptr }, /* context matched text */
    { "fn", &filename_color,       nullptr }, /* filename */
    { "ln", &line_num_color,       nullptr }, /* line number */
    { "bn", &byte_num_color,       nullptr }, /* byte (sic) offset */
    { "se", &sep_color,            nullptr }, /* separator */
    { "sl", &selected_line_color,  nullptr }, /* selected lines */
    { "cx", &context_line_color,   nullptr }, /* context lines */
    { "rv", nullptr,               color_cap_rv_fct }, /* -v reverses sl/cx */
    { "ne", nullptr,               color_cap_ne_fct }, /* no EL on SGR_* */
    { nullptr, nullptr,            nullptr }
  };

static char *grep_colors_buf;

/* Parse GREP_COLORS.  The default would look like:
     GREP_COLORS='ms=01;31:mc=01;31:sl=:cx=:fn=35:ln=32:bn=32:se=36'
   with boolean capabilities (ne and rv) unset (i.e., omitted).
   No character escaping is needed or supported.  */
static void
parse_grep_colors (void)
{
  const char *p;
  char *buf;
  char *q;
  char *name;
  char *val;
  bool buf_used = false;

  p = getenv ("GREP_COLORS"); /* Plural! */
  if (!p || *p == '\0')
    return;

  /* Work off a writable copy.  */
  buf = q = xstrdup (p);

  name = q;
  val = nullptr;
  /* From now on, be well-formed or you're gone.  */
  for (;;)
    if (*q == ':' || *q == '\0')
      {
        char c = *q;
        struct color_cap const *cap;

        *q++ = '\0'; /* Terminate name or val.  */
        /* Empty name without val (empty cap)
         * won't match and will be ignored.  */
        for (cap = color_dict; cap->name; cap++)
          if (STREQ (cap->name, name))
            break;
        /* If name unknown, go on for forward compatibility.  */
        if (cap->var)
          {
            if (val)
              {
                *(cap->var) = val;
                buf_used = true;
                if (cap->fct)
                  cap->fct ();
              }
          }
        else if (cap->fct)
          {
            if (val)
              goto done;
            cap->fct ();
          }
        if (c == '\0')
          goto done;
        name = q;
        val = nullptr;
      }
    else if (*q == '=')
      {
        if (q == name || val)
          goto done;
        *q++ = '\0'; /* Terminate name.  */
        val = q; /* Can be the empty string.  */
      }
    else if (!val)
      q++; /* Accumulate name.  */
    else if (*q == ';' || c_isdigit (*q))
      q++; /* Accumulate val.  Protect the terminal from being sent crap.  */
    else
      goto done;

 done:
  if (buf_used)
    {
      free (grep_colors_buf);
      grep_colors_buf = buf;
    }
  else
    free (buf);
}

void
setup_color_options (void)
{
  if (color_option == 2)
    color_option = possibly_tty && should_colorize () && isatty (STDOUT_FILENO);
  init_colorize ();

  if (color_option)
    {
      /* Legacy.  */
      char *userval = getenv ("GREP_COLOR");
      if (userval && *userval)
        for (char *q = userval; *q == ';' || c_isdigit (*q); q++)
          if (!q[1])
            {
              selected_match_color = context_match_color = userval;
              break;
            }

      /* New GREP_COLORS has priority.  */
      parse_grep_colors ();

      /* Warn if GREP_COLOR has an effect, since it's deprecated.  */
      if (selected_match_color == userval || context_match_color == userval)
        error (0, 0, _("warning: GREP_COLOR='%s' is deprecated;"
                       " use GREP_COLORS='mt=%s'"),
               userval, userval);
    }
}

void
membuf_init (struct membuf *mb, size_t initial_cap)
{
  mb->data = xmalloc (initial_cap);
  mb->len = 0;
  mb->cap = initial_cap;
}

void
membuf_reset (struct membuf *mb)
{
  mb->len = 0;
}

static void
membuf_append (struct membuf *mb, void const *src, size_t n)
{
  if (n == 0)
    return;
  if (mb->len + n > mb->cap)
    {
      size_t new_cap = MAX (mb->cap * 2, mb->len + n + 65536);
      mb->data = xrealloc (mb->data, new_cap);
      mb->cap = new_cap;
    }
  memcpy (mb->data + mb->len, src, n);
  mb->len += n;
}

void
membuf_free (struct membuf *mb)
{
  free (mb->data);
  mb->data = nullptr;
  mb->len = mb->cap = 0;
}

static void
record_stdout_errno (int err)
{
  if (err == EPIPE)
    raise (SIGPIPE);
  stdout_errno = err;
}

void
putchar_errno (int c)
{
  if (buffering_enabled)
    {
      char ch = (char) c;
      membuf_append (&tls_out, &ch, 1);
      return;
    }
  if (putchar (c) < 0)
    record_stdout_errno (errno);
}

/* Record a buffered write of LEN bytes that is about to be appended to
   TLS_OUT, if exact mode needs to know about it.  */
static void
note_big_write (size_t len)
{
  if (exact_stdout && BIG_WRITE_MIN <= len)
    {
      size_t rec[2] = { tls_out.len, len };
      membuf_append (&tls_big, rec, sizeof rec);
    }
}

static void
fputs_errno (char const *s)
{
  if (buffering_enabled)
    {
      size_t len = strlen (s);
      note_big_write (len);
      membuf_append (&tls_out, s, len);
      return;
    }
  if (fputs (s, stdout) < 0)
    record_stdout_errno (errno);
}

static void _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (1, 2)
printf_errno (char const *format, ...)
{
  va_list ap;
  va_start (ap, format);
  if (buffering_enabled)
    {
      char buf[512];
      va_list ap2;
      va_copy (ap2, ap);
      int n = vsnprintf (buf, sizeof buf, format, ap);
      if (n >= 0 && (size_t) n < sizeof buf)
        {
          note_big_write ((size_t) n);
          membuf_append (&tls_out, buf, n);
        }
      else if (n >= 0)
        {
          char *dyn = xmalloc (n + 1);
          vsnprintf (dyn, n + 1, format, ap2);
          note_big_write ((size_t) n);
          membuf_append (&tls_out, dyn, n);
          free (dyn);
        }
      va_end (ap2);
    }
  else
    {
      if (vfprintf (stdout, format, ap) < 0)
        record_stdout_errno (errno);
    }
  va_end (ap);
}

void
fwrite_errno (void const *ptr, idx_t size, idx_t nmemb)
{
  if (buffering_enabled)
    {
      size_t total;
      if (!ckd_mul (&total, size, nmemb) && total > 0)
        {
          note_big_write (total);
          membuf_append (&tls_out, ptr, total);
        }
      return;
    }
  if (fwrite (ptr, size, nmemb, stdout) != nmemb)
    record_stdout_errno (errno);
}

void
fflush_errno (void)
{
  if (buffering_enabled)
    return;
  if (fflush (stdout) != 0)
    record_stdout_errno (errno);
}

/* Return the result of formatting FMT and AP as a string.  If it fits
   in BUF of size BUFSIZE, store it there; otherwise allocate it.  */
static char * _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (3, 0)
format_message (char *buf, size_t bufsize, char const *fmt, va_list ap)
{
  va_list ap2;
  va_copy (ap2, ap);
  int n = vsnprintf (buf, bufsize, fmt, ap);
  if (n < 0)
    {
      buf[0] = '\0';
      n = 0;
    }
  else if (bufsize <= (size_t) n)
    {
      buf = ximalloc ((idx_t) n + 1);
      vsnprintf (buf, (size_t) n + 1, fmt, ap2);
    }
  va_end (ap2);
  return buf;
}

/* The program name that error () outputs before each diagnostic.
   glibc uses argv[0] as given; gnulib's replacement uses getprogname.  */
static char const *
diag_program_name (void)
{
#ifdef __GLIBC__
  return program_invocation_name;
#else
  return getprogname ();
#endif
}

/* Return a newly allocated copy of the diagnostic that
   error (0, ERRNUM, "%s", MSG) would output, and store its length into
   *LENP.  */
char *
diagnostic_text (int errnum, char const *msg, size_t *lenp)
{
  char const *prog = diag_program_name ();
  char const *err = errnum ? strerror (errnum) : nullptr;
  size_t proglen = strlen (prog), msglen = strlen (msg);
  size_t errlen = err ? strlen (err) : 0;
  size_t len = proglen + 2 + msglen + (err ? 2 + errlen : 0) + 1;
  char *text = ximalloc (len + 1);
  char *p = mempcpy (text, prog, proglen);
  p = mempcpy (p, ": ", 2);
  p = mempcpy (p, msg, msglen);
  if (err)
    {
      p = mempcpy (p, ": ", 2);
      p = mempcpy (p, err, errlen);
    }
  *p++ = '\n';
  *p = '\0';
  *lenp = len;
  return text;
}


/* Append to MB a record for diagnostic TEXT of length LEN issued after
   OUTPOS bytes of output, and after the deferred group separator if
   AFTER_SEP.  */
void
errrec_add (struct membuf *mb, size_t outpos, bool after_sep,
            char const *text, size_t len)
{
  struct errrec h = { .outpos = outpos, .len = len, .after_sep = after_sep };
  membuf_append (mb, &h, sizeof h);
  membuf_append (mb, text, len);
}

void _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (2, 3)
task_error_buffered (int errnum, char const *fmt, ...)
{
  char buf[1024];
  va_list ap;
  va_start (ap, fmt);
  char *msg = format_message (buf, sizeof buf, fmt, ap);
  va_end (ap);

  size_t len;
  char *text = diagnostic_text (errnum, msg, &len);
  errrec_add (&tls_err, tls_out.len, task_sep, text, len);
  free (text);
  if (msg != buf)
    free (msg);
}


/* Like format_message, but with a variable argument list.  */
char * _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (3, 4)
format_message_l (char *buf, size_t bufsize, char const *fmt, ...)
{
  va_list ap;
  va_start (ap, fmt);
  char *msg = format_message (buf, bufsize, fmt, ap);
  va_end (ap);
  return msg;
}

char const *
input_filename (void)
{
  if (!filename)
    filename = (tls_filename_resolver
                ? tls_filename_resolver ()
                : _("(standard input)"));
  return filename;
}

/* Unless requested, diagnose an error about the input file.  */
void
suppressible_error (int errnum)
{
  if (! suppress_errors)
    task_error (errnum, "%s", input_filename ());
  if (buffering_enabled)
    tls_errseen = true;
  else
    errseen = true;
}

/* If there has already been a write error, don't bother closing
   standard output, as that might elicit a duplicate diagnostic.  */
void
clean_up_stdout (void)
{
  if (! stdout_errno && ! atomic_load (&skip_clean_up_stdout))
    {
      if (fflush (stdout) != 0)
        {
          int err = errno;
          if (err == EPIPE)
            raise (SIGPIPE);
          error (0, err, _("write error"));
          _exit (EXIT_TROUBLE);
        }
      close_stdout ();
    }
}

_Noreturn void
die_write_error (void)
{
  if (stdout_errno == EPIPE)
    raise (SIGPIPE);
  atomic_store (&skip_clean_up_stdout, true);
  if (atomic_exchange (&write_error_dying, true))
    for (;;)
      pause ();
  die (EXIT_TROUBLE, stdout_errno, _("write error"));
}

/* Report a fatal matcher error.  Outside a parallel worker (when
   DEFER_FATAL_ERRORS is false), terminate immediately as die does;
   inside a worker, save the first message in TLS_FATAL_MSG so the
   ordered committer can report it in sequence order.  */
void
grep_fatal_error (char const *fmt, ...)
{
  char buf[1024];
  va_list ap;
  va_start (ap, fmt);
  char *msg = format_message (buf, sizeof buf, fmt, ap);
  va_end (ap);
  if (!defer_fatal_errors)
    die (EXIT_TROUBLE, 0, "%s", msg);
  if (!tls_fatal_msg)
    tls_fatal_msg = (msg == buf) ? xstrdup (buf) : msg;
  else if (msg != buf)
    free (msg);
}

/* Output the group separator, as prtext does.  */
void
print_group_separator (void)
{
  pr_sgr_start_if (sep_color);
  fputs_errno (group_separator);
  pr_sgr_end_if (sep_color);
  putchar_errno ('\n');
}

/* Return true if a task's output needs a leading group separator,
   given what has been output so far.  HAD_PRTEXT tells whether the task
   called prtext at all, and SEP whether its first call left the
   decision to the committer (see TASK_SEP).  Like the static variable
   USED of single-threaded grep, GLOBAL_USED becomes true after any
   prtext call, even one that output nothing.  */
bool _GL_ATTRIBUTE_PURE
need_group_separator (bool had_prtext, bool sep)
{
  return (had_prtext && sep && (0 <= out_before || 0 <= out_after)
          && global_used && group_separator);
}

/* The size of the pieces in which exact mode replays small writes; see
   BIG_WRITE_MIN.  */
static size_t
exact_piece_size (void)
{
#ifdef __GLIBC__
  size_t bufsize = __fbufsize (stdout);
  if (BIG_WRITE_MIN <= bufsize)
    return bufsize - 1;
#endif
  return BIG_WRITE_MIN - 1;
}

/* Write OUT[FROM..TO) to standard output.  BIG[0..2*NBIG) are the
   large writes recorded while buffering, and *BIGI is the index of the
   first one not yet replayed.  */
static void
commit_stdout (char const *out, size_t from, size_t to,
               size_t const *big, size_t nbig, size_t *bigi)
{
  if (!exact_stdout)
    {
      if (from < to && !stdout_errno)
        fwrite_errno (out + from, 1, to - from);
      return;
    }
  while (from < to && !stdout_errno)
    {
      if (*bigi < nbig && big[2 * *bigi] == from)
        {
          size_t len = big[2 * *bigi + 1];
          fwrite_errno (out + from, 1, len);
          from += len;
          ++*bigi;
          continue;
        }
      size_t lim = *bigi < nbig ? MIN (to, big[2 * *bigi]) : to;
      size_t n = MIN (lim - from, exact_piece_size ());
      fwrite_errno (out + from, 1, n);
      from += n;
    }
}

/* Commit output captured by a worker: OUTLEN bytes of standard output
   at OUT, the diagnostic records ERR..ERR+ERRLEN (see struct errrec),
   and the large writes BIG[0..2*NBIG) recorded in exact mode.  Write
   each diagnostic after the output that preceded it, flushing standard
   output first, as error () does.  If SEP, output a group separator
   first.  Buffering must be disabled.  */
void
commit_output (char const *out, size_t outlen, char const *err,
               size_t errlen, size_t const *big, size_t nbig, bool sep,
               bool had_prline)
{
  size_t pos = 0, bigi = 0;
  char const *lim = err + errlen;
  for (char const *p = err; p < lim; )
    {
      struct errrec h;
      memcpy (&h, p, sizeof h);
      char const *text = p + sizeof h;
      bool wrote_stdout = (sep && h.after_sep) || (h.outpos > pos);
      if (sep && h.after_sep)
        {
          print_group_separator ();
          sep = false;
        }
      commit_stdout (out, pos, h.outpos, big, nbig, &bigi);
      pos = h.outpos;
      if (wrote_stdout && stdout_errno && had_prline)
        die_write_error ();
      fflush (stdout);
      fwrite (text, 1, h.len, stderr);
      p = text + h.len;
    }
  bool tail_stdout = sep || (outlen > pos);
  if (sep)
    print_group_separator ();
  commit_stdout (out, pos, outlen, big, nbig, &bigi);
  if (tail_stdout && stdout_errno && had_prline)
    die_write_error ();
}

/* Reset the per-file state of the current thread before searching a
   file into its buffers.  */
void
task_reset (void)
{
#define GREP_TLS_RESET(type, name, reset) reset;
  GREP_TASK_TLS_SAVED (GREP_TLS_RESET)
  GREP_TASK_TLS_UNSAVED (GREP_TLS_RESET)
#undef GREP_TLS_RESET
}


/* Format nonnegative VAL into the end of BUF[0..31], padded with
   leading spaces to at least WIDTH bytes, and return the start
   pointer; store the formatted length in *OUT_LEN.  */
static char *
format_intmax_width (char buf[32], intmax_t val, int width, size_t *out_len)
{
  uintmax_t v = (uintmax_t) val;
  char *p = buf + 32;
  do
    {
      *--p = '0' + (v % 10);
      v /= 10;
    }
  while (v != 0);
  int len = (int) ((buf + 32) - p);
  while (len < width && p > buf)
    {
      *--p = ' ';
      len++;
    }
  *out_len = (size_t) ((buf + 32) - p);
  return p;
}

/* Return the field width for line numbers and byte offsets if
   ALIGN_TABS is enabled, or 0 otherwise.  If ST is non-null and has a
   usable file size, bound the width by ST->st_size; otherwise use
   INTMAX_MAX.  */
int _GL_ATTRIBUTE_PURE
compute_offset_width (struct stat const *st)
{
  if (!align_tabs)
    return 0;
  int width = 0;
  /* Width is log of maximum number.  Line numbers are origin-1.  */
  intmax_t num = st && usable_st_size (st) ? st->st_size : INTMAX_MAX;
  num += out_line && num < INTMAX_MAX;
  do
    width++;
  while ((num /= 10) != 0);
  return width;
}

/* Print the current filename.  */
void
print_filename (void)
{
  pr_sgr_start_if (filename_color);
  char const *fn = input_filename ();
  if (buffering_enabled)
    {
      if (fn != cached_filename_ptr)
        {
          cached_filename_ptr = fn;
          cached_filename_len = strlen (fn);
        }
      note_big_write (cached_filename_len);
      membuf_append (&tls_out, fn, cached_filename_len);
    }
  else
    fputs_errno (fn);
  pr_sgr_end_if (filename_color);
}

/* Print a character separator.  */
void
print_sep (char sep)
{
  pr_sgr_start_if (sep_color);
  putchar_errno (sep);
  pr_sgr_end_if (sep_color);
}

/* Print a line number or a byte offset.  */
void
print_offset (intmax_t pos, const char *color)
{
  pr_sgr_start_if (color);
  char numbuf[32];
  size_t numlen;
  char *numstr = format_intmax_width (numbuf, pos, offset_width, &numlen);
  fwrite_errno (numstr, 1, numlen);
  pr_sgr_end_if (color);
}

/* Print the match count COUNT for the current file, preceded by the
   file name if OUT_FILE.  */
void
print_file_count (intmax_t count)
{
  if (out_file)
    {
      print_filename ();
      if (filename_mask)
        print_sep (SEP_CHAR_SELECTED);
      else
        putchar_errno (0);
    }
  char numbuf[33];
  size_t numlen;
  char *numstr = format_intmax_width (numbuf, count, 0, &numlen);
  numstr[numlen] = '\n';
  fwrite_errno (numstr, 1, numlen + 1);
  if (line_buffered)
    fflush_errno ();
}

/* Print the current file name for -l or -L if STATUS (true when no
   lines matched) matches LIST_FILES.  */
void
print_listed_file (bool status)
{
  if (list_files == (status ? LISTFILES_NONMATCHING : LISTFILES_MATCHING))
    {
      print_filename ();
      putchar_errno ('\n' & filename_mask);
      if (line_buffered)
        fflush_errno ();
    }
}

