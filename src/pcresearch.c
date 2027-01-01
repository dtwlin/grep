/* pcresearch.c - searching subroutines using PCRE for grep.
   Copyright 2000, 2007, 2009-2026 Free Software Foundation, Inc.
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

#include <search.h>
#include "die.h"
#include "grep-test-hooks.h"
#include "regex-lex.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdckdint.h>
#if defined __AVX2__
# include <immintrin.h>
#endif

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

/* For older PCRE2.  */
#ifndef PCRE2_SIZE_MAX
# define PCRE2_SIZE_MAX SIZE_MAX
#endif
#ifndef PCRE2_CONFIG_DEPTHLIMIT
# define PCRE2_CONFIG_DEPTHLIMIT PCRE2_CONFIG_RECURSIONLIMIT
# define PCRE2_ERROR_DEPTHLIMIT PCRE2_ERROR_RECURSIONLIMIT
# define pcre2_set_depth_limit pcre2_set_recursion_limit
#endif
#ifndef PCRE2_EXTRA_ASCII_BSD
# define PCRE2_EXTRA_ASCII_BSD 0
#endif

/* Use PCRE2_MATCH_INVALID_UTF if supported and not buggy;
   see <https://github.com/PCRE2Project/pcre2/issues/224>.
   Assume the bug will be fixed after PCRE2 10.42.  */
#if defined PCRE2_MATCH_INVALID_UTF && 10 < PCRE2_MAJOR + (42 < PCRE2_MINOR)
# define MATCH_INVALID_UTF PCRE2_MATCH_INVALID_UTF
#else
# define MATCH_INVALID_UTF 0
#endif

/* Lazily compiled non-UTF/non-UCP secondary code for proven ASCII-safe
   patterns in UTF-8 locales, shared read-only across Pclone instances.  */
struct pcre_ascii_cache
{
  pthread_mutex_t mu;
  atomic_int state; /* 0 = uninit, 1 = ready, -1 = unavailable */
  pcre2_general_context *gcontext;
  pcre2_code *cre;
  bool jit_ok;
  char *pattern;
  idx_t size;
  int flags;
  uint32_t extra_options;
};

struct pcre_comp
{
  /* General context for PCRE operations.  */
  pcre2_general_context *gcontext;

  /* Compiled internal form of a Perl regular expression.  */
  pcre2_code *cre;

  /* Optional lazy ASCII-only secondary matcher and per-thread match data.  */
  struct pcre_ascii_cache *ascii;
  pcre2_match_data *data_ascii;

  /* Match context and data block.  */
  pcre2_match_context *mcontext;
  pcre2_match_data *data;

  /* The JIT stack and its maximum size.  */
  pcre2_jit_stack *jit_stack;
  idx_t jit_stack_size;

  /* Table, indexed by ! (flag & PCRE2_NOTBOL), of whether the empty
     string matches when that flag is used.  */
  int empty_match[2];

  /* Required literal substring pre-filter (AVX2-accelerated via kwset). */
  kwset_t must_kwset;
  uint8_t const *tables;
  bool is_clone;
};

/* Memory allocation functions for PCRE.  */
static void *
private_malloc (PCRE2_SIZE size, _GL_UNUSED void *unused)
{
  if (IDX_MAX < size)
    xalloc_die ();
  return ximalloc (size);
}
static void
private_free (void *ptr, _GL_UNUSED void *unused)
{
  free (ptr);
}

void
Pprint_version (void)
{
  char *buf = ximalloc (pcre2_config (PCRE2_CONFIG_VERSION, nullptr));
  pcre2_config (PCRE2_CONFIG_VERSION, buf);
  printf (_("\ngrep -P uses PCRE2 %s\n"), buf);
  free (buf);
}

/* Match the already-compiled PCRE pattern against the data in SUBJECT,
   of size SEARCH_BYTES and starting with offset SEARCH_OFFSET, with
   options OPTIONS.
   Return the (nonnegative) match count or a (negative) error number.  */
