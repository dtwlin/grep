/* Unit tests for src/dfa-prefilter.h and src/dfa-prefilter.c.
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

#include "dfa-prefilter.h"
#include "regex-lex.h"
#include "system.h"

#include <stdint.h>
#include <stdio.h>

#define S(lit) (lit), (idx_t) (sizeof (lit) - 1)

static int failures;

/* Copy SRC[0..LEN) into an exact-sized heap buffer without any trailing
   NUL or newline sentinel so AddressSanitizer catches over-reads.  */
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

struct exp_branch
{
  char const *lit;
  bool exact;
};

static void
check_branches_n (char const *label, char const *pat, idx_t pat_len,
                  reg_syntax_t syn, bool utf8, bool words_or_lines,
                  ptrdiff_t exp_n, struct exp_branch const *exp)
{
  char *buf = exact_dup (pat, pat_len);
  struct prefilter_branch *br = nullptr;
  ptrdiff_t n = prefilter_branch_literals (buf, pat_len, syn, utf8,
                                           words_or_lines, &br);
  if (n != exp_n)
    {
      fprintf (stderr, "FAIL %s: n=%td, expected %td\n", label, n, exp_n);
      failures++;
    }
  else if (n > 0 && exp)
    {
      for (ptrdiff_t i = 0; i < n; i++)
        {
          idx_t elen = strlen (exp[i].lit);
          if (br[i].len != elen || memcmp (br[i].lit, exp[i].lit, elen) != 0
              || br[i].exact != exp[i].exact)
            {
              fprintf (stderr,
                       "FAIL %s[%td]: got (%.*s/%d), expected (%s/%d)\n",
                       label, i, (int) br[i].len, br[i].lit,
                       (int) br[i].exact, exp[i].lit, (int) exp[i].exact);
              failures++;
            }
        }
    }
  prefilter_branches_free (br, n > 0 ? n : 0);
  free (buf);
}

static void
check_branches_2 (char const *label, char const *pat, idx_t pat_len,
                  reg_syntax_t syn, bool utf8, bool words_or_lines,
                  ptrdiff_t exp_n,
                  char const *lit0, bool exact0,
                  char const *lit1, bool exact1)
{
  struct exp_branch exp[2] = { { lit0, exact0 }, { lit1, exact1 } };
  check_branches_n (label, pat, pat_len, syn, utf8, words_or_lines,
                    exp_n, exp_n == 2 ? exp : nullptr);
}

static void
check_must2 (char const *label, char const *pat, idx_t pat_len,
             reg_syntax_t syn, bool utf8, char const *primary,
             char const *exp_must2)
{
  char *buf = exact_dup (pat, pat_len);
  char must2[64];
  memset (must2, 'X', sizeof must2);
  idx_t got_len = prefilter_secondary_must (buf, pat_len, syn, utf8,
                                            primary, must2);
  idx_t exp_len = exp_must2 ? strlen (exp_must2) : 0;
  if (got_len != exp_len
      || (exp_len > 0 && memcmp (must2, exp_must2, exp_len) != 0))
    {
      fprintf (stderr, "FAIL %s: got len=%td, expected %s (len=%td)\n",
               label, got_len, exp_must2 ? exp_must2 : "<none>", exp_len);
      failures++;
    }
  free (buf);
}

static void
check_backref (char const *label, char const *pat, idx_t pat_len,
               reg_syntax_t syn, bool utf8,
               bool exp_enabled, idx_t exp_min_len, char const *exp_sep)
{
  char *buf = exact_dup (pat, pat_len);
  struct backref_filter bf;
  memset (&bf, 0x5a, sizeof bf);
  prefilter_backref_filter (buf, pat_len, syn, utf8, &bf);
  idx_t exp_sep_len = exp_sep ? strlen (exp_sep) : 0;
  if (bf.enabled != exp_enabled
      || (exp_enabled
          && (bf.min_len != exp_min_len
              || bf.sep_len != exp_sep_len
              || (exp_sep_len > 0
                  && memcmp (bf.sep, exp_sep, exp_sep_len) != 0))))
    {
      fprintf (stderr,
               "FAIL %s: got enabled=%d min=%td sep_len=%td, "
               "expected enabled=%d min=%td sep_len=%td\n",
               label, (int) bf.enabled, bf.min_len, bf.sep_len,
               (int) exp_enabled, exp_min_len, exp_sep_len);
      failures++;
    }
  free (buf);
}

static void
check_line_match (char const *label, struct backref_filter const *bf,
                  char const *line, bool exp)
{
  idx_t len = strlen (line);
  char *buf = exact_dup (line, len);
  bool got = backref_line_can_match (bf, buf, len);
  if (got != exp)
    {
      fprintf (stderr, "FAIL %s: got %d, expected %d on '%s'\n",
               label, (int) got, (int) exp, line);
      failures++;
    }
  free (buf);
}

