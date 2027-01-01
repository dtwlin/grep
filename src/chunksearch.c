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

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined __AVX2__
# include <immintrin.h>
#endif

#include "system.h"
#include "chunksearch.h"
#include "fcntl-safer.h"
#include "filesearch.h"
#include "grep-test-hooks.h"
#include "grep-tunables.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "parallel.h"
#include "xalloc.h"

enum chunk_mode
{
  CHUNK_MODE_STATELESS,
  CHUNK_MODE_COUNT,
  CHUNK_MODE_LINE_NUMBER
};

struct chunk_match
{
  char const *line_beg;
  char const *line_end;
  intmax_t rel_nl;
};

struct chunk_match_list
{
  struct chunk_match *v;
  size_t n;
  size_t cap;
};

struct chunk_file_state
{
  char *base_addr;
  size_t base_size;
  char *mmap_data;
  size_t mmap_size;
  size_t file_size;
  int file_desc;
  bool close_fd;
  char const *fname;
  bool fname_allocated;
  size_t num_chunks;
  size_t *bounds;

  _Atomic size_t chunks_completed;
  _Atomic intmax_t total_count;
  _Atomic bool has_match;
  _Atomic size_t first_match_chunk;

  /* Whether some chunk contains a null byte.  Single-threaded grep
     then treats the rest of the file as binary from a point that
     depends on where its read buffers end, so the file is searched
     sequentially instead.  In the modes that search each chunk in a
     single pass, the chunks' slots must not be committed before that
     is decided: CHUNKS_DONE counts the filled slots, which start at
     FIRST_SEQ, and DECIDED tells whether they are final.  These three
     are protected by pool_mutex.  */
  _Atomic bool has_nul;
  _Atomic bool has_fatal;
  size_t chunks_done;
  bool decided;
  uint64_t first_seq;

  pthread_mutex_t done_mutex;
  pthread_cond_t done_cv;

  intmax_t *chunk_nls;
  intmax_t *prefix_nls;
  bool *chunk_has_matches;

  struct chunk_match_list *chunk_matches;
  size_t chunk_matches_len;
  _Atomic size_t match_total;
  size_t match_cap;
  _Atomic bool match_overflow;
  bool use_cached_matches;
  int offset_width;
};

/* Return true if chunk tasks of the file of STATE should still check
   for null bytes.  */
static bool
chunk_nul_check (struct chunk_file_state *state)
{
  return (eolbyte && binary_files != TEXT_BINARY_FILES
          && !atomic_load_explicit (&state->has_nul, memory_order_relaxed));
}

/* Note that the file of STATE contains a null byte.  */
static void
chunk_note_nul (struct chunk_file_state *state)
{
  atomic_store_explicit (&state->has_nul, true, memory_order_relaxed);
}

/* Return the number of lines in the chunk [BEG, LIM) of the file of
   STATE, and note whether the chunk contains a null byte.  */
static idx_t
chunk_count_newlines (char const *beg, char const *lim,
                      struct chunk_file_state *state)
{
  if (!chunk_nul_check (state))
    return count_newlines (beg, lim);

  idx_t newlines = 0;
  bool nul = false;
#if defined __AVX2__
  if (lim - beg >= 128)
    {
      /* Count line ends as count_newlines does, and track the least
         byte seen, which is zero if there is a null byte.  */
      __m256i match_eol = _mm256_set1_epi8 (eolbyte);
      __m256i least = _mm256_set1_epi8 (-1);
      while (lim - beg >= 128)
        {
          __m256i v0 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 0));
          __m256i v1 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 32));
          __m256i v2 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 64));
          __m256i v3 = _mm256_loadu_si256 ((__m256i const *) (void const *) (beg + 96));
          unsigned int m0 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v0, match_eol));
          unsigned int m1 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v1, match_eol));
          unsigned int m2 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v2, match_eol));
          unsigned int m3 = _mm256_movemask_epi8 (_mm256_cmpeq_epi8 (v3, match_eol));
          newlines += __builtin_popcount (m0) + __builtin_popcount (m1)
                    + __builtin_popcount (m2) + __builtin_popcount (m3);
          least = _mm256_min_epu8 (least,
                                   _mm256_min_epu8 (_mm256_min_epu8 (v0, v1),
                                                    _mm256_min_epu8 (v2, v3)));
          beg += 128;
        }
      nul = (_mm256_movemask_epi8 (_mm256_cmpeq_epi8 (least,
                                                      _mm256_setzero_si256 ()))
             != 0);
    }
#endif
  newlines += count_newlines (beg, lim);
  if (nul || memchr (beg, '\0', lim - beg))
    chunk_note_nul (state);
  return newlines;
}

/* If SEARCH, search the chunk [BEG, LIM) of the file of STATE with
   grepbuf, a line-aligned piece at a time, stopping at the first match
   if DONE_ON_MATCH; and note whether the chunk contains a null byte.
   Return what grepbuf returned in total.  */