static int
jit_exec_code (struct pcre_comp *pc, pcre2_code *code,
               pcre2_match_data *data, bool use_jit_match,
               char const *subject, idx_t search_bytes,
               idx_t search_offset, int options)
{
  while (true)
    {
      /* STACK_GROWTH_RATE is taken from PCRE's src/pcre2_jit_compile.c.
         Going over the jitstack_max limit could trigger an int
         overflow bug.  */
      int STACK_GROWTH_RATE = 8192;
      idx_t jitstack_max = MIN (IDX_MAX, SIZE_MAX - (STACK_GROWTH_RATE - 1));

      int e;
      if (use_jit_match)
        {
          e = pcre2_jit_match (code, (PCRE2_SPTR) subject, search_bytes,
                               search_offset, options, data, pc->mcontext);
          if (e == PCRE2_ERROR_JIT_BADOPTION)
            e = pcre2_match (code, (PCRE2_SPTR) subject, search_bytes,
                             search_offset, options, data, pc->mcontext);
        }
      else
        e = pcre2_match (code, (PCRE2_SPTR) subject, search_bytes,
                         search_offset, options, data, pc->mcontext);
      if (e == PCRE2_ERROR_JIT_STACKLIMIT
          && pc->jit_stack_size <= jitstack_max / 2)
        {
          idx_t old_size = pc->jit_stack_size;
          idx_t new_size = pc->jit_stack_size = old_size * 2;
          pcre2_jit_stack_free (pc->jit_stack);
          pc->jit_stack = pcre2_jit_stack_create (old_size, new_size,
                                                  pc->gcontext);
          if (!pc->jit_stack)
            xalloc_die ();
          if (!pc->mcontext)
            pc->mcontext = pcre2_match_context_create (pc->gcontext);
          pcre2_jit_stack_assign (pc->mcontext, nullptr, pc->jit_stack);
        }
      else if (e == PCRE2_ERROR_DEPTHLIMIT)
        {
          uint32_t lim;
          pcre2_config (PCRE2_CONFIG_DEPTHLIMIT, &lim);
          if (ckd_mul (&lim, lim, 2))
            return e;
          if (!pc->mcontext)
            pc->mcontext = pcre2_match_context_create (pc->gcontext);
          pcre2_set_depth_limit (pc->mcontext, lim);
        }
      else
        return e;
    }
}

static int
jit_exec (struct pcre_comp *pc, char const *subject, idx_t search_bytes,
          idx_t search_offset, int options)
{
  return jit_exec_code (pc, pc->cre, pc->data, false, subject,
                        search_bytes, search_offset, options);
}

/* Return true if RAW_PAT[0..SIZE) is guaranteed to have identical match
   semantics on pure-ASCII subjects without PCRE2_UTF or PCRE2_UCP.  */
static bool _GL_ATTRIBUTE_PURE
pcre_pattern_ascii_safe (char const *pat, idx_t size)
{
  for (idx_t i = 0; i < size; i++)
    {
      unsigned char c = pat[i];
      if (0x80 <= c)
        return false;
      if (c == '\\')
        {
          if (i + 1 >= size)
            return false;
          unsigned char next = pat[++i];
          if (0x80 <= next)
            return false;
          switch (next)
            {
            case 'p': case 'P': case 'X': case 'N':
            case 'x': case 'o': case 'C': case 'R':
            case 'Q': case 'E': case 'c': case 'g':
            case 'k': case '0':
              return false;
            default:
              if ('1' <= next && next <= '7' && i + 1 < size
                  && '0' <= pat[i + 1] && pat[i + 1] <= '7')
                return false;
              break;
            }
        }
      else if (c == '[' && i + 1 < size
               && (pat[i + 1] == ':' || pat[i + 1] == '.'
                   || pat[i + 1] == '='))
        return false;
      else if (c == '(' && i + 1 < size)
        {
          if (pat[i + 1] == '*')
            return false;
          if (pat[i + 1] == '?')
            {
              if (i + 2 < size
                  && (pat[i + 2] == ':' || pat[i + 2] == '='
                      || pat[i + 2] == '!'))
                i += 2;
              else if (i + 3 < size && pat[i + 2] == '<'
                       && (pat[i + 3] == '=' || pat[i + 3] == '!'))
                i += 3;
              else
                return false;
            }
        }
    }
  return true;
}

/* Return true if all N bytes of S have the high bit clear.  */
static inline bool
is_all_ascii (char const *s, idx_t n)
{
#if defined __AVX2__
  while (n >= 32)
    {
      __m256i v = _mm256_loadu_si256 ((__m256i const *) (void const *) s);
      if (_mm256_movemask_epi8 (v) != 0)
        return false;
      s += 32;
      n -= 32;
    }
#endif
  while (n >= 8)
    {
      uint64_t w;
      memcpy (&w, s, sizeof w);
      if (w & 0x8080808080808080ULL)
        return false;
      s += 8;
      n -= 8;
    }
  for (idx_t i = 0; i < n; i++)
    if (s[i] & 0x80)
      return false;
  return true;
}

