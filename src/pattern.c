/* Pattern loading, deduplication, location tracking, and -F reduction.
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>

#include "system.h"
#include "die.h"
#include "hash.h"
#include "options.h"
#include "pattern.h"
#include <search.h>
#include "xalloc.h"
#include "xbinary-io.h"

/* An entry in the PATLOC array saying where patterns came from.  */
struct patloc
  {
    /* Line number of the pattern in PATTERN_ARRAY.  Line numbers
       start at 0, and each pattern is terminated by '\n'.  */
    idx_t lineno;

    /* Input location of the pattern.  The FILENAME "-" represents
       standard input, and "" represents the command line.  FILELINE is
       origin-1 for files and is irrelevant for the command line.  */
    char const *filename;
    idx_t fileline;
  };

/* The array of pattern locations.  The concatenation of all patterns
   is stored in a single array, KEYS.  Given the invocation
   'grep -f <(seq 5) -f <(seq 6) -f <(seq 3)', there will initially be
   28 bytes in KEYS.  After duplicate patterns are removed, KEYS
   will have 12 bytes and PATLOC will be {0,x,1}, {10,y,1}
   where x, y and z are just place-holders for shell-generated names
   since and z is omitted as it contains only duplicates.  Sometimes
   removing duplicates will grow PATLOC, since each run of
   removed patterns not at a file start or end requires another
   PATLOC entry for the first non-removed pattern.  */
static struct patloc *patloc;
static idx_t patlocs_allocated, patlocs_used;

/* Pointer to the array of patterns, each terminated by newline.  */
static char *pattern_array;

/* The number of unique patterns seen so far.  */
static idx_t n_patterns;

/* Hash table of patterns seen so far.  */
static Hash_table *pattern_table;

/* Hash and compare newline-terminated patterns for textual equality.
   Patterns are represented by origin-1 offsets into PATTERN_ARRAY,
   cast to void *.  The origin-1 is so that the first pattern offset
   does not appear to be a null pointer when cast to void *.  */
static size_t _GL_ATTRIBUTE_PURE
hash_pattern (void const *pat, size_t n_buckets)
{
  /* This uses the djb2 algorithm, except starting with a larger prime
     in place of djb2's 5381, if size_t is wide enough.  The primes
     are taken from the primeth recurrence sequence
     <https://oeis.org/A007097>.  h15, h32 and h64 are the largest
     sequence members that fit into 15, 32 and 64 bits, respectively.
     Since any H will do, hashing works correctly on oddball machines
     where size_t has some other width.  */
  uint_fast64_t h15 = 5381, h32 = 3657500101, h64 = 4123221751654370051;
  size_t h = h64 <= SIZE_MAX ? h64 : h32 <= SIZE_MAX ? h32 : h15;
  intptr_t pat_offset = (intptr_t) pat - 1;
  unsigned char const *s = (unsigned char const *) pattern_array + pat_offset;
  for ( ; *s != '\n'; s++)
    h = h * 33 ^ *s;
  return h % n_buckets;
}
static bool _GL_ATTRIBUTE_PURE
compare_patterns (void const *a, void const *b)
{
  intptr_t a_offset = (intptr_t) a - 1;
  intptr_t b_offset = (intptr_t) b - 1;
  char const *p = pattern_array + a_offset;
  char const *q = pattern_array + b_offset;
  for (; *p == *q; p++, q++)
    if (*p == '\n')
      return true;
  return false;
}

/* Update KEYS to remove duplicate patterns, and return the number of
   bytes in the resulting KEYS.  KEYS contains a sequence of patterns
   each terminated by '\n'.  The first DUPFREE_SIZE bytes are a
   sequence of patterns with no duplicates; SIZE is the total number
   of bytes in KEYS.  If some patterns past the first DUPFREE_SIZE
   bytes are not duplicates, update PATLOCS accordingly.  */
