/* Single-file search, line rendering, byte scanning, and sentinel mmaps.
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

#ifndef GREP_FILESEARCH_H
#define GREP_FILESEARCH_H 1

#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "idx.h"
#include "system.h"

/* Optional cooperative hooks supplied by a concurrent directory walker
   while searching one file; null outside a walk.  */
struct search_walk_hooks
{
  void (*split_rest) (void);
  void (*maybe_recruit) (void);
  bool (*bin_scan) (char const *map, size_t size, size_t scan_offset);
};

/* What a lookahead proved: each line from where it was asked to begin
   up to offset RESUME, which starts a line, ends in a newline, matches
   nothing and has no null byte.  NEWLINES counts them if OUT_LINE.  */
struct lookahead_result
{
  off_t resume;
  intmax_t newlines;
};
typedef bool (*lookahead_fn) (int fd, struct stat const *st, off_t beg,
                              struct lookahead_result *res);

/* If nonnull, the reader calls this once, after LOOK_PREFIX bytes of a
   file, and skips the lines that it proves clean.  */
extern _Thread_local lookahead_fn tls_lookahead;

extern _Thread_local bool known_reg_nostat;
extern _Thread_local bool seek_failed;
extern _Thread_local bool search_defer_post;
extern _Thread_local struct search_walk_hooks const *tls_walk_hooks;

extern void initialize_unibyte_mask (void);
extern bool file_must_have_nulls (idx_t size, int fd, struct stat const *st);

extern void init_worker_buffer (void);
extern void free_worker_buffer (void);

extern idx_t count_newlines (char const *beg, char const *lim)
  _GL_ATTRIBUTE_PURE;
extern void prpending (char const *lim);
extern void prtext (char *beg, char *lim);
extern void zap_nuls (char *p, char *lim, char eol);
extern intmax_t grepbuf (char *beg, char const *lim);

extern bool grepfile (int dirdesc, char const *name, bool follow,
                      bool command_line);
extern bool grepdesc (int desc, bool command_line);
extern bool grep_command_line_arg (char const *arg);

extern bool filemap_map_with_sentinels (int fd, char const *fname,
                                        struct stat *st, char **base_out,
                                        size_t *total_alloc_out,
                                        char **data_out,
                                        size_t *effective_size_out);
extern void filemap_release (void *map_addr, size_t map_size,
                             size_t mmap_size);

#endif /* GREP_FILESEARCH_H */
