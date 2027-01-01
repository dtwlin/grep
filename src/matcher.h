/* Matcher selection, compilation, and per-thread pattern cloning.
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

#ifndef GREP_MATCHER_H
#define GREP_MATCHER_H 1

#include <stddef.h>

#include "idx.h"

typedef ptrdiff_t (*execute_fp_t) (void *, char const *, idx_t, idx_t *,
                                   char const *);

extern execute_fp_t execute;
extern _Thread_local void *compiled_pattern;

extern int setmatcher (char const *m, int matcher);
extern bool using_fgrep_matcher (void) _GL_ATTRIBUTE_PURE;
#if HAVE_LIBPCRE
extern bool using_pcre_matcher (void) _GL_ATTRIBUTE_PURE;
#else
extern bool using_pcre_matcher (void) _GL_ATTRIBUTE_CONST;
#endif
extern idx_t matcher_pattern_bytes (void) _GL_ATTRIBUTE_PURE;
extern bool matcher_has_backrefs (void) _GL_ATTRIBUTE_PURE;
extern void compile_matcher_and_patterns (int matcher, char *keys,
                                          idx_t keycc);
extern void *clone_compiled_pattern (void);
extern void free_compiled_pattern (void *pat);
extern void free_primary_compiled_pattern (void);

#endif /* GREP_MATCHER_H */
