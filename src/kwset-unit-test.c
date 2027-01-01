/* White-box unit tests for lib/kwset.c.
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

/* Override DFA_MAX_ENTRIES so the 256-class DFA fits (513*256=131328)
   while the cap-exceeded fallback still runs in milliseconds.  */
#define KWS_DFA_MAX_ENTRIES 200000
#if defined __GNUC__ && !defined __clang__
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#include "../lib/kwset.c"
#if defined __GNUC__ && !defined __clang__
# pragma GCC diagnostic pop
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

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

static void
make_ascii_upper_trans (char out[NCHAR])
{
  for (int i = 0; i < NCHAR; i++)
    out[i] = ('a' <= i && i <= 'z') ? (char) (i - 32) : (char) i;
}

static void
make_iso8859_15_trans (char out[NCHAR])
{
  make_ascii_upper_trans (out);
  /* ISO-8859-15 non-0x20 pairs: 0xA8->0xA6 (diff 0x0E), 0xB8->0xB4 (0x0C),
     0xBD->0xBC (0x01, pow2), 0xFF->0xBE (0x41), plus 0xE0..0xFE - 0x20.  */
  out[0xA8] = (char) 0xA6;
  out[0xB8] = (char) 0xB4;
  out[0xBD] = (char) 0xBC;
  out[0xFF] = (char) 0xBE;
  for (int i = 0xE0; i <= 0xFE; i++)
    if (i != 0xF7)
      out[i] = (char) (i - 0x20);
}

static void
make_3to1_trans (char out[NCHAR])
{
  for (int i = 0; i < NCHAR; i++)
    out[i] = (char) i;
  out['a'] = 'A';
  out['b'] = 'A';
  out['c'] = 'A';
}

static void
make_non_idempotent_trans (char out[NCHAR])
{
  for (int i = 0; i < NCHAR; i++)
    out[i] = (char) i;
  out['a'] = 'b';
  out['b'] = 'c';
}

static void
make_non_foldable_trans (char out[NCHAR])
{
  for (int i = 0; i < NCHAR; i++)
    out[i] = (char) i;
  /* Idempotent, but qf_fold_byte('a') != qf_fold_byte('b').  */
  out['a'] = 'b';
}

/* Brute-force single-pattern reference finder (under optional TRANS).  */
static ptrdiff_t
ref_find_one (char const *pat, idx_t plen, char const *text, idx_t tlen,
              char const *trans)
{
  if (plen == 0)
    return 0;
  if (plen > tlen)
    return -1;
  for (idx_t i = 0; i <= tlen - plen; i++)
    {
      idx_t j = 0;
      for (; j < plen; j++)
        if (tr (trans, text[i + j]) != tr (trans, pat[j]))
          break;
      if (j == plen)
        return i;
    }
  return -1;
}

/* Verify BST ordering, AVL balance factors, and node count of TREE.  */
static int
verify_avl (struct tree const *t, int min_lbl, int max_lbl, int *nodes_out)
{
  if (!t)
    return 0;
  if ((int) t->label <= min_lbl || (int) t->label >= max_lbl)
    {
      fprintf (stderr, "FAIL avl order: label=%u bounds=(%d,%d)\n",
               t->label, min_lbl, max_lbl);
      failures++;
    }
  (*nodes_out)++;
  int lh = verify_avl (t->llink, min_lbl, (int) t->label, nodes_out);
  int rh = verify_avl (t->rlink, (int) t->label, max_lbl, nodes_out);
  int bal = rh - lh;
  if (bal < -1 || bal > 1 || (int) (signed char) t->balance != bal)
    {
      fprintf (stderr, "FAIL avl balance: label=%u got=%d exp=%d\n",
               t->label, (int) (signed char) t->balance, bal);
      failures++;
    }
  return 1 + (lh > rh ? lh : rh);
}

static void
check_avl_seq (char const *label, unsigned char const *seq, int n)
{
  kwset_t kw = kwsalloc (nullptr);
  for (int i = 0; i < n; i++)
    {
      char c = (char) seq[i];
      kwsincr (kw, &c, 1);
    }
  int nodes = 0;
  int h = verify_avl (kw->trie->links, -1, NCHAR, &nodes);
  if (nodes != n || h > DEPTH_SIZE)
    {
      fprintf (stderr, "FAIL avl %s: nodes=%d/%d h=%d\n", label, nodes, n, h);
      failures++;
    }
  kwsprep (kw);
  for (int i = 0; i < n; i++)
    {
      char c = (char) seq[i];
      char *buf = exact_dup (&c, 1);
      struct kwsmatch m;
      ptrdiff_t r = kwsexec (kw, buf, 1, &m, false);
      if (r != 0 || m.index != i || m.size != 1)
        {
          fprintf (stderr, "FAIL avl lookup %s[%d]: r=%td idx=%td\n",
                   label, i, r, m.index);
          failures++;
        }
      free (buf);
    }
  kwsfree (kw);
}