/* Lazily compile and return the shared ASCII-only pcre2_code for AC.  */
static pcre2_code *
pcre_get_ascii_code (struct pcre_ascii_cache *ac, bool *jit_ok_out)
{
  int st = atomic_load_explicit (&ac->state, memory_order_acquire);
  if (st != 0)
    {
      if (st > 0)
        {
          *jit_ok_out = ac->jit_ok;
          return ac->cre;
        }
      return nullptr;
    }

  pthread_mutex_lock (&ac->mu);
  st = atomic_load_explicit (&ac->state, memory_order_relaxed);
  if (st == 0)
    {
      ac->gcontext = pcre2_general_context_create (private_malloc,
                                                   private_free, nullptr);
      pcre2_compile_context *cc = pcre2_compile_context_create (ac->gcontext);
#ifdef PCRE2_EXTRA_MATCH_LINE
      pcre2_set_compile_extra_options (cc, ac->extra_options);
#endif
      int ec = 0;
      PCRE2_SIZE e = 0;
      pcre2_code *cre = pcre2_compile ((PCRE2_SPTR) ac->pattern, ac->size,
                                       ac->flags, &ec, &e, cc);
      pcre2_compile_context_free (cc);
      if (cre)
        {
          ac->jit_ok = (pcre2_jit_compile (cre, PCRE2_JIT_COMPLETE) == 0);
          ac->cre = cre;
          atomic_store_explicit (&ac->state, 1, memory_order_release);
        }
      else
        atomic_store_explicit (&ac->state, -1, memory_order_release);
      st = atomic_load_explicit (&ac->state, memory_order_relaxed);
    }
  pthread_mutex_unlock (&ac->mu);
  if (st > 0)
    {
      *jit_ok_out = ac->jit_ok;
      return ac->cre;
    }
  return nullptr;
}

#if MATCH_INVALID_UTF == 0
/* Return true if E is an error code for bad UTF-8.  */
static bool
bad_utf8_from_pcre2 (int e)
{
  return PCRE2_ERROR_UTF8_ERR21 <= e && e <= PCRE2_ERROR_UTF8_ERR1;
}
#endif