static intmax_t
chunk_grepbuf (char *beg, char *lim, struct chunk_file_state *state,
               bool search)
{
  if (eolbyte && binary_files != TEXT_BINARY_FILES
      && atomic_load_explicit (&state->has_nul, memory_order_relaxed))
    return 0;

  bool check = chunk_nul_check (state);
  intmax_t n = 0;
  for (char *p = beg; p < lim && (search || check); )
    {
      char *q = lim;
      if (CHUNK_PIECE < lim - p)
        {
          char *nl = memchr (p + CHUNK_PIECE, eolbyte,
                             lim - (p + CHUNK_PIECE));
          if (nl)
            q = nl + 1;
        }
      /* Check for null bytes before searching the piece, so matchers
         such as PCRE do not run on an unzapped run of null bytes.  */
      if (check)
        {
          if (atomic_load_explicit (&state->has_nul, memory_order_relaxed))
            return 0;
          if (memchr (p, '\0', q - p))
            {
              chunk_note_nul (state);
              return 0;
            }
        }

      bool stop = false;
      if (search)
        {
          n += grepbuf (p, q);
          if (__builtin_expect (tls_fatal_msg != nullptr, 0))
            return 0;
          stop = n && done_on_match;
        }

      if (stop)
        {
          /* Single-threaded grep stops reading here.  A null byte
             further on matters only if it would make the file not
             match.  */
          search = false;
          if (binary_files != WITHOUT_MATCH_BINARY_FILES
              && !patterns_have_nul && skip_empty_lines)
            check = false;
        }
      p = q;
    }
  return n;
}


/* Execute a Pass-1 mmap scan task for a single file chunk.  */
static void
worker_run_mmap_scan (struct work_task const *task)
{
  struct chunk_file_state *state = task->shared_state;
  size_t idx = task->chunk_idx;
  char const *cbeg = task->chunk_data;
  char const *clim = task->chunk_data + task->chunk_len;
  filename = task->filename;

  intmax_t chunk_nl = 0;
  bool has_match = false;
  bool check_nul = (eolbyte && binary_files != TEXT_BINARY_FILES);
  bool capped = (out_before < 0 && out_after < 0);
  struct chunk_match_list *ml = &state->chunk_matches[idx];
  size_t match_batch = (state->match_cap <= CHUNK_MATCH_SERIAL_MAX
                        ? 1 : 256);
  size_t match_reserved = 0;

  for (char const *tp = cbeg; tp < clim; )
    {
      char const *tq = clim;
      if (CHUNK_PIECE < clim - tp)
        {
          char const *nl = memchr (tp + CHUNK_PIECE, eolbyte,
                                   clim - (tp + CHUNK_PIECE));
          if (nl)
            tq = nl + 1;
        }

      intmax_t tile_nl_base = chunk_nl;
      chunk_nl += chunk_count_newlines (tp, tq, state);

      if ((check_nul
           && atomic_load_explicit (&state->has_nul, memory_order_relaxed))
          || atomic_load_explicit (&state->has_fatal, memory_order_relaxed))
        {
          has_match = false;
          break;
        }

      if (out_invert)
        {
          has_match = true;
          tp = tq;
          continue;
        }

      bool overflow = (capped
                       && atomic_load_explicit (&state->match_overflow,
                                                memory_order_relaxed));
      if (!has_match || !overflow)
        {
          char const *nl_cursor = tp;
          intmax_t running_nl = tile_nl_base;
          char const *p = tp;
          while (p < tq)
            {
              if (has_match && capped
                  && atomic_load_explicit (&state->match_overflow,
                                           memory_order_relaxed))
                break;

              idx_t match_size;
              ptrdiff_t mo = execute (compiled_pattern, p, tq - p,
                                      &match_size, nullptr);
              if (__builtin_expect (tls_fatal_msg != nullptr, 0))
                {
                  atomic_store_explicit (&state->has_fatal, true,
                                         memory_order_relaxed);
                  free (tls_fatal_msg);
                  tls_fatal_msg = nullptr;
                  has_match = false;
                  goto scan_done;
                }
              if (mo < 0)
                break;
              char const *b = p + mo;
              if (b == tq)
                break;
              has_match = true;

              if (capped)
                {
                  if (match_reserved == 0)
                    {
                      size_t prev = atomic_fetch_add_explicit (
                        &state->match_total, match_batch, memory_order_relaxed);
                      if (prev >= state->match_cap)
                        {
                          atomic_store_explicit (&state->match_overflow, true,
                                                 memory_order_relaxed);
                          break;
                        }
                      match_reserved = match_batch;
                    }
                  match_reserved--;
                }

              char const *lbeg = b;
              while (lbeg > tp && lbeg[-1] != eolbyte)
                lbeg--;
              char const *lend = memchr (b, eolbyte, tq - b);
              lend = lend ? lend + 1 : tq;

              if (out_line)
                {
                  running_nl += count_newlines (nl_cursor, lbeg);
                  nl_cursor = lbeg;
                }

              if (ml->n == ml->cap)
                {
                  ml->cap = ml->cap ? ml->cap * 2 : 64;
                  ml->v = xrealloc (ml->v, ml->cap * sizeof *ml->v);
                }
              ml->v[ml->n++] = (struct chunk_match) {
                .line_beg = lbeg,
                .line_end = lend,
                .rel_nl = running_nl
              };
              p = lend;
            }
        }
      tp = tq;
    }

 scan_done:
  state->chunk_nls[idx] = chunk_nl;
  state->chunk_has_matches[idx] = has_match;

  filename = nullptr;
  /* Count the chunk under DONE_MUTEX and do not touch STATE
     afterwards: once the last chunk is counted, the producer
     may go on to free STATE.  */
  pthread_mutex_lock (&state->done_mutex);
  if (atomic_fetch_add (&state->chunks_completed, 1) == state->num_chunks - 1)
    pthread_cond_signal (&state->done_cv);
  pthread_mutex_unlock (&state->done_mutex);
  GREP_TEST_DELAY ("mmap_scan_done");
}