static void
test_avl_rotations (void)
{
  /* Direct LL, RR, LR (bal 0/-1/+1), and RL (bal 0/-1/+1) sequences.  */
  unsigned char const ll[] = { 'C', 'B', 'A' };
  unsigned char const rr[] = { 'A', 'B', 'C' };
  unsigned char const lr0[] = { 'C', 'A', 'B' };
  unsigned char const lr_neg[] = { 'H', 'D', 'L', 'B', 'F', 'E' };
  unsigned char const lr_pos[] = { 'H', 'D', 'L', 'B', 'F', 'G' };
  unsigned char const rl0[] = { 'A', 'C', 'B' };
  unsigned char const rl_neg[] = { 'D', 'B', 'H', 'F', 'J', 'E' };
  unsigned char const rl_pos[] = { 'D', 'B', 'H', 'F', 'J', 'G' };
  check_avl_seq ("ll", ll, sizeof ll);
  check_avl_seq ("rr", rr, sizeof rr);
  check_avl_seq ("lr0", lr0, sizeof lr0);
  check_avl_seq ("lr-neg", lr_neg, sizeof lr_neg);
  check_avl_seq ("lr-pos", lr_pos, sizeof lr_pos);
  check_avl_seq ("rl0", rl0, sizeof rl0);
  check_avl_seq ("rl-neg", rl_neg, sizeof rl_neg);
  check_avl_seq ("rl-pos", rl_pos, sizeof rl_pos);

  unsigned char asc[NCHAR], desc[NCHAR], zig[NCHAR], perm[NCHAR];
  for (int i = 0; i < NCHAR; i++)
    {
      asc[i] = (unsigned char) i;
      desc[i] = (unsigned char) (NCHAR - 1 - i);
      zig[i] = (unsigned char) ((i & 1) ? (NCHAR - 1 - (i >> 1)) : (i >> 1));
      perm[i] = (unsigned char) ((i * 73 + 41) & 0xFF);
    }
  check_avl_seq ("asc-256", asc, NCHAR);
  check_avl_seq ("desc-256", desc, NCHAR);
  check_avl_seq ("zig-256", zig, NCHAR);
  check_avl_seq ("perm-256", perm, NCHAR);
}

#if defined __AVX2__
static void
test_compute_simd_byte_mask (void)
{
  char up[NCHAR], iso[NCHAR], t3[NCHAR];
  make_ascii_upper_trans (up);
  make_iso8859_15_trans (iso);
  make_3to1_trans (t3);

  uint8_t m = 0, v = 0;
  if (!compute_simd_byte_mask (nullptr, 'Z', &m, &v) || m != 0xFF || v != 'Z')
    {
      fprintf (stderr, "FAIL simd-mask null\n");
      failures++;
    }
  if (compute_simd_byte_mask (up, 'a', &m, &v))
    {
      fprintf (stderr, "FAIL simd-mask count0\n");
      failures++;
    }
  if (!compute_simd_byte_mask (up, '0', &m, &v) || m != 0xFF || v != '0')
    {
      fprintf (stderr, "FAIL simd-mask count1\n");
      failures++;
    }
  if (!compute_simd_byte_mask (up, 'A', &m, &v) || m != 0xDF || v != 'A')
    {
      fprintf (stderr, "FAIL simd-mask count2-pow2\n");
      failures++;
    }
  if (compute_simd_byte_mask (iso, 0xA6, &m, &v))
    {
      fprintf (stderr, "FAIL simd-mask iso-nonpow2\n");
      failures++;
    }
  if (!compute_simd_byte_mask (iso, 0xBC, &m, &v) || m != 0xFE || v != 0xBC)
    {
      fprintf (stderr, "FAIL simd-mask iso-pow2\n");
      failures++;
    }
  if (compute_simd_byte_mask (t3, 'A', &m, &v))
    {
      fprintf (stderr, "FAIL simd-mask count3\n");
      failures++;
    }
}
#endif

static void
check_single_parity (char const *label, char const *pat, idx_t plen,
                     char const *text, idx_t tlen, char const *trans)
{
  kwset_t kw = kwsalloc (trans);
  kwsincr (kw, pat, plen);
  kwsprep (kw);

  char *buf = exact_dup (text, tlen);
  struct kwsmatch m;
  ptrdiff_t r_exec = kwsexec (kw, buf, tlen, &m, false);
  ptrdiff_t r_ref = ref_find_one (pat, plen, buf, tlen, trans);
  if (r_exec != r_ref || (r_exec >= 0 && (m.offset != r_exec || m.size != plen
                                          || m.index != 0)))
    {
      fprintf (stderr, "FAIL single %s: exec=%td ref=%td\n",
               label, r_exec, r_ref);
      failures++;
    }
  if (plen >= 2)
    {
      ptrdiff_t r_scalar = bmexec_trans_scalar (kw, buf, tlen);
      ptrdiff_t r_bm = bmexec_trans (kw, buf, tlen);
      if (r_bm != r_scalar || r_bm != r_ref)
        {
          fprintf (stderr, "FAIL bm-parity %s: bm=%td scalar=%td ref=%td\n",
                   label, r_bm, r_scalar, r_ref);
          failures++;
        }
    }
  free (buf);
  kwsfree (kw);
}

