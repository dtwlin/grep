/* Matcher selection, compilation, and per-thread pattern cloning.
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

#include <pthread.h>
#include <string.h>

#include "system.h"
#include "die.h"
#include "matcher.h"
#include "options.h"
#include "pattern.h"
#include <search.h>
#include "xalloc.h"

typedef void *(*compile_fp_t) (char *, idx_t, reg_syntax_t, bool);
execute_fp_t execute;
_Thread_local void *compiled_pattern;
static void *primary_compiled_pattern;
static char *raw_keys;
static idx_t raw_keycc;
static reg_syntax_t raw_matcher_syntax;
static int raw_matcher_index;
static bool raw_exact;

/* Pattern compilers and matchers.  */

static struct
{
  char name[12];
  int syntax; /* used if compile == GEAcompile */
  compile_fp_t compile;
  execute_fp_t execute;
} const matchers[] = {
  { "grep", RE_SYNTAX_GREP, GEAcompile, EGexecute },
  { "egrep", RE_SYNTAX_EGREP, GEAcompile, EGexecute },
  { "fgrep", 0, Fcompile, Fexecute, },
  { "awk", RE_SYNTAX_AWK, GEAcompile, EGexecute },
  { "gawk", RE_SYNTAX_GNU_AWK, GEAcompile, EGexecute },
  { "posixawk", RE_SYNTAX_POSIX_AWK, GEAcompile, EGexecute },
#if HAVE_LIBPCRE
  { "perl", 0, Pcompile, Pexecute, },
#endif
};

bool _GL_ATTRIBUTE_PURE
using_fgrep_matcher (void)
{
  return raw_matcher_index == F_MATCHER_INDEX;
}

#if HAVE_LIBPCRE
bool _GL_ATTRIBUTE_PURE
#else
bool _GL_ATTRIBUTE_CONST
#endif
using_pcre_matcher (void)
{
#if HAVE_LIBPCRE
  return matchers[raw_matcher_index].compile == Pcompile;
#else
  return false;
#endif
}

idx_t _GL_ATTRIBUTE_PURE
matcher_pattern_bytes (void)
{
  return raw_keycc;
}

/* Whether GNU regex may have to match back-references.  If so, it can
   recurse as deep as a line is long.  PCRE2 does not.  */
bool _GL_ATTRIBUTE_PURE
matcher_has_backrefs (void)
{
  return (matchers[raw_matcher_index].compile == GEAcompile
          && possible_backrefs_in_pattern (raw_keys, raw_keycc,
                                           (!localeinfo.multibyte
                                            | localeinfo.using_utf8)));
}

/* Clone a compiled pattern instance for a worker thread.  */
void *
clone_compiled_pattern (void)
{
#if HAVE_LIBPCRE
  if (matchers[raw_matcher_index].compile == Pcompile)
    return Pclone (primary_compiled_pattern);
#endif
  static pthread_mutex_t compile_mutex = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock (&compile_mutex);
  if (matchers[raw_matcher_index].compile == Fcompile)
    {
      void *pat = Fclone (primary_compiled_pattern);
      if (pat)
        {
          pthread_mutex_unlock (&compile_mutex);
          return pat;
        }
    }
  suppress_dfawarn = true;
  char *keys_copy = ximalloc (raw_keycc + 2);
  memcpy (keys_copy, raw_keys, raw_keycc);
  keys_copy[raw_keycc] = '\n';
  keys_copy[raw_keycc + 1] = '\0';
  void *pat = matchers[raw_matcher_index].compile (keys_copy, raw_keycc,
                                                   raw_matcher_syntax,
                                                   raw_exact);
  free (keys_copy);
  suppress_dfawarn = false;
  pthread_mutex_unlock (&compile_mutex);
  return pat;
}

void
free_compiled_pattern (void *pat)
{
  if (!pat)
    return;
#if HAVE_LIBPCRE
  if (matchers[raw_matcher_index].compile == Pcompile)
    {
      Pfree (pat);
      return;
    }
#endif
  if (matchers[raw_matcher_index].compile == Fcompile)
    Ffree (pat);
  else
    EGfree (pat);
}

/* Return the index of the matcher corresponding to M if available.
   MATCHER is the index of the previous matcher, or -1 if none.
   Exit in case of conflicts or if M is not available.  */
int
setmatcher (char const *m, int matcher)
{
  for (int i = 0; i < sizeof matchers / sizeof *matchers; i++)
    if (STREQ (m, matchers[i].name))
      {
        if (0 <= matcher && matcher != i)
          die (EXIT_TROUBLE, 0, _("conflicting matchers specified"));
        return i;
      }

#if !HAVE_LIBPCRE
  if (STREQ (m, "perl"))
    die (EXIT_TROUBLE, 0,
         _("Perl matching not supported in a --disable-perl-regexp build"));
#endif
  die (EXIT_TROUBLE, 0, _("invalid matcher %s"), m);
}

void
free_primary_compiled_pattern (void)
{
  free_compiled_pattern (primary_compiled_pattern);
  primary_compiled_pattern = nullptr;
  compiled_pattern = nullptr;
}

void
compile_matcher_and_patterns (int matcher, char *keys, idx_t keycc)
{
  if (matcher < 0)
    matcher = G_MATCHER_INDEX;

  matcher = pattern_reduce_matcher (matcher, &keys, &keycc);

  raw_keys = ximalloc (keycc + 2);
  memcpy (raw_keys, keys, keycc);
  raw_keys[keycc] = '\n';
  raw_keys[keycc + 1] = '\0';
  raw_keycc = keycc;
  patterns_have_nul = memchr (raw_keys, '\0', raw_keycc) != nullptr;
  raw_matcher_syntax = matchers[matcher].syntax;
  raw_matcher_index = matcher;
  raw_exact = only_matching | color_option;

  execute = matchers[matcher].execute;
  compiled_pattern =
    matchers[matcher].compile (keys, keycc, matchers[matcher].syntax,
                               only_matching | color_option);
  primary_compiled_pattern = compiled_pattern;
  /* We need one byte prior and one after.  */
  char eolbytes[3] = { 0, eolbyte, 0 };
  idx_t match_size;
  skip_empty_lines = (!execute (compiled_pattern, eolbytes + 1, 1,
                                &match_size, nullptr)
                      == out_invert);

  single_byte_count_ok = (count_matches && !match_words && !match_lines
                          && !match_icase && !out_line && !out_byte
                          && eolbyte == '\n' && max_count == INTMAX_MAX
                          && raw_matcher_index == F_MATCHER_INDEX
                          && raw_keycc == 1
                          && (unsigned char) raw_keys[0] < 0x80
                          && raw_keys[0] != '\n' && raw_keys[0] != '\0'
                          && (!localeinfo.multibyte
                              || localeinfo.using_utf8));
  if (single_byte_count_ok)
    single_byte_count_target = (unsigned char) raw_keys[0];
}
