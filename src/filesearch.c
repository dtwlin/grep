/* Single-file search, line rendering, byte scanning, and sentinel mmaps.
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
#include <inttypes.h>
#include <stdatomic.h>
#include <stdckdint.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#if defined __AVX2__
# include <immintrin.h>
#endif

#ifndef MAP_ANONYMOUS
# ifdef MAP_ANON
#  define MAP_ANONYMOUS MAP_ANON
# else
#  define MAP_ANONYMOUS 0
# endif
#endif

#ifndef MAP_NORESERVE
# define MAP_NORESERVE 0
#endif

#ifndef SEEK_DATA
enum { SEEK_DATA = SEEK_SET };
#endif
#ifndef SEEK_HOLE
enum { SEEK_HOLE = SEEK_SET };
#endif

#include "system.h"
#include "die.h"
#include "fcntl-safer.h"
#include "filesearch.h"
#include "fts_.h"
#include "grep-test-hooks.h"
#include "grep-tunables.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "safe-read.h"
#include <search.h>
#include "xalloc.h"
#include "xbinary-io.h"

static uword const uword_max = UINTMAX_MAX;

_Thread_local bool known_reg_nostat;
_Thread_local bool seek_failed;
static _Thread_local bool seek_data_failed;
_Thread_local bool search_defer_post;
_Thread_local struct search_walk_hooks const *tls_walk_hooks;
_Thread_local lookahead_fn tls_lookahead;

static _Thread_local char *buffer;
static _Thread_local idx_t bufalloc;
static _Thread_local int bufdesc;
static _Thread_local idx_t good_readsize;
static _Thread_local off_t bufoffset;
static _Thread_local off_t after_last_match;
static _Thread_local bool skip_nuls;
static _Thread_local bool buffer_is_mmap;
static _Thread_local bool eof_known;

#if HAVE_ASAN
/* Record the starting address and length of the sole poisoned region,
   so that we can unpoison it later, just before each following read.  */
static _Thread_local void const *poison_buf;
static _Thread_local idx_t poison_len;

static void
clear_asan_poison (void)
{
  if (poison_buf)
    {
      __asan_unpoison_memory_region (poison_buf, poison_len);
      poison_buf = nullptr;
      poison_len = 0;
    }
}

static void
asan_poison (void const *addr, idx_t size)
{
  poison_buf = addr;
  poison_len = size;

  __asan_poison_memory_region (poison_buf, poison_len);
}
#else
static void clear_asan_poison (void) { }
static void asan_poison (void const volatile *addr, idx_t size) { }
#endif

/* A mask to test for unibyte characters, with the pattern repeated to
   fill a uword.  For a multibyte character encoding where
   all bytes are unibyte characters, this is 0.  For UTF-8, this is
   0x808080....  For encodings where unibyte characters have no discerned
   pattern, this is all 1s.  The unsigned char C is a unibyte
   character if C & UNIBYTE_MASK is zero.  If the uword W is the
   concatenation of bytes, the bytes are all unibyte characters
   if W & UNIBYTE_MASK is zero.  */
static uword unibyte_mask;

void
initialize_unibyte_mask (void)
{
  /* For each encoding error I that MASK does not already match,
     accumulate I's most significant 1 bit by ORing it into MASK.
     Although any 1 bit of I could be used, in practice high-order
     bits work better.  */
  unsigned char mask = 0;
  int ms1b = 1;
  for (int i = 1; i <= UCHAR_MAX; i++)
    if ((localeinfo.sbclen[i] != 1) & ! (mask & i))
      {
        while (ms1b * 2 <= i)
          ms1b *= 2;
        mask |= ms1b;
      }

  /* Now MASK will detect any encoding-error byte, although it may
     cry wolf and it may not be optimal.  Build a uword-length mask by
     repeating MASK.  */
  unibyte_mask = uword_max / UCHAR_MAX * mask;
}

/* Skip the easy bytes in [B, LIM), and return a pointer to the first
   non-easy byte or LIM.  The easy bytes all have UNIBYTE_MASK off.  */
static char const * _GL_ATTRIBUTE_PURE
skip_easy_bytes_lim (char const *b, char const *lim)
{
  /* Search a byte at a time until the pointer is aligned.  */
  for (; (uintptr_t) b % uword_size != 0 && b < lim; b++)
    if (to_uchar (*b) & unibyte_mask)
      return b;

  /* Search a word at a time while full words remain in [b, lim).  */
  for (; lim - b >= uword_size; b += uword_size)
    {
      uword const *s = CAST_ALIGNED (uword const *, b);
      if (*s & unibyte_mask)
        break;
    }

  /* Finish byte by byte up to lim.  */
  for (; b < lim; b++)
    if (to_uchar (*b) & unibyte_mask)
      return b;

  return lim;
}

/* Return true if BUF, of size SIZE, has an encoding error.  */
static bool
buf_has_encoding_errors (char *buf, idx_t size)
{
  if (! unibyte_mask)
    return false;

  char const *lim = buf + size;
  char const *p = skip_easy_bytes_lim (buf, lim);
  if (p == lim)
    return false;

  mbstate_t mbs; mbszero (&mbs);
  ptrdiff_t clen;

  for (; p < lim; p = skip_easy_bytes_lim (p + clen, lim))
    {
      clen = imbrlen (p, lim - p, &mbs);
      if (clen < 0)
        return true;
    }

  return false;
}


/* Return true if BUF, of size SIZE, has a null byte.  */
static bool
buf_has_nulls (char const *buf, idx_t size)
{
  return memchr (buf, '\0', size) != nullptr;
}

/* Return true if a file is known to contain null bytes.
   SIZE bytes have already been read from the file
   with descriptor FD and status ST.  */
bool
file_must_have_nulls (idx_t size, int fd, struct stat const *st)
{
  /* If the file has holes, it must contain a null byte somewhere.  */
  if (SEEK_HOLE != SEEK_SET && !seek_failed
      && usable_st_size (st) && size < st->st_size)
    {
      off_t cur = size;
      if (O_BINARY || fd == STDIN_FILENO)
        {
          cur = lseek (fd, 0, SEEK_CUR);
          if (cur < 0)
            return false;
        }

      /* Look for a hole after the current location.  */
      off_t hole_start = lseek (fd, cur, SEEK_HOLE);
      if (0 <= hole_start)
        {
          if (lseek (fd, cur, SEEK_SET) < 0)
            suppressible_error (errno);
          if (hole_start < st->st_size)
            return true;
        }
    }

  return false;
}

