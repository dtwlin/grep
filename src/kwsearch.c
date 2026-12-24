/* kwsearch.c - searching subroutines using kwset for grep.
   Copyright 1992, 1998, 2000, 2007, 2009-2026 Free Software Foundation, Inc.
   Copyright (C) 2026 David Lin <dtwlin@gmail.com>

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3, or (at your option)
   any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.  */

/* Written August 1992 by Mike Haertel. */

#include <config.h>
#include <search.h>

#include <stdatomic.h>

#if defined __AVX2__
# include <immintrin.h>
#endif

/* A kwset compiled from a pattern list.  All compilations of the same
   pattern list with the same options share it, as it is read-only
   after kwsprep; this saves each worker thread from building its own
   copy, which can be costly for large pattern lists.  */

struct shared_kwset
{
  kwset_t kwset;

  /* The number of words in KWSET.  */
  idx_t words;

  /* The number of compiled patterns that use KWSET, plus one if
     KWSET is in the cache.  */
  atomic_ptrdiff_t refs;

  /* The pattern list and options KWSET was compiled from.  */
  char *pattern;
  idx_t size;
  bool match_icase, match_words, match_lines, exact;
  char eolbyte;
  unsigned char utf8_quirk_mask;
};

/* The first shared kwset, kept for the life of the process.  It is set
   before any worker thread starts, and the worker threads only read it.  */
static struct shared_kwset *kwset_cache;

/* A compiled -F pattern list.  */

struct kwsearch
{
  /* The kwset for this pattern list, and its shared owner.  */
  kwset_t kwset;
  struct shared_kwset *shared;

  /* The number of user-specified patterns.  This is less than
     'kwswords (kwset)' when some extra one-character words have been
     appended, one for each troublesome character that will require a
     DFA search.  */
  idx_t words;

  /* The user's pattern and its size in bytes.  */
  char *pattern;
  idx_t size;

  /* The user's pattern compiled as a regular expression,
     or null if it has not been compiled.  */
  void *re;
  unsigned char utf8_quirk_mask;

  /* Reusable buffers for UTF-8 case-folding quirk normalization.  */
  char *quirk_norm;
  idx_t *quirk_orig;
  idx_t quirk_cap;
};

static unsigned char _GL_ATTRIBUTE_PURE
compute_utf8_quirk_mask (char const *pattern, idx_t size)
{
  if (!match_icase || !localeinfo.using_utf8)
    return 0;
  unsigned char qmask = 0;
  for (idx_t i = 0; i < size; i++)
    {
      if (pattern[i] == 'i' || pattern[i] == 'I')
        qmask |= 1;
      else if (pattern[i] == 's' || pattern[i] == 'S')
        qmask |= 2;
    }
  return qmask;
}

/* Return a shared kwset for the -F style PATTERN, containing SIZE bytes
   that are followed by '\n', compiled with the current options and
   EXACT.  The caller owns one reference to it.  */

static struct shared_kwset *
shared_kwset_get (char const *pattern, idx_t size, bool exact)
{
  struct shared_kwset *sk = kwset_cache;
  if (sk && sk->size == size && memcmp (sk->pattern, pattern, size) == 0
      && sk->match_icase == match_icase && sk->match_words == match_words
      && sk->match_lines == match_lines && sk->exact == exact
      && sk->eolbyte == eolbyte)
    {
      atomic_fetch_add (&sk->refs, 1);
      return sk;
    }

  kwset_t kwset;
  char *buf = nullptr;
  idx_t bufalloc = 0;

  kwset = kwsinit (true);

  char const *p = pattern;
  do
    {
      char const *sep = rawmemchr (p, '\n');
      idx_t len = sep - p;

      if (match_lines)
        {
          if (eolbyte == '\n' && pattern < p)
            p--;
          else
            {
              if (bufalloc < len + 2)
                {
                  free (buf);
                  bufalloc = len;
                  buf = xpalloc (nullptr, &bufalloc, 2, -1, 1);
                  buf[0] = eolbyte;
                }
              memcpy (buf + 1, p, len);
              buf[len + 1] = eolbyte;
              p = buf;
            }
          len += 2;
        }
      kwsincr (kwset, p, len);

      p = sep + 1;
    }
  while (p <= pattern + size);

  free (buf);

  sk = xmalloc (sizeof *sk);
  sk->words = kwswords (kwset);
  kwsprep (kwset);
  sk->kwset = kwset;
  sk->pattern = ximemdup (pattern, size);
  sk->size = size;
  sk->match_icase = match_icase;
  sk->match_words = match_words;
  sk->match_lines = match_lines;
  sk->exact = exact;
  sk->eolbyte = eolbyte;
  sk->utf8_quirk_mask = compute_utf8_quirk_mask (pattern, size);
  atomic_init (&sk->refs, 1);
  if (!kwset_cache)
    kwset_cache = sk;
  return sk;
}

