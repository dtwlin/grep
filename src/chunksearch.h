/* Parallel chunked regular-file search.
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

#ifndef GREP_CHUNKSEARCH_H
#define GREP_CHUNKSEARCH_H 1

#include <sys/stat.h>

extern void chunked_grep_fd (int fd, bool close_fd, char const *fname,
                             struct stat const *st_in);
extern void chunked_grep_file (char const *fname, struct stat const *st_in);

#endif /* GREP_CHUNKSEARCH_H */