static void
test_single_bm_and_simd_pair (void)
{
  char up[NCHAR], iso[NCHAR], t3[NCHAR];
  make_ascii_upper_trans (up);
  make_iso8859_15_trans (iso);
  make_3to1_trans (t3);

  /* Empty pattern (len == 0) and 1-byte patterns (gc1help >= 0 and < 0).  */
  check_single_parity ("empty-on-empty", "", 0, "", 0, nullptr);
  check_single_parity ("empty-on-text", "", 0, "abcdef", 6, nullptr);
  char h1[80];
  memset (h1, '.', sizeof h1);
  h1[0] = 'x';
  check_single_parity ("len1-off0", "x", 1, h1, sizeof h1, nullptr);
  h1[0] = '.';
  h1[47] = 'x';
  check_single_parity ("len1-off47", "x", 1, h1, sizeof h1, nullptr);
  h1[47] = 'X';
  check_single_parity ("len1-icase", "x", 1, h1, sizeof h1, up);
  h1[47] = 'c';
  check_single_parity ("len1-gc1help-neg", "a", 1, h1, sizeof h1, t3);
  h1[47] = '.';
  check_single_parity ("len1-gc1help-neg-miss", "a", 1, h1, sizeof h1, t3);

  /* Exact ASan sizes around 64 + len (minus 1, 0, plus 1) and offsets.  */
  static idx_t const lens[] = { 2, 3, 7, 16, 32, 33, 64 };
  for (size_t li = 0; li < sizeof lens / sizeof *lens; li++)
    {
      idx_t plen = lens[li];
      char pat[64];
      for (idx_t i = 0; i < plen; i++)
        pat[i] = (char) ('a' + (i % 23));
      idx_t sizes[4] = { 64 + plen - 1, 64 + plen, 64 + plen + 1,
                         128 + plen + 5 };
      for (int si = 0; si < 4; si++)
        {
          idx_t tlen = sizes[si];
          char *txt = malloc ((size_t) tlen);
          if (!txt)
            abort ();
          memset (txt, 'Z', (size_t) tlen);
          check_single_parity ("bm-miss", pat, plen, txt, tlen, nullptr);
          idx_t offs[6] = { 0, 1, 31, 32, 63, tlen - plen };
          for (int oi = 0; oi < 6; oi++)
            {
              idx_t off = offs[oi];
              if (off < 0 || off + plen > tlen)
                continue;
              memset (txt, 'Z', (size_t) tlen);
              memcpy (txt + off, pat, (size_t) plen);
              check_single_parity ("bm-hit", pat, plen, txt, tlen, nullptr);
              txt[off] = (char) (pat[0] - 32);
              check_single_parity ("bm-icase", pat, plen, txt, tlen, up);
            }
          free (txt);
        }
    }

  /* False positives in mask0 -> true match in mask0, mask1, and tail.  */
  /* Rarest-2-byte selection cases: len 2 (r1 < r0), middle rarest, swap.  */
  {
    static char const *const rpats[] = {
      "ze", "ez", "eeeeeZeeeeeQeeeee", "eQeZe", "kmalloc_array_node"
    };
    char rtxt[256];
    for (size_t ri = 0; ri < sizeof rpats / sizeof rpats[0]; ri++)
      {
        idx_t rlen = (idx_t) strlen (rpats[ri]);
        memset (rtxt, 'e', sizeof rtxt);
        check_single_parity ("rare-miss", rpats[ri], rlen,
                             rtxt, sizeof rtxt, nullptr);
        memcpy (rtxt + 73, rpats[ri], (size_t) rlen);
        check_single_parity ("rare-hit", rpats[ri], rlen,
                             rtxt, sizeof rtxt, nullptr);
      }
    /* Case-insensitive rarest-2-byte parity: mask0 hit, mask1 hit, and
       false positive in mask0 followed by true match in mask1 or tail.  */
    static char const rfp[] = "eeQeeZee";
    idx_t const rfp_len = 8;
    memset (rtxt, 'E', sizeof rtxt);
    memcpy (rtxt + 5, "EEqEEyEE", rfp_len);
    memcpy (rtxt + 16, "eeQeeZee", rfp_len);
    check_single_parity ("rare-icase-fp-m0", rfp, rfp_len,
                         rtxt, sizeof rtxt, up);
    memset (rtxt + 16, 'E', rfp_len);
    memcpy (rtxt + 40, "EEqEEzEE", rfp_len);
    check_single_parity ("rare-icase-fp-m1", rfp, rfp_len,
                         rtxt, sizeof rtxt, up);
    memset (rtxt + 40, 'E', rfp_len);
    memcpy (rtxt + 220, "eEqEeZeE", rfp_len);
    check_single_parity ("rare-icase-fp-tail", rfp, rfp_len,
                         rtxt, sizeof rtxt, up);
  }
  char const fp_pat[] = "aXXXXb";
  idx_t const fp_len = 6;
  char fp_txt[160];
  memset (fp_txt, '.', sizeof fp_txt);
  /* False positive at offset 3 (matches first & last byte, wrong middle).  */
  memcpy (fp_txt + 3, "aYYYYb", 6);
  memcpy (fp_txt + 18, "aXXXXb", 6);
  check_single_parity ("fp-mask0-then-mask0", fp_pat, fp_len,
                       fp_txt, sizeof fp_txt, nullptr);
  memcpy (fp_txt + 18, "AxxxxB", 6);
  check_single_parity ("fp-mask0-icase", fp_pat, fp_len,
                       fp_txt, sizeof fp_txt, up);
  memset (fp_txt + 18, '.', 6);
  memcpy (fp_txt + 40, "aXXXXb", 6);
  check_single_parity ("fp-mask0-then-mask1", fp_pat, fp_len,
                       fp_txt, sizeof fp_txt, nullptr);
  memcpy (fp_txt + 40, "aZZZZb", 6);
  memcpy (fp_txt + 140, "aXXXXb", 6);
  check_single_parity ("fp-both-then-tail", fp_pat, fp_len,
                       fp_txt, sizeof fp_txt, nullptr);

  /* simd_pair_ready == false fallback (ISO-8859-15 0xA6/0xA8 non-pow2).  */
  char iso_pat[4] = { (char) 0xA6, 'x', 'y', (char) 0xA8 };
  char iso_txt[128];
  memset (iso_txt, '.', sizeof iso_txt);
  iso_txt[90] = (char) 0xA8;
  iso_txt[91] = 'X';
  iso_txt[92] = 'y';
  iso_txt[93] = (char) 0xA6;
  {
    kwset_t kw = kwsalloc (iso);
    kwsincr (kw, iso_pat, 4);
    kwsprep (kw);
#if defined __AVX2__
    if (kw->simd_pair_ready)
      {
        fprintf (stderr, "FAIL iso simd_pair_ready should be false\n");
        failures++;
      }
#endif
    kwsfree (kw);
  }
  check_single_parity ("iso-fallback", iso_pat, 4, iso_txt,
                       sizeof iso_txt, iso);

  /* Huge words (>= UCHAR_MAX = 255) and periodic patterns (delta2 skip).  */
  static idx_t const big_lens[] = { 255, 256, 512 };
  for (size_t i = 0; i < sizeof big_lens / sizeof *big_lens; i++)
    {
      idx_t plen = big_lens[i];
      char *pat = malloc ((size_t) plen);
      idx_t tlen = plen * 14 + 37;
      char *txt = malloc ((size_t) tlen);
      if (!pat || !txt)
        abort ();
      for (idx_t j = 0; j < plen; j++)
        pat[j] = (char) ('a' + (j * 7 + 3) % 26);
      memset (txt, '0', (size_t) tlen);
      memcpy (txt + tlen - plen - 11, pat, (size_t) plen);
      check_single_parity ("big-word", pat, plen, txt, tlen, nullptr);
      free (pat);
      free (txt);
    }

  /* Periodic patterns exercising bm_delta2_search skip & advance_heuristic.  */
  char per_txt[2048];
  for (size_t i = 0; i < sizeof per_txt; i++)
    per_txt[i] = (i & 1) ? 'b' : 'a';
  memcpy (per_txt + 1900, "abababab", 8);
  per_txt[1899] = 'c';
  check_single_parity ("periodic-abab", "cabababab", 9, per_txt,
                       sizeof per_txt, nullptr);
  memset (per_txt, 'a', sizeof per_txt);
  per_txt[1850] = 'b';
  check_single_parity ("periodic-aaaab", "aaaaaaaab", 9, per_txt,
                       sizeof per_txt, nullptr);
}