static inline bool
is_lit_char (char c)
{
  return ((c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') ||
          c == '_' || c == '-' || c == '/' || c == ':' ||
          c == '=' || c == '@' || c == '%' || c == '#' ||
          c == '~' || c == ';' || c == ',');
}

static inline bool
is_escaped_lit_char (char c)
{
  return (c == '(' || c == ')' || c == '[' || c == ']' ||
          c == '{' || c == '}' || c == '.' || c == '*' ||
          c == '+' || c == '?' || c == '^' || c == '$' ||
          c == '\\' || c == '/' || c == '|' || c == '-' ||
          c == ':' || c == '=');
}

static bool
pcre_group_header (char const *pat, idx_t p, idx_t size,
                   idx_t *header_len, bool *is_neg_lookaround)
{
  *is_neg_lookaround = false;
  if (p + 1 < size && pat[p + 1] == '*')
    return false;
  if (p + 1 < size && pat[p + 1] == '?')
    {
      if (p + 2 < size
          && (pat[p + 2] == ':' || pat[p + 2] == '=' || pat[p + 2] == '>'))
        {
          *header_len = 3;
          return true;
        }
      if (p + 2 < size && pat[p + 2] == '!')
        {
          *header_len = 3;
          *is_neg_lookaround = true;
          return true;
        }
      if (p + 3 < size && pat[p + 2] == '<' && pat[p + 3] == '=')
        {
          *header_len = 4;
          return true;
        }
      if (p + 3 < size && pat[p + 2] == '<' && pat[p + 3] == '!')
        {
          *header_len = 4;
          *is_neg_lookaround = true;
          return true;
        }
      return false;
    }
  *header_len = 1;
  return true;
}

static bool _GL_ATTRIBUTE_PURE
is_pcre_brace_quantifier (char const *pat, idx_t p, idx_t size)
{
  struct regex_interval iv;
  return regex_parse_interval (pat + p, pat + size,
                               REGEX_IV_ALLOW_EMPTY_MIN | REGEX_IV_ALLOW_SPACE,
                               &iv);
}

static idx_t _GL_ATTRIBUTE_PURE
skip_pcre_quantifiers (char const *pat, idx_t p, idx_t size)
{
  struct regex_interval iv;
  while (p < size)
    {
      if (pat[p] == '*' || pat[p] == '?' || pat[p] == '+')
        p++;
      else if (regex_parse_interval (pat + p, pat + size,
                                     (REGEX_IV_ALLOW_EMPTY_MIN
                                      | REGEX_IV_ALLOW_SPACE), &iv))
        p = iv.end - pat;
      else
        break;
    }
  return p;
}

static idx_t _GL_ATTRIBUTE_PURE
skip_pcre_escape (char const *pat, idx_t p, idx_t size, bool in_char_class)
{
  p++;
  char esc = pat[p++];
  if (esc == 'x')
    {
      if (p < size && pat[p] == '{')
        {
          p++;
          while (p < size && pat[p] != '}')
            p++;
          if (p < size && pat[p] == '}')
            p++;
        }
      else
        {
          for (int i = 0; i < 2 && p < size && isxdigit ((unsigned char) pat[p]); i++)
            p++;
        }
    }
  else if (esc == 'o' && p < size && pat[p] == '{')
    {
      p++;
      while (p < size && pat[p] != '}')
        p++;
      if (p < size && pat[p] == '}')
        p++;
    }
  else if (esc == '0' || (esc >= '1' && esc <= '9'))
    {
      while (p < size && pat[p] >= '0' && pat[p] <= '9')
        p++;
    }
  else if ((esc == 'p' || esc == 'P' || esc == 'N') && p < size)
    {
      if (pat[p] == '{')
        {
          p++;
          while (p < size && pat[p] != '}')
            p++;
          if (p < size && pat[p] == '}')
            p++;
        }
      else if (esc == 'p' || esc == 'P')
        p++;
    }
  else if (!in_char_class && (esc == 'g' || esc == 'k') && p < size)
    {
      char closer = 0;
      if (pat[p] == '{') closer = '}';
      else if (pat[p] == '<') closer = '>';
      else if (pat[p] == '\'') closer = '\'';
      if (closer)
        {
          p++;
          while (p < size && pat[p] != closer)
            p++;
          if (p < size && pat[p] == closer)
            p++;
        }
      else if (esc == 'g')
        {
          if (pat[p] == '-' || pat[p] == '+')
            p++;
          while (p < size && pat[p] >= '0' && pat[p] <= '9')
            p++;
        }
    }
  return p;
}

static idx_t _GL_ATTRIBUTE_PURE
skip_pcre_char_class (char const *pat, idx_t p, idx_t size)
{
  p++;
  if (p < size && pat[p] == '^')
    p++;
  if (p < size && pat[p] == ']')
    p++;
  while (p < size && pat[p] != ']')
    {
      if (pat[p] == '\\')
        p = skip_pcre_escape (pat, p, size, true);
      else
        {
          char const *end = regex_bracket_class_end (pat + p, pat + size,
                                                     false);
          if (end)
            p = end - pat;
          else
            p++;
        }
    }
  if (p < size && pat[p] == ']')
    p++;
  return p;
}

/* Inspect the parenthesized group starting at PAT[P] == '('.  Store the
   next scan index in *NEXT_P_OUT (either skipping the entire group if it is
   negative, optional, or contains top-level alternation, or stepping just past
   its opening header if its body is unconditionally required).  Return false
   if the group header is unsupported for literal extraction.  */
static bool
scan_pcre_group (char const *pat, idx_t p, idx_t size, idx_t *next_p_out)
{
  idx_t header_len = 0;
  bool is_neg = false;
  if (!pcre_group_header (pat, p, size, &header_len, &is_neg))
    return false;

  int depth = 1;
  bool has_alt = false;
  idx_t q = p + header_len;
  while (q < size && depth > 0)
    {
      if (pat[q] == '\\')
        q = skip_pcre_escape (pat, q, size, false);
      else if (pat[q] == '[')
        q = skip_pcre_char_class (pat, q, size);
      else if (pat[q] == '(')
        {
          idx_t inner_hdr = 0;
          bool inner_neg = false;
          if (!pcre_group_header (pat, q, size, &inner_hdr, &inner_neg))
            return false;
          depth++;
          q += inner_hdr;
        }
      else if (pat[q] == ')')
        {
          depth--;
          if (depth == 0)
            break;
          q++;
        }
      else if (pat[q] == '|' && depth == 1)
        {
          has_alt = true;
          q++;
        }
      else
        q++;
    }

  idx_t after_p = skip_pcre_quantifiers (pat, q + 1, size);
  bool is_optional = (q + 1 < size
                      && (pat[q + 1] == '*' || pat[q + 1] == '?'
                          || is_pcre_brace_quantifier (pat, q + 1, size)));
  *next_p_out = (is_neg || is_optional || has_alt) ? after_p : p + header_len;
  return true;
}

/* Consume a contiguous run of unconditionally required literal characters
   starting at PAT[P] into CUR_BUF, storing the run length in *RUN_LEN_OUT
   and returning the updated pattern index.  */
static idx_t
consume_pcre_literal_run (char const *pat, idx_t p, idx_t size,
                          char *cur_buf, idx_t *run_len_out)
{
  idx_t cur_len = 0;
  while (p < size)
    {
      char c;
      idx_t next_p;
      if (pat[p] == '\\' && p + 1 < size && is_escaped_lit_char (pat[p + 1]))
        {
          c = pat[p + 1];
          next_p = p + 2;
        }
      else if (is_lit_char (pat[p]))
        {
          c = pat[p];
          next_p = p + 1;
        }
      else
        break;

      if (next_p < size
          && (pat[next_p] == '*' || pat[next_p] == '?'
              || is_pcre_brace_quantifier (pat, next_p, size)))
        break;

      cur_buf[cur_len++] = c;
      p = next_p;

      if (p < size && pat[p] == '+')
        {
          p = skip_pcre_quantifiers (pat, p, size);
          break;
        }
    }

  if (p < size
      && ((pat[p] == '\\' && p + 1 < size && is_escaped_lit_char (pat[p + 1]))
          || is_lit_char (pat[p])))
    {
      idx_t next_p = (pat[p] == '\\') ? p + 2 : p + 1;
      if (next_p < size
          && (pat[next_p] == '*' || pat[next_p] == '?'
              || is_pcre_brace_quantifier (pat, next_p, size)))
        p = skip_pcre_quantifiers (pat, next_p, size);
    }

  *run_len_out = cur_len;
  return p;
}

/* Extract the longest contiguous literal ASCII substring (>= 2 chars)
   that is unconditionally required by the PCRE pattern. */
static char *
find_must_literal (char const *pat, idx_t size, idx_t *out_len)
{
  if (size < 2)
    return nullptr;

  for (idx_t i = 0; i + 1 < size; ++i)
    if (pat[i] == '\\'
        && (pat[i + 1] == 'Q' || pat[i + 1] == 'E' || pat[i + 1] == 'c'))
      return nullptr;

  char *best_buf = ximalloc (size + 1);
  char *cur_buf = ximalloc (size + 1);
  idx_t best_len = 0;
  idx_t p = 0;

  while (p < size)
    {
      if (pat[p] == '|')
        {
          free (best_buf);
          free (cur_buf);
          return nullptr;
        }

      if (pat[p] == '(')
        {
          if (!scan_pcre_group (pat, p, size, &p))
            {
              free (best_buf);
              free (cur_buf);
              return nullptr;
            }
          continue;
        }

      if (pat[p] == ')')
        {
          p = skip_pcre_quantifiers (pat, p + 1, size);
          continue;
        }

      if (pat[p] == '[')
        {
          p = skip_pcre_char_class (pat, p, size);
          p = skip_pcre_quantifiers (pat, p, size);
          continue;
        }

      if (pat[p] == '\\' && !(p + 1 < size && is_escaped_lit_char (pat[p + 1])))
        {
          p = skip_pcre_escape (pat, p, size, false);
          p = skip_pcre_quantifiers (pat, p, size);
          continue;
        }

      if (!is_lit_char (pat[p])
          && !(pat[p] == '\\' && p + 1 < size && is_escaped_lit_char (pat[p + 1])))
        {
          if (is_pcre_brace_quantifier (pat, p, size))
            p = skip_pcre_quantifiers (pat, p, size);
          else
            p++;
          continue;
        }

      idx_t cur_len = 0;
      p = consume_pcre_literal_run (pat, p, size, cur_buf, &cur_len);
      if (cur_len >= 2 && cur_len > best_len)
        {
          best_len = cur_len;
          memcpy (best_buf, cur_buf, cur_len);
        }
    }

  free (cur_buf);
  if (best_len >= 2)
    {
      *out_len = best_len;
      best_buf[best_len] = '\0';
      return best_buf;
    }

  free (best_buf);
  return nullptr;
}

/* Compile the -P style PATTERN, containing SIZE bytes that are
   followed by '\n'.  Return a description of the compiled pattern.  */

void *
Pcompile (char *pattern, idx_t size, reg_syntax_t ignored, bool exact)
{
  PCRE2_SIZE e;
  int ec;
  int flags = PCRE2_DOLLAR_ENDONLY | (match_icase ? PCRE2_CASELESS : 0);
  char const *raw_pat = pattern;
  idx_t raw_size = size;
  char *patlim = pattern + size;
  struct pcre_comp *pc = ximalloc (sizeof *pc);
  pcre2_general_context *gcontext = pc->gcontext
    = pcre2_general_context_create (private_malloc, private_free, nullptr);
  pcre2_compile_context *ccontext = pcre2_compile_context_create (gcontext);

  if (localeinfo.multibyte)
    {
      uint32_t unicode;
      if (pcre2_config (PCRE2_CONFIG_UNICODE, &unicode) < 0 || !unicode)
        {
          pcre2_compile_context_free (ccontext);
          pcre2_general_context_free (gcontext);
          free (pc);
          die (EXIT_TROUBLE, 0,
               _("-P supports only unibyte locales on this platform"));
        }
      if (! localeinfo.using_utf8)
        {
          pcre2_compile_context_free (ccontext);
          pcre2_general_context_free (gcontext);
          free (pc);
          die (EXIT_TROUBLE, 0, _("-P supports only unibyte and UTF-8 locales"));
        }

      flags |= PCRE2_UTF;

      /* If supported, consider invalid UTF-8 as a barrier not an error.  */
      flags |= MATCH_INVALID_UTF;

      /* If PCRE2_EXTRA_ASCII_BSD is available, use PCRE2_UCP
         so that \d does not have the undesirable effect of matching
         non-ASCII digits.  Otherwise (i.e., with PCRE2 10.42 and earlier),
         escapes like \w have only their ASCII interpretations,
         but that's better than the confusion that would ensue if \d
         matched non-ASCII digits.  */
      flags |= PCRE2_EXTRA_ASCII_BSD ? PCRE2_UCP : 0;

#if 0
      /* Do not match individual code units but only UTF-8.  */
      flags |= PCRE2_NEVER_BACKSLASH_C;
#endif
    }

  /* FIXME: Remove this restriction.  */
  if (rawmemchr (pattern, '\n') != patlim)
    {
      pcre2_compile_context_free (ccontext);
      pcre2_general_context_free (gcontext);
      free (pc);
      die (EXIT_TROUBLE, 0, _("the -P option only supports a single pattern"));
    }

#ifdef PCRE2_EXTRA_MATCH_LINE
  uint32_t extra_options = (PCRE2_EXTRA_ASCII_BSD
                            | (match_lines ? PCRE2_EXTRA_MATCH_LINE : 0));
  pcre2_set_compile_extra_options (ccontext, extra_options);
#endif

  void *re_storage = nullptr;
  if (match_lines)
    {
#ifndef PCRE2_EXTRA_MATCH_LINE
      static char const *const xprefix = "^(?:";
      static char const *const xsuffix = ")$";
      idx_t re_size = size + strlen (xprefix) + strlen (xsuffix);
      char *re = re_storage = ximalloc (re_size);
      char *rez = mempcpy (re, xprefix, strlen (xprefix));
      rez = mempcpy (rez, pattern, size);
      memcpy (rez, xsuffix, strlen (xsuffix));
      pattern = re;
      size = re_size;
#endif
    }
  else if (match_words)
    {
      /* PCRE2_EXTRA_MATCH_WORD is incompatible with grep -w;
         do things the grep way.  */
      static char const *const wprefix = "(?<!\\w)(?:";
      static char const *const wsuffix = ")(?!\\w)";
      idx_t re_size = size + strlen (wprefix) + strlen (wsuffix);
      char *re = re_storage = ximalloc (re_size);
      char *rez = mempcpy (re, wprefix, strlen (wprefix));
      rez = mempcpy (rez, pattern, size);
      memcpy (rez, wsuffix, strlen (wsuffix));
      pattern = re;
      size = re_size;
    }

  pc->tables = nullptr;
  if (!localeinfo.multibyte)
    {
      pc->tables = pcre2_maketables (gcontext);
      pcre2_set_character_tables (ccontext, pc->tables);
    }

  pc->cre = pcre2_compile ((PCRE2_SPTR) pattern, size, flags,
                           &ec, &e, ccontext);
  if (!pc->cre)
    {
      enum { ERRBUFSIZ = 256 }; /* Taken from pcre2grep.c ERRBUFSIZ.  */
      PCRE2_UCHAR8 ep[ERRBUFSIZ];
      pcre2_get_error_message (ec, ep, sizeof ep);
      free (re_storage);
      pcre2_compile_context_free (ccontext);
      free ((void *) pc->tables);
      pcre2_general_context_free (gcontext);
      free (pc);
      die (EXIT_TROUBLE, 0, "%s", ep);
    }

  pc->ascii = nullptr;
  pc->data_ascii = nullptr;
  if (localeinfo.using_utf8 && pcre_pattern_ascii_safe (raw_pat, raw_size))
    {
      struct pcre_ascii_cache *ac = xcalloc (1, sizeof *ac);
      pthread_mutex_init (&ac->mu, nullptr);
      atomic_init (&ac->state, 0);
      ac->pattern = ximemdup (pattern, size);
      ac->size = size;
      ac->flags = flags & ~(PCRE2_UTF | MATCH_INVALID_UTF | PCRE2_UCP);
#ifdef PCRE2_EXTRA_MATCH_LINE
      ac->extra_options = extra_options & ~PCRE2_EXTRA_ASCII_BSD;
#endif
      pc->ascii = ac;
    }

  free (re_storage);
  pcre2_compile_context_free (ccontext);

  pc->mcontext = nullptr;
  pc->data = pcre2_match_data_create_from_pattern (pc->cre, gcontext);

  /* Ignore any failure return from pcre2_jit_compile, as that merely
     means JIT won't be used during matching.  */
  pcre2_jit_compile (pc->cre, PCRE2_JIT_COMPLETE);

  /* The PCRE documentation says that a 32 KiB stack is the default.  */
  pc->jit_stack = nullptr;
  pc->jit_stack_size = 32 << 10;

  pc->empty_match[false] = jit_exec (pc, "", 0, 0, PCRE2_NOTBOL);
  pc->empty_match[true] = jit_exec (pc, "", 0, 0, 0);

  pc->must_kwset = nullptr;
  pc->is_clone = false;
  if (!match_icase || !localeinfo.multibyte)
    {
      idx_t lit_len = 0;
      char *lit = find_must_literal (raw_pat, raw_size, &lit_len);
      GREP_TEST_PREFILTER ("pcre-pat", raw_pat, raw_size,
                           "found=%d", lit != nullptr);
      if (lit)
        {
          GREP_TEST_PREFILTER ("pcre-must", lit, lit_len, "len=%td", lit_len);
          kwset_t kws = kwsinit (true);
          kwsincr (kws, lit, lit_len);
          kwsprep (kws);
          pc->must_kwset = kws;
          free (lit);
        }
    }

  return pc;
}

void *
Pclone (void const *vcp)
{
  struct pcre_comp const *orig = vcp;
  struct pcre_comp *pc = ximalloc (sizeof *pc);

  pc->gcontext = pcre2_general_context_create (private_malloc, private_free, nullptr);
  pc->cre = orig->cre;
  pc->ascii = orig->ascii;
  pc->data_ascii = nullptr;
  pc->empty_match[0] = orig->empty_match[0];
  pc->empty_match[1] = orig->empty_match[1];

  pc->mcontext = pcre2_match_context_create (pc->gcontext);
  pc->data = pcre2_match_data_create_from_pattern (pc->cre, pc->gcontext);

  pc->jit_stack_size = 2 << 20; /* 2 MiB */
  pc->jit_stack = pcre2_jit_stack_create (64 << 10, pc->jit_stack_size, pc->gcontext);
  if (pc->jit_stack && pc->mcontext)
    pcre2_jit_stack_assign (pc->mcontext, nullptr, pc->jit_stack);

  pc->must_kwset = orig->must_kwset;
  pc->tables = nullptr;
  pc->is_clone = true;

  return pc;
}

/* Match a single line [*P_INOUT, LINE_END) using PCRE2 JIT/interpreter,
   advancing *P_INOUT and *SUBJECT_INOUT past any invalid single-byte or
   UTF-8 sequences.  Return the PCRE2 match status (> 0 on match).  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE int
pcre_match_line (struct pcre_comp *pc, PCRE2_SIZE *sub, char const *line_end,
                 char const **p_inout, char const **subject_inout,
                 bool *bol_inout)
{
  char const *p = *p_inout;
  char const *subject = *subject_inout;
  bool bol = *bol_inout;
  int e = PCRE2_ERROR_NOMATCH;

  if (pc->ascii && p < line_end
      && is_all_ascii (subject, line_end - subject))
    {
      bool jit_ok = false;
      pcre2_code *acre = pcre_get_ascii_code (pc->ascii, &jit_ok);
      if (acre)
        {
          if (!pc->data_ascii)
            pc->data_ascii
              = pcre2_match_data_create_from_pattern (acre, pc->gcontext);
          int options = bol ? 0 : PCRE2_NOTBOL;
          e = jit_exec_code (pc, acre, pc->data_ascii, jit_ok, subject,
                             line_end - subject, p - subject, options);
          if (e > 0)
            {
              PCRE2_SIZE *asub = pcre2_get_ovector_pointer (pc->data_ascii);
              sub[0] = asub[0];
              sub[1] = asub[1];
            }
          return e;
        }
    }

  for (;;)
    {
      /* Skip past bytes that are easily determined to be encoding
         errors, treating them as data that cannot match.  This is
         faster than having PCRE check them.  */
      while (localeinfo.sbclen[to_uchar (*p)] == -1)
        {
          p++;
          subject = p;
          bol = false;
        }

      idx_t search_offset = p - subject;

      /* Check for an empty match; this is faster than letting
         PCRE do it.  */
      if (p == line_end)
        {
          sub[0] = sub[1] = search_offset;
          e = pc->empty_match[bol];
          break;
        }

      int options = bol ? 0 : PCRE2_NOTBOL;
      e = jit_exec (pc, subject, line_end - subject, search_offset, options);
#if MATCH_INVALID_UTF == 0
      if (!bad_utf8_from_pcre2 (e))
        break;

      idx_t valid_bytes = pcre2_get_startchar (pc->data);

      if (search_offset <= valid_bytes)
        {
          if (valid_bytes == 0)
            {
              sub[0] = valid_bytes;
              sub[1] = 0;
              e = pc->empty_match[bol];
            }
          else
            e = jit_exec (pc, subject, valid_bytes, search_offset,
                          options | PCRE2_NO_UTF_CHECK | PCRE2_NOTEOL);

          if (e != PCRE2_ERROR_NOMATCH)
            break;

          p = subject + valid_bytes + 1;
          bol = false;
        }

      subject += valid_bytes + 1;
#else
      break;
#endif
    }

  *p_inout = p;
  *subject_inout = subject;
  *bol_inout = bol;
  return e;
}