static idx_t
update_patterns (char *keys, idx_t dupfree_size, idx_t size,
                 char const *filename)
{
  char *dst = keys + dupfree_size;
  idx_t fileline = 1;
  int prev_inserted = 0;

  char const *srclim = keys + size;
  idx_t patsize;
  for (char const *src = keys + dupfree_size; src < srclim; src += patsize)
    {
      char const *patend = rawmemchr (src, '\n');
      patsize = patend + 1 - src;
      memmove (dst, src, patsize);

      intptr_t dst_offset_1 = dst - keys + 1;
      int inserted = hash_insert_if_absent (pattern_table,
                                            (void *) dst_offset_1, nullptr);
      if (inserted)
        {
          if (inserted < 0)
            xalloc_die ();
          dst += patsize;

          /* Add a PATLOCS entry unless this input line is simply the
             next one in the same file.  */
          if (!prev_inserted)
            {
              if (patlocs_used == patlocs_allocated)
                patloc = xpalloc (patloc, &patlocs_allocated, 1, -1,
                                  sizeof *patloc);
              patloc[patlocs_used++]
                = (struct patloc) { .lineno = n_patterns,
                                    .filename = filename,
                                    .fileline = fileline };
            }
          n_patterns++;
        }

      prev_inserted = inserted;
      fileline++;
    }

  return dst - keys;
}

/* Map LINENO, the origin-0 line number of one of the input patterns,
   to the name of the file from which it came.  Return "-" if it was
   read from stdin, "" if it was specified on the command line.
   Set *NEW_LINENO to the origin-1 line number of PATTERN in the file,
   or to an unspecified value if PATTERN came from the command line.  */
char const * _GL_ATTRIBUTE_PURE
pattern_file_name (idx_t lineno, idx_t *new_lineno)
{
  idx_t i;
  for (i = 1; i < patlocs_used; i++)
    if (lineno < patloc[i].lineno)
      break;
  *new_lineno = lineno - patloc[i - 1].lineno + patloc[i - 1].fileline;
  return patloc[i - 1].filename;
}

void
pattern_table_init (void)
{
  pattern_table = hash_initialize (0, nullptr, hash_pattern, compare_patterns,
                                   nullptr);
  if (!pattern_table)
    xalloc_die ();
}

void
pattern_table_free (void)
{
  hash_free (pattern_table);
}

idx_t
pattern_set_single (char *keys, idx_t patlen)
{
  pattern_array = keys;
  keys[patlen] = '\n';
  return update_patterns (keys, 0, patlen + 1, "");
}

/* Append a command-line -e pattern argument ARG to *KEYS_INOUT.  */
void
append_pattern_option_e (char **keys_inout, idx_t *keycc_inout,
                         idx_t *keyalloc_inout, char const *arg)
{
  char *keys = *keys_inout;
  idx_t keycc = *keycc_inout;
  idx_t keyalloc = *keyalloc_inout;
  idx_t cc = strlen (arg);
  ptrdiff_t shortage = keycc - keyalloc + cc + 1;
  if (0 < shortage)
    pattern_array = keys = xpalloc (keys, &keyalloc, shortage, -1, 1);
  char *keyend = mempcpy (keys + keycc, arg, cc);
  *keyend = '\n';
  *keys_inout = keys;
  *keyalloc_inout = keyalloc;
  *keycc_inout = update_patterns (keys, keycc, keycc + cc + 1, "");
}

/* Append patterns from file ARG (or stdin if "-") to *KEYS_INOUT.  */
void
append_pattern_option_f (char **keys_inout, idx_t *keycc_inout,
                         idx_t *keyalloc_inout, char const *arg)
{
  char *keys = *keys_inout;
  idx_t keycc = *keycc_inout;
  idx_t keyalloc = *keyalloc_inout;
  FILE *fp;

  if (STREQ (arg, "-"))
    {
      if (binary)
        xset_binary_mode (STDIN_FILENO, O_BINARY);
      fp = stdin;
    }
  else
    {
      fp = fopen (arg, binary ? "rb" : "r");
      if (!fp)
        die (EXIT_TROUBLE, errno, "%s", arg);
    }

  idx_t newkeycc = keycc, cc;
  for (;; newkeycc += cc)
    {
      ptrdiff_t shortage = newkeycc - keyalloc + 2;
      if (0 < shortage)
        pattern_array = keys = xpalloc (keys, &keyalloc, shortage, -1, 1);
      cc = fread (keys + newkeycc, 1, keyalloc - (newkeycc + 1), fp);
      if (cc == 0)
        break;
    }

  int err = errno;
  if (!ferror (fp))
    {
      err = 0;
      if (fp == stdin)
        clearerr (fp);
      else if (fclose (fp) != 0)
        err = errno;
    }
  if (err)
    die (EXIT_TROUBLE, err, "%s", arg);

  if (newkeycc != keycc && keys[newkeycc - 1] != '\n')
    keys[newkeycc++] = '\n';

  *keys_inout = keys;
  *keyalloc_inout = keyalloc;
  *keycc_inout = update_patterns (keys, keycc, newkeycc, arg);
}

