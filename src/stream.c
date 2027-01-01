/* Parallel standard-input stream slicer.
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

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdckdint.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef MAP_ANONYMOUS
# ifdef MAP_ANON
#  define MAP_ANONYMOUS MAP_ANON
# else
#  define MAP_ANONYMOUS 0
# endif
#endif

#ifndef MAP_POPULATE
# define MAP_POPULATE 0
#endif

#include "system.h"
#include "filesearch.h"
#include "grep-test-hooks.h"
#include "grep-tunables.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "parallel.h"
#include "safe-read.h"
#include "stream.h"
#include "xalloc.h"

struct stream_slice
{
  intmax_t chunk_nls;
  char *chunk_alloc;
  char *chunk_data;
  size_t chunk_len;
  char *first_lbeg;
  intmax_t first_rel_nl;
  off_t totalcc;
  bool has_nul;
  bool synthetic_eol;
};

static struct stream_slice stream_slices[ROB_CAP];
static char *slice_freelist[SLICE_POOL_CAP];
static int slice_freelist_cnt = 0;
static intmax_t stream_commit_totalnl = 0;
static bool stream_binary;
static bool stream_binary_match;
static idx_t stream_readsize;

/* Bytes added around a slice buffer's CAP payload: the leading CAP header,
   leading and trailing EOL sentinels, and a zeroed trailing uword.  */
enum { SLICE_BUF_OVERHEAD = sizeof (size_t) + 2 + uword_size };

static char *
alloc_slice_buf_cap (size_t cap)
{
  size_t buf_sz;
  if (ckd_add (&buf_sz, cap, SLICE_BUF_OVERHEAD))
    xalloc_die ();
  void *p = mmap (NULL, buf_sz, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED)
    xalloc_die ();
  memcpy (p, &cap, sizeof cap);
  return (char *) p + sizeof (size_t);
}