/* Brute-force O(m^2) reference for single-pattern Boyer-Moore shift[]
   matching the historical reversed-trie algorithm.  */
static void
ref_bm_shifts (char const *pat, idx_t m, idx_t *out)
{
  idx_t *fail = malloc ((size_t) (m + 1) * sizeof *fail);
  idx_t *sh = malloc ((size_t) (m + 1) * sizeof *sh);
  idx_t *msh = malloc ((size_t) (m + 1) * sizeof *msh);
  if (!fail || !sh || !msh)
    abort ();
  fail[0] = -1;
  fail[1] = 0;
  for (idx_t d = 2; d <= m; d++)
    {
      idx_t f = fail[d - 1];
      while (f >= 0 && pat[m - 1 - f] != pat[m - d])
        f = fail[f];
      fail[d] = f + 1;
    }
  for (idx_t d = 0; d <= m; d++)
    sh[d] = msh[d] = m;
  for (idx_t d = 1; d <= m; d++)
    for (idx_t f = fail[d]; f >= 0; f = fail[f])
      {
        if (d < m && pat[m - 1 - f] != pat[m - 1 - d] && d - f < sh[f])
          sh[f] = d - f;
        if (d == m && d - f < msh[f])
          msh[f] = d - f;
      }
  for (idx_t d = 1; d <= m; d++)
    {
      if (msh[d] > msh[d - 1])
        msh[d] = msh[d - 1];
      if (sh[d] > msh[d])
        sh[d] = msh[d];
    }
  for (idx_t i = 0; i < m - 1; i++)
    out[i] = sh[i + 1];
  free (fail);
  free (sh);
  free (msh);
}

static void
test_single_shift_and_deferred_flush (void)
{
  char non_idemp[NCHAR];
  make_non_idempotent_trans (non_idemp);

  /* Exhaustive binary patterns up to length 10 against reference shifts.  */
  idx_t ref[64];
  for (idx_t len = 2; len <= 10; len++)
    {
      unsigned int lim = 1u << len;
      char pat[16];
      for (unsigned int mask = 0; mask < lim; mask++)
        {
          for (idx_t i = 0; i < len; i++)
            pat[i] = ((mask >> i) & 1u) ? 'b' : 'a';
          kwset_t kw = kwsalloc (nullptr);
          kwsincr (kw, pat, len);
          kwsprep (kw);
          ref_bm_shifts (pat, len, ref);
          if (memcmp (kw->shift, ref, (size_t) (len - 1) * sizeof *ref) != 0)
            {
              fprintf (stderr, "FAIL shift parity len=%td mask=%u\n",
                       len, mask);
              failures++;
            }
          kwsfree (kw);
        }
    }

  /* Ternary / multi-border edge cases (including ababac / periodic).  */
  static char const *const tricky[] = {
    "cababa", "ababac", "ababa", "aaaaaa", "abcabcabc", "abacabadabacaba"
  };
  for (size_t ti = 0; ti < sizeof tricky / sizeof tricky[0]; ti++)
    {
      idx_t len = (idx_t) strlen (tricky[ti]);
      kwset_t kw = kwsalloc (nullptr);
      kwsincr (kw, tricky[ti], len);
      kwsprep (kw);
      ref_bm_shifts (tricky[ti], len, ref);
      if (memcmp (kw->shift, ref, (size_t) (len - 1) * sizeof *ref) != 0)
        {
          fprintf (stderr, "FAIL shift tricky=%s\n", tricky[ti]);
          failures++;
        }
      kwsfree (kw);
    }

  /* Linear-time single-pattern compilation on long periodic input (O(m)
     vs historical O(m^2) reversed-trie failure walk).  */
  {
    idx_t const big = 200000;
    char *pat = malloc ((size_t) big);
    if (!pat)
      abort ();
    memset (pat, 'a', (size_t) big);
    kwset_t kw = kwsalloc (nullptr);
    kwsincr (kw, pat, big);
    kwsprep (kw);
    if (kw->mind != big || kw->shift[0] != big - 1 || kw->shift[big - 2] != 1)
      {
        fprintf (stderr, "FAIL long-periodic shift\n");
        failures++;
      }
    for (idx_t i = 0; i < big - 1; i++)
      if (kw->shift[i] != big - 1 - i)
        {
          fprintf (stderr, "FAIL long-periodic shift[%td]=%td\n",
                   i, kw->shift[i]);
          failures++;
          break;
        }
    char *txt = exact_dup ("x", 1);
    struct kwsmatch m;
    if (kwsexec (kw, txt, 1, &m, false) != -1)
      {
        fprintf (stderr, "FAIL long-periodic miss\n");
        failures++;
      }
    free (txt);
    kwsfree (kw);
    free (pat);
  }

  /* Non-idempotent TRANS single-word vs deferred multi-word flush.  */
  {
    kwset_t kw1 = kwsalloc (non_idemp);
    kwsincr (kw1, "a", 1);
    kwsprep (kw1);
    char *buf = exact_dup ("c", 1);
    struct kwsmatch m;
    if (kwsexec (kw1, buf, 1, &m, false) != 0 || kw1->gc1 != 'c')
      {
        fprintf (stderr, "FAIL single non-idemp trans\n");
        failures++;
      }
    free (buf);
    kwsfree (kw1);

    /* Empty 1st word flushed cleanly when 2nd word arrives.  */
    kwset_t kw2 = kwsalloc (nullptr);
    kwsincr (kw2, "", 0);
    if (kwswords (kw2) != 1)
      {
        fprintf (stderr, "FAIL kwswords deferred\n");
        failures++;
      }
    kwsincr (kw2, "xyz", 3);
    if (kwswords (kw2) != 2 || kw2->mind != 0)
      {
        fprintf (stderr, "FAIL kwswords after flush\n");
        failures++;
      }
    kwsprep (kw2);
    buf = exact_dup ("xyz", 3);
    if (kwsexec (kw2, buf, 3, &m, false) != 0 || m.size != 0)
      {
        fprintf (stderr, "FAIL empty+word flush exec\n");
        failures++;
      }
    free (buf);
    kwsfree (kw2);

    /* Zero-word kwset still prepares and returns -1 cleanly.  */
    kwset_t kw0 = kwsalloc (nullptr);
    kwsprep (kw0);
    buf = exact_dup ("abc", 3);
    if (kwsexec (kw0, buf, 3, &m, false) != -1)
      {
        fprintf (stderr, "FAIL zero-word kwset\n");
        failures++;
      }
    free (buf);
    kwsfree (kw0);
  }
}

