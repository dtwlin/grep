/* Unit tests for src/pcresearch.c.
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
#include "pcresearch.c"

#include <stdarg.h>
#include <stdio.h>

#define S(lit) (lit), (idx_t) (sizeof (lit) - 1)

/* Minimal grep.c globals and stubs needed by pcresearch & searchutils.  */
bool match_icase;
bool match_words;
bool match_lines;
char eolbyte = '\n';
struct localeinfo localeinfo;

char const * _GL_ATTRIBUTE_CONST
input_filename (void)
{
  return "pcresearch-unit-input";
}

static bool capture_fatal;
static char captured_fatal[256];

void
grep_fatal_error (char const *fmt, ...)
{
  va_list ap;
  va_start (ap, fmt);
  if (capture_fatal)
    {
      vsnprintf (captured_fatal, sizeof captured_fatal, fmt, ap);
      va_end (ap);
      return;
    }
  vfprintf (stderr, fmt, ap);
  fputc ('\n', stderr);
  va_end (ap);
  exit (EXIT_TROUBLE);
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

/* Allocate a pattern buffer with a trailing '\n' as Pcompile expects.  */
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

static void
check_escape (char const *label, char const *src, idx_t len,
              bool in_cc, idx_t exp_next)
{
  char *buf = exact_dup (src, len);
  idx_t got = skip_pcre_escape (buf, 0, len, in_cc);
  if (got != exp_next)
    {
      fprintf (stderr, "FAIL %s: got %td, expected %td\n",
               label, got, exp_next);
      failures++;
    }
  free (buf);
}

static void
check_must (char const *label, char const *pat, idx_t len,
            char const *exp)
{
  char *buf = exact_dup (pat, len);
  idx_t got_len = -1;
  char *got = find_must_literal (buf, len, &got_len);
  if (!exp)
    {
      if (got != nullptr)
        {
          fprintf (stderr, "FAIL %s: got '%.*s', expected nullptr\n",
                   label, (int) got_len, got);
          failures++;
        }
    }
  else
    {
      idx_t exp_len = strlen (exp);
      if (!got || got_len != exp_len
          || memcmp (got, exp, (size_t) exp_len) != 0)
        {
          fprintf (stderr, "FAIL %s: got '%s' (%td), expected '%s' (%td)\n",
                   label, got ? got : "<null>", got_len, exp, exp_len);
          failures++;
        }
    }
  free (got);
  free (buf);
}

static void
test_skip_pcre_escape_all_branches (void)
{
  /* \xHH, \xH, \xZ, \x{...}, unclosed \x{, EOF \x.  */
  check_escape ("esc-x-2hex", S ("\\x41Z"), false, 4);
  check_escape ("esc-x-1hex", S ("\\x4Z"), false, 3);
  check_escape ("esc-x-0hex", S ("\\xZZ"), false, 2);
  check_escape ("esc-x-brace", S ("\\x{1F600}a"), false, 9);
  check_escape ("esc-x-unclosed", S ("\\x{1F6"), false, 6);
  check_escape ("esc-x-eof", S ("\\x"), false, 2);

  /* \o{...}, unclosed \o{, non-brace \o.  */
  check_escape ("esc-o-brace", S ("\\o{101}a"), false, 7);
  check_escape ("esc-o-unclosed", S ("\\o{101"), false, 6);
  check_escape ("esc-o-plain", S ("\\o12"), false, 2);

  /* \0 and \1..\9 multi-digit and single-digit.  */
  check_escape ("esc-0-multi", S ("\\0123x"), false, 5);
  check_escape ("esc-1-single", S ("\\1x"), false, 2);
  check_escape ("esc-9-multi", S ("\\90x"), false, 3);

  /* \p, \P, \N with and without braces, unclosed, and at EOF.  */
  check_escape ("esc-p-short", S ("\\pLx"), false, 3);
  check_escape ("esc-P-short", S ("\\PLx"), false, 3);
  check_escape ("esc-p-brace", S ("\\p{Latin}x"), false, 9);
  check_escape ("esc-P-brace", S ("\\P{Nd}x"), false, 6);
  check_escape ("esc-p-unclosed", S ("\\p{Lat"), false, 6);
  check_escape ("esc-N-brace", S ("\\N{U+0041}x"), false, 10);
  check_escape ("esc-N-unclosed", S ("\\N{U+00"), false, 7);
  check_escape ("esc-N-plain", S ("\\Nx"), false, 2);
  check_escape ("esc-p-eof", S ("\\p"), false, 2);

  /* \g and \k outside character classes.  */
  check_escape ("esc-g-brace", S ("\\g{1}x"), false, 5);
  check_escape ("esc-g-brace-uncl", S ("\\g{1"), false, 4);
  check_escape ("esc-g-angle", S ("\\g<ab>x"), false, 6);
  check_escape ("esc-g-angle-uncl", S ("\\g<ab"), false, 5);
  check_escape ("esc-g-quote", S ("\\g'ab'x"), false, 6);
  check_escape ("esc-g-quote-uncl", S ("\\g'ab"), false, 5);
  check_escape ("esc-g-minus", S ("\\g-12x"), false, 5);
  check_escape ("esc-g-plus", S ("\\g+3x"), false, 4);
  check_escape ("esc-g-num", S ("\\g12x"), false, 4);
  check_escape ("esc-g-eof", S ("\\g"), false, 2);
  check_escape ("esc-k-brace", S ("\\k{nm}x"), false, 6);
  check_escape ("esc-k-brace-uncl", S ("\\k{nm"), false, 5);
  check_escape ("esc-k-angle", S ("\\k<nm>x"), false, 6);
  check_escape ("esc-k-quote", S ("\\k'nm'x"), false, 6);
  check_escape ("esc-k-plain", S ("\\k1x"), false, 2);
  check_escape ("esc-k-eof", S ("\\k"), false, 2);

  /* \g and \k inside character classes must consume only 2 bytes.  */
  check_escape ("esc-cc-g-brace", S ("\\g{a}"), true, 2);
  check_escape ("esc-cc-g-angle", S ("\\g<a>"), true, 2);
  check_escape ("esc-cc-g-quote", S ("\\g'a'"), true, 2);
  check_escape ("esc-cc-g-minus", S ("\\g-1"), true, 2);
  check_escape ("esc-cc-k-brace", S ("\\k{a}"), true, 2);
  check_escape ("esc-cc-k-angle", S ("\\k<a>"), true, 2);
  check_escape ("esc-cc-k-quote", S ("\\k'a'"), true, 2);

  /* Plain character-type escape.  */
  check_escape ("esc-d", S ("\\dx"), false, 2);
}

static void
test_group_header_class_and_must_literal (void)
{
  /* All pcre_group_header variants.  */
  struct
  {
    char const *label;
    char const *pat;
    idx_t len;
    bool ok;
    idx_t hdr;
    bool neg;
  } const gh_cases[] = {
    { "gh-plain", "(a)", 3, true, 1, false },
    { "gh-noncap", "(?:a)", 5, true, 3, false },
    { "gh-pos-la", "(?=a)", 5, true, 3, false },
    { "gh-atomic", "(?>a)", 5, true, 3, false },
    { "gh-neg-la", "(?!a)", 5, true, 3, true },
    { "gh-pos-lb", "(?<=a)", 6, true, 4, false },
    { "gh-neg-lb", "(?<!a)", 6, true, 4, true },
    { "gh-verb", "(*ACCEPT)", 9, false, 0, false },
    { "gh-inline-i", "(?i)", 4, false, 0, false },
    { "gh-named", "(?P<n>a)", 8, false, 0, false },
    { "gh-trunc-q", "(?", 2, false, 0, false },
    { "gh-trunc-lt", "(?<", 3, false, 0, false },
  };
  for (size_t i = 0; i < sizeof gh_cases / sizeof gh_cases[0]; i++)
    {
      char *buf = exact_dup (gh_cases[i].pat, gh_cases[i].len);
      idx_t hdr = 0;
      bool neg = false;
      bool ok = pcre_group_header (buf, 0, gh_cases[i].len, &hdr, &neg);
      check_cond (gh_cases[i].label,
                  ok == gh_cases[i].ok
                  && (!ok || (hdr == gh_cases[i].hdr
                              && neg == gh_cases[i].neg)));
      free (buf);
    }

  /* skip_pcre_char_class edge cases.  */
  char *cc = exact_dup (S ("[^]a[:alpha:]\\]]tail"));
  check_cond ("cc-complex", skip_pcre_char_class (cc, 0, 20) == 16);
  free (cc);
  cc = exact_dup (S ("[[:unclosed"));
  check_cond ("cc-unclosed", skip_pcre_char_class (cc, 0, 11) == 11);
  free (cc);

  /* scan_pcre_group: nested depth==2 alt must NOT poison outer group,
     while depth==1 alt skips the group.  */
  char *g1 = exact_dup (S ("((a|b)xyz)"));
  idx_t next_p = 0;
  check_cond ("sg-nested-alt",
              scan_pcre_group (g1, 0, 10, &next_p) && next_p == 1);
  free (g1);

  char *g2 = exact_dup (S ("(abc|def)xyz"));
  check_cond ("sg-top-alt",
              scan_pcre_group (g2, 0, 12, &next_p) && next_p == 9);
  free (g2);

  char *g3 = exact_dup (S ("([)|]\\)|abc)xyz"));
  check_cond ("sg-cc-esc-in-grp",
              scan_pcre_group (g3, 0, 15, &next_p) && next_p == 12);
  free (g3);

  char *g4 = exact_dup (S ("((?i)abc)"));
  check_cond ("sg-inner-unsupported",
              !scan_pcre_group (g4, 0, 9, &next_p));
  free (g4);

  /* All 18 is_escaped_lit_char characters.  */
  check_must ("must-all-18-esc",
              S ("\\(\\)\\[\\]\\{\\}\\.\\*\\+\\?\\^\\$\\\\\\/\\|\\-\\:\\="),
              "()[]{}.*+?^$\\/|-:=");

  /* Group, quantifier, escape, and bailout coverage in find_must_literal.  */
  check_must ("must-short", S ("a"), nullptr);
  check_must ("must-Q-bail", S ("\\Qabcdef\\E"), nullptr);
  check_must ("must-E-bail", S ("abc\\Edef"), nullptr);
  check_must ("must-c-bail", S ("\\cAabcdef"), nullptr);
  check_must ("must-top-alt", S ("abc|def"), nullptr);
  check_must ("must-inline-flag", S ("(?i)abcdef"), nullptr);
  check_must ("must-verb-bail", S ("foo(*ACCEPT)barbaz"), nullptr);
  check_must ("must-named-bail", S ("(?P<x>foo)barbaz"), nullptr);
  check_must ("must-nested-d2-alt", S ("((a|b)xyz_lit)"), "xyz_lit");
  check_must ("must-plus-run", S ("ab+longer_run"), "longer_run");
  check_must ("must-plus-kept", S ("abc+xy"), "abc");
  check_must ("must-qmark-stop", S ("abc?defg"), "defg");
  check_must ("must-star-stop", S ("ab\\.*cdef"), "cdef");
  check_must ("must-brace-quant", S ("ab{1,3}cdef"), "cdef");
  check_must ("must-brace-empty-min", S ("ab{,2}cdef"), "cdef");
  check_must ("must-brace-nonquant", S ("ab{notq}cd"), "notq");
  /* Regression M8: PCRE2 allows ASCII space and tab inside {min,max}.  */
  check_must ("m8-space-both", S ("ab{ 0, 2 }cd"), "cd");
  check_must ("m8-space-after-comma", S ("ab{0, 2}cd"), "cd");
  check_must ("m8-space-exact", S ("ab{ 0}cd"), "cd");
  check_must ("m8-tab-range", S ("ab{\t0,2}cd"), "cd");
  check_must ("m8-space-empty-min", S ("ab{ , 2 }cd"), "cd");
  check_must ("m8-space-empty-max", S ("ab{0 , }cd"), "cd");
  check_must ("m8-space-lazy", S ("ab{ 0, 2 }?cd"), "cd");
  check_must ("m8-space-possessive", S ("ab{ 0, 2 }+cd"), "cd");
  check_must ("m8-space-group", S ("(?:foo){\t0,1}bar"), "bar");
  check_must ("m8-space-lookahead", S ("(?=foobar){0, 1}baz"), "baz");
  check_must ("m8-space-esc-lit", S ("a\\.{ 0, 1 }cd"), "cd");
  check_must ("m8-nonquant-space-digit", S ("abcd{0 1,2}e"), "abcd");
  check_must ("m8-nonquant-empty-both", S ("ab{ , }cd"), "ab");
  check_must ("m8-nonquant-blank", S ("ab{  }cd"), "ab");
  /* Regression M9 caveat: PCRE2 supports only [:...:], not [....]/[=...=],
     and closes [...] at ']' before a malformed [:a]...:]/[.].]/[=]=].  */
  check_must ("m9-pcre-collate-closes", S ("[a[.].]foo|bar]xyz"), nullptr);
  check_must ("m9-pcre-equiv-closes", S ("[a[=]=]foo|bar]xyz"), nullptr);
  check_must ("m9-pcre-bad-posix-closes", S ("[a[:a]foo|bar:]xyz"), nullptr);
  check_must ("m9-pcre-neg-posix-class", S ("[a[:^alpha:]]xyz"), "xyz");
  check_must ("must-neg-la-skip", S ("(?!ignore_me)keep_me"), "keep_me");
  check_must ("must-neg-lb-skip", S ("(?<!ignore_me)keep_me"), "keep_me");
  check_must ("must-pos-lb-enter", S ("(?<=prefix_tok)x"), "prefix_tok");
  check_must ("must-atomic-enter", S ("(?>atomic_tok)x"), "atomic_tok");
  check_must ("must-opt-grp-skip", S ("(skip_me)?real_tok"), "real_tok");
  check_must ("must-only-1char", S ("a.b.c"), nullptr);
  check_must ("must-longest-wins", S ("ab.*longest_literal.*cd"),
              "longest_literal");
}

static void
test_pclone_pexecute_and_jit_limits (bool is_utf8)
{
  match_icase = false;
  match_words = false;
  match_lines = false;
  eolbyte = '\n';

  /* 1. Pcompile + Pclone lifecycle and must_kwset hit/miss + start_ptr.  */
  char *pat = make_pat (S ("(?<=key=)val_[0-9]+"));
  struct pcre_comp *pc = Pcompile (pat, 19, 0, false);
  check_cond ("pcomp-must-kwset",
              pc->must_kwset != nullptr && !pc->is_clone);

  struct pcre_comp *cl = Pclone (pc);
  check_cond ("pclone-shared",
              cl != nullptr && cl->is_clone
              && cl->cre == pc->cre && cl->must_kwset == pc->must_kwset
              && cl->mcontext != nullptr && cl->jit_stack != nullptr);

  /* Multi-line buffer: line 1 no must-lit, line 2 false-pos must-lit,
     line 3 true match.  */
  char *raw = nullptr;
  char const hay[] = "no_lit\nkey=val_abc\nxx key=val_123 and key=val_9\n";
  idx_t hlen = sizeof (hay) - 1;
  char *sbuf = make_search_buf (hay, hlen, '\n', &raw);
  idx_t msz = 0;

  ptrdiff_t off = Pexecute (cl, sbuf, hlen, &msz, nullptr);
  check_cond ("pexec-clone-line", off == 19 && msz == hlen - 19);

  /* start_ptr (-o) bypasses must_kwset and steps across two matches.  */
  off = Pexecute (cl, sbuf, hlen, &msz, sbuf);
  check_cond ("pexec-clone-o1",
              off == 26 && msz == 7
              && memcmp (sbuf + off, "val_123", 7) == 0);
  off = Pexecute (cl, sbuf, hlen, &msz, sbuf + off + msz);
  check_cond ("pexec-clone-o2",
              off == 42 && msz == 5 && memcmp (sbuf + off, "val_9", 5) == 0);

  /* Free clone FIRST; parent must keep working cleanly under ASan.  */
  Pfree (cl);
  off = Pexecute (pc, sbuf, hlen, &msz, nullptr);
  check_cond ("pexec-parent-after-clone-free",
              off == 19 && msz == hlen - 19);
  free (raw);

  /* Fast must_kwset miss returns -1.  */
  sbuf = make_search_buf (S ("line1\nline2\n"), '\n', &raw);
  off = Pexecute (pc, sbuf, 12, &msz, nullptr);
  check_cond ("pexec-must-miss", off == -1);
  free (raw);
  Pfree (pc);
  Pfree (nullptr);
  free (pat);

  /* 2. -w, -x, -i, and -z (eolbyte = '\0').  */
  match_icase = true;
  pat = make_pat (S ("hello_world"));
  pc = Pcompile (pat, 11, 0, false);
  check_cond ("pcomp-icase-kwset",
              is_utf8 ? (pc->must_kwset == nullptr)
                      : (pc->must_kwset != nullptr));
  sbuf = make_search_buf (S ("HELLO_WORLD\n"), '\n', &raw);
  off = Pexecute (pc, sbuf, 12, &msz, nullptr);
  check_cond ("pexec-icase", off == 0 && msz == 12);
  free (raw);
  Pfree (pc);
  match_icase = false;

  match_words = true;
  pc = Pcompile (pat, 11, 0, false);
  sbuf = make_search_buf (S ("xhello_world\nhello_world!\n"), '\n', &raw);
  off = Pexecute (pc, sbuf, 26, &msz, nullptr);
  check_cond ("pexec-words", off == 13 && msz == 13);
  free (raw);
  Pfree (pc);
  match_words = false;

  match_lines = true;
  eolbyte = '\0';
  pc = Pcompile (pat, 11, 0, false);
  char zdata[24];
  memcpy (zdata, "hello_worldX", 12);
  zdata[12] = '\0';
  memcpy (zdata + 13, "hello_world", 11);
  sbuf = make_search_buf (zdata, 24, '\0', &raw);
  off = Pexecute (pc, sbuf, 24, &msz, nullptr);
  check_cond ("pexec-lines-z", off == 13 && msz == 12);
  free (raw);
  Pfree (pc);
  free (pat);
  match_lines = false;
  eolbyte = '\n';

  /* 3. jit_exec PCRE2_ERROR_DEPTHLIMIT doubling (interpreter with tiny
     initial depth limit = 2).  */
  pat = make_pat (S ("(*NO_JIT)^((((((a))))))$"));
  pc = Pcompile (pat, 24, 0, false);
  if (!pc->mcontext)
    pc->mcontext = pcre2_match_context_create (pc->gcontext);
  pcre2_set_depth_limit (pc->mcontext, 2);
  int rc = jit_exec (pc, "a", 1, 0, 0);
  check_cond ("jit-depthlimit-double", rc >= 1);
  Pfree (pc);
  free (pat);

  /* 4. jit_exec PCRE2_ERROR_JIT_STACKLIMIT growth on deep recursion.  */
  pat = make_pat (S ("^(a(?1)?)$"));
  pc = Pcompile (pat, 10, 0, false);
  char *deep = ximalloc (2001);
  memset (deep, 'a', 2000);
  deep[2000] = '\0';
  rc = jit_exec (pc, deep, 2000, 0, 0);
  check_cond ("jit-stacklimit-grow", rc >= 1);
  free (deep);
  Pfree (pc);
  free (pat);
}

static void
test_pcre_match_line_utf8 (void)
{
  match_icase = false;
  match_words = false;
  match_lines = false;
  eolbyte = '\n';

  /* Invalid UTF-8 byte (sbclen == -1) skips past bad byte and clears bol.  */
  char *pat = make_pat (S ("^abc"));
  struct pcre_comp *pc = Pcompile (pat, 4, 0, false);
  PCRE2_SIZE *sub = pcre2_get_ovector_pointer (pc->data);

  char *raw = nullptr;
  char const bad_bol[] = "\377abc\n";
  char *sbuf = make_search_buf (bad_bol, 5, '\n', &raw);
  char const *p = sbuf;
  char const *subj = sbuf;
  bool bol = true;
  int e = pcre_match_line (pc, sub, sbuf + 4, &p, &subj, &bol);
  check_cond ("pml-bad-clears-bol",
              e == PCRE2_ERROR_NOMATCH && !bol && p == sbuf + 1
              && subj == sbuf + 1);
  free (raw);
  Pfree (pc);
  free (pat);

  /* Unanchored pattern still matches after skipped invalid byte.  */
  pat = make_pat (S ("abc"));
  pc = Pcompile (pat, 3, 0, false);
  sub = pcre2_get_ovector_pointer (pc->data);
  sbuf = make_search_buf (bad_bol, 5, '\n', &raw);
  p = subj = sbuf;
  bol = true;
  e = pcre_match_line (pc, sub, sbuf + 4, &p, &subj, &bol);
  check_cond ("pml-bad-then-match",
              e >= 1 && !bol && subj == sbuf + 1
              && sub[0] == 0 && sub[1] == 3);
  free (raw);
  Pfree (pc);
  free (pat);

  /* p == line_end empty_match[bol]: ^$ matches empty line (bol=true)
     but NOT "\xff\n" (bol cleared to false).  */
  pat = make_pat (S ("^$"));
  pc = Pcompile (pat, 2, 0, false);
  sub = pcre2_get_ovector_pointer (pc->data);

  sbuf = make_search_buf (S ("\n"), '\n', &raw);
  p = subj = sbuf;
  bol = true;
  e = pcre_match_line (pc, sub, sbuf, &p, &subj, &bol);
  check_cond ("pml-empty-bol-true", e >= 1 && sub[0] == 0 && sub[1] == 0);
  free (raw);

  sbuf = make_search_buf (S ("\377\n"), '\n', &raw);
  p = subj = sbuf;
  bol = true;
  e = pcre_match_line (pc, sub, sbuf + 1, &p, &subj, &bol);
  check_cond ("pml-empty-bol-false", e == PCRE2_ERROR_NOMATCH && !bol);
  free (raw);
  Pfree (pc);
  free (pat);

  /* Empty pattern matches at p == line_end even with bol == false.  */
  pat = make_pat (S (""));
  pc = Pcompile (pat, 0, 0, false);
  sub = pcre2_get_ovector_pointer (pc->data);
  sbuf = make_search_buf (S ("\377\n"), '\n', &raw);
  p = subj = sbuf;
  bol = true;
  e = pcre_match_line (pc, sub, sbuf + 1, &p, &subj, &bol);
  check_cond ("pml-empty-pat-bol-false", e >= 1 && !bol && p == sbuf + 1);
  free (raw);
  Pfree (pc);
  free (pat);
}

static void *
ascii_clone_worker (void *arg)
{
  struct pcre_comp *clone = Pclone (arg);
  char const line[] = "static struct task_struct *curr;\n";
  char *raw = nullptr;
  char *sbuf = make_search_buf (S (line), '\n', &raw);
  for (int i = 0; i < 64; i++)
    {
      idx_t msize = 0;
      ptrdiff_t off = Pexecute (clone, sbuf, (idx_t) sizeof line - 1,
                                &msize, nullptr);
      if (off != 0 || msize != (idx_t) sizeof line - 1)
        {
          free (raw);
          Pfree (clone);
          return (void *) 1;
        }
    }
  free (raw);
  Pfree (clone);
  return nullptr;
}

static void
test_ascii_secondary_matcher (void)
{
  static struct { char const *pat; bool ok; } const safe_cases[] = {
    { "foo", true },
    { "(?:a|b)", true },
    { "(?<=\\bstruct\\s)\\w+(?=\\s*\\*)", true },
    { "(?<!x)(?!y)z", true },
    { "\\1", true },
    { "\\1a", true },
    { "[[:alpha:]]+", false },
    { "[[:lower:]]", false },
    { "[[:upper:]]", false },
    { "[[:punct:]]", false },
    { "[[.a.]]", false },
    { "[[=a=]]", false },
    { "a[", true },
    { "a[b]", true },
    { "a(b)", true },
    { "\xc3\xa9", false },
    { "\\\xc3\xa9", false },
    { "\\", false },
    { "\\p{L}", false },
    { "\\P{N}", false },
    { "\\X", false },
    { "\\N{A}", false },
    { "\\x80", false },
    { "\\o{200}", false },
    { "\\C", false },
    { "\\R", false },
    { "\\Qa\\E", false },
    { "\\cA", false },
    { "\\g1", false },
    { "\\k<a>", false },
    { "\\0", false },
    { "\\200", false },
    { "(*UTF)a", false },
    { "(?i)a", false },
    { "(?-i)a", false },
    { "(?P<a>x)", false },
    { "(?", false },
    { "(?<", false },
    { "(?<x)", false },
  };
  for (size_t i = 0; i < sizeof safe_cases / sizeof safe_cases[0]; i++)
    {
      bool got = pcre_pattern_ascii_safe (safe_cases[i].pat,
                                          (idx_t) strlen (safe_cases[i].pat));
      check_cond (safe_cases[i].pat, got == safe_cases[i].ok);
    }

  /* is_all_ascii across AVX2, SWAR, and scalar tail lengths.  */
  for (idx_t len = 0; len <= 97; len++)
    {
      char *buf = malloc (len ? (size_t) len : 1);
      if (!buf)
        abort ();
      memset (buf, 'a', (size_t) len);
      check_cond ("is_all_ascii-clean", is_all_ascii (buf, len));
      for (idx_t pos = 0; pos < len; pos++)
        {
          buf[pos] = (char) 0x80;
          check_cond ("is_all_ascii-hi", !is_all_ascii (buf, len));
          buf[pos] = 'a';
        }
      free (buf);
    }

  /* Lazy compilation, ASCII hit, non-ASCII fallback, and start_ptr.  */
  {
    char const pstr[] = "(?<=\\bstruct\\s)\\w+(?=\\s*\\*\\s*\\w+;)";
    char *pat = make_pat (pstr, (idx_t) strlen (pstr));
    struct pcre_comp *pc = Pcompile (pat, (idx_t) strlen (pstr), 0, false);
    check_cond ("ascii-cache-present", pc->ascii != nullptr);
    check_cond ("ascii-cache-lazy",
                atomic_load (&pc->ascii->state) == 0);

    pthread_t th[4];
    for (int i = 0; i < 4; i++)
      check_cond ("ascii-clone-create",
                  pthread_create (&th[i], nullptr,
                                  ascii_clone_worker, pc) == 0);
    for (int i = 0; i < 4; i++)
      {
        void *res = (void *) 1;
        pthread_join (th[i], &res);
        check_cond ("ascii-clone-ok", res == nullptr);
      }
    check_cond ("ascii-cache-ready",
                atomic_load (&pc->ascii->state) == 1);

    /* Non-ASCII prefix on the same line with start_ptr falls back cleanly.  */
    char const mix[] = "caf\xc3\xa9 struct foo *bar;\n";
    char *raw = nullptr;
    char *sbuf = make_search_buf (mix, (idx_t) strlen (mix), '\n', &raw);
    idx_t msize = 0;
    ptrdiff_t off = Pexecute (pc, sbuf, (idx_t) strlen (mix), &msize,
                              sbuf + 6);
    check_cond ("ascii-mix-startptr", off == 13 && msize == 3);
    free (raw);

    /* Pure ASCII start_ptr hit + miss via cre_ascii.  */
    char const asc[] = "x struct foo *bar;\n";
    sbuf = make_search_buf (asc, (idx_t) strlen (asc), '\n', &raw);
    off = Pexecute (pc, sbuf, (idx_t) strlen (asc), &msize, sbuf + 2);
    check_cond ("ascii-pure-startptr-hit", off == 9 && msize == 3);
    check_cond ("ascii-data-created", pc->data_ascii != nullptr);
    off = Pexecute (pc, sbuf, (idx_t) strlen (asc), &msize, sbuf + 12);
    check_cond ("ascii-pure-startptr-miss", off == -1);
    free (raw);
    Pfree (pc);
    free (pat);
  }

  /* Case-insensitive ASCII + Unicode Kelvin sign (U+212A) & long s (U+017F). */
  match_icase = true;
  {
    char *pat = make_pat (S ("k"));
    struct pcre_comp *pc = Pcompile (pat, 1, 0, false);
    check_cond ("ascii-icase-cache", pc->ascii != nullptr);
    char const *lines[] = { "aKb\n", ("a\xe2\x84\xaa" "b\n"), "axb\n" };
    bool exp[] = { true, true, false };
    for (int i = 0; i < 3; i++)
      {
        char *raw = nullptr;
        char *sbuf = make_search_buf (lines[i], (idx_t) strlen (lines[i]),
                                      '\n', &raw);
        idx_t msize = 0;
        ptrdiff_t off = Pexecute (pc, sbuf, (idx_t) strlen (lines[i]),
                                  &msize, nullptr);
        check_cond ("ascii-icase-k", (off >= 0) == exp[i]);
        free (raw);
      }
    Pfree (pc);
    free (pat);
  }
  {
    char *pat = make_pat (S ("\\p{L}+"));
    struct pcre_comp *pc = Pcompile (pat, 6, 0, false);
    check_cond ("ascii-unsafe-null", pc->ascii == nullptr);
    Pfree (pc);
    free (pat);
  }
  {
    static struct
    {
      char const *pat;
      char const *line;
      bool want;
    } const ucp_cases[] = {
      { "[[:lower:]]", "A\n", false },
      { "[[:lower:]]", "a\n", true },
      { "[[:upper:]]", "a\n", false },
      { "[[:upper:]]", "A\n", true },
      { "[[:^lower:]]", "A\n", true },
      { "[^[:lower:]]", "A\n", true },
      { "[[:lower:]0-9]", "A\n", false },
      { "[[:punct:]]", "$\n", true },
    };
    for (size_t i = 0; i < sizeof ucp_cases / sizeof ucp_cases[0]; i++)
      {
        idx_t plen = (idx_t) strlen (ucp_cases[i].pat);
        char *pat = make_pat (ucp_cases[i].pat, plen);
        struct pcre_comp *pc = Pcompile (pat, plen, 0, false);
        check_cond ("ascii-posix-null", pc->ascii == nullptr);
        char *raw = nullptr;
        idx_t llen = (idx_t) strlen (ucp_cases[i].line);
        char *sbuf = make_search_buf (ucp_cases[i].line, llen, '\n', &raw);
        idx_t msize = 0;
        ptrdiff_t off = Pexecute (pc, sbuf, llen, &msize, nullptr);
        check_cond (ucp_cases[i].pat, (off >= 0) == ucp_cases[i].want);
        free (raw);
        Pfree (pc);
        free (pat);
      }
  }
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
      test_pclone_pexecute_and_jit_limits (true);
      test_pcre_match_line_utf8 ();
      test_ascii_secondary_matcher ();
    }
  else
    {
      setlocale (LC_ALL, "C");
      init_localeinfo (&localeinfo);
      wordinit ();
      test_skip_pcre_escape_all_branches ();
      test_group_header_class_and_must_literal ();
      test_pclone_pexecute_and_jit_limits (false);
    }

  /* Verify deferred fatal error handling in Pexecute on backtracking
     limit exhaustion.  */
  {
    char *pat = make_pat (S ("(a+)+$"));
    struct pcre_comp *pc = Pcompile (pat, 6, 0, false);
    char input[48];
    memset (input, 'a', 40);
    input[40] = 'x';
    input[41] = '\n';
    char *raw = nullptr;
    char *sbuf = make_search_buf (input, 42, '\n', &raw);
    capture_fatal = true;
    captured_fatal[0] = '\0';
    idx_t msize = 0;
    ptrdiff_t off = Pexecute (pc, sbuf, 42, &msize, nullptr);
    capture_fatal = false;
    check_cond ("pexec-deferred-fatal-rc", off == -1);
    check_cond ("pexec-deferred-fatal-msg",
                strstr (captured_fatal, "backtracking limit") != nullptr);
    free (raw);
    Pfree (pc);
    free (pat);
  }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