/* Execute a TASK_TYPE_CHUNK task on a regular file mmap slice.  */
static bool
worker_run_file_chunk (struct work_task const *task, bool *status_out,
                       intmax_t *chunk_matched_cnt_out, bool *enc_error_out)
{
  filename = task->filename;
  bufbeg = (char *) task->chunk_data;
  buflim = (char *) task->chunk_data + task->chunk_len;
  totalcc = task->chunk_totalcc;
  totalnl = task->chunk_lineno_offset;
  lastnl = (char *) task->chunk_data;
  offset_width = (task->shared_state
                  ? ((struct chunk_file_state *) task->shared_state)->offset_width
                  : 0);
  encoding_error_output = false;

  if (task->mode == CHUNK_MODE_COUNT)
    {
      struct chunk_file_state *state = task->shared_state;
      GREP_TEST_DELAY ("chunk_early_stop");
      if (atomic_load_explicit (&state->first_match_chunk,
                                memory_order_relaxed) < task->chunk_idx)
        {
          *status_out = true;

          /* With --binary-files=without-match, a null byte
             before the first match makes the file not match.  */
          if (binary_files == WITHOUT_MATCH_BINARY_FILES
              || patterns_have_nul || !skip_empty_lines)
            chunk_grepbuf (bufbeg, buflim, state, false);
        }
      else
        {
          out_quiet = true;
          intmax_t cnt = chunk_grepbuf (bufbeg, buflim, state, true);
          *chunk_matched_cnt_out = cnt;
          if (cnt > 0)
            {
              atomic_store (&state->has_match, true);
              if (exit_on_match || list_files == LISTFILES_MATCHING
                  || initial_done_on_match)
                {
                  size_t prev = atomic_load_explicit (
                    &state->first_match_chunk, memory_order_relaxed);
                  while (task->chunk_idx < prev
                         && !atomic_compare_exchange_weak_explicit (
                              &state->first_match_chunk, &prev,
                              task->chunk_idx, memory_order_relaxed,
                              memory_order_relaxed))
                    continue;
                }
            }
          *status_out = (cnt == 0);
        }
    }
  else
    {
      struct chunk_file_state *state = task->shared_state;
      intmax_t lines_matched;
      if (task->mode == CHUNK_MODE_STATELESS)
        lines_matched = chunk_grepbuf (bufbeg, buflim, state, true);
      else if (state->use_cached_matches)
        {
          struct chunk_match_list const *ml
            = &state->chunk_matches[task->chunk_idx];
          intmax_t base_nl = task->chunk_lineno_offset;
          lines_matched = 0;
          for (size_t i = 0; i < ml->n; i++)
            {
              if (outleft == 0
                  || __builtin_expect (tls_fatal_msg != nullptr, 0))
                break;
              struct chunk_match const *m = &ml->v[i];
              totalnl = base_nl + m->rel_nl;
              lastnl = (char *) m->line_beg;
              prtext ((char *) m->line_beg, (char *) m->line_end);
              lines_matched++;
            }
        }
      else
        lines_matched = grepbuf (bufbeg, buflim);
      *status_out = (lines_matched == 0);
      *enc_error_out = (!tls_fatal_msg && binary_files == BINARY_BINARY_FILES
                        && !out_quiet && encoding_error_output);
    }
  if (__builtin_expect (tls_fatal_msg != nullptr, 0))
    {
      struct chunk_file_state *state = task->shared_state;
      atomic_store_explicit (&state->has_fatal, true, memory_order_relaxed);
      free (tls_fatal_msg);
      tls_fatal_msg = nullptr;
    }
  filename = nullptr;
  return false;
}