static void
handle_pcre_error (int e)
{
  switch (e)
    {
    case PCRE2_ERROR_NOMATCH:
      return;

    case PCRE2_ERROR_NOMEMORY:
      grep_fatal_error (_("%s: memory exhausted"), input_filename ());
      break;

    case PCRE2_ERROR_JIT_STACKLIMIT:
      grep_fatal_error (_("%s: exhausted PCRE JIT stack"),
                        input_filename ());
      break;

    case PCRE2_ERROR_MATCHLIMIT:
      grep_fatal_error (_("%s: exceeded PCRE's backtracking limit"),
                        input_filename ());
      break;

    case PCRE2_ERROR_DEPTHLIMIT:
      grep_fatal_error (_("%s: exceeded PCRE's nested backtracking limit"),
                        input_filename ());
      break;

    case PCRE2_ERROR_RECURSELOOP:
      grep_fatal_error (_("%s: PCRE detected recurse loop"),
                        input_filename ());
      break;

#ifdef PCRE2_ERROR_HEAPLIMIT
    case PCRE2_ERROR_HEAPLIMIT:
      grep_fatal_error (_("%s: exceeded PCRE's heap limit"),
                        input_filename ());
      break;
#endif

    default:
      grep_fatal_error (_("%s: internal PCRE error: %d"),
                        input_filename (), e);
      break;
    }
}