/* Compile the -F style PATTERN, containing SIZE bytes that are
   followed by '\n'.  Return a description of the compiled pattern.  */

void *
Fcompile (char *pattern, idx_t size, reg_syntax_t ignored, bool exact)
{
  struct shared_kwset *sk = shared_kwset_get (pattern, size, exact);

  struct kwsearch *kwsearch = xmalloc (sizeof *kwsearch);
  kwsearch->kwset = sk->kwset;
  kwsearch->shared = sk;
  kwsearch->words = sk->words;
  kwsearch->pattern = nullptr;
  kwsearch->size = size;
  kwsearch->re = nullptr;
  kwsearch->utf8_quirk_mask = sk->utf8_quirk_mask;
  kwsearch->quirk_norm = nullptr;
  kwsearch->quirk_orig = nullptr;
  kwsearch->quirk_cap = 0;

  if (!localeinfo.multibyte && match_words)
    {
      kwsearch->pattern = ximemdup0 (pattern, size);
      fgrep_to_grep_pattern (&kwsearch->pattern, &kwsearch->size);
      kwsearch->re = GEAcompile (kwsearch->pattern,
                                 kwsearch->size,
                                 RE_SYNTAX_GREP, exact);
    }

  return kwsearch;
}

void *
Fclone (void const *vcp)
{
  struct kwsearch const *orig = vcp;
  if (orig->re)
    return nullptr;
  struct shared_kwset *sk = orig->shared;
  atomic_fetch_add (&sk->refs, 1);

  struct kwsearch *kwsearch = xmalloc (sizeof *kwsearch);
  kwsearch->kwset = sk->kwset;
  kwsearch->shared = sk;
  kwsearch->words = sk->words;
  kwsearch->pattern = nullptr;
  kwsearch->size = orig->size;
  kwsearch->re = nullptr;
  kwsearch->utf8_quirk_mask = sk->utf8_quirk_mask;
  kwsearch->quirk_norm = nullptr;
  kwsearch->quirk_orig = nullptr;
  kwsearch->quirk_cap = 0;
  return kwsearch;
}

static char const * _GL_ATTRIBUTE_PURE
find_utf8_icase_quirk (char const *buf, idx_t len, unsigned char mask)
{
  if (!mask || len < 2)
    return nullptr;

  char const *p = buf;
  char const *end = buf + len;

#if defined __AVX2__
  while (p + 32 <= end)
    {
      __m256i chunk = _mm256_loadu_si256 ((void const *) p);
      unsigned int high_mask = (unsigned int) _mm256_movemask_epi8 (chunk);
      if (high_mask == 0)
        {
          p += 32;
          continue;
        }
      char const *chunk_end = p + 32;
      if (chunk_end > end - 1)
        chunk_end = end - 1;
      for (; p < chunk_end; p++)
        {
          if ((mask & 1) && (unsigned char) p[0] == 0xc4 && (unsigned char) p[1] == 0xb1)
            return p;
          if ((mask & 2) && (unsigned char) p[0] == 0xc5 && (unsigned char) p[1] == 0xbf)
            return p;
        }
    }
#endif

  for (; p + 1 < end; p++)
    {
      if ((mask & 1) && (unsigned char) p[0] == 0xc4 && (unsigned char) p[1] == 0xb1)
        return p;
      if ((mask & 2) && (unsigned char) p[0] == 0xc5 && (unsigned char) p[1] == 0xbf)
        return p;
    }

  return nullptr;
}

