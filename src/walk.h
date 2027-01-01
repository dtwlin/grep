/* Parallel ordered directory and file-list walker.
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

#ifndef GREP_WALK_H
#define GREP_WALK_H 1

#include <stddef.h>

extern void walk_run_dirs (char *const *dirs, size_t ndirs);
extern void walk_run_cmd_files (char *const *files, size_t nfiles);

#endif /* GREP_WALK_H */