ptrdiff_t
Pexecute (void *vcp, char const *buf, idx_t size, idx_t *match_size,
          char const *start_ptr)
{
  char const *p = start_ptr ? start_ptr : buf;
  bool bol = p[-1] == eolbyte;
  char const *line_start = buf;
  int e = PCRE2_ERROR_NOMATCH;
  char const *line_end;
  struct pcre_comp *pc = vcp;
  PCRE2_SIZE *sub = pcre2_get_ovector_pointer (pc->data);
  char const *subject = buf;

  do
    {
      if (pc->must_kwset && !start_ptr && p == line_start)
        {
          struct kwsmatch kwsm;
          ptrdiff_t off = kwsexec (pc->must_kwset, p, (buf + size) - p,
                                   &kwsm, true);
          if (off < 0)
            break;

          char const *hit = p + off;
          char const *prev_nl = memrchr (p, eolbyte, hit - p);
          line_start = prev_nl ? prev_nl + 1 : p;
          p = subject = line_start;
          bol = true;
        }

      line_end = rawmemchr (p, eolbyte);
      if (PCRE2_SIZE_MAX < line_end - p)
        {
          grep_fatal_error (_("exceeded PCRE's line length limit"));
          return -1;
        }

      e = pcre_match_line (pc, sub, line_end, &p, &subject, &bol);
      if (e != PCRE2_ERROR_NOMATCH)
        break;
      bol = true;
      p = subject = line_start = line_end + 1;
    }
  while (p < buf + size);

  if (e <= 0)
    {
      handle_pcre_error (e);
      return -1;
    }

  char const *beg = start_ptr ? subject + sub[0] : line_start;
  char const *end = start_ptr ? subject + sub[1] : line_end + 1;
  *match_size = end - beg;
  return beg - buf;
}

void
Pfree (void *vpc)
{
  if (!vpc)
    return;
  struct pcre_comp *pc = vpc;
  if (pc->jit_stack)
    pcre2_jit_stack_free (pc->jit_stack);
  if (pc->data_ascii)
    pcre2_match_data_free (pc->data_ascii);
  if (pc->data)
    pcre2_match_data_free (pc->data);
  if (pc->mcontext)
    pcre2_match_context_free (pc->mcontext);
  if (pc->gcontext)
    pcre2_general_context_free (pc->gcontext);
  if (!pc->is_clone)
    {
      if (pc->ascii)
        {
          if (pc->ascii->cre)
            pcre2_code_free (pc->ascii->cre);
          if (pc->ascii->gcontext)
            pcre2_general_context_free (pc->ascii->gcontext);
          free (pc->ascii->pattern);
          pthread_mutex_destroy (&pc->ascii->mu);
          free (pc->ascii);
        }
      if (pc->cre)
        pcre2_code_free (pc->cre);
      if (pc->must_kwset)
        kwsfree (pc->must_kwset);
      free ((void *) pc->tables);
    }
  free (pc);
}
