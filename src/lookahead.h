/* Parallel lookahead for the next match in a large cached file.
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

#ifndef GREP_LOOKAHEAD_H
#define GREP_LOOKAHEAD_H 1

#include "filesearch.h"

#if HAVE_PREADV2_NOWAIT
extern bool look_ahead (int fd, struct stat const *st, off_t beg,
                        struct lookahead_result *res);
#else
static inline bool
look_ahead (_GL_UNUSED int fd, _GL_UNUSED struct stat const *st,
            _GL_UNUSED off_t beg, _GL_UNUSED struct lookahead_result *res)
{
  return false;
}
#endif

#endif /* GREP_LOOKAHEAD_H */