static char *
alloc_slice_buf_locked (void)
{
  if (slice_freelist_cnt > 0)
    return slice_freelist[--slice_freelist_cnt];

  size_t buf_sz = SLICE_BUF_SIZE + SLICE_BUF_OVERHEAD;
  void *p = MAP_FAILED;
  if (MAP_POPULATE)
    p = mmap (NULL, buf_sz, PROT_READ | PROT_WRITE,
              MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
  if (p == MAP_FAILED)
    {
      p = mmap (NULL, buf_sz, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      if (p == MAP_FAILED)
        xalloc_die ();
    }
  size_t cap = SLICE_BUF_SIZE;
  memcpy (p, &cap, sizeof cap);
  return (char *) p + sizeof (size_t);
}

static void
free_slice_buf_locked (char *ptr)
{
  char *raw = ptr - sizeof (size_t);
  size_t cap;
  memcpy (&cap, raw, sizeof cap);
  if (cap == SLICE_BUF_SIZE && slice_freelist_cnt < SLICE_POOL_CAP)
    slice_freelist[slice_freelist_cnt++] = ptr;
  else
    munmap (raw, cap + SLICE_BUF_OVERHEAD);
}

static void
stream_free_raw_locked (void *arg)
{
  free_slice_buf_locked (arg);
}

static void
stream_release_slice_locked (void *arg)
{
  struct stream_slice *ss = arg;
  if (ss->chunk_alloc)
    {
      free_slice_buf_locked (ss->chunk_alloc);
      ss->chunk_alloc = nullptr;
      ss->chunk_data = nullptr;
    }
}

static char *
grow_slice_buf (char *chunk_alloc, size_t used_len, size_t new_cap)
{
  char *old_raw = chunk_alloc - sizeof (size_t);
  size_t old_cap;
  memcpy (&old_cap, old_raw, sizeof old_cap);
  char *new_alloc = alloc_slice_buf_cap (new_cap);
  memcpy (new_alloc, chunk_alloc, 1 + used_len);
  if (old_cap == SLICE_BUF_SIZE)
    {
      pthread_mutex_lock (&pool_mutex);
      free_slice_buf_locked (chunk_alloc);
      pthread_mutex_unlock (&pool_mutex);
    }
  else
    munmap (old_raw, old_cap + SLICE_BUF_OVERHEAD);
  return new_alloc;
}

void
stream_cleanup (void)
{
  for (int i = 0; i < slice_freelist_cnt; ++i)
    {
      char *raw = slice_freelist[i] - sizeof (size_t);
      munmap (raw, SLICE_BUF_SIZE + SLICE_BUF_OVERHEAD);
    }
  slice_freelist_cnt = 0;
}

/* Initialize thread-local search state to scan an unbuffered stdin
   slice [BEG, LIM).  This sets only the part of GREP_TASK_TLS_SAVED
   that a slice needs.  */
static inline void
init_stream_slice_tls (char *beg, char *lim, off_t slice_totalcc,
                       intmax_t slice_totalnl, char const *slice_lastnl)
{
  buffering_enabled = false;
  defer_fatal_errors = false;
  filename = label;
  bufbeg = beg;
  buflim = lim;
  totalcc = slice_totalcc;
  totalnl = slice_totalnl;
  lastnl = slice_lastnl;
  lastout = nullptr;
  outleft = max_count;
  pending = 0;
  out_quiet = initial_out_quiet;
  done_on_match = initial_done_on_match;
  encoding_error_output = false;
  file_used = false;
  task_had_prtext = false;
  task_had_prline = false;
  task_sep = false;
  offset_width = compute_offset_width (nullptr);
}

/* Commit the slice of standard input in SLOT in the light of null
   bytes.  From the start of the read buffer that holds the first null
   byte of the input, single-threaded grep outputs nothing more, stops
   at the next match (which it reports at the end), and turns null bytes
   into line ends.  How much a read from a pipe returns varies with the
   writer; suppose a writer that keeps the pipe full, so that each read
   returns STREAM_READSIZE bytes.  Single-threaded grep then switches at
   the same point, and its results do not depend on the writer anyway
   with -c, -l, -L and -q.  */
static void
stream_commit_binary (struct rob_slot *slot, struct stream_slice *ss)
{
  /* What a worker output from the slice does not count.  */
  rob_slot_discard_stdout (slot);

  if (!ss->chunk_data)
    {
      /* A worker searched the slice, which has no null byte, and its
         count and status hold.  If an earlier slice, or an earlier line
         in this slice, already matched in binary mode, single-threaded
         grep would have stopped before any later fatal matcher error.  */
      if (!count_matches && !slot->status)
        stream_binary_match = true;
      if (!count_matches && stream_binary_match && slot->fatal_msg)
        {
          free (slot->fatal_msg);
          slot->fatal_msg = nullptr;
        }
      return;
    }

  if (stream_binary && !count_matches && stream_binary_match)
    {
      free (slot->fatal_msg);
      slot->fatal_msg = nullptr;
      free_slice_buf_locked (ss->chunk_alloc);
      ss->chunk_alloc = nullptr;
      ss->chunk_data = nullptr;
      slot->status = true;
      ss->chunk_nls = 0;
      return;
    }

  char *beg = ss->chunk_data;
  char *lim = beg + ss->chunk_len;
  char *from = beg;
  if (!stream_binary)
    {
      char *z = memchr (beg, '\0', lim - beg);
      intmax_t boundary = ((ss->totalcc + (z - beg))
                           / stream_readsize * stream_readsize);
      if (ss->totalcc < boundary)
        {
          char *eol = memrchr (beg, eolbyte, boundary - ss->totalcc);
          if (eol)
            from = eol + 1;
        }
      stream_binary = true;
    }
  if (ss->synthetic_eol && lim - from >= 2 && lim[-2] == '\0')
    {
      --lim;
      --ss->chunk_len;
    }
  zap_nuls (from, lim, eolbyte);

  struct search_tls_state saved;
  save_search_tls (&saved);
  init_stream_slice_tls (beg, lim, ss->totalcc, stream_commit_totalnl, beg);

  intmax_t n = beg < from ? grepbuf (beg, from) : 0;
  slot->enc_error = (binary_files == BINARY_BINARY_FILES && !out_quiet
                     && encoding_error_output);
  if (!count_matches)
    {
      out_quiet = true;
      done_on_match = true;
    }
  intmax_t nb = grepbuf (from, lim);
  if (!count_matches && 0 < nb)
    stream_binary_match = true;
  slot->chunk_count = count_matches ? n + nb : 0;
  slot->status = n + nb == 0;
  ss->chunk_nls = count_newlines (beg, lim);
  slot->had_prline = task_had_prline;
  slot->had_prtext = task_had_prtext;

  restore_search_tls (&saved);

  free_slice_buf_locked (ss->chunk_alloc);
  ss->chunk_alloc = nullptr;
  ss->chunk_data = nullptr;
}

/* Finish a terminal stream slot: report whether binary mode matched
   and reset per-stream state.  POOL_MUTEX must be held.  */
static void
stream_finish_last_locked (bool *binary_match_out)
{
  *binary_match_out = stream_binary_match;
  stream_commit_totalnl = 0;
  stream_binary = stream_binary_match = false;
}

static struct rob_slot *
stream_commit_empty_last_locked (struct rob_slot *slot, void *arg,
                                 bool *binary_match_out)
{
  (void) arg;
  stream_finish_last_locked (binary_match_out);
  slot->on_commit_locked = nullptr;
  slot->on_commit_arg = nullptr;
  return slot;
}

/* Commit the deferred stream slice in SLOT (either binary or line-numbered
   with matches) and return the updated slot pointer.  POOL_MUTEX must be
   held; it may be released and re-acquired while scanning.  */
static struct rob_slot *
stream_commit_slice_locked (struct rob_slot *slot, void *arg,
                            bool *binary_match_out)
{
  struct stream_slice *ss = arg;
  if (ss->has_nul || stream_binary)
    stream_commit_binary (slot, ss);
  else if (ss->chunk_data != nullptr)
    {
      struct search_tls_state saved;
      save_search_tls (&saved);
      char *beg = ss->chunk_data;
      char *slice_lim = beg + ss->chunk_len;
      char *first_lbeg = ss->first_lbeg;
      init_stream_slice_tls (beg, slice_lim, ss->totalcc,
                             stream_commit_totalnl + ss->first_rel_nl,
                             first_lbeg);

      pthread_mutex_unlock (&pool_mutex);
      GREP_TEST_DELAY ("stream_commit_slice");
      intmax_t mcnt = grepbuf (first_lbeg, slice_lim);
      bool had_enc_err = (binary_files == BINARY_BINARY_FILES
                          && !out_quiet && encoding_error_output);
      pthread_mutex_lock (&pool_mutex);
      slot = &rob[commit_seq % ROB_CAP];
      slot->status = (mcnt == 0);
      if (mcnt > 0)
        slot->had_prtext = true;
      slot->had_prline = task_had_prline;
      slot->enc_error |= had_enc_err;

      restore_search_tls (&saved);

      free_slice_buf_locked (ss->chunk_alloc);
      ss->chunk_alloc = nullptr;
      ss->chunk_data = nullptr;
    }
  stream_commit_totalnl += ss->chunk_nls;
  ss->chunk_nls = 0;
  slot->on_commit_locked = nullptr;
  slot->on_commit_arg = nullptr;
  if (slot->is_last_chunk)
    stream_finish_last_locked (binary_match_out);
  return slot;
}

/* Execute a stream-slice task.  Return true if the ROB slot was
   directly completed under POOL_MUTEX (which remains held on return);
   return false if normal slot completion should proceed.  */
static bool
worker_run_stream_chunk (struct work_task const *task, bool *status_out,
                         intmax_t *chunk_matched_cnt_out, bool *enc_error_out)
{
  filename = label;
  bufbeg = (char *) task->chunk_data;
  buflim = (char *) task->chunk_data + task->chunk_len;
  totalcc = task->chunk_totalcc;
  totalnl = task->chunk_lineno_offset;
  lastnl = bufbeg;
  offset_width = compute_offset_width (nullptr);

  /* Whether and how a slice with a null byte is output depends on
     what precedes it, which only the committer knows; leave such a
     slice to it.  */
  if (eolbyte && binary_files != TEXT_BINARY_FILES
      && memchr (bufbeg, '\0', buflim - bufbeg))
    {
      pthread_mutex_lock (&pool_mutex);
      size_t idx = task->seq % ROB_CAP;
      struct rob_slot *slot = &rob[idx];
      struct stream_slice *ss = &stream_slices[idx];
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
      ss->has_nul = true;
      ss->chunk_alloc = (char *) (task->chunk_data - 1);
      ss->chunk_data = bufbeg;
      ss->chunk_len = task->chunk_len;
      ss->totalcc = task->chunk_totalcc;
      slot->status = true;
      slot->state = ROB_SLOT_DONE;
      rob_try_commit_locked ();
      return true;
    }

  if (out_line && !out_quiet && !count_matches && list_files == LISTFILES_NONE)
    {
      intmax_t chunk_nls = count_newlines (bufbeg, buflim);
      char *lbeg = bufbeg;
      intmax_t first_rel_nl = 0;

      if (!out_invert)
        {
          idx_t match_size;
          ptrdiff_t mo = execute (compiled_pattern, bufbeg, buflim - bufbeg,
                                  &match_size, nullptr);
          if (mo < 0 || bufbeg + mo == buflim)
            {
              pthread_mutex_lock (&pool_mutex);
              free_slice_buf_locked ((char *) (task->chunk_data - 1));
              size_t idx = task->seq % ROB_CAP;
              struct rob_slot *slot = &rob[idx];
              struct stream_slice *ss = &stream_slices[idx];
              slot->is_chunk = true;
              slot->is_last_chunk = task->is_last_chunk;
              ss->chunk_nls = chunk_nls;
              ss->chunk_alloc = nullptr;
              ss->chunk_data = nullptr;
              slot->status = true;
              slot->fatal_msg = tls_fatal_msg;
              tls_fatal_msg = nullptr;
              slot->state = ROB_SLOT_DONE;
              rob_try_commit_locked ();
              return true;
            }
          if (out_before < 0 && out_after < 0)
            {
              lbeg = bufbeg + mo;
              while (lbeg > bufbeg && lbeg[-1] != eolbyte)
                lbeg--;
              first_rel_nl = count_newlines (bufbeg, lbeg);
            }
        }

      pthread_mutex_lock (&pool_mutex);
      size_t idx = task->seq % ROB_CAP;
      struct rob_slot *slot = &rob[idx];
      struct stream_slice *ss = &stream_slices[idx];
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
      ss->chunk_nls = chunk_nls;
      ss->chunk_alloc = (char *) (task->chunk_data - 1);
      ss->chunk_data = bufbeg;
      ss->chunk_len = task->chunk_len;
      ss->first_lbeg = lbeg;
      ss->first_rel_nl = first_rel_nl;
      ss->totalcc = task->chunk_totalcc;
      slot->status = false;
      slot->state = ROB_SLOT_DONE;
      rob_try_commit_locked ();
      return true;
    }

  if (count_matches)
    {
      out_quiet = true;
      *chunk_matched_cnt_out = grepbuf (bufbeg, buflim);
      *status_out = (*chunk_matched_cnt_out == 0);
    }
  else
    {
      encoding_error_output = false;
      intmax_t lines_matched = grepbuf (bufbeg, buflim);
      *status_out = (lines_matched == 0);
      *enc_error_out = (binary_files == BINARY_BINARY_FILES && !out_quiet
                        && encoding_error_output);
    }
  return false;
}


/* Enqueue an empty terminal chunk slot for FNAME (or standard input
   if null) so that file-level summary output (-c, -L) is committed in
   sequence order.  */
static void
rob_enqueue_empty_last_chunk (char const *fname)
{
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  slot->status = true;
  slot->errseen = false;
  slot->had_prtext = false;
  slot->is_chunk = true;
  slot->is_last_chunk = true;
  slot->on_commit_locked = stream_commit_empty_last_locked;
  slot->filename = fname ? xstrdup (fname) : nullptr;
  slot->state = ROB_SLOT_DONE;
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

/* Allocate a slice buffer, prepend RESIDUE_BUF[0..RESIDUE_LEN), and read
   from STDIN_FILENO until at least one complete line is buffered or EOF/error
   is reached.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE char *
stream_read_next_slice (char const *residue_buf, size_t residue_len,
                        size_t *total_in_buf_out, bool *is_eof_out,
                        int *read_err_out)
{
  size_t slice_cap = SLICE_BUF_SIZE;
  char *chunk_alloc;
  if (residue_len < SLICE_BUF_SIZE)
    {
      pthread_mutex_lock (&pool_mutex);
      chunk_alloc = alloc_slice_buf_locked ();
      pthread_mutex_unlock (&pool_mutex);
    }
  else
    {
      while (slice_cap <= residue_len)
        if (ckd_mul (&slice_cap, slice_cap, 2))
          xalloc_die ();
      chunk_alloc = alloc_slice_buf_cap (slice_cap);
    }

  chunk_alloc[0] = eolbyte;
  char *chunk_data = chunk_alloc + 1;

  if (residue_len > 0)
    memcpy (chunk_data, residue_buf, residue_len);

  size_t total_in_buf = residue_len;
  bool is_eof = false;
  int read_err = 0;

  while (total_in_buf < slice_cap)
    {
      ssize_t nread = safe_read (STDIN_FILENO, chunk_data + total_in_buf,
                                 slice_cap - total_in_buf);
      if (nread <= 0)
        {
          if (nread < 0)
            read_err = errno;
          is_eof = true;
          break;
        }
      total_in_buf += nread;
    }

  while (!is_eof && memrchr (chunk_data, eolbyte, total_in_buf) == nullptr)
    {
      if (ckd_mul (&slice_cap, slice_cap, 2))
        xalloc_die ();
      chunk_alloc = grow_slice_buf (chunk_alloc, total_in_buf, slice_cap);
      chunk_data = chunk_alloc + 1;
      while (total_in_buf < slice_cap)
        {
          ssize_t nread = safe_read (STDIN_FILENO, chunk_data + total_in_buf,
                                     slice_cap - total_in_buf);
          if (nread <= 0)
            {
              if (nread < 0)
                read_err = errno;
              is_eof = true;
              break;
            }
          size_t old_pos = total_in_buf;
          total_in_buf += nread;
          if (memchr (chunk_data + old_pos, eolbyte, (size_t) nread) != nullptr)
            break;
        }
    }

  *total_in_buf_out = total_in_buf;
  *is_eof_out = is_eof;
  *read_err_out = read_err;
  return chunk_alloc;
}

/* Enqueue a line-aligned stdin slice [CHUNK_DATA, CHUNK_DATA + CHUNK_LEN)
   into the ROB and worker queue.  Return false if the pool terminated
   while waiting for queue space.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE bool
stream_enqueue_slice_task (char *chunk_alloc, char *chunk_data,
                           size_t chunk_len, intmax_t stream_totalcc,
                           bool chunk_is_last, bool synthetic_eol)
{
  chunk_data[chunk_len] = eolbyte;
  memset (chunk_data + chunk_len + 1, 0, uword_size);

  GREP_TEST_DELAY ("slice_enqueue");
  pthread_mutex_lock (&pool_mutex);

  rob_wait_inflight_locked (STREAM_MAX_INFLIGHT);

  uint64_t seq = producer_alloc_slot_locked ();
  size_t idx = seq % ROB_CAP;
  struct rob_slot *slot = &rob[idx];
  struct stream_slice *ss = &stream_slices[idx];
  *ss = (struct stream_slice) { .synthetic_eol = synthetic_eol };
  slot->is_chunk = true;
  slot->is_last_chunk = chunk_is_last;
  slot->on_commit_locked = stream_commit_slice_locked;
  slot->on_commit_arg = ss;
  slot->cleanup_fn = stream_release_slice_locked;
  slot->cleanup_arg = ss;
  if (chunk_is_last)
    slot->filename = label ? xstrdup (label) : nullptr;

  if (!work_queue_wait_space_locked (1))
    {
      free_slice_buf_locked (chunk_alloc);
      slot->status = true;
      slot->state = ROB_SLOT_DONE;
      rob_try_commit_locked ();
      pthread_mutex_unlock (&pool_mutex);
      return false;
    }

  struct work_task t = {
    .run_slot = worker_run_stream_chunk,
    .release_locked = stream_free_raw_locked,
    .release_arg = chunk_alloc,
    .seq = seq,
    .filename = nullptr,
    .chunk_data = chunk_data,
    .chunk_len = chunk_len,
    .chunk_totalcc = stream_totalcc,
    .chunk_lineno_offset = 0,
    .is_last_chunk = chunk_is_last,
    .shared_state = nullptr
  };
  work_queue_push_locked (&t, true);
  pthread_mutex_unlock (&pool_mutex);
  return true;
}

void
stream_slicer_stdin (void)
{
  producer_flush_batch ();
  if (pool_started)
    rob_wait_all_committed ();
  stream_readsize = ALIGN_TO (GOOD_READSIZE_MIN, pagesize);
#ifdef F_GETPIPE_SZ
  int pipe_size = fcntl (STDIN_FILENO, F_GETPIPE_SZ);
  if (0 < pipe_size)
    stream_readsize = MIN (stream_readsize, pipe_size);
#endif
#ifdef F_SETPIPE_SZ
  /* Fewer, larger reads keep the slices coming.  This changes how far
     the writer can get ahead of grep, which matters little here, as
     the slicer reads ahead anyway.  */
  fcntl (STDIN_FILENO, F_SETPIPE_SZ, 1024 * 1024);
#endif
  ensure_pool ();

  size_t residue_cap = 64 * 1024;
  char *residue_buf = xmalloc (residue_cap);
  size_t residue_len = 0;
  intmax_t stream_totalcc = 0;

  while (true)
    {
      size_t total_in_buf = 0;
      bool is_eof = false;
      int read_err = 0;
      char *chunk_alloc = stream_read_next_slice (residue_buf, residue_len,
                                                  &total_in_buf, &is_eof,
                                                  &read_err);
      char *chunk_data = chunk_alloc + 1;
      size_t chunk_len = 0;
      size_t next_residue = 0;
      bool synthetic_eol = false;

      if (read_err != 0)
        {
          char const *last_eol = (total_in_buf > 0
                                  ? memrchr (chunk_data, eolbyte, total_in_buf)
                                  : nullptr);
          chunk_len = last_eol ? (size_t) (last_eol + 1 - chunk_data) : 0;
          next_residue = 0;
        }
      else if (total_in_buf == 0)
        {
          pthread_mutex_lock (&pool_mutex);
          free_slice_buf_locked (chunk_alloc);
          pthread_mutex_unlock (&pool_mutex);
          rob_enqueue_empty_last_chunk (label);
          break;
        }
      else if (is_eof)
        {
          if (total_in_buf > 0 && chunk_data[total_in_buf - 1] != eolbyte)
            {
              chunk_data[total_in_buf] = eolbyte;
              total_in_buf++;
              synthetic_eol = true;
            }
          chunk_len = total_in_buf;
          next_residue = 0;
        }
      else
        {
          char const *last_eol = memrchr (chunk_data, eolbyte, total_in_buf);
          chunk_len = last_eol + 1 - chunk_data;
          next_residue = total_in_buf - chunk_len;
        }

      if (next_residue > 0)
        {
          if (next_residue > residue_cap)
            {
              if (ckd_add (&residue_cap, next_residue, 4096))
                xalloc_die ();
              residue_buf = xrealloc (residue_buf, residue_cap);
            }
          memcpy (residue_buf, chunk_data + chunk_len, next_residue);
        }
      residue_len = next_residue;

      if (chunk_len > 0)
        {
          bool chunk_is_last = (is_eof && read_err == 0);
          if (!stream_enqueue_slice_task (chunk_alloc, chunk_data, chunk_len,
                                          stream_totalcc, chunk_is_last,
                                          synthetic_eol))
            break;
          stream_totalcc += chunk_len;
        }
      else
        {
          pthread_mutex_lock (&pool_mutex);
          free_slice_buf_locked (chunk_alloc);
          pthread_mutex_unlock (&pool_mutex);
        }

      if (read_err != 0)
        {
          if (!suppress_errors)
            producer_enqueue_error (read_err,
                                    label ? label : _("(standard input)"));
          else
            producer_enqueue_errseen ();
          rob_enqueue_empty_last_chunk (label);
        }

      if (is_eof)
        break;
    }

  free (residue_buf);
  if (pool_started)
    rob_wait_all_committed ();
}