static ptrdiff_t
Fexecute_core (void *vcp, char const *buf, idx_t size, idx_t *match_size,
               char const *start_ptr)
{
  char const *beg, *end, *mb_start;
  idx_t len;
  char eol = eolbyte;
  struct kwsearch *kwsearch = vcp;
  kwset_t kwset = kwsearch->kwset;
  bool mb_check = localeinfo.multibyte & !localeinfo.using_utf8 & !match_lines;
  bool longest = (mb_check | !!start_ptr | match_words) & !match_lines;

  mb_start = kwsearch->utf8_quirk_mask ? buf : (start_ptr ? start_ptr : buf);
  for (beg = start_ptr ? start_ptr : buf; beg <= buf + size; beg++)
    {
      struct kwsmatch kwsmatch;
      ptrdiff_t offset = kwsexec (kwset, beg - match_lines,
                                  buf + size - beg + match_lines, &kwsmatch,
                                  longest);
      if (offset < 0)
        break;
      len = kwsmatch.size - 2 * match_lines;

      idx_t mbclen = 0;
      if (mb_check
          && mb_goback (&mb_start, &mbclen, beg + offset, buf + size) != 0)
        {
          /* We have matched a single byte that is not at the beginning of a
             multibyte character.  mb_goback has advanced MB_START past that
             multibyte character.  Now, we want to position BEG so that the
             next kwsexec search starts there.  Thus, to compensate for the
             for-loop's BEG++, above, subtract one here.  This code is
             unusually hard to reach, and exceptionally, let's show how to
             trigger it here:

               printf '\203AA\n'|LC_ALL=ja_JP.SHIFT_JIS src/grep -F A

             That assumes the named locale is installed.
             Note that your system's shift-JIS locale may have a different
             name, possibly including "sjis".  */
          beg = mb_start - 1;
          continue;
        }
      beg += offset;
      if (!!start_ptr & !match_words)
        goto success_in_beg_and_len;
      if (match_lines)
        {
          len += !start_ptr;
          goto success_in_beg_and_len;
        }
      if (! match_words)
        goto success;

      /* We need a preceding mb_start pointer.  Use the beginning of line
         if there is a preceding newline.  */
      if (mbclen == 0)
        {
          char const *nl = memrchr (mb_start, eol, beg - mb_start);
          if (nl)
            mb_start = nl + 1;
        }

      /* Succeed if neither the preceding nor the following character is a
         word constituent.  If the preceding is not, yet the following
         character IS a word constituent, keep trying with shorter matches.  */
      if (mbclen > 0
          ? ! wordchar_next (beg - mbclen, buf + size)
          : ! wordchar_prev (mb_start, beg, buf + size))
        for (;;)
          {
            if (! wordchar_next (beg + len, buf + size))
              {
                if (start_ptr)
                  goto success_in_beg_and_len;
                else
                  goto success;
              }
            if (!start_ptr && !localeinfo.multibyte)
              {
                char const *nl = memchr (beg + len, eol, buf + size - (beg + len));
                end = nl ? nl + 1 : buf + size;

                if (0 <= EGexecute (kwsearch->re, beg, end - beg,
                                    match_size, nullptr))
                  goto success_match_words;
                beg = end - 1;
                break;
              }
            if (!len)
              break;

            struct kwsmatch shorter_match;
            if (kwsexec (kwset, beg, --len, &shorter_match, true) != 0)
              break;
            len = shorter_match.size;
          }

      /* No word match was found at BEG.  Skip past word constituents,
         since they cannot precede the next match and not skipping
         them could make things much slower.  */
      beg += wordchars_size (beg, buf + size);
      mb_start = beg;
    }

  return -1;

 success:
  if (beg + len < buf + size)
    {
      char const *nl = memchr (beg + len, eol, buf + size - (beg + len));
      end = nl ? nl + 1 : buf + size;
    }
  else
    end = buf + size;
 success_match_words:
  beg = memrchr (buf, eol, beg - buf);
  beg = beg ? beg + 1 : buf;
  len = end - beg;
 success_in_beg_and_len:;
  *match_size = len;
  return beg - buf;
}