void
init_worker_buffer (void)
{
  if (buffer)
    return;

  if (!rlimit_as_limited ())
    {
      size_t target_sizes[] = {
        16 * 1024 * 1024,
        2 * 1024 * 1024
      };

      for (size_t i = 0; i < sizeof target_sizes / sizeof target_sizes[0]; ++i)
        {
          size_t slab = target_sizes[i];
          size_t alloc_sz = slab + pagesize + uword_size;
          void *ptr = mmap (NULL, alloc_sz, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
          if (ptr != MAP_FAILED)
            {
#ifdef MADV_NOHUGEPAGE
              /* Reads slide through the start of the buffer, so huge pages
                 would not save page faults; they would only make the first
                 read of each thread clear 2 MiB.  */
              madvise (ptr, alloc_sz, MADV_NOHUGEPAGE);
#endif
              buffer = ptr;
              bufalloc = alloc_sz;
              buffer_is_mmap = true;
              good_readsize = ALIGN_TO (GOOD_READSIZE_MIN, pagesize);
              return;
            }
        }
    }

  good_readsize = ALIGN_TO (GOOD_READSIZE_MIN, pagesize);
  bufalloc = 2 * good_readsize + pagesize + uword_size;
  buffer = ximalloc (bufalloc);
  buffer_is_mmap = false;
}

void
free_worker_buffer (void)
{
  if (buffer)
    {
      clear_asan_poison ();
      if (buffer_is_mmap)
        munmap (buffer, bufalloc);
      else
        free (buffer);
      buffer = nullptr;
      bufalloc = 0;
      buffer_is_mmap = false;
    }
}

/* Add two numbers that count input bytes or lines, and report an
   error if the addition overflows.  */
static intmax_t
add_count (intmax_t a, intmax_t b)
{
  intmax_t sum;
  if (ckd_add (&sum, a, b))
    die (EXIT_TROUBLE, 0, _("input is too large to count"));
  return sum;
}

/* Return true if BUF (of size SIZE) is all zeros.  */
static bool _GL_ATTRIBUTE_PURE
all_zeros (char const *buf, idx_t size)
{
  char const *p = buf;
  char const *lim = buf + size;

#if defined __AVX2__
  while (lim - p >= 128)
    {
      __m256i v0 = _mm256_loadu_si256 ((__m256i const *) (void const *) (p + 0));
      __m256i v1 = _mm256_loadu_si256 ((__m256i const *) (void const *) (p + 32));
      __m256i v2 = _mm256_loadu_si256 ((__m256i const *) (void const *) (p + 64));
      __m256i v3 = _mm256_loadu_si256 ((__m256i const *) (void const *) (p + 96));
      __m256i or01 = _mm256_or_si256 (v0, v1);
      __m256i or23 = _mm256_or_si256 (v2, v3);
      __m256i combined = _mm256_or_si256 (or01, or23);
      if (!_mm256_testz_si256 (combined, combined))
        return false;
      p += 128;
    }
  while (lim - p >= 32)
    {
      __m256i v = _mm256_loadu_si256 ((__m256i const *) (void const *) p);
      if (!_mm256_testz_si256 (v, v))
        return false;
      p += 32;
    }
#endif

  while (p < lim)
    {
      if (*p)
        return false;
      p++;
    }
  return true;
}

/* Reset the buffer for a new file, returning false if we should skip it.
   Initialize on the first time through. */
static bool
reset (int fd, struct stat *st)
{
  init_worker_buffer ();
  bufbeg = buflim = ALIGN_TO (buffer + 1, pagesize);
  bufbeg[-1] = eolbyte;
  bufdesc = fd;
  eof_known = false;
  bufoffset = fd == STDIN_FILENO ? lseek (fd, 0, SEEK_CUR) : 0;
  seek_failed = bufoffset < 0;

  /* Assume SEEK_DATA fails if SEEK_CUR does.  */
  seek_data_failed = seek_failed;

  if (seek_failed)
    {
      if (errno != ESPIPE)
        {
          suppressible_error (errno);
          return false;
        }
      bufoffset = 0;
    }
  return true;
}

/* Read up to READSIZE bytes, which is at most GOOD_READSIZE, of new
   stuff into the buffer, saving the specified
   amount of old stuff.  When we're done, 'bufbeg' points
   to the beginning of the buffer contents, and 'buflim'
   points just after the end.  Return false if there's an error.  */
static bool
fillbuf (idx_t save, struct stat *st, idx_t readsize)
{
  char *readbuf;

  /* After BUFLIM, we need room for a good-sized read plus a
     trailing uword.  Wrap within a hot L2-sized window unless a
     single long line forces a larger save.  */
  idx_t min_after_buflim = good_readsize + uword_size;
  idx_t hot_limit = 2 * good_readsize + pagesize + uword_size;
  idx_t limit = (ALIGN_TO (buffer + 1 + save, pagesize) < buflim
                 ? MIN (bufalloc, hot_limit)
                 : bufalloc);

  if (min_after_buflim <= buffer + limit - buflim)
    readbuf = buflim;
  else
    {
      char *newbuf;

      /* For data to be searched we need room for the saved bytes,
         plus at least a good-sized read.  */
      idx_t minsize = save + good_readsize;

      /* Add enough room so that the buffer is aligned and has room
         for byte sentinels fore and aft, and so that a uword can
         be read aft.  */
      ptrdiff_t incr_min = minsize - bufalloc + min_after_buflim;

      idx_t old_bufalloc = bufalloc;
      if (incr_min <= 0)
        newbuf = buffer;
      else
        {
          /* Try not to allocate more memory than the file size indicates,
             as that might cause unnecessary memory exhaustion if the file
             is large.  However, do not use the original file size as a
             heuristic if we've already read past the file end, as most
             likely the file is growing.  */
          ptrdiff_t alloc_max = -1;
          if (usable_st_size (st))
            {
              off_t to_be_read = st->st_size - bufoffset;
              ptrdiff_t a;
              if (0 <= to_be_read
                  && !ckd_add (&a, to_be_read, save + min_after_buflim))
                alloc_max = MAX (a, bufalloc + incr_min);
            }

          newbuf = xpalloc (nullptr, &bufalloc, incr_min, alloc_max, 1);
        }

      readbuf = ALIGN_TO (newbuf + 1 + save, pagesize);
      idx_t moved = save + 1;  /* Move the preceding byte sentinel too.  */
      memmove (readbuf - moved, buflim - moved, moved);
      if (0 < incr_min)
        {
          clear_asan_poison ();
          if (buffer_is_mmap)
            munmap (buffer, old_bufalloc);
          else
            free (buffer);
          buffer_is_mmap = false;
          buffer = newbuf;
        }
    }

  bufbeg = readbuf - save;

  clear_asan_poison ();

  ptrdiff_t fillsize;
  bool cc = true;

  while (true)
    {
      if (eof_known)
        fillsize = 0;
      else
        {
          fillsize = safe_read (bufdesc, readbuf, readsize);
          if (fillsize < 0)
            {
              fillsize = 0;
              cc = false;
            }
          else if (fillsize >= 0 && st->st_size < 0)
            {
              if (fillsize < good_readsize)
                {
                  st->st_size = fillsize;
                  eof_known = true;
                }
              else
                {
                  if (fstat (bufdesc, st) != 0)
                    {
                      fillsize = 0;
                      cc = false;
                    }
                  if (tls_walk_hooks && tls_walk_hooks->split_rest
                      && S_ISREG (st->st_mode)
                      && WALK_SPLIT_SIZE <= st->st_size)
                    tls_walk_hooks->split_rest ();
                }
            }
          /* Pseudo-files may report sizes of 0 or 4096, and files may
             grow, so trust the size only if one read returned exactly
             that many bytes and was not limited by the buffer.  */
          else if (bufoffset == 0 && S_ISREG (st->st_mode) && 0 < st->st_size
                   && fillsize == st->st_size && fillsize < good_readsize)
            eof_known = true;
        }
      bufoffset += fillsize;

      if (((fillsize == 0) | !skip_nuls) || save != 0
          || !all_zeros (readbuf, fillsize))
        break;
      if (out_byte)
        totalcc = add_count (totalcc, fillsize);
      totalnl = add_count (totalnl, fillsize);

      if (SEEK_DATA != SEEK_SET && !seek_data_failed)
        {
          /* Solaris SEEK_DATA fails with errno == ENXIO in a hole at EOF.  */
          off_t data_start = lseek (bufdesc, bufoffset, SEEK_DATA);
          if (data_start < 0 && errno == ENXIO
              && usable_st_size (st) && bufoffset < st->st_size)
            data_start = lseek (bufdesc, 0, SEEK_END);

          if (data_start < 0)
            seek_data_failed = true;
          else
            {
              if (out_byte)
                totalcc = add_count (totalcc, data_start - bufoffset);
              totalnl = add_count (totalnl, data_start - bufoffset);
              bufoffset = data_start;
            }
        }
    }

  buflim = readbuf + fillsize;

  /* Initialize the following word, because skip_easy_bytes and some
     matchers read (but do not use) those bytes.  This avoids false
     positive reports of these bytes being used uninitialized.  */
  memset (buflim, 0, uword_size);

  /* Mark the part of the buffer not filled by the read or set by
     the above memset call as ASAN-poisoned.  */
  asan_poison (buflim + uword_size, bufalloc - (buflim - buffer) - uword_size);

  return cc;
}

/* Flags controlling the style of output. */

/* Count '\n'-terminated lines in [BEG, LIM) containing TARGET (which
   must differ from '\n'), storing the total line count in *TOTAL_OUT.
   Caller guarantees BEG == LIM or LIM[-1] == '\n'.  */
static idx_t
count_lines_with_byte (char const *beg, char const *lim,
                       unsigned char target, idx_t *total_out)
{
  idx_t total = 0;
  idx_t matched = 0;
  uint64_t carry = 0;
#if defined __AVX2__
  __m256i v_nl = _mm256_set1_epi8 ('\n');
  __m256i v_tg = _mm256_set1_epi8 ((char) target);
  while (lim - beg >= 64)
    {
      __m256i v0 = _mm256_loadu_si256 ((__m256i const *) (void const *) beg);
      __m256i v1 = _mm256_loadu_si256 ((__m256i const *) (void const *)
                                       (beg + 32));
      uint32_t nl0 = (uint32_t) _mm256_movemask_epi8 (
        _mm256_cmpeq_epi8 (v0, v_nl));
      uint32_t tg0 = (uint32_t) _mm256_movemask_epi8 (
        _mm256_cmpeq_epi8 (v0, v_tg));
      uint64_t sum0 = (uint64_t) tg0 + (uint64_t) (~nl0) + carry;
      carry = sum0 >> 32;
      total += __builtin_popcount (nl0);
      matched += __builtin_popcount ((uint32_t) sum0 & nl0);

      uint32_t nl1 = (uint32_t) _mm256_movemask_epi8 (
        _mm256_cmpeq_epi8 (v1, v_nl));
      uint32_t tg1 = (uint32_t) _mm256_movemask_epi8 (
        _mm256_cmpeq_epi8 (v1, v_tg));
      uint64_t sum1 = (uint64_t) tg1 + (uint64_t) (~nl1) + carry;
      carry = sum1 >> 32;
      total += __builtin_popcount (nl1);
      matched += __builtin_popcount ((uint32_t) sum1 & nl1);
      beg += 64;
    }
#endif
  while (beg < lim)
    {
      unsigned char c = (unsigned char) *beg++;
      if (c == '\n')
        {
          total++;
          matched += (idx_t) carry;
          carry = 0;
        }
      else if (c == target)
        carry = 1;
    }
  *total_out = total;
  return matched;
}

idx_t _GL_ATTRIBUTE_PURE
count_newlines (char const *beg, char const *lim)
{
  idx_t newlines = 0;

#if defined __AVX2__
  if (lim - beg >= 128)
    {
      __m256i match_eol = _mm256_set1_epi8 (eolbyte);
      while (lim - beg >= 128)
        {
          __m256i v0 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 0));
          __m256i v1 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 32));
          __m256i v2 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 64));
          __m256i v3 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 96));
          unsigned int m0 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v0, match_eol));
          unsigned int m1 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v1, match_eol));
          unsigned int m2 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v2, match_eol));
          unsigned int m3 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v3, match_eol));
          newlines += __builtin_popcount (m0) + __builtin_popcount (m1)
                    + __builtin_popcount (m2) + __builtin_popcount (m3);
          beg += 128;
        }
    }
  while (lim - beg >= 32)
    {
      __m256i v = _mm256_loadu_si256 ((__m256i const *) (void const *) beg);
      __m256i match_eol = _mm256_set1_epi8 (eolbyte);
      unsigned int m = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v, match_eol));
      newlines += __builtin_popcount (m);
      beg += 32;
    }
