/* Unit tests for lib/dfa.c EOL sentinel-write avoidance.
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

#include "dfa.h"
#include "localeinfo.h"
#include "system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int failures;

void
dfaerror (char const *mesg)
{
  fprintf (stderr, "dfaerror: %s\n", mesg);
  abort ();
}

void
dfawarn (char const *mesg)
{
  (void) mesg;
}

static struct dfa *
compile_dfa (struct localeinfo const *linfo, char const *pat, idx_t len,
             reg_syntax_t syn, int dfaopts)
{
  struct dfa *d = dfaalloc ();
  dfasyntax (d, linfo, syn, dfaopts);
  dfaparse (pat, len, d);
  dfacomp (nullptr, 0, d, true);
  return d;
}

/* Map a read-only page containing DATA[0..LEN) aligned to the very end of
   the page, followed by a PROT_NONE guard page so both writes to *END and
   reads past *END trigger SIGSEGV immediately.  */
static char *
map_ro_tail (char const *data, idx_t len, size_t *map_sz_out,
             void **base_out)
{
  long ps_l = sysconf (_SC_PAGESIZE);
  size_t ps = ps_l > 0 ? (size_t) ps_l : 4096;
  size_t total = 2 * ps;
  char *base = mmap (nullptr, total, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == MAP_FAILED)
    abort ();
  char *buf = base + ps - (size_t) len;
  memcpy (buf, data, (size_t) len);
  if (mprotect (base, ps, PROT_READ) != 0)
    abort ();
  if (mprotect (base + ps, ps, PROT_NONE) != 0)
    abort ();
  *map_sz_out = total;
  *base_out = base;
  return buf;
}

static void
check_ro_exec (char const *label, struct localeinfo const *linfo,
               char const *pat, char const *text, idx_t text_len,
               int dfaopts, bool allow_nl, bool exp_hit,
               idx_t exp_count, bool exp_backref)
{
  struct dfa *d = compile_dfa (linfo, pat, (idx_t) strlen (pat),
                               RE_SYNTAX_EGREP, dfaopts);
  size_t map_sz = 0;
  void *base = nullptr;
  char *buf = map_ro_tail (text, text_len, &map_sz, &base);
  /* Pass END = buf + text_len - 1 so *END == eolbyte (like safe_dfaexec).  */
  char *end = buf + text_len - 1;
  idx_t count = 0;
  bool backref = false;
  char *res = dfaexec (d, buf, end, allow_nl, &count, &backref);
  bool got_hit = res != nullptr;
  if (got_hit != exp_hit || (exp_count >= 0 && count != exp_count)
      || backref != exp_backref)
    {
      fprintf (stderr,
               "FAIL ro %s: hit=%d/%d count=%td/%td bref=%d/%d\n",
               label, (int) got_hit, (int) exp_hit, count, exp_count,
               (int) backref, (int) exp_backref);
      failures++;
    }
  munmap (base, map_sz);
  dfafree (d);
  free (d);
}

static void
check_rw_sentinel (char const *label, struct localeinfo const *linfo,
                   char const *pat, char const *text, idx_t text_len,
                   char saved_byte, int dfaopts, bool allow_nl,
                   bool exp_hit, idx_t exp_count)
{
  struct dfa *d = compile_dfa (linfo, pat, (idx_t) strlen (pat),
                               RE_SYNTAX_EGREP, dfaopts);
  char *buf = malloc ((size_t) text_len + 1);
  if (!buf)
    abort ();
  memcpy (buf, text, (size_t) text_len);
  buf[text_len] = saved_byte;
  idx_t count = 0;
  bool backref = false;
  char *res = dfaexec (d, buf, buf + text_len, allow_nl, &count, &backref);
  bool got_hit = res != nullptr;
  if (got_hit != exp_hit || buf[text_len] != saved_byte
      || (exp_count >= 0 && count != exp_count))
    {
      fprintf (stderr,
               "FAIL rw %s: hit=%d/%d end=0x%02x/0x%02x count=%td/%td\n",
               label, (int) got_hit, (int) exp_hit,
               (unsigned char) buf[text_len], (unsigned char) saved_byte,
               count, exp_count);
      failures++;
    }
  free (buf);
  dfafree (d);
  free (d);
}