static void
run_c_locale_tests (void)
{
  reg_syntax_t ere = RE_SYNTAX_EGREP;
  reg_syntax_t bre = RE_SYNTAX_GREP;
  reg_syntax_t awk = RE_SYNTAX_AWK;
  reg_syntax_t gawk = RE_SYNTAX_GNU_AWK;
  reg_syntax_t paw = RE_SYNTAX_POSIX_AWK;

  /* Phase 22: bracket '|' does not split; BRE '\|' splits unless limited.  */
  check_branches_2 ("p22-bracket-pipe-single", S ("[a|b]"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("p22-bracket-pipe-two", S ("[a|b]cd|ef.*gh"), ere, false,
                    false, 2, "cd", false, "ef", false);
  check_branches_2 ("p22-bre-vbar", S ("ab\\|cd"), bre, false, false,
                    2, "ab", true, "cd", true);
  check_branches_2 ("p22-bre-vbar-words", S ("ab\\|cd"), bre, false, true,
                    2, "ab", false, "cd", false);
  check_branches_2 ("p22-bre-limited", S ("ab\\|cd"),
                    RE_SYNTAX_POSIX_MINIMAL_BASIC, false, false,
                    -1, nullptr, false, nullptr, false);

  /* Phase 27: '{a}' vs BRE '\{1,2\}'.  */
  check_branches_2 ("p27-ere-non-interval", S ("ab{a}cd|ef.*gh"), ere, false,
                    false, 2, "ab", false, "ef", false);
  check_branches_2 ("p27-bre-brace-literal", S ("ab{a}cd\\|ef.*gh"), bre,
                    false, false, 2, "ab{a}cd", true, "ef", false);
  check_branches_2 ("p27-bre-interval", S ("ab\\{1,2\\}cd\\|ef.*gh"), bre,
                    false, false, 2, "cd", false, "ef", false);

  /* Phase 28: '[\]]' under RE_BACKSLASH_ESCAPE_IN_LISTS and '{,}' under
     RE_INTERVALS.  */
  check_branches_2 ("p28-bk-in-list-ere", S ("[\\]|x]ab|cd.*ef"), ere, false,
                    false, -1, nullptr, false, nullptr, false);
  check_branches_2 ("p28-bk-in-list-awk", S ("[\\]|x]ab|cd.*ef"), awk, false,
                    false, 2, "ab", false, "cd", false);
  check_branches_2 ("p28-empty-iv-on", S ("xb{,}cd|ef.*gh"), ere, false,
                    false, 2, "cd", false, "ef", false);
  check_branches_2 ("p28-empty-iv-off", S ("xb{,}cd|ef.*gh"),
                    ere & ~RE_INTERVALS, false, false,
                    2, "xb", false, "ef", false);

  /* Phase 28: back-reference filter bailout cases and interval bounds.  */
  check_backref ("p28-bref-alt-close", S ("(abcdef)\\1)|xy"), ere, false,
                 false, 0, nullptr);
  check_backref ("p28-bref-leading-star", S ("(*abcdef)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("p28-bref-escaped-high", S ("(\\\303\251*abc)\\1"), ere,
                 false, false, 0, nullptr);
  check_backref ("p28-bref-qmin-2559", S ("(a{2559})_\\1"), ere, false,
                 true, 2559, "_");
  check_backref ("p28-bref-qmin-2560", S ("(a{2560})_\\1"), ere, false,
                 false, 0, nullptr);

  /* Phase 31: unclosed '[[:' inside '[...]', unbalanced ')', and exact-buffer
     trailing backslash / truncated token bounds.  */
  check_branches_2 ("p31-unclosed-charclass", S ("[[:a|b]cd|ef.*gh"), ere,
                    false, false, 2, "cd", false, "ef", false);
  check_branches_2 ("p31-unmatched-rparen-lit", S ("ef.*gh|ab)cd"), ere,
                    false, false, 2, "ef", false, "ab)cd", true);
  check_branches_2 ("p31-unmatched-rparen-quant", S ("ef.*gh|ab)+cd"), ere,
                    false, false, 2, "ef", false, "ab", false);
  check_branches_2 ("p31-bre-unmatched-rparen", S ("ef.*gh\\|ab\\)cd"), bre,
                    false, false, -1, nullptr, false, nullptr, false);

  /* Regression M5: under -w/-x, top-level unmatched ')' in RE_NO_BK_PARENS
     syntaxes closes wrap_word_or_line_motif's '(', so bail out; balanced
     '()' and escaped '\)' remain accepted.  */
  check_branches_2 ("m5-ere-words-unmatched-rparen", S ("a)b|foo.*"), ere,
                    false, true, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m5-awk-words-unmatched-rparen", S ("a)b|cd"), awk,
                    false, true, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m5-gawk-words-unmatched-rparen", S ("a)b|foo.*"), gawk,
                    false, true, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m5-paw-words-unmatched-rparen", S ("a)b|foo.*"), paw,
                    false, true, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m5-ere-words-esc-rparen", S ("a\\)b|foo.*"), ere,
                    false, true, 2, "a)b", false, "foo", false);
  check_branches_2 ("m5-ere-words-balanced-paren", S ("(ab)cd|foo.*"), ere,
                    false, true, 2, "cd", false, "foo", false);

  /* Regression M2: '\n' is only an alternation separator under
     RE_NEWLINE_ALT; awk/gawk/posixawk must bail out on multi-line input.  */
  check_branches_2 ("m2-awk-nl-no-alt", S ("foo|qux\nbar"), awk,
                    false, false, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m2-gawk-nl-no-alt", S ("foo|qux\nbar"), gawk,
                    false, false, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m2-paw-nl-no-alt", S ("foo|qux\nbar"), paw,
                    false, false, -1, nullptr, false, nullptr, false);
  check_branches_2 ("m2-awk-vbar-only", S ("foo|bar.*"), awk,
                    false, false, 2, "foo", true, "bar", false);
  check_branches_2 ("m2-awk-braces-lit", S ("ab{2}cd|ef.*"), awk,
                    false, false, 2, "ab{2}cd", true, "ef", false);

  /* Regression M1: back-reference prefilter must bail out under
     RE_NO_BK_REFS (RE_SYNTAX_AWK), while staying active for gawk/posixawk.  */
  check_backref ("m1-awk-no-bk-refs", S ("(ab)\\1"), awk, false,
                 false, 0, nullptr);
  check_backref ("m1-awk-no-bk-refs-sep", S ("(a)_\\1"), awk, false,
                 false, 0, nullptr);
  check_backref ("m1-gawk-bk-refs", S ("(ab)\\1"), gawk, false,
                 true, 2, nullptr);
  check_backref ("m1-paw-bk-refs", S ("(ab)_\\1"), paw, false,
                 true, 2, "_");

  /* Syntax-bit matrix coverage: RE_LIMITED_OPS, !RE_INTERVALS,
     RE_NO_BK_BRACES, RE_BK_PLUS_QM, escaped literals, and '\n' in
     find_first_capture_group.  */
  reg_syntax_t min_bre = RE_SYNTAX_POSIX_MINIMAL_BASIC;
  reg_syntax_t min_bre_nl = min_bre | RE_NEWLINE_ALT;
  reg_syntax_t ere_lim = ere | RE_LIMITED_OPS;
  reg_syntax_t ere_noiv = ere & ~RE_INTERVALS;

  check_branches_2 ("syn-lim-bre-nl-pq", S ("ab+cd\nef?gh"), min_bre_nl,
                    false, false, 2, "ab+cd", true, "ef?gh", true);
  check_branches_2 ("syn-lim-bre-nl-skip", S ("a*bc\\+d\ne*fg\\?h"),
                    min_bre_nl, false, false, 2, "bc+d", false, "fg?h", false);
  check_branches_2 ("syn-lim-ere-nl", S ("ab+cd|x\nef?gh"), ere_lim,
                    false, false, 2, "ab+cd|x", true, "ef?gh", true);
  check_branches_2 ("syn-ere-all-esc-lits",
                    S ("a\\^b\\[c\\$d\\\\e\\(f\\)g\\|h\\?i\\{j\\}k|xyz"),
                    ere, false, false, 2, "a^b[c$d\\e(f)g|h?i{j}k", true,
                    "xyz", true);
  check_branches_2 ("syn-awk-esc-braces", S ("a\\{b\\}c|d\\?e"), awk,
                    false, false, 2, "a{b}c", true, "d?e", true);
  check_branches_2 ("syn-bre-esc-braces", S ("ab\\{cd\\}ef\\|gh\\(i\\)jk"),
                    bre, false, false, 2, "ab", false, "gh", false);
  check_branches_2 ("syn-ere-meta-pq-caret", S ("^ab|+cd?ef"), ere,
                    false, false, 2, "ab", false, "ef", false);

  check_must2 ("syn-must2-lim-bre", S ("ab.*cd+ef"), min_bre, false,
               "ab", "cd+ef");
  check_must2 ("syn-must2-lim-ere", S ("ab.*cd|ef?gh"), ere_lim, false,
               "ab", "cd|ef?gh");
  check_must2 ("syn-must2-ere-pq-rbrace", S ("ab.*c+d?ef"), ere, false,
               "ab", "ef");
  check_must2 ("syn-must2-ere-rbrace-bail", S ("ab.*cd}ef"), ere, false,
               "ab", nullptr);
  check_must2 ("syn-must2-bre-esc-rbrace-bail", S ("ab.*cd\\}ef"), bre,
               false, "ab", nullptr);
  check_must2 ("syn-must2-bre-esc-rparen-bail", S ("ab.*cd\\)ef"), bre,
               false, "ab", nullptr);

  check_backref ("syn-bref-nl-alt", S ("(ab)\\1\ncd"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-nl-no-alt", S ("(ab)\n\\1"), gawk, false,
                 true, 2, "\n");
  check_backref ("syn-bref-lim-bre-ok", S ("\\(ab\\)\\1"), min_bre, false,
                 true, 2, nullptr);
  check_backref ("syn-bref-lim-bre-vbar", S ("\\(a\\|b\\)\\1"), min_bre,
                 false, false, 0, nullptr);
  check_backref ("syn-bref-lim-bre-after", S ("\\(ab\\)\\1\\+"), min_bre,
                 false, true, 2, nullptr);
  check_backref ("syn-bref-lim-ere-vbar", S ("(a|b)\\1"), ere_lim, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-lim-ere-after", S ("(ab)\\1+"), ere_lim, false,
                 true, 2, nullptr);
  check_backref ("syn-bref-noiv-after", S ("(ab)\\1{2}"), ere_noiv, false,
                 true, 2, nullptr);
  check_backref ("syn-bref-noiv-inside", S ("(a{2}b)\\1"), ere_noiv, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-inner-alt-ere", S ("(ab|cd)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-inner-alt-bre", S ("\\(ab\\|cd\\)\\1"), bre,
                 false, false, 0, nullptr);
  check_backref ("syn-bref-two-groups-ere", S ("(ab)\\1(cd)"), ere, false,
                 true, 2, nullptr);
  check_backref ("syn-bref-two-groups-bre", S ("\\(ab\\)\\1\\(cd\\)"), bre,
                 false, true, 2, nullptr);
  check_backref ("syn-bref-esc-rejects", S ("(\\+ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-qmark", S ("(\\?ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-lbrace", S ("(\\{ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-rbrace", S ("(\\}ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-lparen", S ("(\\(ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-rparen", S ("(\\)ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-vbar", S ("(\\|ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-esc-digit", S ("(\\1ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-meta-lbrace", S ("({ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-meta-rbrace", S ("(}ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-caret", S ("(ab)^\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-dollar", S ("(ab)$\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-dot", S ("(ab).\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-lbrk", S ("(ab)[x]\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-rbrk", S ("(ab)]\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-star", S ("(ab)*\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-plus", S ("(ab)+\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-qmark", S ("(ab)?\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-lbrace", S ("(ab){\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("syn-bref-sep-meta-rbrace", S ("(ab)}\\1"), ere, false,
                 false, 0, nullptr);
  check_branches_2 ("bounds-trailing-bs", S ("ef.*gh|abc\\"), ere, false,
                    false, 2, "ef", false, "abc", false);
  check_branches_2 ("bounds-trunc-bracket", S ("ef.*gh|abc[[:"), ere, false,
                    false, 2, "ef", false, "abc", false);
  check_backref ("bounds-bref-trailing-bs", S ("(abcd)\\1\\"), ere, false,
                 true, 4, nullptr);
  check_backref ("bounds-bref-unclosed-bs", S ("(abcd\\"), ere, false,
                 false, 0, nullptr);

  /* BRE back-reference patterns and unmatched '\)' balancing guard.  */
  check_backref ("bre-bref-sep", S ("\\(abcd\\)_\\1"), bre, false,
                 true, 4, "_");
  check_backref ("bre-bref-nosep", S ("\\(ab\\)\\1"), bre, false,
                 true, 2, nullptr);
  check_backref ("bre-bref-unmatched-after", S ("\\(abcd\\)_\\1\\)\\("),
                 bre, false, false, 0, nullptr);
  check_backref ("bre-bref-unmatched-before", S ("\\)\\(\\(abcd\\)_\\1"),
                 bre, false, false, 0, nullptr);
  check_backref ("bre-bref-unmatched-wrap", S ("\\)\\(abcd\\)_\\1\\("),
                 bre, false, false, 0, nullptr);

  /* Multi-branch (>2 and >16 xpalloc), newline separators, empty/unclosed
     branches, escaped literals + quantifiers, BRE/ERE groups, bracket
     expressions, and quantifier chains.  */
  struct exp_branch exp3[3] = {
    { "alpha", true }, { "beta", false }, { "gamma", true }
  };
  check_branches_n ("multi-3", S ("alpha|beta.*x|gamma"), ere, false, false,
                    3, exp3);
  struct exp_branch exp_nl[3] = {
    { "ab", true }, { "cd", true }, { "ef", false }
  };
  check_branches_n ("multi-nl-mix", S ("ab\ncd|ef.*g"), ere, false, false,
                    3, exp_nl);
  check_branches_2 ("multi-nl-2", S ("ab\ncd"), ere, false, false,
                    2, "ab", true, "cd", true);
  check_branches_2 ("multi-nl-in-paren", S ("(ab\ncd)|ef"), ere, false,
                    false, -1, nullptr, false, nullptr, false);

  char const pat17[] =
    "aa|bb|cc|dd|ee|ff|gg|hh|ii|jj|kk|ll|mm|nn|oo|pp|qq.*";
  struct exp_branch exp17[17] = {
    { "aa", true }, { "bb", true }, { "cc", true }, { "dd", true },
    { "ee", true }, { "ff", true }, { "gg", true }, { "hh", true },
    { "ii", true }, { "jj", true }, { "kk", true }, { "ll", true },
    { "mm", true }, { "nn", true }, { "oo", true }, { "pp", true },
    { "qq", false }
  };
  check_branches_n ("multi-17-xpalloc", pat17, sizeof pat17 - 1, ere, false,
                    false, 17, exp17);

  char const pat20[] =
    "aa|bb|cc|dd|ee|ff|gg|hh|ii|jj|kk|ll|mm|nn|oo|pp|qq|rr|ss|tt.*";
  struct exp_branch exp20[20] = {
    { "aa", true }, { "bb", true }, { "cc", true }, { "dd", true },
    { "ee", true }, { "ff", true }, { "gg", true }, { "hh", true },
    { "ii", true }, { "jj", true }, { "kk", true }, { "ll", true },
    { "mm", true }, { "nn", true }, { "oo", true }, { "pp", true },
    { "qq", true }, { "rr", true }, { "ss", true }, { "tt", false }
  };
  check_branches_n ("multi-20-xpalloc", pat20, sizeof pat20 - 1, ere, false,
                    false, 20, exp20);

  check_branches_2 ("empty-pat", "", 0, ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("empty-lead-alt", S ("|ab"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("empty-trail-alt", S ("ab|"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("empty-mid-alt", S ("ab||cd"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("empty-lead-nl", S ("\nab"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("unclosed-paren", S ("(ab|cd"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("unclosed-bracket", S ("ab[cd|ef"), ere, false, false,
                    -1, nullptr, false, nullptr, false);
  check_branches_2 ("short-second-branch", S ("ab|x"), ere, false, false,
                    -1, nullptr, false, nullptr, false);

  check_branches_2 ("ere-esc-lit", S ("a\\.b|c\\+d\\*e"), ere, false, false,
                    2, "a.b", true, "c+d*e", true);
  check_branches_2 ("ere-esc-lit-quant", S ("ab\\.+cd|ef\\.{1,2}gh"), ere,
                    false, false, 2, "ab", false, "ef", false);
  check_branches_2 ("ere-esc-nonlit", S ("ab\\w+cd|ef"), ere, false, false,
                    2, "ab", false, "ef", true);
  check_branches_2 ("bre-esc-lit", S ("a\\.b\\|c\\*d"), bre, false, false,
                    2, "a.b", true, "c*d", true);
  check_branches_2 ("bre-esc-quant", S ("ab\\**cd\\|ef\\+gh"), bre, false,
                    false, 2, "ab", false, "gh", false);
  check_branches_2 ("bre-group", S ("\\(foo\\)bar\\|baz"), bre, false, false,
                    2, "bar", false, "baz", true);
  check_branches_2 ("ere-nested-grp", S ("((a|b))cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  check_branches_2 ("ere-bs-in-grp", S ("(a\\)b)cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  check_branches_2 ("brk-lead-rbrack", S ("[]a|b]cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  check_branches_2 ("brk-neg-rbrack", S ("[^]a|b]cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  check_branches_2 ("brk-collate", S ("[[.ch.]|x]cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  check_branches_2 ("brk-equiv", S ("[[=e=]|x]cd|ef"), ere, false, false,
                    2, "cd", false, "ef", true);
  /* Regression M9: [.].] and [=]=] enclose ']' inside bracket exprs.  */
  check_branches_n ("m9-brk-collate-rbrack-ere", S ("[[.].]foobar]|zzz"),
                    ere, false, false, -1, nullptr);
  check_branches_n ("m9-brk-equiv-rbrack-ere", S ("[[=]=]foobar]|zzz"),
                    ere, false, false, -1, nullptr);
  check_branches_n ("m9-brk-collate-neg", S ("[^[.].]foobar]|zzz"),
                    ere, false, false, -1, nullptr);
  check_branches_n ("m9-brk-collate-rbrack-bre", S ("[[.].]foobar]\\|zzz"),
                    bre, false, false, -1, nullptr);
  check_branches_2 ("m9-brk-collate-after-ere", S ("[[.].]]foo|bar"), ere,
                    false, false, 2, "foo", false, "bar", true);
  check_branches_2 ("m9-brk-equiv-after-posixawk", S ("[[=]=]]foo|bar"),
                    RE_SYNTAX_POSIX_AWK, false, false,
                    2, "foo", false, "bar", true);
  check_branches_2 ("quant-chain-ere", S ("a+*?bcd|e{1,2}+fgh"), ere, false,
                    false, 2, "bcd", false, "fgh", false);
  check_branches_2 ("quant-chain-bre", S ("a\\+\\?bcd\\|e\\{1,2\\}*fgh"),
                    bre, false, false, 2, "bcd", false, "fgh", false);

  /* Secondary-must extraction (ERE, BRE, 63/64B cap, brackets, escapes).  */
  check_must2 ("must2-basic", S ("ab.*cd_efg"), ere, false, "ab", "cd_efg");
  check_must2 ("must2-substr-skip", S ("ab_cd.*cd"), ere, false, "ab_cd",
               nullptr);
  check_must2 ("must2-alt-bail", S ("ab.*(cd|ef)ghij"), ere, false, "ab",
               nullptr);
  check_must2 ("must2-bre-basic", S ("ab.*cd_efg"), bre, false, "ab",
               "cd_efg");
  check_must2 ("must2-bre-brace-lit", S ("ab.*cd{a}"), bre, false, "ab",
               "cd{a}");
  check_must2 ("must2-bre-alt-bail", S ("ab.*cd\\|ef"), bre, false, "ab",
               nullptr);
  check_must2 ("must2-bre-grp-bail", S ("ab.*\\(cd\\)ef"), bre, false, "ab",
               nullptr);
  check_must2 ("must2-bre-dot-iv", S ("ab.*.\\{1,2\\}cd"), bre, false, "ab",
               "cd");
  check_must2 ("must2-bre-iv-bail", S ("ab.*\\{cd"), bre, false, "ab",
               nullptr);
  check_must2 ("must2-bre-char-iv", S ("ab.*x\\{1,2\\}cd_ef"), bre, false,
               "ab", "cd_ef");
  check_must2 ("must2-bracket-quant", S ("ab[[:alpha:]]+cd_ef"), ere, false,
               "ab", "cd_ef");
  check_must2 ("m9-must2-collate-rbrack", S ("aaa.*[[.].]foobar]"), ere, false,
               "aaa", nullptr);
  check_must2 ("m9-must2-equiv-rbrack-bre", S ("aaa.*[[=]=]foobar]"), bre,
               false, "aaa", nullptr);
  check_must2 ("m9-must2-collate-after", S ("aaa.*[[.].]]cd_ef"), ere, false,
               "aaa", "cd_ef");
  check_must2 ("must2-esc-quant", S ("ab\\w+cd_ef"), ere, false, "ab",
               "cd_ef");
  check_must2 ("must2-nl-bail", S ("ab.*cd\nef_gh"), ere, false, "ab",
               nullptr);
  check_must2 ("must2-len1-skip", S ("ab.*x.*y"), ere, false, "ab", nullptr);

  char pat63[80];
  char exp63[64];
  memset (exp63, 'z', 63);
  exp63[63] = '\0';
  memcpy (pat63, "ab.*", 4);
  memcpy (pat63 + 4, exp63, 63);
  check_must2 ("must2-cap-63", pat63, 67, ere, false, "ab", exp63);
  memset (pat63 + 4, 'z', 70);
  check_must2 ("must2-cap-70-trunc63", pat63, 74, ere, false, "ab", exp63);

  /* Back-reference filter: chained quantifiers, quantified \1, anchors,
     separator & min_len bounds, and BRE quantifiers.  */
  check_backref ("bref-chain-ere", S ("(a+?)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-chain-iv", S ("(a{2}{3})\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-chain-bre", S ("\\(a\\+\\?\\)\\1"), bre, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-star", S ("(abcd)\\1*"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-qmark", S ("(abcd)\\1?"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-plus", S ("(abcd)\\1+"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-iv", S ("(abcd)\\1{1,2}"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-bre-star", S ("\\(abcd\\)\\1*"), bre, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-bre-qmark", S ("\\(abcd\\)\\1\\?"), bre, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-bre-plus", S ("\\(abcd\\)\\1\\+"), bre, false,
                 false, 0, nullptr);
  check_backref ("bref-q1-bre-iv", S ("\\(abcd\\)\\1\\{1,2\\}"), bre, false,
                 false, 0, nullptr);
  check_backref ("bref-anchor-b", S ("(\\b[a-z]{4}\\b)_\\1"), ere, false,
                 true, 4, "_");
  check_backref ("bref-anchor-caret", S ("(^ab$)_\\1"), ere, false,
                 true, 2, "_");
  check_backref ("bref-anchor-angle", S ("(\\<ab\\>)_\\1"), ere, false,
                 true, 2, "_");
  check_backref ("bref-anchor-buf", S ("(\\`ab\\')_\\1"), ere, false,
                 true, 2, "_");
  check_backref ("bref-anchor-B", S ("(\\Bab)_\\1"), ere, false,
                 true, 2, "_");
  check_backref ("bref-min1-sep0", S ("(a)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-min1-sep1", S ("(a)_\\1"), ere, false,
                 true, 1, "_");
  check_backref ("bref-min1-sep8", S ("(a)12345678\\1"), ere, false,
                 true, 1, "12345678");
  check_backref ("bref-min1-sep9", S ("(a)123456789\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-min0-sep1", S ("(a*)_\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("bref-bre-iv", S ("\\(a\\{2,4\\}\\)_\\1"), bre, false,
                 true, 2, "_");
  check_backref ("bref-bre-plus", S ("\\(a\\+\\)::\\1"), bre, false,
                 true, 1, "::");
  check_backref ("bref-bre-qmark", S ("\\(a\\?b\\)_\\1"), bre, false,
                 true, 1, "_");
  check_backref ("bref-bre-alt", S ("\\(ab\\)\\|cd\\1"), bre, false,
                 false, 0, nullptr);
  check_backref ("m9-bref-collate-rbrack", S ("([[.].]]a)\\1"), ere, false,
                 true, 2, "");
  check_backref ("m9-bref-collate-single", S ("([[.].]ab)\\1"), ere, false,
                 false, 0, nullptr);
  check_backref ("m9-bref-equiv-rbrack", S ("([[=]=]]a)\\1"), ere, false,
                 true, 2, "");

  /* P-01 style back-reference filter and line matcher.  */
  char const p01[] = "\\b([a-z]{4,})_\\1\\b";
  check_backref ("p01-compile", p01, sizeof p01 - 1, ere, false,
                 true, 4, "_");

  char *p01_buf = exact_dup (p01, sizeof p01 - 1);
  struct backref_filter bf;
  prefilter_backref_filter (p01_buf, sizeof p01 - 1, ere, false, &bf);
  free (p01_buf);

  check_line_match ("p01-hit", &bf, "static int irq_lock_irq_lock = 1;", true);
  check_line_match ("p01-short-word", &bf, "xx abc_abc yy", false);
  check_line_match ("p01-diff-word", &bf, "xx abcd_efgh yy", false);
  check_line_match ("p01-short-line", &bf, "abcd_abc", false);

  char const nosep[] = "(abcd)\\1";
  char *nosep_buf = exact_dup (nosep, sizeof nosep - 1);
  struct backref_filter bf_nosep;
  prefilter_backref_filter (nosep_buf, sizeof nosep - 1, ere, false,
                            &bf_nosep);
  free (nosep_buf);
  check_line_match ("nosep-hit", &bf_nosep, "zzabcdabcdzz", true);
  check_line_match ("nosep-miss", &bf_nosep, "zzabcabcdezz", false);

  char const sep2[] = "(ab)::\\1";
  char *sep2_buf = exact_dup (sep2, sizeof sep2 - 1);
  struct backref_filter bf_sep2;
  prefilter_backref_filter (sep2_buf, sizeof sep2 - 1, ere, false, &bf_sep2);
  free (sep2_buf);
  check_line_match ("sep2-hit", &bf_sep2, "xxab:ab::abzz", true);
  check_line_match ("sep2-miss", &bf_sep2, "xxab:ab:cdzz", false);
  check_line_match ("sep2-multi-hit", &bf_sep2, "xxab:cd::efab::abzz", true);
  check_line_match ("sep2-multi-miss", &bf_sep2, "xxab:ab:cd::efzz", false);

  /* Exact min length, q_min > line (sep near right end), pos - line < rem
     (sep near left end, regression M6), sep_len==0 overlap, and high-bit
     byte separator.  */
  struct backref_filter bf_m2s1 = { true, 2, 1, "_" };
  check_line_match ("qmin-right-hit", &bf_m2s1, "zzzzzzab_ab", true);
  check_line_match ("qmin-right-miss", &bf_m2s1, "zzzzzzab_cd", false);
  check_line_match ("qmin-right-short", &bf_m2s1, "zzzzzzab_a", false);
  check_line_match ("m6-left-sep-hit", &bf_m2s1, "ab_abzzzzzzzz", true);
  check_line_match ("m6-left-sep-miss", &bf_m2s1, "ab_cdzzzzzzzz", false);
  check_line_match ("exact-minlen-hit", &bf_m2s1, "ab_ab", true);
  check_line_match ("exact-minlen-miss", &bf_m2s1, "ab_ac", false);

  struct backref_filter bf_m3s0 = { true, 3, 0, "" };
  check_line_match ("nosep-exact-hit", &bf_m3s0, "abcabc", true);
  check_line_match ("nosep-exact-miss", &bf_m3s0, "abcabd", false);
  check_line_match ("nosep-overlap-miss", &bf_m3s0, "abcababc", false);
  check_line_match ("nosep-aaa-hit", &bf_m3s0, "aaaaaa", true);

  struct backref_filter bf_m2s0 = { true, 2, 0, "" };
  check_line_match ("nosep-overlap-hit", &bf_m2s0, "xababaabax", true);

  struct backref_filter bf_hi = { true, 2, 1, "\376" };
  check_line_match ("hibyte-sep-hit", &bf_hi, "x\375a\376\375ay", true);
  check_line_match ("hibyte-sep-miss", &bf_hi, "x\375a\376\375by", false);
}

static void
run_utf8_tests (void)
{
  reg_syntax_t ere = RE_SYNTAX_EGREP;

  /* Plain UTF-8 literal runs across branches.  */
  check_branches_2 ("utf8-plain-runs", S ("caf\303\251|th\303\251"),
                    ere, true, false, 2, "caf\303\251", true,
                    "th\303\251", true);
  check_branches_2 ("utf8-euro-run", S ("a\342\202\254b|cd.*e"),
                    ere, true, false, 2, "a\342\202\254b", true, "cd", false);

  /* Phase 27: quantified multibyte U+20AC '*' and U+00E9 '?' add no lead
     bytes.  */
  check_branches_2 ("p27-utf8-euro-star", S ("x\342\202\254*bar|ef.*gh"),
                    ere, true, false, 2, "bar", false, "ef", false);
  check_branches_2 ("p27-utf8-eacute-qmark", S ("a\303\251?bcd|ef.*gh"),
                    ere, true, false, 2, "bcd", false, "ef", false);
  check_must2 ("p27-utf8-must2-no-lead", S ("ab.*x\303\251?z"), ere, true,
               "ab", nullptr);
  check_must2 ("p27-utf8-must2-after", S ("ab.*\342\202\254?cd_ef"), ere, true,
               "ab", "cd_ef");

  /* Phase 28 & 31: invalid UTF-8 in capture group and escaped multibyte.  */
  check_backref ("p28-utf8-invalid-bref", S ("(\200\200{2})\\1"), ere, true,
                 false, 0, nullptr);
  check_backref ("p28-utf8-valid-bref", S ("(\342\202\254{2})_\\1"), ere,
                 true, true, 6, "_");
  check_backref ("p28-nonutf8-mb-guard", S ("(abcd)_\\1"), ere, false,
                 false, 0, nullptr);
  check_branches_2 ("p31-utf8-escaped-mb-star",
                    S ("x\\\303\251*bcd|ef.*gh"),
                    ere, true, false, 2, "bcd", false, "ef", false);
  check_must2 ("p31-utf8-escaped-mb-must2",
               S ("ab.*\\\342\202\254*cd_ef"),
               ere, true, "ab", "cd_ef");
}

static void
run_regex_lex_c_tests (void)
{
  char *b1 = exact_dup (S ("\342\202\254xyz"));
  if (utf8_byte_run_len (b1, b1 + 6) != 3
      || utf8_byte_run_len (b1 + 3, b1 + 6) != 1)
    {
      fprintf (stderr, "FAIL lex-utf8-run\n");
      failures++;
    }
  free (b1);

  char *b2 = exact_dup (S ("\303\251\360\237\230\200\177\000"));
  char *b3 = exact_dup (S ("\342\202"));
  char *b4 = exact_dup (S ("\200\200a"));
  if (utf8_byte_run_len (b2, b2 + 8) != 2
      || utf8_byte_run_len (b2 + 2, b2 + 8) != 4
      || utf8_byte_run_len (b2 + 6, b2 + 8) != 1
      || utf8_byte_run_len (b2 + 7, b2 + 8) != 1
      || utf8_byte_run_len (b3, b3 + 2) != 2
      || utf8_byte_run_len (b4, b4 + 3) != 2)
    {
      fprintf (stderr, "FAIL lex-utf8-run-ext\n");
      failures++;
    }
  free (b2);
  free (b3);
  free (b4);

  struct regex_interval iv;
  char *iv1 = exact_dup (S ("{,3}tail"));
  if (!regex_parse_interval (iv1, iv1 + 8, REGEX_IV_ALLOW_EMPTY_MIN, &iv)
      || iv.min_rep != 0 || !iv.has_comma || iv.end != iv1 + 4
      || regex_parse_interval (iv1, iv1 + 8, 0, &iv)
      || regex_parse_interval (iv1, iv1 + 8, REGEX_IV_ALLOW_EMPTY_BOTH, &iv))
    {
      fprintf (stderr, "FAIL lex-iv-empty-min\n");
      failures++;
    }
  free (iv1);

  char *iv2 = exact_dup (S ("{,}"));
  if (regex_parse_interval (iv2, iv2 + 3, 0, &iv)
      || regex_parse_interval (iv2, iv2 + 3, REGEX_IV_ALLOW_EMPTY_MIN, &iv)
      || !regex_parse_interval (iv2, iv2 + 3, REGEX_IV_ALLOW_EMPTY_BOTH, &iv)
      || !regex_parse_interval (iv2, iv2 + 3,
                                REGEX_IV_ALLOW_EMPTY_MIN
                                | REGEX_IV_ALLOW_EMPTY_BOTH, &iv)
      || iv.end != iv2 + 3)
    {
      fprintf (stderr, "FAIL lex-iv-empty-both\n");
      failures++;
    }
  free (iv2);

  char *iv3 = exact_dup (S ("\\{12,34\\}z"));
  if (!regex_parse_interval (iv3, iv3 + 10, REGEX_IV_BACKSLASH, &iv)
      || iv.min_rep != 12 || !iv.has_comma || iv.end != iv3 + 9
      || regex_parse_interval (iv3, iv3 + 10, 0, &iv))
    {
      fprintf (stderr, "FAIL lex-iv-backslash\n");
      failures++;
    }
  free (iv3);

  char *iv4 = exact_dup (S ("{99999999999999999999999999}"));
  if (!regex_parse_interval (iv4, iv4 + 28, 0, &iv) || iv.min_rep != IDX_MAX)
    {
      fprintf (stderr, "FAIL lex-iv-overflow\n");
      failures++;
    }
  free (iv4);

  /* Exact IDX_MAX and IDX_MAX + 1 (triggers ckd_add overflow).  */
  char iv_max_str[64];
  int iv_max_len = snprintf (iv_max_str, sizeof iv_max_str, "{%ju}",
                             (uintmax_t) IDX_MAX);
  char *iv_max = exact_dup (iv_max_str, iv_max_len);
  if (!regex_parse_interval (iv_max, iv_max + iv_max_len, 0, &iv)
      || iv.min_rep != IDX_MAX || iv.has_comma)
    {
      fprintf (stderr, "FAIL lex-iv-idxmax\n");
      failures++;
    }
  free (iv_max);

  int iv_ov_len = snprintf (iv_max_str, sizeof iv_max_str, "{%ju}",
                            (uintmax_t) IDX_MAX + 1);
  char *iv_ov = exact_dup (iv_max_str, iv_ov_len);
  if (!regex_parse_interval (iv_ov, iv_ov + iv_ov_len, 0, &iv)
      || iv.min_rep != IDX_MAX)
    {
      fprintf (stderr, "FAIL lex-iv-ckd-add-overflow\n");
      failures++;
    }
  free (iv_ov);

  /* Valid & invalid interval syntax cases under all flag modes.  */
  char *iv_ok0 = exact_dup (S ("{0}"));
  char *iv_ok1 = exact_dup (S ("{5,}"));
  char *iv_ok2 = exact_dup (S ("{5,2}"));
  char *iv_b0 = exact_dup (S ("{}"));
  char *iv_b1 = exact_dup (S ("{a}"));
  char *iv_b2 = exact_dup (S ("{1,a}"));
  char *iv_b3 = exact_dup (S ("{1,2"));
  char *iv_b4 = exact_dup (S ("\\{1,2}"));
  char *iv_b5 = exact_dup (S ("\\{1"));
  char *iv_b6 = exact_dup (S ("\\"));
  int all_iv = REGEX_IV_ALLOW_EMPTY_MIN | REGEX_IV_ALLOW_EMPTY_BOTH;
  if (!regex_parse_interval (iv_ok0, iv_ok0 + 3, 0, &iv)
      || iv.min_rep != 0 || iv.has_comma
      || !regex_parse_interval (iv_ok1, iv_ok1 + 4, 0, &iv)
      || iv.min_rep != 5 || !iv.has_comma
      || !regex_parse_interval (iv_ok2, iv_ok2 + 5, 0, &iv)
      || iv.min_rep != 5 || !iv.has_comma
      || regex_parse_interval (iv_b0, iv_b0 + 2, all_iv, &iv)
      || regex_parse_interval (iv_b1, iv_b1 + 3, all_iv, &iv)
      || regex_parse_interval (iv_b2, iv_b2 + 5, all_iv, &iv)
      || regex_parse_interval (iv_b3, iv_b3 + 4, all_iv, &iv)
      || regex_parse_interval (iv_b4, iv_b4 + 6, REGEX_IV_BACKSLASH, &iv)
      || regex_parse_interval (iv_b5, iv_b5 + 3, REGEX_IV_BACKSLASH, &iv)
      || regex_parse_interval (iv_b6, iv_b6 + 1, REGEX_IV_BACKSLASH, &iv)
      || regex_parse_interval (iv_b6, iv_b6, 0, &iv))
    {
      fprintf (stderr, "FAIL lex-iv-matrix\n");
      failures++;
    }
  free (iv_ok0);
  free (iv_ok1);
  free (iv_ok2);
  free (iv_b0);
  free (iv_b1);
  free (iv_b2);
  free (iv_b3);
  free (iv_b4);
  free (iv_b5);
  free (iv_b6);

  /* Regression M8: REGEX_IV_ALLOW_SPACE accepts ' ' and '\t' only when set.  */
  char *ivs1 = exact_dup (S ("{ 0 , 2 }"));
  char *ivs2 = exact_dup (S ("{\t0\t,\t2\t}"));
  char *ivs3 = exact_dup (S ("{ 0 }"));
  char *ivs4 = exact_dup (S ("{ , 2 }"));
  char *ivs5 = exact_dup (S ("{ 0 , }"));
  char *ivs6 = exact_dup (S ("{0 1,2}"));
  char *ivs7 = exact_dup (S ("{ , }"));
  char *ivs8 = exact_dup (S ("{  }"));
  int sp_iv = REGEX_IV_ALLOW_EMPTY_MIN | REGEX_IV_ALLOW_SPACE;
  if (!regex_parse_interval (ivs1, ivs1 + 9, sp_iv, &iv)
      || iv.min_rep != 0 || !iv.has_comma || iv.end != ivs1 + 9
      || regex_parse_interval (ivs1, ivs1 + 9, REGEX_IV_ALLOW_EMPTY_MIN, &iv)
      || !regex_parse_interval (ivs2, ivs2 + 9, sp_iv, &iv)
      || iv.min_rep != 0 || !iv.has_comma || iv.end != ivs2 + 9
      || !regex_parse_interval (ivs3, ivs3 + 5, sp_iv, &iv)
      || iv.min_rep != 0 || iv.has_comma || iv.end != ivs3 + 5
      || !regex_parse_interval (ivs4, ivs4 + 7, sp_iv, &iv)
      || iv.min_rep != 0 || !iv.has_comma || iv.end != ivs4 + 7
      || !regex_parse_interval (ivs5, ivs5 + 7, sp_iv, &iv)
      || iv.min_rep != 0 || !iv.has_comma || iv.end != ivs5 + 7
      || regex_parse_interval (ivs6, ivs6 + 7, sp_iv, &iv)
      || regex_parse_interval (ivs7, ivs7 + 5, sp_iv, &iv)
      || regex_parse_interval (ivs8, ivs8 + 4, sp_iv, &iv))
    {
      fprintf (stderr, "FAIL lex-iv-space\n");
      failures++;
    }
  free (ivs1);
  free (ivs2);
  free (ivs3);
  free (ivs4);
  free (ivs5);
  free (ivs6);
  free (ivs7);
  free (ivs8);

  char *cc1 = exact_dup (S ("[:alpha:]]"));
  char *cc2 = exact_dup (S ("[:unclosed]"));
  char *cc3 = exact_dup (S ("[.ch.]]"));
  char *cc4 = exact_dup (S ("[=e=]]"));
  char *cc5 = exact_dup (S ("[::]"));
  char *cc6 = exact_dup (S ("[:]"));
  char *cc7 = exact_dup (S ("[.a"));
  char *cc8 = exact_dup (S ("[a]"));
  char *cc9 = exact_dup (S ("[.] .]"));
  char *cc10 = exact_dup (S ("[.].]]"));
  char *cc11 = exact_dup (S ("[=]=]]"));
  char *cc12 = exact_dup (S ("[:a]b:]"));
  char *cc13 = exact_dup (S ("[...]]"));
  if (regex_bracket_class_end (cc1, cc1 + 10, true) != cc1 + 9
      || regex_bracket_class_end (cc1, cc1 + 10, false) != cc1 + 9
      || regex_bracket_class_end (cc2, cc2 + 11, true) != nullptr
      || regex_bracket_class_end (cc2, cc2 + 11, false) != nullptr
      || regex_bracket_class_end (cc1, cc1 + 1, true) != nullptr
      || regex_bracket_class_end (cc3, cc3 + 7, true) != cc3 + 6
      || regex_bracket_class_end (cc3, cc3 + 7, false) != nullptr
      || regex_bracket_class_end (cc4, cc4 + 6, true) != cc4 + 5
      || regex_bracket_class_end (cc4, cc4 + 6, false) != nullptr
      || regex_bracket_class_end (cc5, cc5 + 4, true) != cc5 + 4
      || regex_bracket_class_end (cc6, cc6 + 3, true) != nullptr
      || regex_bracket_class_end (cc7, cc7 + 3, true) != nullptr
      || regex_bracket_class_end (cc8, cc8 + 3, true) != nullptr
      || regex_bracket_class_end (cc9, cc9 + 6, true) != cc9 + 6
      || regex_bracket_class_end (cc10, cc10 + 6, true) != cc10 + 5
      || regex_bracket_class_end (cc10, cc10 + 6, false) != nullptr
      || regex_bracket_class_end (cc11, cc11 + 6, true) != cc11 + 5
      || regex_bracket_class_end (cc11, cc11 + 6, false) != nullptr
      || regex_bracket_class_end (cc12, cc12 + 7, true) != nullptr
      || regex_bracket_class_end (cc12, cc12 + 7, false) != nullptr
      || regex_bracket_class_end (cc13, cc13 + 6, true) != cc13 + 5)
    {
      fprintf (stderr, "FAIL lex-bracket-class\n");
      failures++;
    }
  free (cc1);
  free (cc2);
  free (cc3);
  free (cc4);
  free (cc5);
  free (cc6);
  free (cc7);
  free (cc8);
  free (cc9);
  free (cc10);
  free (cc11);
  free (cc12);
  free (cc13);
}

static void
run_regex_lex_utf8_tests (void)
{
  char *u1 = exact_dup (S ("\342\202\254"));
  char *u2 = exact_dup (S ("\200"));
  char *u3 = exact_dup (S ("\342\202"));
  char *u4 = exact_dup (S ("\000"));
  char *u5 = exact_dup (S ("\303\251"));
  char *u6 = exact_dup (S ("\360\237\230\200"));
  char *u7 = exact_dup (S ("\300\257"));
  char *u8 = exact_dup (S ("\355\240\200"));
  char *u9 = exact_dup (S ("\364\220\200\200"));
  if (utf8_char_len (u1, u1 + 3) != 3
      || utf8_char_len (u2, u2 + 1) != (size_t) -1
      || utf8_char_len (u3, u3 + 2) != (size_t) -2
      || utf8_char_len (u4, u4 + 1) != 0
      || utf8_char_len (u5, u5 + 2) != 2
      || utf8_char_len (u6, u6 + 4) != 4
      || utf8_char_len (u7, u7 + 2) != (size_t) -1
      || utf8_char_len (u8, u8 + 3) != (size_t) -1
      || utf8_char_len (u9, u9 + 4) != (size_t) -1)
    {
      fprintf (stderr, "FAIL lex-utf8-char-len\n");
      failures++;
    }
  free (u1);
  free (u2);
  free (u3);
  free (u4);
  free (u5);
  free (u6);
  free (u7);
  free (u8);
  free (u9);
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
      run_utf8_tests ();
      run_regex_lex_utf8_tests ();
    }
  else
    {
      setlocale (LC_ALL, "C");
      run_c_locale_tests ();
      run_regex_lex_c_tests ();
    }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