/* Normalize UTF-8 case-folding quirks (U+0131 -> 'i', U+017F -> 's') in
   [LINE_BEG, LINE_BEG + LINE_LEN) into KWSEARCH's reusable buffer,
   recording each normalized byte's original offset in KWSEARCH->quirk_orig.
   Store the normalized length in *NLEN_OUT and the translated START_PTR
   (or nullptr) in *NORM_START_OUT.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE char *
normalize_utf8_quirk_line (struct kwsearch *kwsearch, char const *line_beg,
                           idx_t line_len, bool has_eol,
                           char const *start_ptr, idx_t *nlen_out,
                           char const **norm_start_out)
{
  char eol = eolbyte;
  unsigned char mask = kwsearch->utf8_quirk_mask;
  idx_t needed = MAX (line_len + 8, 1024);
  if (kwsearch->quirk_cap < needed)
    {
      free (kwsearch->quirk_norm);
      free (kwsearch->quirk_orig);
      kwsearch->quirk_cap = needed;
      kwsearch->quirk_norm = ximalloc (needed);
      kwsearch->quirk_orig = xinmalloc (needed, sizeof *kwsearch->quirk_orig);
    }

  char *norm = kwsearch->quirk_norm + 1;
  idx_t *orig_off = kwsearch->quirk_orig;
  norm[-1] = eol;

  idx_t norm_start_idx = 0;
  idx_t nlen = 0;
  for (idx_t i = 0; i < line_len; )
    {
      if (start_ptr && line_beg + i <= start_ptr)
        norm_start_idx = (line_beg + i == start_ptr) ? nlen : nlen + 1;
      orig_off[nlen] = i;
      if (i + 1 < line_len)
        {
          unsigned char c0 = line_beg[i];
          unsigned char c1 = line_beg[i + 1];
          if ((mask & 1) && c0 == 0xc4 && c1 == 0xb1)
            {
              norm[nlen++] = 'i';
              i += 2;
              continue;
            }
          if ((mask & 2) && c0 == 0xc5 && c1 == 0xbf)
            {
              norm[nlen++] = 's';
              i += 2;
              continue;
            }
        }
      norm[nlen++] = line_beg[i++];
    }

  orig_off[nlen] = line_len;
  orig_off[nlen + 1] = line_len;
  orig_off[nlen + 2] = line_len;
  orig_off[nlen + 3] = line_len;
  norm[nlen] = has_eol ? eol : 0;
  norm[nlen + 1] = 0;

  *nlen_out = nlen;
  *norm_start_out = start_ptr ? norm + norm_start_idx : nullptr;
  return norm;
}

static ptrdiff_t
Fexecute_with_utf8_quirk (struct kwsearch *kwsearch, char const *buf,
                          idx_t size, idx_t *match_size,
                          char const *start_ptr)
{
  char eol = eolbyte;
  unsigned char mask = kwsearch->utf8_quirk_mask;
  char const *p = buf;
  if (start_ptr)
    {
      char const *prev_nl = memrchr (buf, eol, start_ptr - buf);
      p = prev_nl ? prev_nl + 1 : buf;
    }
  char const *buflim = buf + size;

  while (p < buflim)
    {
      char const *cur_start = (start_ptr
                               ? ((p <= start_ptr && start_ptr <= buflim)
                                  ? start_ptr : p)
                               : nullptr);
      char const *quirk_pos = find_utf8_icase_quirk (p, buflim - p, mask);
      if (!quirk_pos)
        {
          ptrdiff_t off = Fexecute_core (kwsearch, p, buflim - p, match_size,
                                         cur_start);
          return (off >= 0 && (cur_start || off < buflim - p))
                 ? (p - buf) + off : -1;
        }

      char const *quirk_line_start = memrchr (p, eol, quirk_pos - p);
      quirk_line_start = quirk_line_start ? quirk_line_start + 1 : p;

      if (quirk_line_start > p)
        {
          ptrdiff_t off = Fexecute_core (kwsearch, p, quirk_line_start - p,
                                         match_size, cur_start);
          if (off >= 0 && (cur_start || off < quirk_line_start - p))
            return (p - buf) + off;
          p = quirk_line_start;
        }

      char const *line_beg = p;
      char const *nl = memchr (line_beg, eol, buflim - line_beg);
      char const *line_end = nl ? nl + 1 : buflim;
      idx_t line_len = line_end - line_beg;

      idx_t nlen = 0;
      char const *norm_start = nullptr;
      char *norm = normalize_utf8_quirk_line (kwsearch, line_beg, line_len,
                                              nl != nullptr, start_ptr,
                                              &nlen, &norm_start);

      idx_t norm_msize = 0;
      ptrdiff_t norm_off = Fexecute_core (kwsearch, norm, nlen, &norm_msize,
                                          norm_start);
      if (norm_off >= 0 && (norm_start || norm_off < nlen))
        {
          idx_t orig_mstart = kwsearch->quirk_orig[norm_off];
          idx_t orig_mend = kwsearch->quirk_orig[norm_off + norm_msize];
          *match_size = orig_mend - orig_mstart;
          return (line_beg - buf) + orig_mstart;
        }

      p = line_end;
    }

  return -1;
}

/* Use the compiled pattern VCP to search the buffer BUF of size SIZE.
   If found, return the offset of the first match and store its
   size into *MATCH_SIZE.  If not found, return -1.
   If START_PTR is nonnull, start searching there.  */