#endif

  while (beg < lim)
    {
      beg = memchr (beg, eolbyte, lim - beg);
      if (!beg)
        break;
      newlines++;
      beg++;
    }

  return newlines;
}

static void
nlscan (char const *lim)
{
  idx_t newlines = count_newlines (lastnl, lim);
  totalnl = add_count (totalnl, newlines);
  lastnl = lim;
}

/* Print a whole line head (filename, line, byte).  The output data
   starts at BEG and contains LEN bytes; it is followed by at least
   uword_size bytes, the first of which may be temporarily modified.
   The output data comes from what is perhaps a larger input line that
   goes until LIM, where LIM[-1] is an end-of-line byte.  Use SEP as
   the separator on output.

   Return true unless the line was suppressed due to an encoding error.  */

static bool
print_line_head (char *beg, idx_t len, char const *lim, char sep)
{
  if (binary_files != TEXT_BINARY_FILES && unibyte_mask)
    {
      bool encoding_errors = buf_has_encoding_errors (beg, len);
      if (encoding_errors)
        {
          encoding_error_output = true;
          return false;
        }
    }

  if (out_file)
    {
      print_filename ();
      if (filename_mask)
        print_sep (sep);
      else
        putchar_errno (0);
    }

  if (out_line)
    {
      if (lastnl < lim)
        {
          nlscan (beg);
          totalnl = add_count (totalnl, 1);
          lastnl = lim;
        }
      print_offset (totalnl, line_num_color);
      print_sep (sep);
    }

  if (out_byte)
    {
      intmax_t pos = add_count (totalcc, beg - bufbeg);
      print_offset (pos, byte_num_color);
      print_sep (sep);
    }

  if (align_tabs && (out_file | out_line | out_byte) && len != 0)
    putchar_errno ('\t');

  return true;
}

static char *
print_line_middle (char *beg, char *lim,
                   const char *line_color, const char *match_color)
{
  idx_t match_size;
  ptrdiff_t match_offset;
  char *cur;
  char *mid = nullptr;
  char *b;

  for (cur = beg;
       (cur < lim
        && 0 <= (match_offset = execute (compiled_pattern, beg, lim - beg,
                                         &match_size, cur)));
       cur = b + match_size)
    {
      b = beg + match_offset;

      /* Avoid matching the empty line at the end of the buffer. */
      if (b == lim)
        break;

      /* Avoid hanging on grep --color "" foo */
      if (match_size == 0)
        {
          /* Make minimal progress; there may be further non-empty matches.  */
          /* XXX - Could really advance by one whole multi-octet character.  */
          match_size = 1;
          if (!mid)
            mid = cur;
        }
      else
        {
          /* This function is called on a matching line only,
             but is it selected or rejected/context?  */
          if (only_matching)
            {
              char sep = out_invert ? SEP_CHAR_REJECTED : SEP_CHAR_SELECTED;
              if (! print_line_head (b, match_size, lim, sep))
                return nullptr;
            }
          else
            {
              pr_sgr_start (line_color);
              if (mid)
                {
                  cur = mid;
                  mid = nullptr;
                }
              fwrite_errno (cur, 1, b - cur);
            }

          pr_sgr_start_if (match_color);
          fwrite_errno (b, 1, match_size);
          pr_sgr_end_if (match_color);
          if (only_matching)
            putchar_errno (eolbyte);
        }
    }

  if (only_matching)
    cur = lim;
  else if (mid)
    cur = mid;

  return cur;
}

static char *
print_line_tail (char *beg, const char *lim, const char *line_color)
{
  idx_t eol_size;
  idx_t tail_size;

  eol_size   = (lim > beg && lim[-1] == eolbyte);
  eol_size  += (lim - eol_size > beg && lim[-(1 + eol_size)] == '\r');
  tail_size  =  lim - eol_size - beg;

  if (tail_size > 0)
    {
      pr_sgr_start (line_color);
      fwrite_errno (beg, 1, tail_size);
      beg += tail_size;
      pr_sgr_end (line_color);
    }

  return beg;
}

