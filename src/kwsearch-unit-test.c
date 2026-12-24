/* Unit tests for src/kwsearch.c.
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

#include <config.h>
#include "kwsearch.c"

#include <stdio.h>

#define S(lit) (lit), (idx_t) (sizeof (lit) - 1)

/* Minimal grep.c globals and stubs needed by kwsearch.c and dfasearch.c.  */
bool match_icase;
bool match_words;
bool match_lines;
char eolbyte = '\n';
struct localeinfo localeinfo;

char const * _GL_ATTRIBUTE_CONST
input_filename (void)
{
  return "kwsearch-unit-input";
}

char const *
pattern_file_name (idx_t lineno, idx_t *new_lineno)
{
  *new_lineno = lineno;
  return "";
}

void
fgrep_to_grep_pattern (char **keys_p, idx_t *len_p)
{
  idx_t len = *len_p;
  char *keys = *keys_p;
  mbstate_t mb_state;
  mbszero (&mb_state);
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
              *p++ = '\\';
              break;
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

static int failures;

static void
check_cond (char const *label, bool ok)
{
  if (!ok)
    {
      fprintf (stderr, "FAIL %s\n", label);
      failures++;
    }
}

/* Copy SRC[0..LEN) into an exact-sized heap buffer without sentinel so
   AddressSanitizer catches any out-of-bounds read.  */
static char *
exact_dup (char const *src, idx_t len)
{
  char *p = malloc (len ? (size_t) len : 1);
  if (!p)
    abort ();
  if (len > 0)
    memcpy (p, src, (size_t) len);
  return p;
}

/* Allocate a pattern buffer with a trailing '\n' as Fcompile expects.  */
static char *
make_pat (char const *src, idx_t len)
{
  char *p = ximalloc (len + 2);
  if (len > 0)
    memcpy (p, src, (size_t) len);
  p[len] = '\n';
  p[len + 1] = '\0';
  return p;
}

/* Allocate a search buffer with a leading EOL sentinel at buf[-1].  */
static char *
make_search_buf (char const *src, idx_t len, char eol, char **raw_out)
{
  char *raw = ximalloc (len + 3);
  raw[0] = eol;
  if (len > 0)
    memcpy (raw + 1, src, (size_t) len);
  raw[len + 1] = eol;
  raw[len + 2] = '\0';
  *raw_out = raw;
  return raw + 1;
}

/* Pure scalar reference for find_utf8_icase_quirk.  */
static char const *
ref_find_utf8_icase_quirk (char const *buf, idx_t len, unsigned char mask)
{
  if (!mask || len < 2)
    return nullptr;
  for (idx_t i = 0; i + 1 < len; i++)
    {
      unsigned char c0 = buf[i];
      unsigned char c1 = buf[i + 1];
      if ((mask & 1) && c0 == 0xc4 && c1 == 0xb1)
        return buf + i;
      if ((mask & 2) && c0 == 0xc5 && c1 == 0xbf)
        return buf + i;
    }
  return nullptr;
}

static void
test_find_utf8_icase_quirk_parity (void)
{
  /* Exact-sized ASan sweep across lengths 0..65, masks 0..3, with quirks
     and non-quirk high bytes at every position including 32B straddles.  */
  for (idx_t len = 0; len <= 65; len++)
    {
      char *buf = exact_dup ("", 0);
      free (buf);
      buf = malloc (len ? (size_t) len : 1);
      if (!buf)
        abort ();

      /* Pure ASCII.  */
      if (len > 0)
        memset (buf, 'a', (size_t) len);
      for (unsigned char m = 0; m <= 3; m++)
        check_cond ("quirk-ascii",
                    find_utf8_icase_quirk (buf, len, m)
                    == ref_find_utf8_icase_quirk (buf, len, m));

      /* Non-quirk high bytes (U+00E9, U+0130, U+017E, invalid 0xFF).  */
      if (len >= 2)
        {
          for (idx_t pos = 0; pos + 1 < len; pos += 7)
            {
              buf[pos] = (char) 0xc4;
              buf[pos + 1] = (char) 0xb0;
            }
          buf[len - 1] = (char) 0xc4;
          for (unsigned char m = 0; m <= 3; m++)
            check_cond ("quirk-nonmatch-high",
                        find_utf8_icase_quirk (buf, len, m)
                        == ref_find_utf8_icase_quirk (buf, len, m));
        }

      /* Truncated lead byte 0xc4 or 0xc5 at exact end - 1.  */
      if (len >= 1)
        {
          memset (buf, 'z', (size_t) len);
          buf[len - 1] = (char) 0xc4;
          check_cond ("quirk-trunc-c4",
                      find_utf8_icase_quirk (buf, len, 3) == nullptr);
          buf[len - 1] = (char) 0xc5;
          check_cond ("quirk-trunc-c5",
                      find_utf8_icase_quirk (buf, len, 3) == nullptr);
        }

      /* Quirk placed at every offset 0..len-2 (hits 31/32 & 63/64!).  */
      for (idx_t pos = 0; pos + 1 < len; pos++)
        {
          memset (buf, 'x', (size_t) len);
          /* Put a non-quirk high byte earlier to force the AVX2 inner
             chunk loop to scan past it.  */
          if (pos >= 2)
            {
              buf[0] = (char) 0xc3;
              buf[1] = (char) 0xa9;
            }
          buf[pos] = (char) 0xc4;
          buf[pos + 1] = (char) 0xb1;
          for (unsigned char m = 0; m <= 3; m++)
            check_cond ("quirk-dotless-i",
                        find_utf8_icase_quirk (buf, len, m)
                        == ref_find_utf8_icase_quirk (buf, len, m));

          buf[pos] = (char) 0xc5;
          buf[pos + 1] = (char) 0xbf;
          for (unsigned char m = 0; m <= 3; m++)
            check_cond ("quirk-long-s",
                        find_utf8_icase_quirk (buf, len, m)
                        == ref_find_utf8_icase_quirk (buf, len, m));
        }

      free (buf);
    }

  /* Explicit 32-byte boundary straddle checks with both quirks present.  */
  char straddle[64];
  memset (straddle, 'b', sizeof straddle);
  straddle[31] = (char) 0xc4;
  straddle[32] = (char) 0xb1;
  straddle[40] = (char) 0xc5;
  straddle[41] = (char) 0xbf;
  char *es = exact_dup (straddle, sizeof straddle);
  check_cond ("quirk-straddle-m1",
              find_utf8_icase_quirk (es, 64, 1) == es + 31);
  check_cond ("quirk-straddle-m2",
              find_utf8_icase_quirk (es, 64, 2) == es + 40);
  check_cond ("quirk-straddle-m3",
              find_utf8_icase_quirk (es, 64, 3) == es + 31);
  free (es);
}

static void
test_shared_kwset_and_clone (bool is_utf8)
{
  match_icase = false;
  match_words = false;
  match_lines = false;
  eolbyte = '\n';

  char *p1 = make_pat (S ("alpha"));
  struct kwsearch *kw1 = Fcompile (p1, 5, 0, false);
  check_cond ("sk-init-cache", kwset_cache == kw1->shared);
  check_cond ("sk-init-refs", atomic_load (&kw1->shared->refs) == 1);

  /* Cache hit on identical compile.  */
  struct kwsearch *kw2 = Fcompile (p1, 5, 0, false);
  check_cond ("sk-hit", kw2->shared == kw1->shared);
  check_cond ("sk-hit-refs", atomic_load (&kw1->shared->refs) == 2);

  /* Fclone shares kwset and bumps refs.  */
  struct kwsearch *kw3 = Fclone (kw1);
  check_cond ("sk-clone", kw3 != nullptr && kw3->shared == kw1->shared);
  check_cond ("sk-clone-refs", atomic_load (&kw1->shared->refs) == 3);

  /* Cache miss on each individual key field while kw1 is live.  */
  char *p_diff_sz = make_pat (S ("alpha1"));
  struct kwsearch *km = Fcompile (p_diff_sz, 6, 0, false);
  check_cond ("sk-miss-size",
              km->shared != kw1->shared && atomic_load (&km->shared->refs) == 1
              && kwset_cache == kw1->shared);
  Ffree (km);
  free (p_diff_sz);

  char *p_diff_pat = make_pat (S ("bravo"));
  km = Fcompile (p_diff_pat, 5, 0, false);
  check_cond ("sk-miss-pat", km->shared != kw1->shared);
  Ffree (km);
  free (p_diff_pat);

  match_icase = true;
  km = Fcompile (p1, 5, 0, false);
  check_cond ("sk-miss-icase", km->shared != kw1->shared);
  Ffree (km);
  match_icase = false;

  match_words = true;
  km = Fcompile (p1, 5, 0, false);
  check_cond ("sk-miss-words", km->shared != kw1->shared);
  if (!is_utf8)
    {
      /* In single-byte locale with -w, Fcompile builds kwsearch->re and
         Fclone must return nullptr.  */
      check_cond ("fclone-re-null",
                  km->re != nullptr && Fclone (km) == nullptr);
      char *raw = nullptr;
      char *sbuf = make_search_buf (S ("alphabeta alpha\n"), '\n', &raw);
      idx_t msz = 0;
      ptrdiff_t off = Fexecute (km, sbuf, 16, &msz, nullptr);
      check_cond ("fexec-sb-word-re", off == 0 && msz == 16);
      free (raw);
    }
  Ffree (km);
  match_words = false;

  match_lines = true;
  km = Fcompile (p1, 5, 0, false);
  check_cond ("sk-miss-lines", km->shared != kw1->shared);
  Ffree (km);
  match_lines = false;

  km = Fcompile (p1, 5, 0, true);
  check_cond ("sk-miss-exact", km->shared != kw1->shared);
  Ffree (km);

  eolbyte = '\0';
  km = Fcompile (p1, 5, 0, false);
  check_cond ("sk-miss-eolbyte", km->shared != kw1->shared);
  Ffree (km);
  eolbyte = '\n';

  /* Refcount teardown invalidates kwset_cache only when last ref drops.  */
  Ffree (kw3);
  check_cond ("sk-free-3",
              kwset_cache == kw1->shared
              && atomic_load (&kw1->shared->refs) == 2);
  Ffree (kw2);
  check_cond ("sk-free-2",
              kwset_cache == kw1->shared
              && atomic_load (&kw1->shared->refs) == 1);
  Ffree (kw1);
  check_cond ("sk-free-1-cleared", kwset_cache == nullptr);
  free (p1);

  /* Test -z -x (eolbyte='\0', match_lines=true) multi-pattern buffer growth
     in shared_kwset_get, and -x with eolbyte='\n' multi-pattern fast path.  */
  char bigpat[300];
  memcpy (bigpat, "ab\n", 3);
  memset (bigpat + 3, 'm', 40);
  bigpat[43] = '\n';
  memset (bigpat + 44, 'q', 200);
  bigpat[244] = '\n';
  bigpat[245] = '\0';

  match_lines = true;
  eolbyte = '\0';
  struct kwsearch *kzx = Fcompile (bigpat, 244, 0, false);
  char *raw = nullptr;
  char zdata[205];
  memset (zdata, 'q', 200);
  zdata[200] = '\0';
  char *zbuf = make_search_buf (zdata, 201, '\0', &raw);
  idx_t msz = 0;
  ptrdiff_t off = Fexecute (kzx, zbuf, 201, &msz, nullptr);
  check_cond ("zx-multi-match", off == 0 && msz == 201);
  off = Fexecute (kzx, zbuf, 201, &msz, zbuf);
  check_cond ("zx-multi-startptr", off == 0 && msz == 200);
  free (raw);
  Ffree (kzx);

  eolbyte = '\n';
  struct kwsearch *knx = Fcompile (bigpat, 244, 0, false);
  char ndata[45];
  memset (ndata, 'm', 40);
  ndata[40] = '\n';
  char *nbuf = make_search_buf (ndata, 41, '\n', &raw);
  off = Fexecute (knx, nbuf, 41, &msz, nullptr);
  check_cond ("nx-multi-match", off == 0 && msz == 41);
  free (raw);
  Ffree (knx);
  match_lines = false;
}

static void
test_utf8_quirk_normalize_and_exec (void)
{
  /* compute_utf8_quirk_mask checks.  */
  match_icase = false;
  check_cond ("qmask-no-icase", compute_utf8_quirk_mask (S ("is")) == 0);
  match_icase = true;
  check_cond ("qmask-none", compute_utf8_quirk_mask (S ("abc")) == 0);
  check_cond ("qmask-i", compute_utf8_quirk_mask (S ("abI")) == 1);
  check_cond ("qmask-s", compute_utf8_quirk_mask (S ("abS")) == 2);
  check_cond ("qmask-is", compute_utf8_quirk_mask (S ("iS")) == 3);

  /* Direct normalize_utf8_quirk_line tests.  */
  match_words = false;
  match_lines = false;
  eolbyte = '\n';
  char *pat = make_pat (S ("isi"));
  struct kwsearch *kw = Fcompile (pat, 3, 0, true);
  check_cond ("kw-qmask-3", kw->utf8_quirk_mask == 3);

  /* Line: "x\xc4\xb1\xc5\xbfy\n" (7 bytes -> normalized "xisy\n", 5 bytes).
     Offsets: 0:'x', 1..2:U+0131->'i', 3..4:U+017F->'s', 5:'y', 6:'\n'.  */
  char const sample[] = "x\304\261\305\277y\n";
  idx_t slen = sizeof (sample) - 1;
  char *es = exact_dup (sample, slen);
  idx_t nlen = 0;
  char const *ns = nullptr;

  /* start_ptr before quirk (at 0).  */
  char *norm = normalize_utf8_quirk_line (kw, es, slen, true, es + 0,
                                          &nlen, &ns);
  check_cond ("norm-basic-len", nlen == 5 && memcmp (norm, "xisy\n", 5) == 0);
  check_cond ("norm-sentinel-before", norm[-1] == '\n');
  check_cond ("norm-sentinel-after-eol", norm[nlen] == '\n');
  check_cond ("norm-orig-map",
              kw->quirk_orig[0] == 0 && kw->quirk_orig[1] == 1
              && kw->quirk_orig[2] == 3 && kw->quirk_orig[3] == 5
              && kw->quirk_orig[4] == 6 && kw->quirk_orig[5] == 7);
  check_cond ("norm-start-before", ns == norm + 0);

  /* start_ptr at byte 0 of 2-byte quirk (offset 1 -> norm + 1).  */
  norm = normalize_utf8_quirk_line (kw, es, slen, true, es + 1, &nlen, &ns);
  check_cond ("norm-start-at-quirk", ns == norm + 1);

  /* start_ptr inside byte 1 of 2-byte quirk (offset 2 -> norm + 2).  */
  norm = normalize_utf8_quirk_line (kw, es, slen, true, es + 2, &nlen, &ns);
  check_cond ("norm-start-inside-quirk", ns == norm + 2);

  /* start_ptr after quirks (offset 5 -> norm + 3).  */
  norm = normalize_utf8_quirk_line (kw, es, slen, true, es + 5, &nlen, &ns);
  check_cond ("norm-start-after-quirk", ns == norm + 3);

  /* has_eol == false -> norm[nlen] == 0.  */
  norm = normalize_utf8_quirk_line (kw, es, slen - 1, false, nullptr,
                                    &nlen, &ns);
  check_cond ("norm-no-eol",
              nlen == 4 && norm[nlen] == 0 && ns == nullptr);

  /* eolbyte == '\0' (-z mode).  */
  eolbyte = '\0';
  char const zsample[] = "a\304\261b";
  char *ez = exact_dup (zsample, 5);
  norm = normalize_utf8_quirk_line (kw, ez, 5, true, ez + 3, &nlen, &ns);
  check_cond ("norm-z-mode",
              nlen == 4 && norm[-1] == '\0' && norm[nlen] == '\0'
              && memcmp (norm, "aib\0", 4) == 0 && ns == norm + 2);
  free (ez);
  eolbyte = '\n';

  /* quirk_cap growth beyond initial 1024 bytes.  */
  check_cond ("norm-cap-init", kw->quirk_cap == 1024);
  char *long_line = ximalloc (2100);
  memset (long_line, 'a', 2097);
  long_line[1000] = (char) 0xc4;
  long_line[1001] = (char) 0xb1;
  long_line[2000] = (char) 0xc5;
  long_line[2001] = (char) 0xbf;
  long_line[2097] = '\n';
  char *elong = exact_dup (long_line, 2098);
  norm = normalize_utf8_quirk_line (kw, elong, 2098, true, elong + 2002,
                                    &nlen, &ns);
  check_cond ("norm-cap-grow",
              kw->quirk_cap >= 2106 && nlen == 2096
              && norm[1000] == 'i' && norm[1999] == 's'
              && ns == norm + 2000);
  free (elong);
  free (long_line);
  free (es);

  /* Fexecute fast path (no quirk) vs quirk-preceding-match fallback.  */
  char *raw = nullptr;
  char *sbuf = make_search_buf (S ("plain ISI hit\n"), '\n', &raw);
  idx_t msz = 0;
  ptrdiff_t off = Fexecute (kw, sbuf, 14, &msz, nullptr);
  check_cond ("fexec-u8-fast-line", off == 0 && msz == 14);
  off = Fexecute (kw, sbuf, 14, &msz, sbuf);
  check_cond ("fexec-u8-fast-o", off == 6 && msz == 3);
  free (raw);

  /* Line 1 has non-matching quirk, line 2 has ASCII match; and same-line
     quirk match preceding ASCII match with start_ptr stepping (-o).  */
  char const ml[]
    = "no_\304\261_here\nxx_\304\261\305\277\304\261_and_ISI_end\n";
  idx_t mlen = sizeof (ml) - 1;
  sbuf = make_search_buf (ml, mlen, '\n', &raw);
  off = Fexecute (kw, sbuf, mlen, &msz, nullptr);
  check_cond ("fexec-u8-ml-line", off == 11 && msz == mlen - 11);
  off = Fexecute (kw, sbuf, mlen, &msz, sbuf);
  check_cond ("fexec-u8-ml-o1",
              off == 14 && msz == 6
              && memcmp (sbuf + off, "\304\261\305\277\304\261", 6) == 0);
  off = Fexecute (kw, sbuf, mlen, &msz, sbuf + off + msz);
  check_cond ("fexec-u8-ml-o2",
              off == 25 && msz == 3 && memcmp (sbuf + off, "ISI", 3) == 0);
  off = Fexecute (kw, sbuf, mlen, &msz, sbuf + off + msz);
  check_cond ("fexec-u8-ml-o3-end", off == -1);
  free (raw);

  /* Quirk present on line 1, no match anywhere -> -1.  */
  char const nomatch[] = "aa\304\261bb\nplain_line\n";
  sbuf = make_search_buf (nomatch, sizeof (nomatch) - 1, '\n', &raw);
  off = Fexecute (kw, sbuf, sizeof (nomatch) - 1, &msz, nullptr);
  check_cond ("fexec-u8-nomatch", off == -1);
  free (raw);

  /* Line 1 has ASCII match, line 2 has quirk -> quirk_line_start > p path.  */
  char const pre[] = "first ISI hit\ntrailing_\305\277\n";
  sbuf = make_search_buf (pre, sizeof (pre) - 1, '\n', &raw);
  off = Fexecute_with_utf8_quirk (kw, sbuf, sizeof (pre) - 1, &msz, nullptr);
  check_cond ("fexec-u8-pre-quirk", off == 0 && msz == 14);
  free (raw);
  Ffree (kw);
  free (pat);

  /* -w + -o with UTF-8 quirk and shorter-keyword fallback.  */
  match_words = true;
  match_lines = false;
  char *wpat = make_pat (S ("is\nisi"));
  struct kwsearch *kww = Fcompile (wpat, 6, 0, true);
  char const wline[] = "x \304\261\305\277-\304\261\305\277\304\261z\n";
  sbuf = make_search_buf (wline, sizeof (wline) - 1, '\n', &raw);
  off = Fexecute (kww, sbuf, sizeof (wline) - 1, &msz, sbuf);
  check_cond ("fexec-u8-wo-match", off == 2 && msz == 4);
  free (raw);
  Ffree (kww);
  free (wpat);

  /* Regression M7: -w with empty pattern "" + UTF-8 quirk must not emit
     phantom 0-byte matches at internal line boundaries (non-final lines).  */
  char *ewpat = make_pat (S ("\nxyziz"));
  struct kwsearch *kwew = Fcompile (ewpat, 6, 0, false);

  char const m7_q1[] = "\304\261foo\nbar\n";
  sbuf = make_search_buf (m7_q1, sizeof (m7_q1) - 1, '\n', &raw);
  off = Fexecute (kwew, sbuf, sizeof (m7_q1) - 1, &msz, nullptr);
  check_cond ("m7-quirk-line1-nomatch", off == -1);
  off = Fexecute_with_utf8_quirk (kwew, sbuf, sizeof (m7_q1) - 1, &msz,
                                  nullptr);
  check_cond ("m7-quirk-line1-direct", off == -1);
  free (raw);

  char const m7_q2[] = "foo\n\304\261bar\n";
  sbuf = make_search_buf (m7_q2, sizeof (m7_q2) - 1, '\n', &raw);
  off = Fexecute (kwew, sbuf, sizeof (m7_q2) - 1, &msz, nullptr);
  check_cond ("m7-quirk-line2-nomatch", off == -1);
  free (raw);

  /* Genuine empty-word matches (empty line, space-bounded line, -o start_ptr)
     must still succeed on quirk buffers and pre/post-quirk segments.  */
  char const m7_hit[] = "\304\261foo\n \nbar\n";
  sbuf = make_search_buf (m7_hit, sizeof (m7_hit) - 1, '\n', &raw);
  off = Fexecute (kwew, sbuf, sizeof (m7_hit) - 1, &msz, nullptr);
  check_cond ("m7-quirk-real-match", off == 6 && msz == 2);
  free (raw);

  char const m7_sp[] = " \304\261 \n";
  sbuf = make_search_buf (m7_sp, sizeof (m7_sp) - 1, '\n', &raw);
  off = Fexecute (kwew, sbuf, sizeof (m7_sp) - 1, &msz, sbuf);
  check_cond ("m7-startptr-0", off == 0 && msz == 0);
  off = Fexecute (kwew, sbuf, sizeof (m7_sp) - 1, &msz, sbuf + 4);
  check_cond ("m7-startptr-end", off == 4 && msz == 0);
  free (raw);

  char const m7_pre_o[] = "foo \n\304\261bar\n";
  sbuf = make_search_buf (m7_pre_o, sizeof (m7_pre_o) - 1, '\n', &raw);
  off = Fexecute_with_utf8_quirk (kwew, sbuf, sizeof (m7_pre_o) - 1, &msz,
                                  sbuf);
  check_cond ("m7-pre-quirk-startptr", off == 4 && msz == 0);
  free (raw);

  char const m7_post_o[] = "foo\nbar \n";
  sbuf = make_search_buf (m7_post_o, sizeof (m7_post_o) - 1, '\n', &raw);
  off = Fexecute_with_utf8_quirk (kwew, sbuf, sizeof (m7_post_o) - 1, &msz,
                                  sbuf);
  check_cond ("m7-post-quirk-startptr", off == 8 && msz == 0);
  free (raw);
  Ffree (kwew);

  /* -z NUL-delimited records with empty pattern + -w + UTF-8 quirk.  */
  eolbyte = '\0';
  kwew = Fcompile (ewpat, 6, 0, false);
  char const m7_z[] = "\304\261foo\0bar\0";
  sbuf = make_search_buf (m7_z, sizeof (m7_z) - 1, '\0', &raw);
  off = Fexecute (kwew, sbuf, sizeof (m7_z) - 1, &msz, nullptr);
  check_cond ("m7-z-nomatch", off == -1);
  free (raw);
  Ffree (kwew);
  free (ewpat);
  eolbyte = '\n';
  match_words = false;

  /* -x (match_lines=true) with UTF-8 quirk, both '\n' and '\0' eolbyte.  */
  match_lines = true;
  char *xpat = make_pat (S ("is"));
  struct kwsearch *kwx = Fcompile (xpat, 2, 0, false);
  char const xline[] = "\304\261\305\277\n";
  sbuf = make_search_buf (xline, sizeof (xline) - 1, '\n', &raw);
  off = Fexecute (kwx, sbuf, sizeof (xline) - 1, &msz, nullptr);
  check_cond ("fexec-u8-x-nl", off == 0 && msz == 5);
  free (raw);
  Ffree (kwx);

  eolbyte = '\0';
  kwx = Fcompile (xpat, 2, 0, false);
  char const xzline[] = "\304\261\305\277";
  sbuf = make_search_buf (xzline, 5, '\0', &raw);
  off = Fexecute (kwx, sbuf, 5, &msz, nullptr);
  check_cond ("fexec-u8-x-nul", off == 0 && msz == 5);
  free (raw);
  Ffree (kwx);
  free (xpat);
  eolbyte = '\n';
  match_lines = false;
  match_icase = false;
}

int
main (int argc, char **argv)
{
  if (argc == 2 && STREQ (argv[1], "--utf8"))
    {
      if ((!setlocale (LC_ALL, "en_US.UTF-8") || MB_CUR_MAX <= 1)
          && (!setlocale (LC_ALL, "C.UTF-8") || MB_CUR_MAX <= 1))
        {
          fprintf (stderr, "SKIP: UTF-8 locale unavailable\n");
          return 77;
        }
      init_localeinfo (&localeinfo);
      wordinit ();
      test_find_utf8_icase_quirk_parity ();
      test_shared_kwset_and_clone (true);
      test_utf8_quirk_normalize_and_exec ();
    }
  else
    {
      setlocale (LC_ALL, "C");
      init_localeinfo (&localeinfo);
      wordinit ();
      test_find_utf8_icase_quirk_parity ();
      test_shared_kwset_and_clone (false);
    }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