static void
check_ac_dfa_vs_trie (char const *label, kwset_t kw, char const *text,
                      idx_t tlen)
{
  if (!kw->dfa_trans)
    {
      fprintf (stderr, "FAIL dfa-vs-trie %s: dfa_trans is null\n", label);
      failures++;
      return;
    }
  char *buf = exact_dup (text, tlen);
  for (int lg = 0; lg <= 1; lg++)
    {
      struct kwsmatch m_dfa = { -1, -1, -1 };
      struct kwsmatch m_trie = { -1, -1, -1 };
      ptrdiff_t r_dfa = acexec_dfa (kw, buf, tlen, &m_dfa, lg != 0);
      ptrdiff_t r_trie = acexec (kw, buf, tlen, &m_trie, lg != 0);
      if (r_dfa != r_trie
          || (r_dfa >= 0 && (m_dfa.offset != m_trie.offset
                             || m_dfa.size != m_trie.size
                             || m_dfa.index != m_trie.index)))
        {
          fprintf (stderr,
                   "FAIL dfa-vs-trie %s (long=%d): "
                   "dfa=(%td,%td,%td,%td) trie=(%td,%td,%td,%td)\n",
                   label, lg, r_dfa, m_dfa.offset, m_dfa.size, m_dfa.index,
                   r_trie, m_trie.offset, m_trie.size, m_trie.index);
          failures++;
        }
    }
  free (buf);
}