static void
prline (char *beg, char *lim, char sep)
{
  bool matching;
  const char *line_color;
  const char *match_color;

  if (!only_matching)
    if (! print_line_head (beg, lim - beg - 1, lim, sep))
      return;

  matching = (sep == SEP_CHAR_SELECTED) ^ out_invert;

  if (color_option)
    {
      line_color = (((sep == SEP_CHAR_SELECTED)
                     ^ (out_invert && (color_option < 0)))
                    ? selected_line_color  : context_line_color);
      match_color = (sep == SEP_CHAR_SELECTED
                     ? selected_match_color : context_match_color);
    }
  else
    line_color = match_color = nullptr; /* Shouldn't be used.  */

  if ((only_matching && matching)
      || (color_option && (*line_color || *match_color)))
    {
      /* We already know that non-matching lines have no match (to colorize). */
      if (matching && (only_matching || *match_color))
        {
          beg = print_line_middle (beg, lim, line_color, match_color);
          if (! beg || __builtin_expect (tls_fatal_msg != nullptr, 0))
            return;
        }

      if (!only_matching && *line_color)
        {
          /* This code is exercised at least when grep is invoked like this:
             echo k| GREP_COLORS='sl=01;32' src/grep k --color=always  */
          beg = print_line_tail (beg, lim, line_color);
        }
    }

  if (!only_matching && lim > beg)
    fwrite_errno (beg, 1, lim - beg);

  if (line_buffered)
    fflush_errno ();

  if (!buffering_enabled && stdout_errno)
    die_write_error ();
  task_had_prline = true;

  lastout = lim;
}

/* Print pending lines of trailing context prior to LIM.  */
void
prpending (char const *lim)
{
  if (!lastout)
    lastout = bufbeg;
  for (; 0 < pending && lastout < lim; pending--)
    {
      char *nl = rawmemchr (lastout, eolbyte);
      prline (lastout, nl + 1, SEP_CHAR_REJECTED);
      if (__builtin_expect (tls_fatal_msg != nullptr, 0))
        return;
    }
}

/* Output the lines between BEG and LIM.  Deal with context.  */
void
prtext (char *beg, char *lim)
{
  char eol = eolbyte;

  if (!out_quiet && pending > 0)
    {
      prpending (beg);
      if (__builtin_expect (tls_fatal_msg != nullptr, 0))
        return;
    }

  char *p = beg;

  if (!out_quiet)
    {
      /* Deal with leading context.  */
      char const *bp = lastout ? lastout : bufbeg;
      for (intmax_t i = 0; i < out_before && p > bp; ++i)
        do
          --p;
        while (p[-1] != eol);

      /* Print the group separator unless the output is adjacent to
         the previous output in the file.  */
      bool is_used = buffering_enabled ? file_used : (file_used || global_used);
      if ((0 <= out_before || 0 <= out_after) && is_used
          && p != lastout && group_separator)
        print_group_separator ();
      else if (buffering_enabled && !task_had_prtext)
        task_sep = true;

      while (p < beg)
        {
          char *nl = rawmemchr (p, eol);
          nl++;
          prline (p, nl, SEP_CHAR_REJECTED);
          if (__builtin_expect (tls_fatal_msg != nullptr, 0))
            {
              task_had_prtext = true;
              return;
            }
          p = nl;
        }
    }

  intmax_t n;
  if (out_invert)
    {
      /* One or more lines are output.  */
      for (n = 0; p < lim && n < outleft; n++)
        {
          char *nl = rawmemchr (p, eol);
          nl++;
          if (!out_quiet)
            prline (p, nl, SEP_CHAR_SELECTED);
          p = nl;
        }
    }
  else
    {
      /* Just one line is output.  */
      if (!out_quiet)
        prline (beg, lim, SEP_CHAR_SELECTED);
      n = 1;
      p = lim;
    }

  after_last_match = bufoffset - (buflim - p);
  pending = out_quiet ? 0 : MAX (0, out_after);
  file_used = true;
  if (!buffering_enabled)
    global_used = true;
  task_had_prtext = true;
  outleft -= n;
}

/* Replace all NUL bytes in buffer P (which ends at LIM) with EOL.
   This avoids running out of memory when binary input contains a long
   sequence of zeros, which would otherwise be considered to be part
   of a long line.  *LIM should be EOL.  */
void
zap_nuls (char *p, char *lim, char eol)
{
  if (eol)
    while (true)
      {
        *lim = '\0';
        p += strlen (p);
        *lim = eol;
        if (p == lim)
          break;
        do
          *p++ = eol;
        while (!*p);
      }
}

/* Scan the specified portion of the buffer, matching lines (or
   between matching lines if OUT_INVERT is true).  Return a count of
   lines printed.  Replace all NUL bytes with NUL_ZAPPER as we go.  */
intmax_t
grepbuf (char *beg, char const *lim)
{
  if (__builtin_expect (single_byte_count_ok, 0) && beg < lim)
    {
      idx_t total = 0;
      idx_t matched = count_lines_with_byte (beg, lim,
                                             single_byte_count_target, &total);
      intmax_t n = out_invert ? (total - matched) : matched;
      if (n > 0)
        {
          file_used = true;
          if (!buffering_enabled)
            global_used = true;
          task_had_prtext = true;
          outleft -= n;
        }
      return n;
    }

  intmax_t outleft0 = outleft;
  char *endp;

  for (char *p = beg; p < lim; p = endp)
    {
      idx_t match_size;
      ptrdiff_t match_offset = execute (compiled_pattern, p, lim - p,
                                        &match_size, nullptr);
      if (match_offset < 0)
        {
          if (__builtin_expect (tls_fatal_msg != nullptr, 0))
            break;
          if (!out_invert)
            break;
          match_offset = lim - p;
          match_size = 0;
        }
      char *b = p + match_offset;
      endp = b + match_size;
      /* Avoid matching the empty line at the end of the buffer. */
      if (!out_invert && b == lim)
        break;
      if (!out_invert || p < b)
        {
          if (list_files != LISTFILES_NONE)
            return 1;
          char *prbeg = out_invert ? p : b;
          char *prend = out_invert ? b : endp;
          prtext (prbeg, prend);
          if (__builtin_expect (tls_fatal_msg != nullptr, 0))
            break;
          if (!outleft || done_on_match)
            {
              if (exit_on_match)
                {
                  if (!buffering_enabled)
                    {
                      GREP_TEST_DELAY ("quiet_exit");
                      atomic_store (&skip_clean_up_stdout, true);
                      exit (EXIT_SUCCESS);
                    }
                  task_quiet_exit = true;
                  break;
                }
              break;
            }
        }
    }

  return outleft0 - outleft;
}

/* Files searched in chunks are mapped at an address that is a multiple of
   CHUNK_MAP_ALIGN, the size of a PMD-level huge page on x86-64 and on
   arm64 with 4 KiB pages, so that the kernel can map each 2 MiB page
   cache folio of the file with a single page table entry.  */
enum { CHUNK_MAP_ALIGN = 2 * 1024 * 1024 };

struct retained_mmap_entry
{
  void *addr;
  size_t size;
};

static struct retained_mmap_entry retained_mmaps[MAX_RETAINED_MMAPS];
static size_t retained_mmaps_count = 0;
static uint64_t retained_mmap_bytes = 0;

/* Release MAP_ADDR[0..MAP_SIZE), retaining large mappings up to the
   configured caps so exit does not pay kernel TLB teardown overhead.  */
void
filemap_release (void *map_addr, size_t map_size, size_t mmap_size)
{
  if (!map_addr || map_addr == MAP_FAILED)
    return;
  if (mmap_size >= RETAINED_MMAP_MIN
      && map_size <= RETAINED_MMAP_BYTES_MAX
      && !rlimit_as_limited ())
    {
      while (retained_mmaps_count > 0
             && (retained_mmaps_count >= MAX_RETAINED_MMAPS
                 || (retained_mmap_bytes + map_size
                     > RETAINED_MMAP_BYTES_MAX)))
        {
          retained_mmaps_count--;
          munmap (retained_mmaps[retained_mmaps_count].addr,
                  retained_mmaps[retained_mmaps_count].size);
          retained_mmap_bytes -= retained_mmaps[retained_mmaps_count].size;
        }
      retained_mmaps[retained_mmaps_count].addr = map_addr;
      retained_mmaps[retained_mmaps_count].size = map_size;
      retained_mmaps_count++;
      retained_mmap_bytes += map_size;
    }
  else
    munmap (map_addr, map_size);
}