/* Return true if PAT (of length PATLEN) contains an encoding error.  */
static bool
contains_encoding_error (char const *pat, idx_t patlen)
{
  mbstate_t mbs; mbszero (&mbs);
  ptrdiff_t charlen;

  for (idx_t i = 0; i < patlen; i += charlen)
    {
      charlen = mb_clen (pat + i, patlen - i, &mbs);
      if (charlen < 0)
        return true;
    }
  return false;
}

/* When ignoring case and (-E or -F or -G), then for each single-byte
   character I, ok_fold[I] is 1 if every case folded counterpart of I
   is also single-byte, 2 if the only multibyte counterpart is a UTF-8
   quirk handled by Fexecute (U+0131 or U+017F), and -1 otherwise.  */
static signed char ok_fold[NCHAR];
static void
setup_ok_fold (void)
{
  for (int i = 0; i < NCHAR; i++)
    {
      wint_t wi = localeinfo.sbctowc[i];
      if (wi == WEOF)
        continue;

      int ok = 1;
      char32_t folded[CASE_FOLDED_BUFSIZE];
      for (int n = case_folded_counterparts (wi, folded); 0 <= --n; )
        {
          char buf[MB_LEN_MAX];
          mbstate_t s; mbszero (&s);
          if (c32rtomb (buf, folded[n], &s) != 1)
            {
              if (localeinfo.using_utf8 && (unsigned char) i < 128
                  && (unsigned char) toupper (i) < 128
                  && (unsigned char) tolower (i) < 128
                  && toupper ('i') == 'I' && tolower ('I') == 'i')
                {
                  if ((folded[n] == 0x0131 && (i == 'i' || i == 'I'))
                      || (folded[n] == 0x017F && (i == 's' || i == 'S')))
                    {
                      ok = 2;
                      continue;
                    }
                }
              ok = -1;
              break;
            }
        }
      ok_fold[i] = ok;
    }
}

/* Return the number of bytes in the initial character of PAT, of size
   PATLEN, if Fcompile can handle that character.  Return -1 if
   Fcompile cannot handle it.  MBS is the multibyte conversion state.
   If USED_QUIRK is nonnull and the character relies on Fexecute's
   UTF-8 quirk folding, set *USED_QUIRK to true.  PATLEN must be nonzero.  */

static ptrdiff_t
fgrep_icase_charlen (char const *pat, idx_t patlen, mbstate_t *mbs,
                     bool *used_quirk)
{
  unsigned char pat0 = pat[0];

  /* If PAT starts with a single-byte character, Fcompile works if
     every case folded counterpart is also single-byte (or a UTF-8
     quirk handled by Fexecute).  */
  if (localeinfo.sbctowc[pat0] != WEOF)
    {
      if (ok_fold[pat0] < 0)
        return -1;
      if (ok_fold[pat0] == 2 && used_quirk)
        *used_quirk = true;
      return 1;
    }

  char32_t wc;
  size_t wn = mbrtoc32 (&wc, pat, patlen, mbs);

  /* If PAT starts with an encoding error, Fcompile does not work.  */
  if (MB_LEN_MAX < wn)
    return -1;

  /* PAT starts with a multibyte character.  Fcompile works if the
     character has no case folded counterparts and neither toupper nor
     tolower translates any of its encoding's trail bytes.  */
  char32_t folded[CASE_FOLDED_BUFSIZE];
  if (case_folded_counterparts (wc, folded))
    return -1;
  for (idx_t i = wn; 0 < --i; )
    {
      unsigned char c = pat[i];
      if (toupper (c) != c || tolower (c) != c)
        return -1;
    }
  return wn;
}

