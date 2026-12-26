/* Unit tests for src/dfasearch.c and src/searchutils.c.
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
#include "dfasearch.c"

#include <stdio.h>

#define S(lit) (lit), (idx_t) (sizeof (lit) - 1)

/* Minimal grep.c globals and stubs needed by dfasearch.c and searchutils.c.  */
bool match_icase;
bool match_words;
bool match_lines;
char eolbyte = '\n';
struct localeinfo localeinfo;

char const * _GL_ATTRIBUTE_CONST
input_filename (void)
{
  return "dfasearch-unit-input";
}

char const *
pattern_file_name (idx_t lineno, idx_t *new_lineno)
{
  *new_lineno = lineno;
  return "";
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

/* Allocate a pattern buffer with a trailing '\n' as GEAcompile expects.  */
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

/* Allocate a search buffer with leading and trailing EOL sentinels.  */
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

/* Free DC, also freeing an unshared dc->kwset on cache-miss instances.  */
static void
free_dfa_comp (struct dfa_comp *dc)
{
  if (!dc->shared_kwset && dc->kwset)
    {
      kwsfree (dc->kwset);
      dc->kwset = nullptr;
    }
  EGfree (dc);
}

static void
test_possible_backrefs (void)
{
  struct
  {
    char const *label;
    char const *pat;
    idx_t len;
    bool bs_safe;
    bool expect;
  } const cases[] = {
    { "pb-empty", "", 0, true, false },
    { "pb-len1-bs", "\\", 1, true, false },
    { "pb-len1-digit", "1", 1, true, false },
    { "pb-bs0", "\\0", 2, true, false },
    { "pb-bs1", "\\1", 2, true, true },
    { "pb-bs9", "abc\\9def", 8, true, true },
    { "pb-esc-bs-safe", "\\\\1", 3, true, false },
    { "pb-esc-bs-unsafe", "\\\\1", 3, false, true },
    { "pb-triple-bs-safe", "\\\\\\1", 4, true, true },
    { "pb-trail-dbl-bs", "ab\\\\", 4, true, false },
    { "pb-trail-single-bs", "ab\\", 3, true, false },
    { "pb-plain", "foobar", 6, true, false },
  };

  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
    {
      char *buf = exact_dup (cases[i].pat, cases[i].len);
      bool got = possible_backrefs_in_pattern (buf, cases[i].len,
                                               cases[i].bs_safe);
      check_cond (cases[i].label, got == cases[i].expect);
      free (buf);
    }
}

static void
test_wrap_word_or_line_motif (void)
{
  idx_t sz = 0;

  match_lines = true;
  match_words = false;
  char *m = wrap_word_or_line_motif (S ("abc"), RE_SYNTAX_EGREP, &sz);
  check_cond ("wrap-line-nobk", sz == 7 && memcmp (m, "^(abc)$", 7) == 0);
  free (m);

  m = wrap_word_or_line_motif (S ("abc"), RE_SYNTAX_GREP, &sz);
  check_cond ("wrap-line-bk", sz == 9 && memcmp (m, "^\\(abc\\)$", 9) == 0);
  free (m);

  match_lines = false;
  match_words = true;
  m = wrap_word_or_line_motif (S ("abc"), RE_SYNTAX_EGREP, &sz);
  char const exp_w_nobk[] = "(^|[^[:alnum:]_])(abc)([^[:alnum:]_]|$)";
  check_cond ("wrap-word-nobk",
              sz == (idx_t) (sizeof (exp_w_nobk) - 1)
              && memcmp (m, exp_w_nobk, (size_t) sz) == 0);
  free (m);

  m = wrap_word_or_line_motif (S ("abc"), RE_SYNTAX_GREP, &sz);
  char const exp_w_bk[]
    = "\\(^\\|[^[:alnum:]_]\\)\\(abc\\)\\([^[:alnum:]_]\\|$\\)";
  check_cond ("wrap-word-bk",
              sz == (idx_t) (sizeof (exp_w_bk) - 1)
              && memcmp (m, exp_w_bk, (size_t) sz) == 0);
  free (m);

  match_words = false;
}

static void
test_shared_dfa_and_lazy_compile (void)
{
  match_icase = false;
  match_words = false;
  match_lines = false;
  eolbyte = '\n';
  suppress_dfawarn = false;

  char *pat = make_pat (S ("foo_lit|qux[0-9]+"));
  idx_t plen = 17;
  struct dfa_comp *dc1 = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-cache-init",
              dfa_kwset_cache != nullptr
              && dc1->shared_kwset == dfa_kwset_cache
              && atomic_load (&dc1->shared_kwset->refs) == 1
              && dc1->kwset_exact_matches == 1
              && dc1->dfa_compiled);

  /* Worker clone compile (suppress_dfawarn = true) defers dfacomp.  */
  suppress_dfawarn = true;
  struct dfa_comp *dc2 = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  suppress_dfawarn = false;
  check_cond ("dfa-lazy-hit",
              dc2->shared_kwset == dc1->shared_kwset
              && atomic_load (&dc1->shared_kwset->refs) == 2
              && !dc2->dfa_compiled);

  /* Exact kwset hit must keep dc2->dfa_compiled == false!  */
  char *raw = nullptr;
  char *sbuf = make_search_buf (S ("zz foo_lit yy\n"), '\n', &raw);
  idx_t msz = 0;
  ptrdiff_t off = EGexecute (dc2, sbuf, 14, &msz, nullptr);
  check_cond ("dfa-lazy-stays-false",
              off == 0 && msz == 14 && !dc2->dfa_compiled);
  free (raw);

  /* Non-exact kwset hit must lazily flip dc2->dfa_compiled to true!  */
  sbuf = make_search_buf (S ("zz qux42 yy\n"), '\n', &raw);
  off = EGexecute (dc2, sbuf, 12, &msz, nullptr);
  check_cond ("dfa-lazy-flips-true",
              off == 0 && msz == 12 && dc2->dfa_compiled);
  free (raw);

  /* Cache hit with suppress_dfawarn = false compiles DFA immediately.  */
  struct dfa_comp *dc3 = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-eager-hit",
              dc3->shared_kwset == dc1->shared_kwset
              && atomic_load (&dc1->shared_kwset->refs) == 3
              && dc3->dfa_compiled);
  free_dfa_comp (dc3);

  /* Cache misses on individual fields while dc1 is live.  */
  char *pat_sz = make_pat (S ("foo_lit|qux[0-9]+z"));
  struct dfa_comp *dm = GEAcompile (pat_sz, 18, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-size", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  free (pat_sz);

  char *pat_diff = make_pat (S ("bar_lit|qux[0-9]+"));
  dm = GEAcompile (pat_diff, 17, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-pat", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  free (pat_diff);

  match_icase = true;
  dm = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-icase", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  match_icase = false;

  match_words = true;
  dm = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-words", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  match_words = false;

  match_lines = true;
  dm = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-lines", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  match_lines = false;

  dm = GEAcompile (pat, plen, RE_SYNTAX_EGREP, true);
  check_cond ("dfa-miss-exact", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);

  eolbyte = '\0';
  dm = GEAcompile (pat, plen, RE_SYNTAX_EGREP, false);
  check_cond ("dfa-miss-eolbyte", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);
  eolbyte = '\n';

  dm = GEAcompile (pat, plen, RE_SYNTAX_GREP, false);
  check_cond ("dfa-miss-syntax", dm->shared_kwset == nullptr);
  free_dfa_comp (dm);

  free_dfa_comp (dc2);
  free_dfa_comp (dc1);
  check_cond ("dfa-cache-cleared", dfa_kwset_cache == nullptr);
  free (pat);
}

static void
test_narrow_status_and_kwsmusts (void)
{
  match_icase = false;
  match_words = false;
  match_lines = false;
  eolbyte = '\n';

  /* 1. All 4 dfa_narrow_status returns.  */
  char *pat = make_pat (S ("foo.*bar"));
  struct dfa_comp *dc = GEAcompile (pat, 8, RE_SYNTAX_EGREP, false);
  check_cond ("narrow-must2-set",
              dc->must2_len == 3 && memcmp (dc->must2, "bar", 3) == 0);

  char *raw = nullptr;
  char *sbuf = make_search_buf (S ("nothing here\n"), '\n', &raw);
  char const *beg = sbuf;
  char const *end = sbuf + 13;
  char const *mbs = sbuf;
  enum dfa_narrow_status st
    = dfa_narrow_candidate_line (dc, sbuf, sbuf + 13, &beg, &end, &mbs);
  check_cond ("narrow-no-match", st == DFA_NARROW_NO_MATCH);
  free (raw);

  /* must2 rejects line -> DFA_NARROW_NEXT_LINE.  */
  sbuf = make_search_buf (S ("foo without tail\n"), '\n', &raw);
  beg = sbuf;
  end = sbuf + 17;
  mbs = sbuf;
  st = dfa_narrow_candidate_line (dc, sbuf, sbuf + 17, &beg, &end, &mbs);
  check_cond ("narrow-next-line-must2",
              st == DFA_NARROW_NEXT_LINE && beg == sbuf && end == sbuf + 17);
  free (raw);

  /* DFA matches -> DFA_NARROW_EXACT_LINE.  */
  sbuf = make_search_buf (S ("xx foo123bar yy\n"), '\n', &raw);
  beg = sbuf;
  end = sbuf + 16;
  mbs = sbuf;
  st = dfa_narrow_candidate_line (dc, sbuf, sbuf + 16, &beg, &end, &mbs);
  check_cond ("narrow-exact-line-dfa",
              st == DFA_NARROW_EXACT_LINE && beg == sbuf && end == sbuf + 16);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* Full DFA rejects after kwset hit -> DFA_NARROW_NEXT_LINE.  */
  pat = make_pat (S ("tok_[0-9]+"));
  dc = GEAcompile (pat, 10, RE_SYNTAX_EGREP, false);
  sbuf = make_search_buf (S ("tok_abc\ntok_99\n"), '\n', &raw);
  beg = sbuf;
  end = sbuf + 15;
  mbs = sbuf;
  st = dfa_narrow_candidate_line (dc, sbuf, sbuf + 15, &beg, &end, &mbs);
  check_cond ("narrow-next-line-dfa",
              st == DFA_NARROW_NEXT_LINE && end == sbuf + 8);
  beg = end;
  end = sbuf + 15;
  st = dfa_narrow_candidate_line (dc, sbuf, sbuf + 15, &beg, &end, &mbs);
  check_cond ("narrow-second-line-exact",
              st == DFA_NARROW_EXACT_LINE && beg == sbuf + 8
              && end == sbuf + 15);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* Back-reference pattern -> DFA_NARROW_NEEDS_REGEX.  */
  pat = make_pat (S ("([a-z]{3})-\\1"));
  dc = GEAcompile (pat, 13, RE_SYNTAX_EGREP, false);
  sbuf = make_search_buf (S ("abc-abc\n"), '\n', &raw);
  beg = sbuf;
  end = sbuf + 8;
  mbs = sbuf;
  st = dfa_narrow_candidate_line (dc, sbuf, sbuf + 8, &beg, &end, &mbs);
  check_cond ("narrow-needs-regex",
              st == DFA_NARROW_NEEDS_REGEX && beg == sbuf && end == sbuf + 8);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* 2. kwsmusts_multi 2-pass exact/non-exact partition.  */
  pat = make_pat (S ("br0[0-9]+|exact_one|br2[a-z]+|exact_two"));
  dc = GEAcompile (pat, 39, RE_SYNTAX_EGREP, false);
  check_cond ("multi-exact-cnt",
              dc->kwset != nullptr && dc->kwset_exact_matches == 2);
  struct kwsmatch km;
  check_cond ("multi-exact-idx0",
              kwsexec (dc->kwset, S ("exact_one"), &km, true) == 0
              && km.index < 2);
  check_cond ("multi-exact-idx1",
              kwsexec (dc->kwset, S ("exact_two"), &km, true) == 0
              && km.index < 2);
  check_cond ("multi-nonexact-idx0",
              kwsexec (dc->kwset, S ("br0"), &km, true) == 0
              && km.index >= 2);
  check_cond ("multi-nonexact-idx1",
              kwsexec (dc->kwset, S ("br2"), &km, true) == 0
              && km.index >= 2);
  free_dfa_comp (dc);
  free (pat);

  /* 3. kwsmusts begline/endline with '\n' and '\0'.  */
  char const eols[2] = { '\n', '\0' };
  for (int ei = 0; ei < 2; ei++)
    {
      eolbyte = eols[ei];
      pat = make_pat (S ("^start_only"));
      dc = GEAcompile (pat, 11, RE_SYNTAX_EGREP, false);
      check_cond ("kwsmusts-begline",
                  dc->begline && dc->kwset_exact_matches == 1);
      char data[32];
      memcpy (data, "xstart_only", 11);
      data[11] = eolbyte;
      memcpy (data + 12, "start_only", 10);
      data[22] = eolbyte;
      sbuf = make_search_buf (data, 23, eolbyte, &raw);
      idx_t msz = 0;
      ptrdiff_t off = EGexecute (dc, sbuf, 23, &msz, nullptr);
      check_cond ("kwsmusts-begline-exec", off == 12 && msz == 11);
      free (raw);
      free_dfa_comp (dc);
      free (pat);

      pat = make_pat (S ("^exact_line$"));
      dc = GEAcompile (pat, 12, RE_SYNTAX_EGREP, false);
      check_cond ("kwsmusts-both-ends",
                  dc->begline && dc->kwset_exact_matches == 1);
      memcpy (data, "exact_lineX", 11);
      data[11] = eolbyte;
      memcpy (data + 12, "exact_line", 10);
      data[22] = eolbyte;
      sbuf = make_search_buf (data, 23, eolbyte, &raw);
      off = EGexecute (dc, sbuf, 23, &msz, nullptr);
      check_cond ("kwsmusts-both-ends-exec", off == 12 && msz == 11);
      free (raw);
      free_dfa_comp (dc);
      free (pat);
    }
  eolbyte = '\n';

  /* Regression M3: under -z (eolbyte == '\0'), kwsmusts_multi must not
     extract a NUL-containing literal that can match across record ends.  */
  eolbyte = '\0';
  pat = make_pat (S ("foo\0bar|xyz.*"));
  dc = GEAcompile (pat, 13, RE_SYNTAX_EGREP, false);
  check_cond ("m3-nul-multi-no-kwset", dc->kwset == nullptr);
  char const zdata[] = "foo\0bar\0";
  sbuf = make_search_buf (zdata, 8, '\0', &raw);
  idx_t msz_z = 0;
  ptrdiff_t off_z = EGexecute (dc, sbuf, 8, &msz_z, nullptr);
  check_cond ("m3-nul-multi-no-cross-match", off_z == -1);
  free (raw);
  free_dfa_comp (dc);
  free (pat);
  eolbyte = '\n';

  /* Regression M2: awk/gawk/posixawk do not set RE_NEWLINE_ALT, so
     multi-line patterns must not split into exact kwsmusts_multi hits.  */
  reg_syntax_t const awk_syns[3] = {
    RE_SYNTAX_AWK, RE_SYNTAX_GNU_AWK, RE_SYNTAX_POSIX_AWK
  };
  for (int si = 0; si < 3; si++)
    {
      pat = make_pat (S ("foo|qux\nbar"));
      dc = GEAcompile (pat, 11, awk_syns[si], false);
      check_cond ("m2-awk-no-kwset", dc->kwset == nullptr);
      sbuf = make_search_buf (S ("qux\nbar\n"), '\n', &raw);
      idx_t msz_a = 0;
      check_cond ("m2-awk-no-false-pos",
                  EGexecute (dc, sbuf, 8, &msz_a, nullptr) == -1);
      free (raw);
      sbuf = make_search_buf (S ("foo\n"), '\n', &raw);
      check_cond ("m2-awk-first-branch",
                  EGexecute (dc, sbuf, 4, &msz_a, nullptr) == 0 && msz_a == 4);
      free (raw);
      free_dfa_comp (dc);
      free (pat);
    }

  /* Regression M1: RE_SYNTAX_AWK sets RE_NO_BK_REFS, so '(ab)\1' matches
     literal "ab1" even when EGexecute uses the regex path (start_ptr != 0
     or -w in UTF-8).  */
  suppress_dfawarn = true;
  pat = make_pat (S ("(ab)\\1"));
  dc = GEAcompile (pat, 6, RE_SYNTAX_AWK, true);
  suppress_dfawarn = false;
  check_cond ("m1-awk-bref-disabled",
              dc->pcount >= 1 && !dc->bref_filters[dc->pcount - 1].enabled);
  sbuf = make_search_buf (S ("ab1\n"), '\n', &raw);
  idx_t msz_m1 = 0;
  ptrdiff_t off_m1 = EGexecute (dc, sbuf, 4, &msz_m1, sbuf);
  check_cond ("m1-awk-exact-ab1", off_m1 == 0 && msz_m1 == 3);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* Regression M5: -x/-w with top-level unmatched ')' must not let
     kwsmusts_multi reject lines matched by wrap_word_or_line_motif.  */
  match_lines = true;
  pat = make_pat (S ("a)b|foo.*"));
  dc = GEAcompile (pat, 9, RE_SYNTAX_EGREP, false);
  check_cond ("m5-x-rparen-no-kwset", dc->kwset == nullptr);
  sbuf = make_search_buf (S ("ab\n"), '\n', &raw);
  idx_t msz_m5 = 0;
  check_cond ("m5-x-rparen-matches-ab",
              EGexecute (dc, sbuf, 3, &msz_m5, nullptr) == 0 && msz_m5 == 3);
  free (raw);
  free_dfa_comp (dc);
  free (pat);
  match_lines = false;
}

static void
test_regex_shrink_and_bref_multiline (void)
{
  match_icase = false;
  match_lines = false;
  eolbyte = '\n';

  /* 1. regex_shrink_to_word_boundaries: re_match shrink, match++ advance,
     len == 0 empty match, and best_match early stop.  */
  match_words = true;
  char *pat = make_pat (S ("foo(-bar)?"));
  struct dfa_comp *dc = GEAcompile (pat, 10, RE_SYNTAX_EGREP, true);
  char *raw = nullptr;
  char *sbuf = make_search_buf (S ("foo-barbaz\n"), '\n', &raw);
  idx_t msz = 0;
  ptrdiff_t off = EGexecute (dc, sbuf, 11, &msz, sbuf);
  check_cond ("shrink-rematch", off == 0 && msz == 3);
  free (raw);

  /* Advance past non-word match "foo1" to real word "foo".  */
  sbuf = make_search_buf (S ("foo1 foo\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 9, &msz, sbuf);
  check_cond ("shrink-advance", off == 5 && msz == 3);
  free (raw);

  /* Direct regex_shrink_to_word_boundaries best_match bound rejection.  */
  sbuf = make_search_buf (S ("foo1 foo\n"), '\n', &raw);
  char const *mptr = sbuf;
  idx_t mlen = 3;
  bool ok = regex_shrink_to_word_boundaries (dc, 0, sbuf, sbuf + 9,
                                             sbuf + 2, &mptr, &mlen);
  check_cond ("shrink-best-bound", !ok);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* Regression M12: when start_ptr > beg (2nd+ -w -o/--color match on a
     line), re_match must receive size match + len - beg rather than
     match + len - ptr so shrinking "a!" to "a" succeeds.  */
  pat = make_pat (S ("a!|a"));
  dc = GEAcompile (pat, 4, RE_SYNTAX_EGREP, true);
  sbuf = make_search_buf (S ("a a!b\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 6, &msz, sbuf);
  check_cond ("m12-first-match", off == 0 && msz == 1);
  off = EGexecute (dc, sbuf, 6, &msz, sbuf + 1);
  check_cond ("m12-second-shrink", off == 2 && msz == 1);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* Regression M13: shrinking a non-word-bounded match ("!") to a valid
     0-byte match ("") must succeed (0 <= shorter_len), while a line with
     no valid word-bounded 0-byte match ("abc\n") must terminate cleanly.  */
  pat = make_pat (S ("\n!"));
  dc = GEAcompile (pat, 2, RE_SYNTAX_EGREP, true);
  sbuf = make_search_buf (S ("!c\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 3, &msz, sbuf);
  check_cond ("m13-empty-shrink-exact", off == 0 && msz == 0);
  off = EGexecute (dc, sbuf, 3, &msz, nullptr);
  check_cond ("m13-empty-shrink-line", off == 0 && msz == 3);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  pat = make_pat (S ("a*|!"));
  dc = GEAcompile (pat, 4, RE_SYNTAX_EGREP, true);
  sbuf = make_search_buf (S ("!c\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 3, &msz, sbuf);
  check_cond ("m13-astar-bang-exact", off == 0 && msz == 0);
  off = EGexecute (dc, sbuf, 3, &msz, nullptr);
  check_cond ("m13-astar-bang-line", off == 0 && msz == 3);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  pat = make_pat (S ("a*|a"));
  dc = GEAcompile (pat, 4, RE_SYNTAX_EGREP, true);
  sbuf = make_search_buf (S ("abc\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 4, &msz, sbuf);
  check_cond ("m13-astar-nomatch-exact", off == -1);
  off = EGexecute (dc, sbuf, 4, &msz, nullptr);
  check_cond ("m13-astar-nomatch-line", off == -1);
  free (raw);
  free_dfa_comp (dc);
  free (pat);

  /* len == 0 empty-match path in regex_shrink_to_word_boundaries.  */
  pat = make_pat (S ("a*"));
  dc = GEAcompile (pat, 2, RE_SYNTAX_EGREP, true);
  sbuf = make_search_buf (S ("x  y\n"), '\n', &raw);
  off = EGexecute (dc, sbuf, 5, &msz, sbuf);
  check_cond ("shrink-len0", off == 2 && msz == 0);
  free (raw);
  free_dfa_comp (dc);
  free (pat);
  match_words = false;

  /* 2. Multi-line back-reference + non-back-reference combinations under
     ASan/LSan (exercises Commit 1's bufalloc fix and multi-pattern -o).  */
  struct
  {
    char const *label;
    char const *pat;
    idx_t plen;
    char const *text;
    idx_t tlen;
    ptrdiff_t exp_off;
    idx_t exp_msz;
  } const ml_cases[] = {
    { "ml-bref-then-plain", "([a-z]{3})-\\1\nplain_tok", 23,
      "xx plain_tok yy\n", 16, 3, 9 },
    { "ml-plain-then-bref", "plain_tok\n([a-z]{3})-\\1", 23,
      "xx abc-abc yy\n", 14, 3, 7 },
    { "ml-bref-plain-bref", "([a-z]{3})-\\1\nmid\n([0-9]{2})=\\1", 31,
      "xx 42=42 yy\n", 12, 3, 5 },
    { "ml-bref-then-empty", "([a-z]{3})-\\1\n", 14,
      "abc\n", 4, 0, 0 },
  };

  for (size_t i = 0; i < sizeof ml_cases / sizeof ml_cases[0]; i++)
    for (int ex = 0; ex < 2; ex++)
      {
        pat = make_pat (ml_cases[i].pat, ml_cases[i].plen);
        dc = GEAcompile (pat, ml_cases[i].plen, RE_SYNTAX_EGREP, ex != 0);
        sbuf = make_search_buf (ml_cases[i].text, ml_cases[i].tlen,
                                '\n', &raw);
        msz = 0;
        off = EGexecute (dc, sbuf, ml_cases[i].tlen, &msz,
                         ex ? sbuf : nullptr);
        if (ex)
          check_cond (ml_cases[i].label,
                      off == ml_cases[i].exp_off
                      && msz == ml_cases[i].exp_msz);
        else
          check_cond (ml_cases[i].label,
                      off == 0 && msz == ml_cases[i].tlen);
        free (raw);
        free_dfa_comp (dc);
        free (pat);
      }
}

static void
test_searchutils_c (void)
{
  /* wordchar_next, wordchar_prev, wordchars_size in C locale.  */
  char const line[] = "abc_123-def \200z";
  idx_t len = sizeof (line) - 1;
  char *raw = nullptr;
  char *el = make_search_buf (line, len, '\n', &raw);
  check_cond ("su-c-wnext-a", wordchar_next (el, el + len) == 1);
  check_cond ("su-c-wnext-under", wordchar_next (el + 3, el + len) == 1);
  check_cond ("su-c-wnext-dash", wordchar_next (el + 7, el + len) == 0);
  check_cond ("su-c-wnext-high", wordchar_next (el + 12, el + len) == 0);
  check_cond ("su-c-wsize", wordchars_size (el, el + len) == 7);
  check_cond ("su-c-wprev-start", wordchar_prev (el, el, el + len) == 0);
  check_cond ("su-c-wprev-word", wordchar_prev (el, el + 7, el + len) == 1);
  check_cond ("su-c-wprev-dash", wordchar_prev (el, el + 8, el + len) == 0);
  free (raw);

  /* mb_goback cur <= *mb_start in C locale.  */
  char *sbuf = make_search_buf (S ("abcdef\n"), '\n', &raw);
  char const *mbs = sbuf + 3;
  check_cond ("su-c-goback-lt",
              mb_goback (&mbs, nullptr, sbuf + 1, sbuf + 7) == -2
              && mbs == sbuf + 3);
  check_cond ("su-c-goback-eq",
              mb_goback (&mbs, nullptr, sbuf + 3, sbuf + 7) == 0
              && mbs == sbuf + 3);
  free (raw);

  /* kwsinit case-sensitive vs case-insensitive in C locale.  */
  match_icase = false;
  kwset_t kcs = kwsinit (true);
  kwsincr (kcs, S ("Abc"));
  kwsprep (kcs);
  struct kwsmatch km;
  check_cond ("su-c-kws-cs",
              kwsexec (kcs, S ("abc"), &km, false) == -1
              && kwsexec (kcs, S ("Abc"), &km, false) == 0);
  kwsfree (kcs);

  match_icase = true;
  kwset_t kci = kwsinit (true);
  kwsincr (kci, S ("Abc"));
  kwsprep (kci);
  check_cond ("su-c-kws-ci",
              kwsexec (kci, S ("abc"), &km, false) == 0
              && kwsexec (kci, S ("ABC"), &km, false) == 0);
  kwsfree (kci);
  match_icase = false;
}

static void
test_searchutils_utf8 (void)
{
  /* UTF-8 mb_goback: 2-, 3-, 4-byte chars at every interior offset, plus
     orphan continuation, long_enough==false, truncated, and overlong.  */
  /* "\xc3\xa9" (2B), "\xe2\x82\xac" (3B), "\xf0\x9f\x98\x80" (4B).  */
  char const valid[] = "a\303\251\342\202\254\360\237\230\200z\n";
  idx_t vlen = sizeof (valid) - 1;
  char *raw = nullptr;
  char *sbuf = make_search_buf (valid, vlen, '\n', &raw);
  char const *end = sbuf + vlen - 1;

  char const *mbs = sbuf;
  check_cond ("mb-u8-2b-b0",
              mb_goback (&mbs, nullptr, sbuf + 1, end) == 0
              && mbs == sbuf + 1);
  mbs = sbuf;
  check_cond ("mb-u8-2b-b1",
              mb_goback (&mbs, nullptr, sbuf + 2, end) == 1
              && mbs == sbuf + 3);
  mbs = sbuf;
  check_cond ("mb-u8-3b-b1",
              mb_goback (&mbs, nullptr, sbuf + 4, end) == 1
              && mbs == sbuf + 6);
  mbs = sbuf;
  check_cond ("mb-u8-3b-b2",
              mb_goback (&mbs, nullptr, sbuf + 5, end) == 2
              && mbs == sbuf + 6);
  mbs = sbuf;
  check_cond ("mb-u8-4b-b1",
              mb_goback (&mbs, nullptr, sbuf + 7, end) == 1
              && mbs == sbuf + 10);
  mbs = sbuf;
  check_cond ("mb-u8-4b-b2",
              mb_goback (&mbs, nullptr, sbuf + 8, end) == 2
              && mbs == sbuf + 10);
  mbs = sbuf;
  check_cond ("mb-u8-4b-b3",
              mb_goback (&mbs, nullptr, sbuf + 9, end) == 3
              && mbs == sbuf + 10);
  free (raw);

  /* Orphan continuation, too-short lead (long_enough==false), truncated,
     and overlong UTF-8 sequences.  */
  char const bad[] = "a\200\303\251\200\300\257\342\202\n";
  idx_t blen = sizeof (bad) - 1;
  sbuf = make_search_buf (bad, blen, '\n', &raw);
  end = sbuf + blen - 1;

  mbs = sbuf;
  check_cond ("mb-u8-orphan",
              mb_goback (&mbs, nullptr, sbuf + 1, end) == 0
              && mbs == sbuf + 1);
  mbs = sbuf;
  check_cond ("mb-u8-short-lead",
              mb_goback (&mbs, nullptr, sbuf + 4, end) == 0
              && mbs == sbuf + 4);
  mbs = sbuf;
  check_cond ("mb-u8-overlong",
              mb_goback (&mbs, nullptr, sbuf + 6, end) == 0
              && mbs == sbuf + 6);
  mbs = sbuf;
  check_cond ("mb-u8-truncated",
              mb_goback (&mbs, nullptr, sbuf + 8, end) == 0
              && mbs == sbuf + 8);
  free (raw);

  /* UTF-8 wordchar_next, wordchar_prev, wordchars_size.  */
  char const wtxt[] = "a\303\251_1\342\200\224z";
  idx_t wlen = sizeof (wtxt) - 1;
  char *ew = make_search_buf (wtxt, wlen, '\n', &raw);
  check_cond ("su-u8-wnext-mb-word", wordchar_next (ew + 1, ew + wlen) == 2);
  check_cond ("su-u8-wnext-emdash", wordchar_next (ew + 5, ew + wlen) == 0);
  check_cond ("su-u8-wsize", wordchars_size (ew, ew + wlen) == 5);
  check_cond ("su-u8-wprev-mb-word",
              wordchar_prev (ew, ew + 3, ew + wlen) == 2);
  check_cond ("su-u8-wprev-emdash",
              wordchar_prev (ew, ew + 8, ew + wlen) == 0);
  free (raw);

  /* kwsinit in UTF-8: mb_trans=false must leave kwset case-sensitive.  */
  match_icase = true;
  kwset_t k_notrans = kwsinit (false);
  kwsincr (k_notrans, S ("Abc"));
  kwsprep (k_notrans);
  struct kwsmatch km;
  check_cond ("su-u8-kws-notrans",
              kwsexec (k_notrans, S ("abc"), &km, false) == -1);
  kwsfree (k_notrans);

  kwset_t k_trans = kwsinit (true);
  kwsincr (k_trans, S ("Abc"));
  kwsprep (k_trans);
  check_cond ("su-u8-kws-trans",
              kwsexec (k_trans, S ("abc"), &km, false) == 0);
  kwsfree (k_trans);
  match_icase = false;
}

static void
test_searchutils_mb_non_utf8 (void)
{
  /* In EUC-JP (\244\263 is a valid 2-byte char) or GB18030 (\244\263 is also
     a valid 2-byte char), verify non-UTF-8 forward scan in mb_goback.  Use a
     truncated lead byte (\244 right before END) so mb_clen returns -2 (< 0)
     portably across glibc and BSD/macOS EUC-JP decoders.  */
  char const seq[] = "\244\263\244\n";
  idx_t slen = sizeof (seq) - 1;
  char *raw = nullptr;
  char *sbuf = make_search_buf (seq, slen, '\n', &raw);
  char const *end = sbuf + slen - 1;

  char const *mbs = sbuf;
  idx_t mbclen = 0;
  /* Offset 1 is inside 2-byte char \244\263 -> returns 1, advances to 2.  */
  ptrdiff_t gb = mb_goback (&mbs, &mbclen, sbuf + 1, end);
  check_cond ("mb-nonu8-interior", gb == 1 && mbs == sbuf + 2);

  /* Offset 3 (END) follows truncated lead byte \244 -> returns 0,
     mbclen == 1.  */
  mbs = sbuf;
  mbclen = 0;
  gb = mb_goback (&mbs, &mbclen, sbuf + 3, end);
  check_cond ("mb-nonu8-after-invalid",
              gb == 0 && mbs == sbuf + 3 && mbclen == 1);
  free (raw);
}

static void
test_start_ptr_kwset_tail (void)
{
  reg_syntax_t ere = RE_SYNTAX_EGREP;
  {
    char const pstr[] = "EXPORT_SYMBOL(_GPL)?\\([a-z_0-9]+\\)";
    idx_t plen = (idx_t) strlen (pstr);
    char *pat = make_pat (pstr, plen);
    struct dfa_comp *dc = GEAcompile (pat, plen, ere, true);
    check_cond ("tail-kwset-no-eol", !dc->kwset_has_eol);

    /* Second compile hits dfa_kwset_cache and copies kwset_has_eol.  */
    char *pat2 = make_pat (pstr, plen);
    struct dfa_comp *dc2 = GEAcompile (pat2, plen, ere, true);
    check_cond ("tail-kwset-cached", !dc2->kwset_has_eol);

    char const l1[] = "EXPORT_SYMBOL(foo);\n";
    char *raw = nullptr;
    char *sbuf = make_search_buf (l1, (idx_t) strlen (l1), '\n', &raw);
    idx_t msize = 0;
    check_cond ("tail-reject",
                EGexecute (dc, sbuf, (idx_t) strlen (l1), &msize,
                           sbuf + 18) == -1);
    check_cond ("tail-empty",
                EGexecute (dc, sbuf, (idx_t) strlen (l1), &msize,
                           sbuf + strlen (l1) - 1) == -1);
    free (raw);

    char const l2[] = "EXPORT_SYMBOL(a); EXPORT_SYMBOL(b);\n";
    sbuf = make_search_buf (l2, (idx_t) strlen (l2), '\n', &raw);
    ptrdiff_t off = EGexecute (dc2, sbuf, (idx_t) strlen (l2), &msize,
                               sbuf + 16);
    check_cond ("tail-second-hit", off == 18 && msize == 16);
    free (raw);

    free_dfa_comp (dc2);
    free_dfa_comp (dc);
    free (pat2);
    free (pat);
  }

  /* Anchored exact must-literal sets kwset_has_eol and preserves cache.  */
  {
    char *pat = make_pat (S ("^anchor$"));
    struct dfa_comp *dc = GEAcompile (pat, 8, ere, false);
    check_cond ("tail-anchor-eol", dc->kwset_has_eol);
    char *pat2 = make_pat (S ("^anchor$"));
    struct dfa_comp *dc2 = GEAcompile (pat2, 8, ere, false);
    check_cond ("tail-anchor-eol-cached", dc2->kwset_has_eol);
    free_dfa_comp (dc2);
    free_dfa_comp (dc);
    free (pat2);
    free (pat);
  }

  /* Multi-branch literal without EOL leaves kwset_has_eol false.  */
  {
    char *pat = make_pat (S ("alpha|beta"));
    struct dfa_comp *dc = GEAcompile (pat, 10, ere, false);
    check_cond ("tail-multi-no-eol", !dc->kwset_has_eol);
    free_dfa_comp (dc);
    free (pat);
  }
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
      test_shared_dfa_and_lazy_compile ();
      test_narrow_status_and_kwsmusts ();
      test_regex_shrink_and_bref_multiline ();
      test_searchutils_utf8 ();
    }
  else if (argc == 2 && STREQ (argv[1], "--mb-non-utf8"))
    {
      static char const *const cands[] = {
        "ja_JP.eucJP", "ja_JP.EUC-JP", "zh_CN.gb18030", "zh_CN.GB18030"
      };
      bool ok = false;
      for (size_t i = 0; i < sizeof cands / sizeof cands[0]; i++)
        if (setlocale (LC_ALL, cands[i]) && MB_CUR_MAX > 1)
          {
            init_localeinfo (&localeinfo);
            if (!localeinfo.using_utf8)
              {
                ok = true;
                break;
              }
          }
      if (!ok)
        {
          fprintf (stderr, "SKIP: non-UTF-8 multibyte locale unavailable\n");
          return 77;
        }
      wordinit ();
      test_searchutils_mb_non_utf8 ();
    }
  else
    {
      setlocale (LC_ALL, "C");
      init_localeinfo (&localeinfo);
      wordinit ();
      test_possible_backrefs ();
      test_wrap_word_or_line_motif ();
      test_shared_dfa_and_lazy_compile ();
      test_narrow_status_and_kwsmusts ();
      test_regex_shrink_and_bref_multiline ();
      test_searchutils_c ();
      test_start_ptr_kwset_tail ();
    }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