static void
cleanup_chunk_file_state (void *arg)
{
  struct chunk_file_state *state = arg;
  if (!state)
    return;

  void *map_addr = (state->base_addr && state->base_addr != MAP_FAILED)
                   ? state->base_addr : state->mmap_data;
  size_t map_size = (state->base_addr && state->base_addr != MAP_FAILED)
                    ? state->base_size : state->mmap_size;

  filemap_release (map_addr, map_size, state->mmap_size);

  if (state->close_fd && state->file_desc >= 0)
    close (state->file_desc);
  else if (!state->close_fd && state->file_desc >= 0)
    {
      if (!exit_on_match)
        lseek (state->file_desc, state->file_size, SEEK_SET);
    }

  free (state->bounds);
  free (state->chunk_nls);
  free (state->prefix_nls);
  free (state->chunk_has_matches);
  if (state->chunk_matches)
    {
      for (size_t k = 0; k < state->chunk_matches_len; k++)
        free (state->chunk_matches[k].v);
      free (state->chunk_matches);
    }
  if (state->fname_allocated)
    free ((char *) state->fname);

  pthread_mutex_destroy (&state->done_mutex);
  pthread_cond_destroy (&state->done_cv);

  free (state);
}

/* Search the file of STATE, named FNAME, as single-threaded grep
   would, into the buffers of the current thread, and return its
   status.  This is for the rare files whose output depends on how
   single-threaded grep happens to divide its input into buffers.  */
static bool
chunk_search_sequentially (struct chunk_file_state *state, char const *fname)
{
  char const *saved_filename = filename;
  filename = fname;
  bool status = grepdesc (state->file_desc, true);
  if (state->close_fd)
    state->file_desc = -1;  /* grepdesc closed it.  */
  filename = saved_filename;
  return status;
}

/* Search the file of STATE sequentially into SLOT, as for
   rob_search_deferred.  */
static void
chunk_search_to_slot (struct chunk_file_state *state, struct rob_slot *slot)
{
  struct search_tls_state saved;
  save_search_tls (&saved);
  tls_out = tls_err = tls_big = (struct membuf) { .data = nullptr };
  tls_fatal_msg = nullptr;
  buffering_enabled = true;
  defer_fatal_errors = true;
  task_reset ();
  slot->status = chunk_search_sequentially (state, state->fname);
  rob_capture_tls_output (slot);
  restore_search_tls (&saved);
}

/* Queue the results of a sequential search of the file of STATE, named
   FNAME.  */