/* Map FD into memory with one anonymous guard page before and after the
   file mapping so data[-1] and data[effective_size] can hold eolbyte
   sentinels.  Return false if mmap fails or the initial probe finds NULs.  */
bool
filemap_map_with_sentinels (int fd, char const *fname, struct stat *st,
                             char **base_out, size_t *total_alloc_out,
                             char **data_out, size_t *effective_size_out)
{
  size_t ps = (size_t) pagesize;
  size_t align = MAX (ps, CHUNK_MAP_ALIGN);
  if ((uintmax_t) st->st_size > SIZE_MAX - align - 2 * ps)
    return false;
  size_t file_size = (size_t) st->st_size;
  size_t aligned_file_size = (file_size % ps == 0
                              ? file_size
                              : file_size + (ps - file_size % ps));

  /* Reserve room to start the file mapping on an ALIGN boundary after a
     guard page.  File offsets and addresses then agree modulo the huge
     page size, so the kernel can map each 2 MiB page cache folio with
     one PMD entry, and folios never straddle a PMD boundary.  */
  size_t reserve = aligned_file_size + align + ps;
  char *base = mmap (NULL, reserve, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == MAP_FAILED)
    return false;
#ifdef MADV_NOHUGEPAGE
  /* A guard page holds just one sentinel byte; writing it must not
     clear a whole huge page.  */
  madvise (base, reserve, MADV_NOHUGEPAGE);
#endif

  char *data = ALIGN_TO (base + ps, align);
  if (mmap (data, file_size, PROT_READ | PROT_WRITE,
            MAP_PRIVATE | MAP_FIXED, fd, 0)
      == MAP_FAILED)
    {
      munmap (base, reserve);
      return false;
    }
#ifdef MADV_HUGEPAGE
  /* Also make page faults on uncached parts of the file read 2 MiB
     folios, which later runs can map with PMD entries too.  */
  madvise (data, aligned_file_size, MADV_HUGEPAGE);
#endif

  /* Give back the reservation outside the two guard pages.  */
  char *map_end = base + reserve;
  char *guard_beg = data - ps;
  char *guard_end = data + aligned_file_size + ps;
  if (base < guard_beg && munmap (base, guard_beg - base) == 0)
    base = guard_beg;
  if (guard_end < map_end && munmap (guard_end, map_end - guard_end) == 0)
    map_end = guard_end;
  size_t total_alloc = map_end - base;

  data[-1] = eolbyte;
  if (data[file_size] != eolbyte)
    data[file_size] = eolbyte;

  char const *saved_filename = filename;
  filename = fname;
  seek_failed = false;
  size_t probe_len = MIN (file_size, (size_t) GOOD_READSIZE_MIN);
  bool has_nulls = (eolbyte && binary_files != TEXT_BINARY_FILES
                    && (memchr (data, '\0', probe_len) != nullptr
                        || file_must_have_nulls (0, fd, st)));
  filename = saved_filename;
  if (has_nulls)
    {
      munmap (base, total_alloc);
      return false;
    }

  size_t effective_size = file_size
    + (file_size > 0 && data[file_size - 1] != eolbyte);
  if (data[effective_size] != eolbyte)
    data[effective_size] = eolbyte;

  *base_out = base;
  *total_alloc_out = total_alloc;
  *data_out = data;
  *effective_size_out = effective_size;
  return true;
}


/* Flush buffered serial-mmap output in TLS_OUT to stdout, honoring any
   deferred inter-file group separator, and disable buffering.  */
static void
serial_mmap_flush_buffered (void)
{
  buffering_enabled = false;
  defer_fatal_errors = false;
  if (need_group_separator (task_had_prtext, task_sep))
    print_group_separator ();
  if (tls_out.len > 0)
    {
      fwrite_errno (tls_out.data, 1, tls_out.len);
      if (line_buffered)
        fflush_errno ();
      if (stdout_errno && task_had_prline)
        die_write_error ();
    }
  if (task_had_prtext)
    global_used = true;
  membuf_reset (&tls_out);
  membuf_reset (&tls_big);
  task_had_prtext = false;
  task_had_prline = false;
  task_sep = false;
}

/* Single-threaded mmap scan for large regular files when RLIMIT_AS is
   unlimited.  Returns false (leaving FD's offset and caller state intact)
   to fall back to grep()'s read() loop on mmap failure or NUL/context
   encoding-error boundaries.  */
#if defined __GNUC__ || defined __clang__
__attribute__ ((noinline))
#endif
static bool
grep_mmap_serial (int fd, struct stat *st, bool *ineof, intmax_t *count_out)
{
  if (rlimit_as_limited () || exit_on_match || !can_chunk_reg_file (st)
      || SAME_INODE (*st, out_stat)
      || (using_pcre_matcher ()
          && (out_invert || 0 <= out_before || 0 <= out_after))
      || (fd == STDIN_FILENO
          && (list_files != LISTFILES_NONE || lseek (fd, 0, SEEK_CUR) != 0)))
    return false;

  char *base = nullptr;
  char *data = nullptr;
  size_t total_alloc = 0;
  size_t effective_size = 0;
  if (!filemap_map_with_sentinels (fd, input_filename (), st, &base,
                                    &total_alloc, &data, &effective_size))
    return false;

  struct search_tls_state saved;
  save_search_tls (&saved);
  bool saved_global_used = global_used;
  bool saved_buffering = buffering_enabled;
  bool saved_defer = defer_fatal_errors;
  off_t saved_bufoffset = bufoffset;

  bufbeg = data;
  buflim = data + effective_size;
  lastnl = bufbeg;
  lastout = nullptr;
  totalcc = 0;
  totalnl = 0;
  outleft = max_count;
  after_last_match = 0;
  pending = 0;
  skip_nuls = (skip_empty_lines && !eolbyte
               && (out_quiet || (out_before < 0 && out_after < 0)));
  encoding_error_output = false;
  offset_width = compute_offset_width (st);
  bufoffset = st->st_size;
  seek_failed = false;

  bool check_nul = (eolbyte && binary_files != TEXT_BINARY_FILES);
  bool has_ctx = (0 <= out_before || 0 <= out_after);
  bool buffered = (check_nul && !out_quiet);
  bool used_buffer = buffered;
  if (buffered)
    {
      buffering_enabled = true;
      defer_fatal_errors = true;
      file_used = false;
      task_had_prtext = false;
      task_had_prline = false;
      task_sep = false;
      task_quiet_exit = false;
      tls_out = tls_big = (struct membuf) { .data = nullptr };
      tls_fatal_msg = nullptr;
    }

  intmax_t nlines = 0;
  bool search = true;
  bool fallback = false;
  for (char *p = bufbeg; p < buflim && (search || check_nul); )
    {
      char *q = buflim;
      if (CHUNK_PIECE < buflim - p)
        {
          char *nl = memchr (p + CHUNK_PIECE, eolbyte,
                             buflim - (p + CHUNK_PIECE));
          if (nl)
            q = nl + 1;
        }

      if (check_nul && memchr (p, '\0', q - p) != nullptr)
        {
          fallback = true;
          break;
        }

      if (search)
        {
          nlines += grepbuf (p, q);
          if (buffered
              && (tls_fatal_msg != nullptr
                  || (has_ctx && encoding_error_output)))
            {
              fallback = true;
              break;
            }
          if (out_line && !has_ctx && lastnl < q)
            nlscan (q);
          if (nlines && done_on_match)
            {
              search = false;
              if (binary_files != WITHOUT_MATCH_BINARY_FILES
                  && !patterns_have_nul && skip_empty_lines)
                check_nul = false;
            }
        }

      p = q;
      if (buffered && search && tls_out.len >= (16u << 20))
        {
          if (check_nul && memchr (p, '\0', buflim - p) != nullptr)
            {
              fallback = true;
              break;
            }
          check_nul = false;
          if (!has_ctx && !using_pcre_matcher ())
            {
              serial_mmap_flush_buffered ();
              file_used = (file_used || saved.file_used);
              buffered = false;
            }
          else
            {
              fallback = true;
              break;
            }
        }
    }

  if (!fallback && pending)
    {
      prpending (buflim);
      if (buffered
          && (tls_fatal_msg != nullptr
              || (has_ctx && encoding_error_output)))
        fallback = true;
    }

  if (fallback)
    {
      if (used_buffer)
        {
          membuf_free (&tls_out);
          membuf_free (&tls_big);
          free (tls_fatal_msg);
          tls_fatal_msg = nullptr;
        }
      restore_search_tls (&saved);
      global_used = saved_global_used;
      buffering_enabled = saved_buffering;
      defer_fatal_errors = saved_defer;
      bufoffset = saved_bufoffset;
      munmap (base, total_alloc);
      return false;
    }

  if (buffered)
    serial_mmap_flush_buffered ();
  if (used_buffer)
    {
      membuf_free (&tls_out);
      membuf_free (&tls_big);
      file_used = (file_used || saved.file_used);
    }

  if (binary_files == BINARY_BINARY_FILES && !out_quiet
      && encoding_error_output)
    task_error (0, _("%s: binary file matches"), input_filename ());

  filemap_release (base, total_alloc, effective_size);
  bufbeg = buflim = lastout = nullptr;
  lastnl = nullptr;
  *ineof = (fd != STDIN_FILENO);
  *count_out = nlines;
  return true;
}