/* Return true if the -F patterns PAT, of size PATLEN, contain only
   single-byte characters that case-fold only to single-byte
   characters (or UTF-8 quirks handled by Fexecute, setting *USED_QUIRK
   when nonnull), or multibyte characters not subject to case folding,
   and so can be processed by Fcompile.  */

static bool
fgrep_icase_available (char const *pat, idx_t patlen, bool *used_quirk)
{
  mbstate_t mbs; mbszero (&mbs);

  for (idx_t i = 0; i < patlen; )
    {
      int n = fgrep_icase_charlen (pat + i, patlen - i, &mbs, used_quirk);
      if (n < 0)
        return false;
      i += n;
    }

  return true;
}

/* Change the pattern *KEYS_P, of size *LEN_P, from fgrep to grep style.  */

void
fgrep_to_grep_pattern (char **keys_p, idx_t *len_p)
{
  idx_t len = *len_p;
  char *keys = *keys_p;
  mbstate_t mb_state; mbszero (&mb_state);
  char *new_keys = xnmalloc (len + 1, 2);
  char *p = new_keys;

  for (ptrdiff_t n; len; keys += n, len -= n)
    {
      n = mb_clen (keys, len, &mb_state);
      switch (n)
        {
        case -2:
          n = len;
          FALLTHROUGH;
        default:
          p = mempcpy (p, keys, n);
          break;

        case -1:
          memset (&mb_state, 0, sizeof mb_state);
          n = 1;
          FALLTHROUGH;
        case 1:
          switch (*keys)
            {
            case '$': case '*': case '.': case '[': case '\\': case '^':
              *p++ = '\\'; break;
            }
          *p++ = *keys;
          break;
        }
    }

  *p = '\n';
  free (*keys_p);
  *keys_p = new_keys;
  *len_p = p - new_keys;
}

/* If it is easy, convert the MATCHER-style patterns KEYS (of size
   *LEN_P) to -F style, update *LEN_P to a possibly-smaller value, and
   return F_MATCHER_INDEX.  If not, leave KEYS and *LEN_P alone and
   return MATCHER.  This function is conservative and sometimes misses
   conversions, e.g., it does not convert the -E pattern "(a|a|[aa])"
   to the -F pattern "a".  */