static void
chunk_sequential_to_rob (char const *fname, struct chunk_file_state *state)
{
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  slot->cleanup_fn = cleanup_chunk_file_state;
  slot->cleanup_arg = state;
  slot->filename = xstrdup (fname);
  pthread_mutex_unlock (&pool_mutex);

  chunk_search_to_slot (state, slot);

  pthread_mutex_lock (&pool_mutex);
  slot->state = ROB_SLOT_DONE;
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

/* Note that the slot of one more chunk of the file of STATE is filled,
   in a mode that searches each chunk in a single pass.  When all are,
   decide whether the file must be searched sequentially; if so, do it
   and let the last slot hold the results instead of the chunks'.
   pool_mutex must be held; it is released while searching.  */
static void
chunk_slot_done_locked (struct chunk_file_state *state)
{
  if (++state->chunks_done < state->num_chunks)
    return;

  bool has_nul = atomic_load_explicit (&state->has_nul, memory_order_relaxed);
  bool has_fatal = atomic_load_explicit (&state->has_fatal,
                                         memory_order_relaxed);
  if (has_nul || has_fatal)
    {
      if (has_nul)
        GREP_TEST_ROUTE (CHUNK_NUL_RESEARCH, state->fname);
      struct rob_slot *result = xzalloc (sizeof *result);
      pthread_mutex_unlock (&pool_mutex);
      GREP_TEST_DELAY ("chunk_nul_research");
      chunk_search_to_slot (state, result);
      pthread_mutex_lock (&pool_mutex);

      for (size_t k = 0; k < state->num_chunks; k++)
        {
          struct rob_slot *s = &rob[(state->first_seq + k) % ROB_CAP];
          rob_slot_discard_output (s);
          s->status = true;
          s->chunk_count = 0;
          s->is_chunk = s->is_last_chunk = false;
        }
      struct rob_slot *last
        = &rob[(state->first_seq + state->num_chunks - 1) % ROB_CAP];
      rob_slot_move_output (last, result);
      free (result);
    }

  state->decided = true;
}

static void
chunk_slot_done_cb (void *arg)
{
  chunk_slot_done_locked (arg);
}

static void
format_context_matches_to_rob (char const *fname,
                               struct chunk_file_state *state,
                               size_t total_matches)
{
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  slot->is_chunk = true;
  slot->is_last_chunk = true;
  slot->cleanup_fn = cleanup_chunk_file_state;
  slot->cleanup_arg = state;
  slot->filename = xstrdup (fname);

  if (total_matches == 0)
    {
      slot->status = true;
      slot->state = ROB_SLOT_DONE;
      rob_try_commit_locked ();
      pthread_mutex_unlock (&pool_mutex);
      return;
    }

  struct search_tls_state saved;
  save_search_tls (&saved);
  membuf_init (&tls_out, 64 * 1024);
  tls_err = tls_big = (struct membuf) { .data = nullptr };
  tls_fatal_msg = nullptr;
  buffering_enabled = true;
  defer_fatal_errors = true;
  task_reset ();
  filename = fname;
  bufbeg = state->mmap_data;
  buflim = state->mmap_data + state->mmap_size;
  lastnl = bufbeg;
  totalnl = 0;
  offset_width = state->offset_width;
  encoding_error_output = false;

  bool stopped = false;
  for (size_t ck = 0; ck < state->num_chunks && !stopped; ++ck)
    {
      struct chunk_match_list const *ml = &state->chunk_matches[ck];
      for (size_t i = 0; i < ml->n; ++i)
        {
          if (outleft == 0 || __builtin_expect (tls_fatal_msg != nullptr, 0))
            {
              stopped = true;
              break;
            }
          struct chunk_match const *m = &ml->v[i];
          if (!out_quiet && pending > 0)
            {
              prpending ((char *) m->line_beg);
              if (__builtin_expect (tls_fatal_msg != nullptr, 0))
                {
                  stopped = true;
                  break;
                }
            }

          if (out_line && !out_invert)
            {
              intmax_t match_nl = state->prefix_nls[ck] + m->rel_nl;
              char const *bp = lastout ? lastout : bufbeg;
              char const *p = m->line_beg;
              intmax_t k = 0;
              if (!out_quiet)
                {
                  for (; k < out_before && p > bp; ++k)
                    do
                      --p;
                    while (p[-1] != eolbyte);
                }
              if (lastnl < p)
                {
                  totalnl = match_nl - k;
                  lastnl = p;
                }
            }

          prtext ((char *) m->line_beg, (char *) m->line_end);
        }
    }
  if (pending > 0 && !__builtin_expect (tls_fatal_msg != nullptr, 0))
    prpending (buflim);

  bool status = false;
  if ((0 <= out_before || 0 <= out_after) && encoding_error_output)
    {
      /* After omitting a line with an encoding error, single-threaded
         grep prints context lines that depend on where its read buffers
         happen to end.  Search the file as it does.  */
      GREP_TEST_ROUTE (CHUNK_ENC_SEQUENTIAL, fname);
      task_reset ();
      pthread_mutex_unlock (&pool_mutex);
      GREP_TEST_DELAY ("chunk_enc_seq");
      status = chunk_search_sequentially (state, fname);
      pthread_mutex_lock (&pool_mutex);
    }
  else
    {
      task_had_prtext = true;
      if (!tls_fatal_msg && binary_files == BINARY_BINARY_FILES && !out_quiet
          && encoding_error_output)
        task_error (0, _("%s: binary file matches"), fname);
    }

  slot->status = status;
  rob_capture_tls_output (slot);
  restore_search_tls (&saved);
  slot->state = ROB_SLOT_DONE;

  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}


static void
chunked_fallback_enqueue (int fd, bool close_fd, char const *fname)
{
  GREP_TEST_ROUTE (CHUNK_FALLBACK, fname);
  if (close_fd)
    {
      close (fd);
      producer_enqueue_file (fname, true, true);
    }
  else
    producer_enqueue_stdin ();
}

/* Enqueue all chunks of STATE in a single-pass mode (CHUNK_MODE_COUNT
   or CHUNK_MODE_STATELESS).  */
static inline void
enqueue_single_pass_chunks (struct chunk_file_state *state,
                            char const *fname, enum chunk_mode mode)
{
  size_t num_chunks = state->num_chunks;
  size_t const *bounds = state->bounds;
  char *data = state->mmap_data;

  for (size_t k = 0; k < num_chunks; ++k)
    {
      size_t c_beg = bounds[k];
      size_t c_end = bounds[k + 1];
      bool is_last = (k == num_chunks - 1);

      GREP_TEST_DELAY ("chunk_enqueue");
      pthread_mutex_lock (&pool_mutex);
      uint64_t seq = producer_alloc_slot_locked ();
      struct rob_slot *slot = &rob[seq % ROB_CAP];
      slot->is_chunk = true;
      slot->is_last_chunk = is_last;
      slot->gate_decided = &state->decided;
      slot->on_done_locked = chunk_slot_done_cb;
      slot->on_done_arg = state;
      if (k == 0)
        state->first_seq = seq;
      if (is_last)
        {
          slot->cleanup_fn = cleanup_chunk_file_state;
          slot->cleanup_arg = state;
          slot->filename = xstrdup (fname);
        }

      if (!work_queue_wait_space_locked (1))
        {
          slot->status = true;
          slot->is_last_chunk = true;
          slot->cleanup_fn = cleanup_chunk_file_state;
          slot->cleanup_arg = state;
          if (!slot->filename)
            slot->filename = xstrdup (fname);
          state->num_chunks = k + 1;
          slot->state = ROB_SLOT_DONE;
          chunk_slot_done_locked (state);
          rob_try_commit_locked ();
          pthread_mutex_unlock (&pool_mutex);
          return;
        }

      struct work_task t = {
        .run_slot = worker_run_file_chunk,
        .seq = seq,
        .filename = (char *) state->fname,
        .mode = mode,
        .chunk_data = data + c_beg,
        .chunk_len = c_end - c_beg,
        .chunk_totalcc = c_beg,
        .chunk_lineno_offset = 0,
        .is_last_chunk = is_last,
        .chunk_idx = k,
        .shared_state = state
      };
      work_queue_push_locked (&t, true);
      pthread_mutex_unlock (&pool_mutex);
    }
}


/* Before starting the worker pool, try a quick 64 KiB pread on FD for
   uninverted -q so an immediate match at the start of a large file can
   exit in < 1 ms without spinning up worker threads.  */
static void
chunk_try_early_quiet_match (int fd, char const *fname, struct stat *st)
{
  char const *saved_filename = filename;
  filename = fname;
  char prebuf[GOOD_READSIZE_MIN + 2 + sizeof (uword)];
  prebuf[0] = eolbyte;
  ssize_t n;
  do
    n = pread (fd, prebuf + 1, GOOD_READSIZE_MIN, 0);
  while (n < 0 && errno == EINTR);
  seek_failed = false;
  if (n > 0
      && (!eolbyte || binary_files == TEXT_BINARY_FILES
          || (!patterns_have_nul
              && memchr (prebuf + 1, '\0', n) == nullptr
              && (binary_files != WITHOUT_MATCH_BINARY_FILES
                  || !file_must_have_nulls (n, fd, st)))))
    {
      char *lim = memrchr (prebuf + 1, eolbyte, n);
      if (lim)
        {
          idx_t scan_len = (lim + 1) - (prebuf + 1);
          memset (lim + 1, 0, uword_size);
          idx_t msize = 0;
          ptrdiff_t off = execute (compiled_pattern, prebuf + 1, scan_len,
                                   &msize, nullptr);
          if (off >= 0 && off < scan_len)
            {
              atomic_store (&skip_clean_up_stdout, true);
              exit (EXIT_SUCCESS);
            }
        }
    }
  filename = saved_filename;
}


static bool
chunk_mmap_file_with_sentinels (int fd, bool close_fd, char const *fname,
                                struct stat *st, char **base_out,
                                size_t *total_alloc_out, char **data_out,
                                size_t *effective_size_out)
{
  if (filemap_map_with_sentinels (fd, fname, st, base_out, total_alloc_out,
                                   data_out, effective_size_out))
    return true;
  chunked_fallback_enqueue (fd, close_fd, fname);
  return false;
}


/* Partition DATA[0..EFFECTIVE_SIZE) into line-aligned chunks and allocate
   its shared chunk_file_state descriptor.  */
static struct chunk_file_state *
chunk_create_state (int fd, bool close_fd, char const *fname,
                    struct stat const *st, char *base, size_t total_alloc,
                    char *data, size_t effective_size)
{
  int nthreads = pool_worker_count ();
  size_t eff_threads = MAX (1, nthreads);
  size_t num_chunks = MIN (eff_threads * 2, MAX_FILE_CHUNKS);
  size_t min_chunk_size = CHUNK_MIN_SIZE;
  if (effective_size / num_chunks < min_chunk_size)
    num_chunks = effective_size / min_chunk_size;
  if (num_chunks < 2)
    num_chunks = 2;

  size_t *bounds = xnmalloc (num_chunks + 1, sizeof *bounds);
  bounds[0] = 0;
  for (size_t k = 1; k < num_chunks; ++k)
    {
      size_t target = k * (effective_size / num_chunks);
      if (target <= bounds[k - 1])
        {
          bounds[k] = bounds[k - 1];
          continue;
        }
      if (target < effective_size)
        {
          char *nl = memchr (data + target, eolbyte, effective_size - target);
          bounds[k] = nl ? (size_t) (nl - data) + 1 : effective_size;
        }
      else
        bounds[k] = effective_size;
    }
  bounds[num_chunks] = effective_size;

  struct chunk_file_state *state = xzalloc (sizeof *state);
  state->base_addr = base;
  state->base_size = total_alloc;
  state->mmap_data = data;
  state->mmap_size = effective_size;
  state->file_size = (size_t) st->st_size;
  state->file_desc = fd;
  state->close_fd = close_fd;
  state->fname = xstrdup (fname);
  state->fname_allocated = true;
  state->num_chunks = num_chunks;
  state->bounds = bounds;
  state->offset_width = compute_offset_width (st);
  atomic_init (&state->chunks_completed, 0);
  atomic_init (&state->total_count, 0);
  atomic_init (&state->has_match, false);
  atomic_init (&state->first_match_chunk, SIZE_MAX);
  pthread_mutex_init (&state->done_mutex, NULL);
  pthread_cond_init (&state->done_cv, NULL);
  return state;
}

/* Dispatch Pass-1 TASK_TYPE_MMAP_SCAN tasks for all chunks in STATE, wait
   for completion, and compute the per-chunk newline prefix sums.  */
static void
chunk_run_mmap_scan_pass1 (struct chunk_file_state *state)
{
  size_t num_chunks = state->num_chunks;
  size_t const *bounds = state->bounds;
  char *data = state->mmap_data;

  state->chunk_nls = xnmalloc (num_chunks, sizeof *state->chunk_nls);
  state->prefix_nls = xnmalloc (num_chunks + 1, sizeof *state->prefix_nls);
  state->chunk_has_matches = xnmalloc (num_chunks,
                                       sizeof *state->chunk_has_matches);
  state->chunk_matches = xcalloc (num_chunks, sizeof *state->chunk_matches);
  state->chunk_matches_len = num_chunks;
  size_t density_cap = state->mmap_size / 4096;
  size_t cap = MAX ((size_t) CHUNK_MATCH_SERIAL_MAX,
                    MIN ((size_t) CHUNK_MATCH_CAP, density_cap));
  state->match_cap = (IGNORE_DUPLICATE_BRANCH_WARNING
                      (rlimit_as_limited ()
                       ? CHUNK_MATCH_SERIAL_MAX : cap));
  atomic_init (&state->match_total, 0);
  atomic_init (&state->match_overflow, false);
  state->use_cached_matches = false;

  pthread_mutex_lock (&pool_mutex);
  if (work_queue_wait_space_locked (num_chunks))
    {
      for (size_t k = 0; k < num_chunks; ++k)
        {
          struct work_task t = {
            .run_raw = worker_run_mmap_scan,
            .seq = 0,
            .filename = (char *) state->fname,
            .chunk_data = data + bounds[k],
            .chunk_len = bounds[k + 1] - bounds[k],
            .chunk_idx = k,
            .shared_state = state
          };
          work_queue_push_locked (&t, false);
        }
      work_queue_flush_locked ();
    }
  pthread_mutex_unlock (&pool_mutex);

  pthread_mutex_lock (&state->done_mutex);
  while (atomic_load (&state->chunks_completed) < num_chunks)
    pthread_cond_wait (&state->done_cv, &state->done_mutex);
  pthread_mutex_unlock (&state->done_mutex);

  state->prefix_nls[0] = 0;
  for (size_t k = 0; k < num_chunks; ++k)
    state->prefix_nls[k + 1] = state->prefix_nls[k] + state->chunk_nls[k];
}

/* Dispatch Pass-2 CHUNK_MODE_LINE_NUMBER tasks for chunks that matched
   during Pass 1, marking non-matching chunks immediately done in the ROB.  */
static void
chunk_enqueue_line_number_pass2 (struct chunk_file_state *state,
                                 char const *fname)
{
  size_t num_chunks = state->num_chunks;
  size_t const *bounds = state->bounds;
  char *data = state->mmap_data;
  bool gated = using_pcre_matcher ();

  pthread_mutex_lock (&pool_mutex);
  if (gated)
    {
      state->chunks_done = 0;
      state->decided = false;
    }
  for (size_t k = 0; k < num_chunks; ++k)
    {
      size_t c_beg = bounds[k];
      size_t c_end = bounds[k + 1];
      bool is_last = (k == num_chunks - 1);

      uint64_t seq = producer_alloc_slot_locked ();
      struct rob_slot *slot = &rob[seq % ROB_CAP];
      slot->is_chunk = true;
      slot->is_last_chunk = is_last;
      if (gated)
        {
          slot->gate_decided = &state->decided;
          slot->on_done_locked = chunk_slot_done_cb;
          slot->on_done_arg = state;
          if (k == 0)
            state->first_seq = seq;
        }
      if (is_last)
        {
          slot->cleanup_fn = cleanup_chunk_file_state;
          slot->cleanup_arg = state;
          slot->filename = xstrdup (fname);
        }

      if (!state->chunk_has_matches[k])
        {
          slot->status = true;
          slot->state = ROB_SLOT_DONE;
          if (gated)
            chunk_slot_done_locked (state);
          else
            rob_try_commit_locked ();
          continue;
        }

      if (!work_queue_wait_space_locked (1))
        {
          slot->status = true;
          slot->is_last_chunk = true;
          slot->cleanup_fn = cleanup_chunk_file_state;
          slot->cleanup_arg = state;
          if (!slot->filename)
            slot->filename = xstrdup (fname);
          slot->state = ROB_SLOT_DONE;
          if (gated)
            {
              state->num_chunks = k + 1;
              chunk_slot_done_locked (state);
            }
          break;
        }

      struct work_task t = {
        .run_slot = worker_run_file_chunk,
        .seq = seq,
        .filename = (char *) state->fname,
        .mode = CHUNK_MODE_LINE_NUMBER,
        .chunk_data = data + c_beg,
        .chunk_len = c_end - c_beg,
        .chunk_totalcc = c_beg,
        .chunk_lineno_offset = state->prefix_nls[k],
        .is_last_chunk = is_last,
        .chunk_idx = k,
        .shared_state = state
      };
      work_queue_push_locked (&t, true);
    }
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

void
chunked_grep_fd (int fd, bool close_fd, char const *fname,
                 struct stat const *st_in)
{
  producer_flush_batch ();
  struct stat st = *st_in;

  if (exit_on_match && !out_invert && !pool_started)
    {
      GREP_TEST_ROUTE (CHUNK_QUIET_PROBE, fname);
      chunk_try_early_quiet_match (fd, fname, &st);
    }
  ensure_pool ();

  if (!out_quiet && list_files == LISTFILES_NONE && 1 < max_count
      && S_ISREG (st.st_mode) && SAME_INODE (st, out_stat))
    {
      if (close_fd)
        close (fd);
      producer_enqueue_msg (0, _("%s: input file is also the output"), fname);
      producer_enqueue_errseen ();
      return;
    }

  char *base = nullptr;
  char *data = nullptr;
  size_t total_alloc = 0;
  size_t effective_size = 0;
  if (!chunk_mmap_file_with_sentinels (fd, close_fd, fname, &st,
                                       &base, &total_alloc,
                                       &data, &effective_size))
    return;

  struct chunk_file_state *state
    = chunk_create_state (fd, close_fd, fname, &st, base, total_alloc,
                          data, effective_size);

  if (count_matches || exit_on_match || list_files != LISTFILES_NONE
      || initial_done_on_match)
    {
      GREP_TEST_ROUTE (CHUNK_COUNT, fname);
      enqueue_single_pass_chunks (state, fname, CHUNK_MODE_COUNT);
      return;
    }

  if (!out_line && out_before < 0 && out_after < 0 && max_count == INTMAX_MAX)
    {
      GREP_TEST_ROUTE (CHUNK_STATELESS, fname);
      enqueue_single_pass_chunks (state, fname, CHUNK_MODE_STATELESS);
      return;
    }

  chunk_run_mmap_scan_pass1 (state);
  if (atomic_load (&state->has_nul) || atomic_load (&state->has_fatal))
    {
      if (atomic_load (&state->has_nul))
        GREP_TEST_ROUTE (CHUNK_NUL_SEQUENTIAL, fname);
      chunk_sequential_to_rob (fname, state);
      return;
    }

  size_t total_matches = 0;
  for (size_t k = 0; k < state->num_chunks; k++)
    total_matches += state->chunk_matches[k].n;
  bool overflow = atomic_load (&state->match_overflow);

  if ((0 <= out_before || 0 <= out_after)
      || (!out_invert && !overflow
          && total_matches < CHUNK_MATCH_SERIAL_MAX))
    {
      GREP_TEST_ROUTE (CHUNK_CONTEXT, fname);
      format_context_matches_to_rob (fname, state, total_matches);
      return;
    }

  state->use_cached_matches = (!out_invert && !overflow);
  GREP_TEST_ROUTE (CHUNK_LINENO, fname);
  chunk_enqueue_line_number_pass2 (state, fname);
}

void
chunked_grep_file (char const *fname, struct stat const *st_in)
{
  producer_flush_batch ();
  int oflag = (O_RDONLY | O_NOCTTY
               | (IGNORE_DUPLICATE_BRANCH_WARNING (binary ? O_BINARY : 0)));
  int fd = openat_safer (AT_FDCWD, fname, oflag);
  if (fd < 0)
    {
      if (!suppress_errors)
        producer_enqueue_error (errno, fname);
      else
        producer_enqueue_errseen ();
      return;
    }
  chunked_grep_fd (fd, true, fname, st_in);
}