/* Record that a quiet match in the current file satisfied the search,
   exiting immediately when unbuffered -q is active.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE void
grep_mark_quiet_match_used (void)
{
  if (list_files == LISTFILES_NONE)
    {
      file_used = true;
      if (!buffering_enabled)
        global_used = true;
      task_had_prtext = true;
      if (exit_on_match)
        {
          if (!buffering_enabled)
            {
              GREP_TEST_DELAY ("quiet_exit");
              atomic_store (&skip_clean_up_stdout, true);
              exit (EXIT_SUCCESS);
            }
          task_quiet_exit = true;
        }
    }
}

/* Complete a single-buffer file scan when the deferred-nulls pre-scan
   found a match at DEFER_OFF and the buffer contains no NUL bytes.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE void
grep_finish_defer_nulls (ptrdiff_t defer_off, intmax_t *nlines_inout,
                         bool *ineof_out)
{
  if (list_files == LISTFILES_MATCHING
      || (done_on_match && out_quiet && !count_matches))
    {
      grep_mark_quiet_match_used ();
      *nlines_inout = 1;
      *ineof_out = true;
      return;
    }

  lastnl = bufbeg;
  if (lastout)
    lastout = bufbeg;
  char *beg = (out_before <= 0) ? bufbeg + defer_off : bufbeg;
  char *lim = buflim;
  if (outleft)
    *nlines_inout += grepbuf (beg, lim);
  if (pending)
    prpending (lim);
  *ineof_out = true;
}

/* When scanning a large regular file in quiet/done_on_match mode (-q or
   binary match probing) where NUL zapping does not affect literal -F
   matches, mmap and scan the remainder of FD directly.  Return true if
   the mmap scan completed the file.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE bool
grep_try_fast_binary_mmap (int fd, struct stat *st, idx_t residue,
                           intmax_t *nlines_inout)
{
  if (st->st_size < 0)
    fstat (fd, st);
  if (!S_ISREG (st->st_mode) || st->st_size < FAST_BIN_MMAP_MIN)
    return false;

  if (tls_walk_hooks && tls_walk_hooks->split_rest)
    tls_walk_hooks->split_rest ();
  size_t scan_start = (size_t) bufoffset - (size_t) residue;
  char const *map = mmap (nullptr, st->st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (map == MAP_FAILED)
    return false;

#ifdef MADV_SEQUENTIAL
  madvise ((void *) map, st->st_size, MADV_SEQUENTIAL);
#elif defined POSIX_MADV_SEQUENTIAL
  posix_madvise ((void *) map, st->st_size, POSIX_MADV_SEQUENTIAL);
#endif
  if (tls_walk_hooks && tls_walk_hooks->bin_scan
      && st->st_size >= WALK_BIN_SCAN_MIN && configured_threads > 1)
    {
      GREP_TEST_ROUTE (WALK_BIN_SCAN, input_filename ());
      if (tls_walk_hooks->bin_scan (map, st->st_size, scan_start))
        *nlines_inout = 1;
    }
  else if (scan_start < (size_t) st->st_size)
    {
      GREP_TEST_ROUTE (QUIET_MMAP, input_filename ());
      idx_t msize = 0;
      ptrdiff_t off = execute (compiled_pattern, map + scan_start,
                               st->st_size - scan_start, &msize, nullptr);
      if (off >= 0)
        *nlines_inout = 1;
    }
  munmap ((void *) map, st->st_size);
  if (*nlines_inout > 0)
    grep_mark_quiet_match_used ();
  return true;
}

/* Skip the lines that tls_lookahead proves clean, if any.  The caller
   has accounted for all but the last *RESIDUE bytes read, a partial
   line, and *SAVE == *RESIDUE.  Return how many bytes to read next: null
   bytes are looked for one read at a time, so each read must still end
   where it would have without the skip.  */
static idx_t
skip_clean_lines (int fd, struct stat const *st, idx_t *residue, idx_t *save)
{
  lookahead_fn look = tls_lookahead;
  tls_lookahead = nullptr;

  off_t beg = bufoffset - *residue;
  struct lookahead_result r;
  if (! look (fd, st, beg, &r) || r.resume <= bufoffset
      || lseek (fd, r.resume, SEEK_SET) < 0)
    return good_readsize;

  if (out_byte)
    totalcc = add_count (totalcc, r.resume - beg);
  if (out_line)
    totalnl = add_count (totalnl, r.newlines);
  idx_t into = (r.resume - bufoffset) % good_readsize;
  bufoffset = r.resume;
  buflim[-1] = eolbyte;
  *residue = *save = 0;
  return good_readsize - into;
}

/* Search a given (non-directory) file.  Return a count of lines printed.
   Set *INEOF to true if end-of-file reached.  */