static void
test_teddy_and_boundaries (void)
{
  char up[NCHAR], iso[NCHAR];
  make_ascii_upper_trans (up);
  make_iso8859_15_trans (iso);

  /* 32 words with 32 distinct 2-byte prefixes (all 8 buckets saturated).  */
  kwset_t kw32 = kwsalloc (nullptr);
  char words[33][8];
  for (int i = 0; i < 32; i++)
    {
      words[i][0] = (char) ('a' + (i / 4));
      words[i][1] = (char) ('k' + (i % 4));
      words[i][2] = (char) ('0' + (i % 10));
      words[i][3] = (char) ('A' + (i % 26));
      kwsincr (kw32, words[i], 4);
    }
  kwsprep (kw32);
#if defined __AVX2__
  if (!kw32->teddy_active || kw32->dfa_trans != nullptr)
    {
      fprintf (stderr, "FAIL teddy-32 activation\n");
      failures++;
    }
#endif

  /* Exact ASan lengths around Teddy's 34-byte threshold (32..35, 65, 66).  */
  static idx_t const tlens[] = { 32, 33, 34, 35, 65, 66 };
  for (size_t li = 0; li < sizeof tlens / sizeof *tlens; li++)
    {
      idx_t tlen = tlens[li];
      char *txt = malloc ((size_t) tlen);
      if (!txt)
        abort ();
      memset (txt, 'Z', (size_t) tlen);
      /* Bucket-collision false positive: nibble-pair hitting a bucket bit
         without matching any real prefix, plus a prefix failing at byte 2.  */
      txt[2] = 'a';
      txt[3] = 'k';
      txt[4] = 'Z';
      idx_t offs[5] = { 0, 1, 31, 32, tlen - 4 };
      for (int oi = 0; oi < 5; oi++)
        {
          idx_t off = offs[oi];
          if (off < 0 || off + 4 > tlen)
            continue;
          memset (txt, 'Z', (size_t) tlen);
          if (off >= 6)
            {
              txt[2] = 'a';
              txt[3] = 'k';
              txt[4] = 'Z';
            }
          memcpy (txt + off, words[oi * 5], 4);
          char *buf = exact_dup (txt, tlen);
          struct kwsmatch m;
          ptrdiff_t r = kwsexec (kw32, buf, tlen, &m, true);
          if (r != off || m.index != oi * 5 || m.size != 4)
            {
              fprintf (stderr, "FAIL teddy-32 len=%td off=%td got=%td/%td\n",
                       tlen, off, r, m.index);
              failures++;
            }
          free (buf);
        }
      free (txt);
    }
  kwsfree (kw32);

  /* Teddy fail-chain recovery from have_first_trie: prefix "ab" fails at 'X',
     recovers to "bXcd" starting at cand + 1.  */
  kwset_t kw_fail = kwsalloc (nullptr);
  kwsincr (kw_fail, "ab12", 4);
  kwsincr (kw_fail, "bXcd", 4);
  kwsincr (kw_fail, "bXcdEF", 6);
  kwsprep (kw_fail);
  char ftxt[64];
  memset (ftxt, '.', sizeof ftxt);
  memcpy (ftxt + 10, "abXcdEF", 7);
  char *fbuf = exact_dup (ftxt, sizeof ftxt);
  struct kwsmatch m0, m1;
  ptrdiff_t r0 = kwsexec (kw_fail, fbuf, sizeof ftxt, &m0, false);
  ptrdiff_t r1 = kwsexec (kw_fail, fbuf, sizeof ftxt, &m1, true);
  if (r0 != 11 || m0.size != 4 || r1 != 11 || m1.size != 6)
    {
      fprintf (stderr, "FAIL teddy-fail-chain r0=%td/%td r1=%td/%td\n",
               r0, m0.size, r1, m1.size);
      failures++;
    }
  free (fbuf);
  kwsfree (kw_fail);

  /* Handoff: words == 33 (mind == 2) -> dense AC DFA, not Teddy.  */
  kwset_t kw33 = kwsalloc (nullptr);
  for (int i = 0; i < 33; i++)
    {
      char w[3] = { (char) ('a' + i / 8), (char) ('m' + i % 8), 0 };
      kwsincr (kw33, w, 2);
    }
  kwsprep (kw33);
#if defined __AVX2__
  if (kw33->teddy_active)
    {
      fprintf (stderr, "FAIL words=33 should not use Teddy\n");
      failures++;
    }
#endif
  if (!kw33->dfa_trans || kw33->qf_bits != nullptr)
    {
      fprintf (stderr, "FAIL words=33 mind=2 should use DFA without qf\n");
      failures++;
    }
  check_ac_dfa_vs_trie ("words33-mind2", kw33,
                        "012345678901234567890123456789012345em", 38);
  kwsfree (kw33);

  /* mind == 1 with 4 words -> Teddy inactive, dense AC DFA active.  */
  kwset_t kw_m1 = kwsalloc (nullptr);
  kwsincr (kw_m1, "z", 1);
  kwsincr (kw_m1, "abcd", 4);
  kwsincr (kw_m1, "bc", 2);
  kwsincr (kw_m1, "abcdef", 6);
  kwsprep (kw_m1);
#if defined __AVX2__
  if (kw_m1->teddy_active)
    {
      fprintf (stderr, "FAIL mind=1 should not use Teddy\n");
      failures++;
    }
#endif
  if (!kw_m1->dfa_trans)
    {
      fprintf (stderr, "FAIL mind=1 should use dense DFA\n");
      failures++;
    }
  check_ac_dfa_vs_trie ("ac-fail-chain", kw_m1, "xxabcdfyy", 9);
  check_ac_dfa_vs_trie ("ac-longest", kw_m1, "xxabcdefyy", 10);
  kwsfree (kw_m1);

  /* Case-insensitive & ISO-8859-15 Teddy + duplicate words.  */
  kwset_t kw_ic = kwsalloc (iso);
  char iw0[3] = { (char) 0xA6, 'a', 'b' };
  char iw1[3] = { (char) 0xA6, 'a', 'b' };
  kwsincr (kw_ic, iw0, 3);
  kwsincr (kw_ic, iw1, 3);
  kwsprep (kw_ic);
  char itxt[64];
  memset (itxt, '.', sizeof itxt);
  itxt[40] = (char) 0xA8;
  itxt[41] = 'A';
  itxt[42] = 'B';
  char *ibuf = exact_dup (itxt, sizeof itxt);
  struct kwsmatch mi;
  ptrdiff_t ri = kwsexec (kw_ic, ibuf, sizeof itxt, &mi, false);
  if (ri != 40 || mi.index != 0 || mi.size != 3)
    {
      fprintf (stderr, "FAIL teddy-iso-dup ri=%td idx=%td\n", ri, mi.index);
      failures++;
    }
  free (ibuf);
  kwsfree (kw_ic);
  (void) up;
}

static void
test_qf_fold_exhaustive (void)
{
  /* Check every byte value 0..255 in every one of the 8 lanes of uint64_t,
     plus high-bit neighbor borrow cases (0x80 adjacent to 0x00/0x7F/0xFF).  */
  for (int lane = 0; lane < 8; lane++)
    for (int b = 0; b < NCHAR; b++)
      {
        unsigned char in[8] = { 0x61, 0x80, 0x00, 0x7F,
                                0xFF, 0x41, 0x20, 0x81 };
        in[lane] = (unsigned char) b;
        uint64_t x;
        memcpy (&x, in, sizeof x);
        uint64_t got_u = qf_fold (x);
        unsigned char got[8];
        memcpy (got, &got_u, sizeof got);
        for (int k = 0; k < 8; k++)
          if (got[k] != qf_fold_byte (in[k]))
            {
              fprintf (stderr,
                       "FAIL qf_fold lane=%d b=0x%02x k=%d "
                       "got=0x%02x exp=0x%02x\n",
                       lane, (unsigned int) b, k, got[k],
                       qf_fold_byte (in[k]));
              failures++;
              return;
            }
      }
}