static void
run_suite (struct localeinfo const *linfo, bool utf8)
{
  /* 1. Strictly PROT_READ mappings where *END == eolbyte ('\n' and '\0').  */
  char const t_nl[] = "line1\nneedle\nline3\n";
  idx_t t_nl_len = (idx_t) sizeof t_nl - 1;
  check_ro_exec ("nl-hit-no-allow", linfo, "needle", t_nl, t_nl_len,
                 0, false, true, 1, false);
  check_ro_exec ("nl-hit-allow", linfo, "needle", t_nl, t_nl_len,
                 0, true, true, 1, false);
  check_ro_exec ("nl-miss-no-allow", linfo, "absent", t_nl, t_nl_len,
                 0, false, false, 2, false);
  check_ro_exec ("nl-miss-allow", linfo, "absent", t_nl, t_nl_len,
                 0, true, false, 2, false);
  check_ro_exec ("nl-anchor", linfo, "^line3$", t_nl, t_nl_len,
                 0, false, true, 2, false);
  check_ro_exec ("nl-tail-end", linfo, "line3$", t_nl, t_nl_len,
                 0, false, true, 2, false);

  char const t_empty[] = "a\n\nb\n";
  check_ro_exec ("nl-empty-line", linfo, "^$", t_empty,
                 (idx_t) sizeof t_empty - 1, 0, false, true, 1, false);

  char const t_bref[] = "xx\nabab\n";
  check_ro_exec ("nl-backref", linfo, "(ab)\\1", t_bref,
                 (idx_t) sizeof t_bref - 1, 0, false, true, -1, true);

  char const t_nul[] = "rec1\000needle\000rec3\000";
  idx_t t_nul_len = (idx_t) sizeof t_nul - 1;
  check_ro_exec ("nul-hit-no-allow", linfo, "needle", t_nul, t_nul_len,
                 DFA_EOL_NUL, false, true, 1, false);
  check_ro_exec ("nul-hit-allow", linfo, "needle", t_nul, t_nul_len,
                 DFA_EOL_NUL, true, true, 1, false);
  check_ro_exec ("nul-miss-no-allow", linfo, "absent", t_nul, t_nul_len,
                 DFA_EOL_NUL, false, false, 2, false);
  check_ro_exec ("nul-anchor", linfo, "^rec3$", t_nul, t_nul_len,
                 DFA_EOL_NUL, false, true, 2, false);

  if (utf8)
    {
      char const t_u8[] = "alpha\ncaf\303\251\n\342\202\254ok\n";
      idx_t t_u8_len = (idx_t) sizeof t_u8 - 1;
      check_ro_exec ("u8-cafe", linfo, "caf\303\251", t_u8, t_u8_len,
                     0, false, true, 1, false);
      check_ro_exec ("u8-euro", linfo, "\342\202\254.+k$", t_u8, t_u8_len,
                     0, false, true, 2, false);
      check_ro_exec ("u8-miss", linfo, "caf\303\251.*xyz", t_u8, t_u8_len,
                     0, false, false, 2, false);
    }

  /* 2. Writable buffers with *END != eolbyte: verify exact restoration.  */
  char const w_nl[] = "foo\nbar";
  idx_t w_nl_len = (idx_t) sizeof w_nl - 1;
  check_rw_sentinel ("rw-nl-hit", linfo, "bar", w_nl, w_nl_len, 'Z',
                     0, false, true, 1);
  check_rw_sentinel ("rw-nl-hit-allow", linfo, "foo.*bar", w_nl, w_nl_len,
                     'Z', 0, true, true, 1);
  check_rw_sentinel ("rw-nl-miss", linfo, "zzz", w_nl, w_nl_len, 'Z',
                     0, false, false, 1);
  check_rw_sentinel ("rw-nl-miss-allow", linfo, "zzz", w_nl, w_nl_len, 'Z',
                     0, true, false, 1);

  char const w_nul[] = "foo\000bar";
  idx_t w_nul_len = (idx_t) sizeof w_nul - 1;
  check_rw_sentinel ("rw-nul-hit", linfo, "bar", w_nul, w_nul_len, 'Q',
                     DFA_EOL_NUL, false, true, 1);
  check_rw_sentinel ("rw-nul-miss", linfo, "zzz", w_nul, w_nul_len, 'Q',
                     DFA_EOL_NUL, false, false, 1);
  check_rw_sentinel ("rw-nul-miss-allow", linfo, "zzz", w_nul, w_nul_len, 'Q',
                     DFA_EOL_NUL, true, false, 1);

  /* 3. Regression M10: reorder_tokens backward follow edges to nodes pruned
     from follows[0] must populate all compacted slots and free cleanly.
     In UTF-8 locales, word-boundary constraints fall back to dfaexec_noop
     (delegating to regex) while still exercising superset dfacomp/free.  */
  char const m10_abc[] = "abc\n";
  check_ro_exec ("m10-end-lt-plus", linfo, "$(\\<a|a)+", m10_abc,
                 (idx_t) sizeof m10_abc - 1, 0, false, utf8, 0, utf8);
  check_ro_exec ("m10-end-lt-star", linfo, "$(\\<a|a)*", m10_abc,
                 (idx_t) sizeof m10_abc - 1, 0, false, true, 0, utf8);

  char const m10_bbc[] = "!bbc\n";
  char const m10_bc[] = "!bc\n";
  char const m10_bb[] = "!bb\n";
  char const m10_ac[] = "!ac\n";
  check_ro_exec ("m10-bang-b-bbc", linfo, "!\\b(\\Bb|b)+c", m10_bbc,
                 (idx_t) sizeof m10_bbc - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m10-bang-b-bc", linfo, "!\\b(\\Bb|b)+c", m10_bc,
                 (idx_t) sizeof m10_bc - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m10-bang-b-miss", linfo, "!\\b(\\Bb|b)+c", m10_ac,
                 (idx_t) sizeof m10_ac - 1, 0, false, utf8, 0, utf8);
  check_ro_exec ("m10-bang-b-bb", linfo, "!\\b(\\Bb|b)+", m10_bb,
                 (idx_t) sizeof m10_bb - 1, 0, false, true, 0, utf8);

  char const m10_aa[] = "aa\n";
  char const m10_a[] = "a\n";
  check_ro_exec ("m10-lt-B-aa", linfo, "\\<(\\Ba|a)+", m10_aa,
                 (idx_t) sizeof m10_aa - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m10-lt-B-a", linfo, "\\<(\\Ba|a)+", m10_a,
                 (idx_t) sizeof m10_a - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m10-lt-B-miss", linfo, "\\<(\\Ba|a)+", m10_bb,
                 (idx_t) sizeof m10_bb - 1, 0, false, utf8, 0, utf8);

  char const m10_abbb[] = "abbb\n";
  check_ro_exec ("m10-a-b-B-miss", linfo, "a\\b(\\Bb|b)+", m10_abbb,
                 (idx_t) sizeof m10_abbb - 1, 0, false, utf8, 0, utf8);

  /* 4. Regression M11: dfaoptimize must also traverse backward follow edges
     via a BFS worklist so END constraints are folded into nodes discovered
     from later positions (e.g. '^!\b(\Bb|c)+$' matching '!cb' and '!cbb').  */
  char const m11_cb[] = "!cb\n";
  char const m11_cbb[] = "!cbb\n";
  char const m11_c[] = "!c\n";
  char const m11_b[] = "!b\n";
  check_ro_exec ("m11-cb", linfo, "^!\\b(\\Bb|c)+$", m11_cb,
                 (idx_t) sizeof m11_cb - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m11-cbb", linfo, "^!\\b(\\Bb|c)+$", m11_cbb,
                 (idx_t) sizeof m11_cbb - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m11-c", linfo, "^!\\b(\\Bb|c)+$", m11_c,
                 (idx_t) sizeof m11_c - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m11-b-miss", linfo, "^!\\b(\\Bb|c)+$", m11_b,
                 (idx_t) sizeof m11_b - 1, 0, false, utf8, 0, utf8);
  check_ro_exec ("m11-lt-bc", linfo, "^!\\<(\\Bb|\\<b)*c$", m10_bc,
                 (idx_t) sizeof m10_bc - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m11-lt-bbc", linfo, "^!\\<(\\Bb|\\<b)*c$", m10_bbc,
                 (idx_t) sizeof m10_bbc - 1, 0, false, true, 0, utf8);
  check_ro_exec ("m11-lt-miss", linfo, "^!\\<(\\Bb|\\<b)*c$", m10_ac,
                 (idx_t) sizeof m10_ac - 1, 0, false, utf8, 0, utf8);
}

int
main (int argc, char **argv)
{
  struct localeinfo linfo;
  if (argc == 2 && STREQ (argv[1], "--utf8"))
    {
      if ((!setlocale (LC_ALL, "en_US.UTF-8") || MB_CUR_MAX <= 1)
          && (!setlocale (LC_ALL, "C.UTF-8") || MB_CUR_MAX <= 1))
        {
          fprintf (stderr, "SKIP: UTF-8 locale unavailable\n");
          return 77;
        }
      init_localeinfo (&linfo);
      run_suite (&linfo, true);
    }
  else
    {
      setlocale (LC_ALL, "C");
      init_localeinfo (&linfo);
      run_suite (&linfo, false);
    }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