static intmax_t
grep (int fd, struct stat *st, bool *ineof)
{
  intmax_t nlines, i;
  idx_t residue, save;
  char eol = eolbyte;
  char nul_zapper = '\0';
  bool done_on_match_0 = done_on_match;
  bool out_quiet_0 = out_quiet;

  /* The value of NLINES when nulls were first deduced in the input;
     this is not necessarily the same as the number of matching lines
     before the first null.  -1 if no input nulls have been deduced.  */
  intmax_t nlines_first_null = -1;

  if (! reset (fd, st))
    return 0;

  totalcc = 0;
  lastout = nullptr;
  totalnl = 0;
  outleft = max_count;
  after_last_match = 0;
  pending = 0;
  skip_nuls = (skip_empty_lines && !eol
               && (out_quiet || (out_before < 0 && out_after < 0)));
  encoding_error_output = false;

  nlines = 0;
  residue = 0;
  save = 0;

  if (! fillbuf (save, st, good_readsize))
    {
      suppressible_error (errno);
      return 0;
    }

  offset_width = compute_offset_width (st);

  for (bool firsttime = true; ; firsttime = false)
    {
      ptrdiff_t defer_off = -1;
      bool defer_nulls = (firsttime && eof_known && !out_invert
                          && list_files != LISTFILES_NONMATCHING
                          && using_fgrep_matcher ()
                          && !match_lines
                          && skip_empty_lines && !patterns_have_nul
                          && bufbeg < buflim && buflim[-1] == eol
                          && binary_files != TEXT_BINARY_FILES && eol);
      if (defer_nulls)
        {
          idx_t msize = 0;
          defer_off = execute (compiled_pattern, bufbeg, buflim - bufbeg,
                               &msize, nullptr);
          if (defer_off < 0)
            {
              *ineof = true;
              goto finish_grep;
            }
        }

      if (nlines_first_null < 0 && eol && binary_files != TEXT_BINARY_FILES
          && (buf_has_nulls (bufbeg, buflim - bufbeg)
              || (firsttime && file_must_have_nulls (buflim - bufbeg, fd, st))))
        {
          if (binary_files == WITHOUT_MATCH_BINARY_FILES)
            return 0;
          if (!count_matches)
            {
              out_quiet = true;
              if (max_count == INTMAX_MAX)
                done_on_match = true;
            }
          nlines_first_null = nlines;
          nul_zapper = eol;
          skip_nuls = skip_empty_lines;
        }

      if (defer_off >= 0 && nlines_first_null < 0)
        {
          grep_finish_defer_nulls (defer_off, &nlines, ineof);
          goto finish_grep;
        }

      lastnl = bufbeg;
      if (lastout)
        lastout = bufbeg;

      char *beg = bufbeg + save;

      /* no more data to scan (eof) except for maybe a residue -> break */
      if (beg == buflim)
        {
          *ineof = true;
          break;
        }

      bool can_fast_mmap = (fd != STDIN_FILENO
                            && out_quiet && done_on_match && !out_invert
                            && !count_matches
                            && skip_empty_lines && !patterns_have_nul
                            && (nlines_first_null == 0
                                || (nlines_first_null < 0
                                    && binary_files != WITHOUT_MATCH_BINARY_FILES))
                            && using_fgrep_matcher ()
                            && !match_lines && !match_words && eol != '\0'
                            && (!localeinfo.multibyte || localeinfo.using_utf8));
      zap_nuls (beg, buflim, nul_zapper);

      /* Determine new residue (the length of an incomplete line at the end of
         the buffer, 0 means there is no incomplete last line).  */
      char *last_eol = memrchr (beg, eol, buflim - beg);
      beg -= residue;
      char *lim = last_eol ? last_eol + 1 : beg;
      residue = buflim - lim;

      if (beg < lim)
        {
          if (outleft)
            nlines += grepbuf (beg, lim);
          if (pending && !__builtin_expect (tls_fatal_msg != nullptr, 0))
            prpending (lim);
          if (__builtin_expect (tls_fatal_msg != nullptr, 0)
              || (!outleft && !pending)
              || (done_on_match && MAX (0, nlines_first_null) < nlines))
            goto finish_grep;
        }

      if (can_fast_mmap && firsttime && !eof_known
          && grep_try_fast_binary_mmap (fd, st, residue, &nlines))
        goto finish_grep;

      /* The last OUT_BEFORE lines at the end of the buffer will be needed as
         leading context if there is a matching line at the begin of the
         next data. Make beg point to their begin.  */
      i = 0;
      beg = lim;
      while (i < out_before && beg > bufbeg && beg != lastout)
        {
          ++i;
          do
            --beg;
          while (beg[-1] != eol);
        }

      /* Detect whether leading context is adjacent to previous output.  */
      if (beg != lastout)
        lastout = nullptr;

      /* Handle some details and read more data to scan.  */
      save = residue + lim - beg;
      if (out_byte)
        totalcc = add_count (totalcc, buflim - bufbeg - save);
      if (out_line)
        nlscan (beg);
      idx_t readsize = good_readsize;
      if (tls_lookahead && nlines_first_null < 0
          && LOOK_PREFIX <= bufoffset - residue)
        readsize = skip_clean_lines (fd, st, &residue, &save);
      if (! fillbuf (save, st, readsize))
        {
          suppressible_error (errno);
          goto finish_grep;
        }

      /* A traversal that has not recruited the worker threads yet should
         not wait for the end of a long file to do so.  */
      if (tls_walk_hooks && tls_walk_hooks->maybe_recruit)
        tls_walk_hooks->maybe_recruit ();
    }
  if (residue)
    {
      *buflim++ = eol;
      if (outleft)
        nlines += grepbuf (bufbeg + save - residue, buflim);
      if (pending && !__builtin_expect (tls_fatal_msg != nullptr, 0))
        prpending (buflim);
    }

 finish_grep:
  done_on_match = done_on_match_0;
  out_quiet = out_quiet_0;
  if (!tls_fatal_msg && binary_files == BINARY_BINARY_FILES && !out_quiet
      && (encoding_error_output
          || (0 <= nlines_first_null && nlines_first_null < nlines)))
    task_error (0, _("%s: binary file matches"), input_filename ());
  return nlines;
}

static bool
grepdirent (FTS *fts, FTSENT *ent, bool command_line)
{
  bool follow;
  command_line &= ent->fts_level == FTS_ROOTLEVEL;

  if (ent->fts_info == FTS_DP)
    return true;

  if (!command_line
      && skipped_file (ent->fts_name, false,
                       (ent->fts_info == FTS_D || ent->fts_info == FTS_DC
                        || ent->fts_info == FTS_DNR)))
    {
      fts_set (fts, ent, FTS_SKIP);
      return true;
    }

  filename = ent->fts_path;
  if (omit_dot_slash && filename[1])
    filename += 2;
  follow = (fts->fts_options & FTS_LOGICAL
            || (fts->fts_options & FTS_COMFOLLOW && command_line));

  switch (ent->fts_info)
    {
    case FTS_D:
      return true;

    case FTS_DC:
      if (!suppress_errors)
        task_error (0, _("%s: warning: recursive directory loop"), filename);
      return true;

    case FTS_DNR:
    case FTS_ERR:
    case FTS_NS:
      suppressible_error (ent->fts_errno);
      return true;

    case FTS_DEFAULT:
    case FTS_NSOK:
      if (skip_devices (command_line))
        {
          struct stat *st = ent->fts_statp;
          struct stat st1;
          if (! st->st_mode)
            {
              /* The file type is not already known.  Get the file status
                 before opening, since opening might have side effects
                 on a device.  */
              int flag = follow ? 0 : AT_SYMLINK_NOFOLLOW;
              if (fstatat (fts->fts_cwd_fd, ent->fts_accpath, &st1, flag) != 0)
                {
                  suppressible_error (errno);
                  return true;
                }
              st = &st1;
            }
          if (is_device_mode (st->st_mode))
            return true;
        }
      break;

    case FTS_F:
    case FTS_SLNONE:
      break;

    case FTS_SL:
    case FTS_W:
      return true;

    default:
      abort ();
    }

  return grepfile (fts->fts_cwd_fd, ent->fts_accpath, follow, command_line);
}

/* True if errno is ERR after 'open ("symlink", ... O_NOFOLLOW ...)'.
   POSIX specifies ELOOP, but it's EMLINK on FreeBSD and EFTYPE on NetBSD.  */
static bool
open_symlink_nofollow_error (int err)
{
  if (err == ELOOP || err == EMLINK)
    return true;
#ifdef EFTYPE
  if (err == EFTYPE)
    return true;
#endif
  return false;
}