static void
test_dense_ac_and_qgram (void)
{
  char up[NCHAR], iso[NCHAR], non_idem[NCHAR], non_fold[NCHAR];
  make_ascii_upper_trans (up);
  make_iso8859_15_trans (iso);
  make_non_idempotent_trans (non_idem);
  make_non_foldable_trans (non_fold);

  /* 1. Non-idempotent trans -> kwsprep_dfa rejects, falls back to trie.  */
  kwset_t kw_ni = kwsalloc (non_idem);
  for (int i = 0; i < 40; i++)
    {
      char w[32];
      snprintf (w, sizeof w, "k%02d%c%c", i, 'a' + (i % 3), 'x');
      kwsincr (kw_ni, w, 5);
    }
  kwsprep (kw_ni);
  if (kw_ni->dfa_trans != nullptr || kw_ni->kwsexec != acexec)
    {
      fprintf (stderr, "FAIL non-idempotent trans must reject dense DFA\n");
      failures++;
    }
  {
    char *buf = exact_dup ("____k00ax____", 13);
    struct kwsmatch m;
    /* In trie search, 'a' -> 'b' on root/edge, so 'a' matches edge 'b'.  */
    ptrdiff_t r = kwsexec (kw_ni, buf, 13, &m, false);
    if (r != 4)
      {
        fprintf (stderr, "FAIL non-idempotent trie match got=%td\n", r);
        failures++;
      }
    free (buf);
  }
  kwsfree (kw_ni);

  /* 2. Idempotent non-foldable trans -> DFA enabled, qf_init returns 0.  */
  kwset_t kw_nf = kwsalloc (non_fold);
  for (int i = 0; i < 40; i++)
    {
      char w[32];
      snprintf (w, sizeof w, "pat_%02da", i);
      kwsincr (kw_nf, w, 7);
    }
  kwsprep (kw_nf);
  if (!kw_nf->dfa_trans || kw_nf->qf_bits != nullptr)
    {
      fprintf (stderr, "FAIL non-foldable trans must enable DFA without qf\n");
      failures++;
    }
  check_ac_dfa_vs_trie ("non-foldable", kw_nf,
                        "zzzzzzzzzzzzzzzzpat_17bzzzz", 27);
  kwsfree (kw_nf);

  /* 3. mind sweep (0, 1, 2, 3, 4, 8, 9, 64, 65) with >= 35 words.  */
  static idx_t const minds[] = { 0, 1, 2, 3, 4, 8, 9, 64, 65 };
  for (size_t mi = 0; mi < sizeof minds / sizeof *minds; mi++)
    {
      idx_t md = minds[mi];
      for (int use_trans = 0; use_trans <= 1; use_trans++)
        {
          char const *tr_tbl = use_trans ? (mi & 1 ? iso : up) : nullptr;
          kwset_t kw = kwsalloc (tr_tbl);
          if (md == 0)
            kwsincr (kw, "", 0);
          char target[70];
          for (int i = 0; i < 36; i++)
            {
              idx_t wlen = (md == 0 ? 5 : md) + (i % 3);
              char w[72];
              for (idx_t j = 0; j < wlen; j++)
                w[j] = (char) ('a' + ((i * 5 + j * 3) % 24));
              if (i == 20)
                memcpy (target, w, (size_t) wlen);
              kwsincr (kw, w, wlen);
            }
          kwsprep (kw);
          if (md == 0)
            {
              if (kw->dfa_trans != nullptr)
                {
                  fprintf (stderr, "FAIL mind=0 should not build DFA\n");
                  failures++;
                }
              struct kwsmatch m;
              char *eb = exact_dup ("xyz", 3);
              if (kwsexec (kw, eb, 3, &m, false) != 0 || m.size != 0)
                {
                  fprintf (stderr, "FAIL mind=0 match\n");
                  failures++;
                }
              free (eb);
            }
          else
            {
              bool exp_qf = md >= QF_MIN_WINDOW;
              if (!kw->dfa_trans || (kw->qf_bits != nullptr) != exp_qf)
                {
                  fprintf (stderr, "FAIL mind=%td tr=%d dfa=%d qf=%d/%d\n",
                           md, use_trans, kw->dfa_trans != nullptr,
                           kw->qf_bits != nullptr, (int) exp_qf);
                  failures++;
                }
              idx_t tlen = md + 300;
              char *txt = malloc ((size_t) tlen);
              if (!txt)
                abort ();
              memset (txt, 'Z', (size_t) tlen);
              check_ac_dfa_vs_trie ("mind-miss", kw, txt, tlen);
              idx_t wlen20 = md + (20 % 3);
              memcpy (txt + tlen - wlen20 - 3, target, (size_t) wlen20);
              if (use_trans)
                txt[tlen - wlen20 - 3] = (char) (target[0] - 32);
              check_ac_dfa_vs_trie ("mind-hit-tail", kw, txt, tlen);
              memset (txt, 'Z', (size_t) tlen);
              memcpy (txt + 7, target, (size_t) wlen20);
              check_ac_dfa_vs_trie ("mind-hit-early", kw, txt, tlen);
              free (txt);
            }
          kwsfree (kw);
        }
    }

  /* 4. 4-way probe h0/h1/h2/h3, verify stop=goal+depth extension, verify EOF,
     and post-sampling tail with gc1 >= 0 vs gc1 < 0.  */
  kwset_t kw_v = kwsalloc (nullptr);
  kwsincr (kw_v, "abcdefghijkX", 12);
  kwsincr (kw_v, "efghijkYmmmm", 12);
  for (int i = 0; i < 34; i++)
    {
      char w[32];
      snprintf (w, sizeof w, "q%02d_padding!", i);
      kwsincr (kw_v, w, 12);
    }
  kwsprep (kw_v);
  /* False positive at j=4 ("efghijkY" in qf_bits) while prefix "abcde..."
     extends past goal=5 -> forces stop = goal + depth, then fails cleanly.  */
  check_ac_dfa_vs_trie ("verify-stop-ext", kw_v,
                        "abcdefghijkYzzzzzzzzzzzzzzzzzzzzzzzz", 36);
  /* Same prefix ending right at len -> hits i == len return -1 in verify.  */
  check_ac_dfa_vs_trie ("verify-eof", kw_v, "abcdefghijkY", 12);
  /* Trigger h0, h1, h2, h3 in 4-way unrolled probe (stride = 5).  */
  for (int lane = 0; lane < 4; lane++)
    {
      char htxt[128];
      memset (htxt, '.', sizeof htxt);
      memcpy (htxt + lane * 5, "abcdefghijkX", 12);
      check_ac_dfa_vs_trie ("qf-4way-lane", kw_v, htxt, sizeof htxt);
    }
  /* Match in post-sampling tail (< QF_LOAD bytes after last probe).  */
  {
    char ttxt[20];
    memset (ttxt, '.', sizeof ttxt);
    memcpy (ttxt + 8, "abcdefghijkX", 12);
    check_ac_dfa_vs_trie ("qf-tail-gc1-neg", kw_v, ttxt, sizeof ttxt);
  }
  kwsfree (kw_v);

  /* Shared first byte (gc1 >= 0) with dense AC + q-gram tail loop.  */
  kwset_t kw_gc = kwsalloc (nullptr);
  for (int i = 0; i < 35; i++)
    {
      char w[32];
      snprintf (w, sizeof w, "Mkey_%02d", i);
      kwsincr (kw_gc, w, 7);
    }
  kwsprep (kw_gc);
  if (kw_gc->gc1 != 'M')
    {
      fprintf (stderr, "FAIL shared-gc1 got=%d\n", kw_gc->gc1);
      failures++;
    }
  check_ac_dfa_vs_trie ("qf-tail-gc1-pos", kw_gc, ".......Mkey_12", 14);
  check_ac_dfa_vs_trie ("qf-tail-gc1-miss", kw_gc, "..............", 14);
  kwsfree (kw_gc);

  /* 5. Full 256-class alphabet (some_unused == false).  */
  kwset_t kw_256 = kwsalloc (nullptr);
  for (int b = 0; b < NCHAR; b++)
    {
      char w[2] = { (char) b, (char) ((b * 3 + 7) & 0xFF) };
      kwsincr (kw_256, w, 2);
    }
  kwsprep (kw_256);
  if (!kw_256->dfa_trans || kw_256->dfa_nclasses != NCHAR)
    {
      fprintf (stderr, "FAIL full-256-classes got=%u\n",
               kw_256->dfa_nclasses);
      failures++;
    }
  {
    char txt256[40];
    for (int i = 0; i < 40; i++)
      txt256[i] = (char) (i * 11);
    txt256[25] = (char) 0xAB;
    txt256[26] = (char) ((0xAB * 3 + 7) & 0xFF);
    check_ac_dfa_vs_trie ("full-256", kw_256, txt256, sizeof txt256);
  }
  kwsfree (kw_256);

  /* 6. DFA_MAX_ENTRIES (200000) fallback: both nclasses*nstates & nstates.  */
  kwset_t kw_cap1 = kwsalloc (nullptr);
  char const alpha[] =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-";
  uint32_t rng = 0x12345678u;
  char cap_target[25];
  for (int i = 0; i < 200; i++)
    {
      char w[25];
      for (int j = 0; j < 25; j++)
        {
          rng = rng * 1664525u + 1013904223u;
          w[j] = alpha[(rng >> 24) & 63u];
        }
      if (i == 100)
        memcpy (cap_target, w, 25);
      kwsincr (kw_cap1, w, 25);
    }
  kwsprep (kw_cap1);
  if (kw_cap1->dfa_trans != nullptr || kw_cap1->qf_bits != nullptr
      || kw_cap1->kwsexec != acexec)
    {
      fprintf (stderr, "FAIL dfa-cap-mul fallback\n");
      failures++;
    }
  {
    char ctxt[80];
    memset (ctxt, '!', sizeof ctxt);
    memcpy (ctxt + 33, cap_target, 25);
    char *cbuf = exact_dup (ctxt, sizeof ctxt);
    struct kwsmatch m;
    if (kwsexec (kw_cap1, cbuf, sizeof ctxt, &m, false) != 33 || m.index != 100)
      {
        fprintf (stderr, "FAIL dfa-cap-mul match\n");
        failures++;
      }
    free (cbuf);
  }
  kwsfree (kw_cap1);

  kwset_t kw_cap2 = kwsalloc (nullptr);
  char cap2_target[55];
  for (int i = 0; i < 4000; i++)
    {
      char w[55];
      for (int j = 0; j < 55; j++)
        {
          rng = rng * 1664525u + 1013904223u;
          w[j] = alpha[(rng >> 24) & 63u];
        }
      if (i == 1500)
        memcpy (cap2_target, w, 55);
      kwsincr (kw_cap2, w, 55);
    }
  kwsprep (kw_cap2);
  if (kw_cap2->dfa_trans != nullptr || kw_cap2->kwsexec != acexec)
    {
      fprintf (stderr, "FAIL dfa-cap-nstates fallback\n");
      failures++;
    }
  {
    char ctxt[100];
    memset (ctxt, '!', sizeof ctxt);
    memcpy (ctxt + 25, cap2_target, 55);
    char *cbuf = exact_dup (ctxt, sizeof ctxt);
    struct kwsmatch m;
    if (kwsexec (kw_cap2, cbuf, sizeof ctxt, &m, false) != 25
        || m.index != 1500)
      {
        fprintf (stderr, "FAIL dfa-cap-nstates match\n");
        failures++;
      }
    free (cbuf);
  }
  kwsfree (kw_cap2);
}

int
main (void)
{
  test_avl_rotations ();
#if defined __AVX2__
  test_compute_simd_byte_mask ();
#endif
  test_single_bm_and_simd_pair ();
  test_single_shift_and_deferred_flush ();
  test_teddy_and_boundaries ();
  test_qf_fold_exhaustive ();
  test_dense_ac_and_qgram ();
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