ptrdiff_t
Fexecute (void *vcp, char const *buf, idx_t size, idx_t *match_size,
          char const *start_ptr)
{
  struct kwsearch *kwsearch = vcp;
  if (!kwsearch->utf8_quirk_mask)
    return Fexecute_core (vcp, buf, size, match_size, start_ptr);

  idx_t core_msize = 0;
  ptrdiff_t off = Fexecute_core (vcp, buf, size, &core_msize, start_ptr);

  char const *search_start = start_ptr ? start_ptr : buf;
  if (off >= 0)
    {
      char const *check_end = buf + off + core_msize;
      if (start_ptr)
        {
          char const *nl = memchr (check_end, eolbyte, (buf + size) - check_end);
          check_end = nl ? nl + 1 : buf + size;
        }
      idx_t check_len = check_end - search_start;
      if (find_utf8_icase_quirk (search_start, check_len, kwsearch->utf8_quirk_mask))
        return Fexecute_with_utf8_quirk (kwsearch, buf, size, match_size, start_ptr);
      *match_size = core_msize;
      return off;
    }

  idx_t search_len = (buf + size) - search_start;
  if (find_utf8_icase_quirk (search_start, search_len, kwsearch->utf8_quirk_mask))
    return Fexecute_with_utf8_quirk (kwsearch, buf, size, match_size, start_ptr);

  return -1;
}

void
Ffree (void *vcp)
{
  struct kwsearch *kwsearch = vcp;
  struct shared_kwset *sk = kwsearch->shared;
  if (atomic_fetch_sub (&sk->refs, 1) == 1)
    {
      if (kwset_cache == sk)
        kwset_cache = nullptr;
      kwsfree (sk->kwset);
      free (sk->pattern);
      free (sk);
    }
  free (kwsearch->quirk_norm);
  free (kwsearch->quirk_orig);
  free (kwsearch->pattern);
  if (kwsearch->re)
    EGfree (kwsearch->re);
  free (kwsearch);
}