bool
grepfile (int dirdesc, char const *name, bool follow, bool command_line)
{
  int oflag = (O_RDONLY | O_NOCTTY
               | (IGNORE_DUPLICATE_BRANCH_WARNING
                  (binary ? O_BINARY : 0))
               | (follow ? 0 : O_NOFOLLOW)
               | (skip_devices (command_line) ? O_NONBLOCK : 0));
  int desc = openat_safer (dirdesc, name, oflag);
  if (desc < 0)
    {
      if (follow || ! open_symlink_nofollow_error (errno))
        suppressible_error (errno);
      return true;
    }
  return grepdesc (desc, command_line);
}

/* Read all data from FD, with status ST.  Return true if successful,
   false (setting errno) otherwise.  */
static bool
drain_input (int fd, struct stat const *st)
{
  ssize_t nbytes;
  if (S_ISFIFO (st->st_mode) && dev_null_output)
    {
#ifdef SPLICE_F_MOVE
      /* Should be faster, since it need not copy data to user space.  */
      nbytes = splice (fd, nullptr, STDOUT_FILENO, nullptr,
                       good_readsize, SPLICE_F_MOVE);
      if (0 <= nbytes || errno != EINVAL)
        {
          while (0 < nbytes)
            nbytes = splice (fd, nullptr, STDOUT_FILENO, nullptr,
                             good_readsize, SPLICE_F_MOVE);
          return nbytes == 0;
        }
#endif
    }
  clear_asan_poison ();
  while ((nbytes = safe_read (fd, buffer, bufalloc)))
    if (nbytes < 0)
      return false;
  return true;
}

/* Finish reading from FD, with status ST and where end-of-file has
   been seen if INEOF.  Typically this is a no-op, but when reading
   from standard input this may adjust the file offset or drain a
   pipe.  */

static void
finalize_input (int fd, struct stat const *st, bool ineof)
{
  if (fd == STDIN_FILENO
      && (outleft
          ? (!ineof
             && (seek_failed
                 || (lseek (fd, 0, SEEK_END) < 0
                     /* Linux proc file system has EINVAL (Bug#25180).  */
                     && errno != EINVAL))
             && ! drain_input (fd, st))
          : (bufoffset != after_last_match && !seek_failed
             && lseek (fd, after_last_match, SEEK_SET) < 0)))
    suppressible_error (errno);
}

bool
grepdesc (int desc, bool command_line)
{
  intmax_t count;
  bool status = true;
  bool ineof = false;
  struct stat st;

  if (known_reg_nostat)
    {
      known_reg_nostat = false;
      st.st_mode = S_IFREG;
      st.st_size = -1;
      count = grep (desc, &st, &ineof);
      goto post_grep;
    }

  /* Get the file status, possibly for the second time.  This catches
     a race condition if the directory entry changes after the
     directory entry is read and before the file is opened.  For
     example, normally DESC is a directory only at the top level, but
     there is an exception if some other process substitutes a
     directory for a non-directory while 'grep' is running.  */
  if (fstat (desc, &st) != 0)
    {
      suppressible_error (errno);
      goto closeout;
    }

  if (tls_walk_hooks && tls_walk_hooks->split_rest
      && S_ISREG (st.st_mode) && WALK_SPLIT_SIZE <= st.st_size)
    tls_walk_hooks->split_rest ();

  if (desc != STDIN_FILENO && skip_devices (command_line)
      && is_device_mode (st.st_mode))
    goto closeout;

  if (desc != STDIN_FILENO && command_line
      && skipped_file (filename, true, S_ISDIR (st.st_mode) != 0))
    goto closeout;

  /* Don't output file names if invoked as 'grep -r PATTERN NONDIRECTORY'.  */
  if (out_file < 0)
    out_file = !!S_ISDIR (st.st_mode);

  if (desc != STDIN_FILENO
      && directories == RECURSE_DIRECTORIES && S_ISDIR (st.st_mode))
    {
      /* Traverse the directory starting with its full name, because
         unfortunately fts provides no way to traverse the directory
         starting from its file descriptor.  */

      FTS *fts;
      FTSENT *ent;
      int opts = fts_options & ~(command_line ? 0 : FTS_COMFOLLOW);
      char *fts_arg[2];

      /* Close DESC now, to conserve file descriptors if the race
         condition occurs many times in a deep recursion.  */
      if (close (desc) != 0)
        suppressible_error (errno);

      char *full_arg = xstrdup (input_filename ());
      search_defer_post = false;
      tls_filename_resolver = nullptr;

      fts_arg[0] = full_arg;
      fts_arg[1] = nullptr;
      fts = fts_open (fts_arg, opts, nullptr);

      if (!fts)
        xalloc_die ();
      while ((ent = fts_read (fts)))
        status &= grepdirent (fts, ent, command_line);
      if (errno)
        suppressible_error (errno);
      if (fts_close (fts) != 0)
        suppressible_error (errno);
      free (full_arg);
      return status;
    }
  if (desc != STDIN_FILENO
      && ((directories == SKIP_DIRECTORIES && S_ISDIR (st.st_mode))
          || ((devices == SKIP_DEVICES
               || (devices == READ_COMMAND_LINE_DEVICES && !command_line))
              && is_device_mode (st.st_mode))))
    goto closeout;

  /* If there is a regular file on stdout and the current file refers
     to the same i-node, we have to report the problem and skip it.
     Otherwise when matching lines from some other input reach the
     disk before we open this file, we can end up reading and matching
     those lines and appending them to the file from which we're reading.
     Then we'd have what appears to be an infinite loop that'd terminate
     only upon filling the output file system or reaching a quota.
     However, there is no risk of an infinite loop if grep is generating
     no output, i.e., with --silent, --quiet, -q.
     Similarly, with any of these:
       --max-count=N (-m) (for N >= 2)
       --files-with-matches (-l)
       --files-without-match (-L)
     there is no risk of trouble.
     For --max-count=1, grep stops after printing the first match,
     so there is no risk of malfunction.  But even --max-count=2, with
     input==output, while there is no risk of infloop, there is a race
     condition that could result in "alternate" output.  */
  if (!out_quiet && list_files == LISTFILES_NONE && 1 < max_count
      && S_ISREG (st.st_mode) && SAME_INODE (st, out_stat))
    {
      if (! suppress_errors)
        task_error (0, _("%s: input file is also the output"), input_filename ());
      if (buffering_enabled)
        tls_errseen = true;
      else
        errseen = true;
      goto closeout;
    }

  /* In exact mode, let the committer read the output file; see
     TLS_MAY_DEFER.  */
  if (tls_may_defer && S_ISREG (st.st_mode) && SAME_INODE (st, out_stat))
    {
      tls_deferred = true;
      goto closeout;
    }

  if (__builtin_expect (configured_threads <= 1, 0)
      && grep_mmap_serial (desc, &st, &ineof, &count))
    ;
  else
    count = grep (desc, &st, &ineof);
 post_grep:
  if (__builtin_expect (tls_fatal_msg != nullptr, 0))
    goto closeout;
  status = !count;
  if (search_defer_post && tls_err.len == 0
      && (count_matches || list_files != LISTFILES_NONE))
    {
      if (count_matches
          || list_files == (status ? LISTFILES_NONMATCHING : LISTFILES_MATCHING))
        {
          search_post_grep = true;
          search_post_count = count;
        }
      goto closeout;
    }

  if (count_matches)
    print_file_count (count);

  if (list_files == LISTFILES_NONE)
    finalize_input (desc, &st, ineof);
  else
    print_listed_file (status);

 closeout:
  if (desc != STDIN_FILENO && close (desc) != 0)
    suppressible_error (errno);
  return status;
}

bool
grep_command_line_arg (char const *arg)
{
  if (STREQ (arg, "-"))
    {
      filename = label;
      if (stdin_is_closed)
        {
          suppressible_error (EBADF);
          return true;
        }
      if (binary)
        xset_binary_mode (STDIN_FILENO, O_BINARY);
      return grepdesc (STDIN_FILENO, true);
    }
  else
    {
      filename = arg;
      return grepfile (AT_FDCWD, arg, true, true);
    }
}
