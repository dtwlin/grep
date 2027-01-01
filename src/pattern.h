/* Pattern loading, deduplication, location tracking, and -F reduction.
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

#ifndef GREP_PATTERN_H
#define GREP_PATTERN_H 1

#include "idx.h"

extern void pattern_table_init (void);
extern void pattern_table_free (void);
extern idx_t pattern_set_single (char *keys, idx_t patlen);
extern void append_pattern_option_e (char **keys_inout, idx_t *keycc_inout,
                                     idx_t *keyalloc_inout, char const *arg);
extern void append_pattern_option_f (char **keys_inout, idx_t *keycc_inout,
                                     idx_t *keyalloc_inout, char const *arg);
extern int pattern_reduce_matcher (int matcher, char **keys_p, idx_t *keycc_p);

#endif /* GREP_PATTERN_H */