static int
try_fgrep_pattern (int matcher, char *keys, idx_t *len_p)
{
  int result = matcher;
  idx_t len = *len_p;
  char *new_keys = ximalloc (len + 1);
  char *p = new_keys;
  char const *q = keys;
  mbstate_t mb_state; mbszero (&mb_state);
  idx_t n_alts = 0;
  bool saw_stray_escape = false;
  bool saw_unmatched_rparen = false;
  bool used_utf8_quirk = false;

  while (len != 0)
    {
      switch (*q)
        {
        case '$': case '*': case '.': case '[': case '^':
          goto fail;

        case '(': case '+': case '?': case '{':
          if (matcher != G_MATCHER_INDEX)
            goto fail;
          break;

        case ')':
          /* In -E with -w or -x, GEAcompile wraps the pattern in
             parentheses, so an unmatched ')' closes the wrapper.  */
          if (matcher == E_MATCHER_INDEX)
            saw_unmatched_rparen = true;
          break;

        case '|':
          if (matcher == E_MATCHER_INDEX)
            {
              if (p > new_keys && p[-1] != '\n'
                  && len > 1 && q[1] != '\n' && q[1] != '|')
                {
                  *p++ = '\n';
                  n_alts++;
                  q++;
                  len--;
                  continue;
                }
              goto fail;
            }
          break;

        case '\\':
          if (len <= 1)
            {
              saw_stray_escape = true;
              break;
            }
          if (matcher == G_MATCHER_INDEX && q[1] == '|')
            {
              if (p > new_keys && p[-1] != '\n'
                  && len > 2 && q[2] != '\n'
                  && !(len > 3 && q[2] == '\\' && q[3] == '|'))
                {
                  *p++ = '\n';
                  n_alts++;
                  q += 2;
                  len -= 2;
                  continue;
                }
              goto fail;
            }
          switch (q[1])
            {
            case '\n':
            case 'B': case 'S': case 'W': case '\'': case '<':
            case 'b': case 's': case 'w': case '`': case '>':
            case '1': case '2': case '3': case '4':
            case '5': case '6': case '7': case '8': case '9':
              goto fail;

            case '\\': case '^': case '$': case '*': case '.':
            case '[': case ']': case '}':
              q++, len--;
              break;

            case '(': case '+': case '?': case '{': case '|':
              /* Pass '\)' to GEAcompile so it can complain.  Otherwise,
                 "grep '\)'" would act like "grep ')'" while "grep '.*\)'"
                 would be an error.  */
            case ')':
              if (matcher == G_MATCHER_INDEX)
                goto fail;
              q++, len--;
              break;

            default:
              saw_stray_escape = true;
              q++, len--;
              break;
            }
          break;
        }

      ptrdiff_t clen = (match_icase
                        ? fgrep_icase_charlen (q, len, &mb_state,
                                               &used_utf8_quirk)
                        : mb_clen (q, len, &mb_state));
      if (clen < 0)
        goto fail;
      p = mempcpy (p, q, clen);
      q += clen;
      len -= clen;
    }

  if ((n_patterns == 1 || n_alts > 0 || used_utf8_quirk)
      && (saw_stray_escape
          || (!eolbyte && memchr (new_keys, '\0', p - new_keys) != nullptr)
          || (saw_unmatched_rparen && (match_words || match_lines))
          || (match_words && (only_matching || color_option))))
    goto fail;

  if (matcher != F_MATCHER_INDEX && n_patterns + n_alts <= 1
      && (match_words && !localeinfo.multibyte))
    goto fail;

  if (n_alts > 0 || *len_p != p - new_keys)
    {
      *len_p = p - new_keys;
      char *keys_end = mempcpy (keys, new_keys, p - new_keys);
      *keys_end = '\n';
    }
  n_patterns += n_alts;
  result = F_MATCHER_INDEX;

 fail:
  free (new_keys);
  return result;
}

int
pattern_reduce_matcher (int matcher, char **keys_p, idx_t *keycc_p)
{
  char *keys = *keys_p;
  idx_t keycc = *keycc_p;

  if (matcher == F_MATCHER_INDEX
      || matcher == E_MATCHER_INDEX || matcher == G_MATCHER_INDEX)
    {
      if (match_icase)
        setup_ok_fold ();

      /* In a single-byte locale, switch from -F to -G if it is a single
         pattern that matches words, where -G is typically faster.  In a
         multibyte locale, switch if the patterns have an encoding error
         (where -F does not work) or if -i and the patterns will not work
         for -iF.  */
      if (matcher == F_MATCHER_INDEX)
        {
          bool used_utf8_quirk = false;
          if (! localeinfo.multibyte
              ? n_patterns == 1 && match_words
              : (contains_encoding_error (keys, keycc)
                 || (match_icase
                     && (!fgrep_icase_available (keys, keycc, &used_utf8_quirk)
                         || (used_utf8_quirk
                             && ((match_words && match_lines
                                  && (only_matching || color_option))
                                 || (!eolbyte
                                     && memchr (keys, '\0', keycc)
                                        != nullptr)))))))
            {
              fgrep_to_grep_pattern (&pattern_array, &keycc);
              keys = pattern_array;
              matcher = G_MATCHER_INDEX;
            }
        }
      /* If -F works, switch from either -E or -G when the pattern can be
         reduced to fixed strings (excluding single-pattern -w in a
         single-byte locale, where -G is faster).  */
      else if (1 < n_patterns || match_icase || !match_words
               || localeinfo.multibyte || memchr (keys, '|', keycc) != nullptr)
        matcher = try_fgrep_pattern (matcher, keys, &keycc);
    }

  *keys_p = keys;
  *keycc_p = keycc;
  return matcher;
}
