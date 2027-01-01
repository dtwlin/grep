/* Worker pool and reorder buffer of grep.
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
# include <sched.h>
#endif

#include "system.h"
#include "die.h"
#include "filesearch.h"
#include "grep-test-hooks.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "parallel.h"
#include <search.h>
#include "xalloc.h"

/* Without GREP_THREADS, use as many threads as there are usable
   processors, but at most this many.  With 32 threads instead of 16,
   traversals of a Linux source tree took 5-21% less time and searches
   of a 1.4 GB file 14-19% less on a machine with 64 cores and 128
   hardware threads; on 32 of those cores (64 hardware threads) the
   savings were 18-24% and 9-14%.  More than 32 threads slowed
   traversals down on both.  */
enum { DEFAULT_MAX_THREADS = 32 };

/* Number of threads to use.  */
int
get_num_threads (void)
{
  char const *env = getenv ("GREP_THREADS");
  if (env && *env)
    {
      char *end;
      long val = strtol (env, &end, 10);
      if (*end == '\0' && val > 0)
        return (int) MIN (val, 256);
    }

#if defined CPU_COUNT
  cpu_set_t set;
  CPU_ZERO (&set);
  if (sched_getaffinity (0, sizeof set, &set) == 0)
    {
      int count = CPU_COUNT (&set);
      if (count > 0)
        return MIN (count, DEFAULT_MAX_THREADS);
    }
#endif

#if defined _SC_NPROCESSORS_ONLN
  long n = sysconf (_SC_NPROCESSORS_ONLN);
  if (n > 0)
    return (int) MIN (n, DEFAULT_MAX_THREADS);
#endif

  return 1;
}

struct rob_slot rob[ROB_CAP];
static uint64_t next_seq;
uint64_t commit_seq;

static struct work_task work_queue[WORK_QUEUE_CAP];
static size_t q_head;
static size_t q_tail;
static size_t q_count;

pthread_mutex_t pool_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t q_not_empty_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t q_not_full_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t rob_space_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t rob_done_cv = PTHREAD_COND_INITIALIZER;

static size_t rob_space_waiters = 0;
static size_t rob_done_waiters = 0;

static bool pool_terminate;

static atomic_int pool_nthreads;
static pthread_t *pool_threads;

/* The number of worker threads to use, and whether they have been
   started.  Workers start only when there is work for them; a
   directory traversal first runs on the main thread alone and recruits
   them only if it lasts long enough, so that small trees and early exits
   do not pay for starting and stopping threads.  */
bool pool_started;

/* Target slot count, per-slot creation flags (for ascending-order
   joins matching the binary-tree spawner), and stop signal.  */
static int pool_spawn_target;
static atomic_bool *pool_slot_created;
static atomic_bool pool_stop_spawning;

static intmax_t chunk_accumulated_count = 0;
static bool chunk_has_any_match = false;
static bool chunk_enc_error = false;
static bool chunk_quiet_exit = false;

enum { POOL_MAX_WORKER_CLEANUPS = 4 };
static void (*pool_worker_cleanups[POOL_MAX_WORKER_CLEANUPS]) (void);
static size_t pool_worker_cleanup_count;

int
pool_worker_count (void)
{
  return atomic_load (&pool_nthreads);
}

void
pool_add_worker_cleanup (void (*fn) (void))
{
  pthread_mutex_lock (&pool_mutex);
  for (size_t i = 0; i < pool_worker_cleanup_count; i++)
    if (pool_worker_cleanups[i] == fn)
      {
        pthread_mutex_unlock (&pool_mutex);
        return;
      }
  if (pool_worker_cleanup_count < POOL_MAX_WORKER_CLEANUPS)
    pool_worker_cleanups[pool_worker_cleanup_count++] = fn;
  pthread_mutex_unlock (&pool_mutex);
}

/* Free SLOT's standard output and the offsets of its big writes, and
   clear the flags that describe that output.  */
void
rob_slot_discard_stdout (struct rob_slot *slot)
{
  free (slot->stdout_buf);
  slot->stdout_buf = nullptr;
  slot->stdout_len = 0;
  free (slot->big);
  slot->big = nullptr;
  slot->nbig = 0;
  slot->enc_error = false;
  slot->had_prline = false;
  slot->had_prtext = false;
  slot->sep = false;
  slot->quiet_exit = false;
}

/* Free all of SLOT's output: its standard output as
   rob_slot_discard_stdout does, and its standard error.  */
void
rob_slot_discard_output (struct rob_slot *slot)
{
  rob_slot_discard_stdout (slot);
  free (slot->stderr_buf);
  slot->stderr_buf = nullptr;
  slot->stderr_len = 0;
  free (slot->fatal_msg);
  slot->fatal_msg = nullptr;
  slot->errseen = false;
}

/* Move the status and output of SRC, a slot outside the reorder
   buffer, into DST, whose output has been discarded.  */
void
rob_slot_move_output (struct rob_slot *dst, struct rob_slot const *src)
{
  dst->status = src->status;
  dst->errseen = src->errseen;
  dst->had_prtext = src->had_prtext;
  dst->had_prline = src->had_prline;
  dst->sep = src->sep;
  dst->quiet_exit = src->quiet_exit;
  dst->enc_error = src->enc_error;
  if (!src->stdout_buf && src->stdout_len > 0)
    memcpy (dst->inline_out, src->inline_out, src->stdout_len);
  dst->stdout_buf = src->stdout_buf;
  dst->stdout_len = src->stdout_len;
  dst->stdout_cap = src->stdout_cap;
  dst->stderr_buf = src->stderr_buf;
  dst->stderr_len = src->stderr_len;
  dst->stderr_cap = src->stderr_cap;
  dst->fatal_msg = src->fatal_msg;
  dst->big = src->big;
  dst->nbig = src->nbig;
}

/* Move the current thread's newly allocated output buffers and flags
   (some of the variables of GREP_TASK_TLS_SAVED) into SLOT.  */
void
rob_capture_tls_output (struct rob_slot *slot)
{
  slot->errseen = tls_errseen;
  slot->had_prtext = task_had_prtext;
  slot->had_prline = task_had_prline;
  slot->sep = task_sep;
  slot->quiet_exit = task_quiet_exit;
  if (tls_out.data && tls_out.len <= sizeof slot->inline_out)
    {
      memcpy (slot->inline_out, tls_out.data, tls_out.len);
      slot->stdout_buf = nullptr;
      slot->stdout_len = tls_out.len;
      slot->stdout_cap = sizeof slot->inline_out;
      membuf_free (&tls_out);
    }
  else
    {
      slot->stdout_buf = tls_out.data;
      slot->stdout_len = tls_out.len;
      slot->stdout_cap = tls_out.cap;
    }
  slot->stderr_buf = tls_err.data;
  slot->stderr_len = tls_err.len;
  slot->stderr_cap = tls_err.cap;
  slot->fatal_msg = tls_fatal_msg;
  tls_fatal_msg = nullptr;
  slot->big = CAST_ALIGNED (size_t *, tls_big.data);
  slot->nbig = tls_big.len / (2 * sizeof (size_t));
  tls_out = tls_err = tls_big = (struct membuf) { .data = nullptr };
}

/* Release all dynamic buffers and callbacks owned by SLOT and mark it
   empty.  POOL_MUTEX must be held.  */
static void
rob_free_slot_resources_locked (struct rob_slot *slot)
{
  rob_slot_discard_output (slot);

  if (slot->cleanup_fn)
    {
      slot->cleanup_fn (slot->cleanup_arg);
      slot->cleanup_fn = nullptr;
      slot->cleanup_arg = nullptr;
    }

  free (slot->filename);
  slot->filename = nullptr;
  slot->gate_decided = nullptr;
  slot->on_done_locked = nullptr;
  slot->on_done_arg = nullptr;
  slot->on_commit_locked = nullptr;
  slot->on_commit_arg = nullptr;

  slot->state = ROB_SLOT_EMPTY;
}

static bool rob_committing = false;

void
rob_try_commit_locked (void)
{
  if (rob_committing)
    return;
  rob_committing = true;

  bool saved_buffering = buffering_enabled;
  bool saved_defer = defer_fatal_errors;
  char const *saved_outer_filename = filename;
  buffering_enabled = false;
  defer_fatal_errors = false;
  bool committed_any = false;

  while (commit_seq < next_seq)
    {
      struct rob_slot *slot = &rob[commit_seq % ROB_CAP];
      if (slot->state != ROB_SLOT_DONE)
        break;
      if (slot->gate_decided && !*slot->gate_decided)
        break;

      filename = slot->filename;

      /* Group separator logic across files */
      bool want_sep = need_group_separator (slot->had_prtext, slot->sep);
      if (slot->had_prtext)
        global_used = true;

      bool stream_bin_match = false;
      if (slot->on_commit_locked)
        slot = slot->on_commit_locked (slot, slot->on_commit_arg,
                                       &stream_bin_match);

      if (slot->fatal_msg && slot->is_chunk
          && (list_files == LISTFILES_MATCHING || initial_done_on_match)
          && chunk_has_any_match)
        {
          free (slot->fatal_msg);
          slot->fatal_msg = nullptr;
        }

      bool binary_message = false;
      if (slot->is_chunk)
        {
          chunk_accumulated_count += slot->chunk_count;
          if (slot->chunk_count > 0 || !slot->status)
            chunk_has_any_match = true;
          chunk_enc_error |= slot->enc_error;
          chunk_quiet_exit |= slot->quiet_exit;

          if (slot->is_last_chunk)
            {
              if (!slot->fatal_msg)
                {
                  if (count_matches)
                    print_file_count (chunk_accumulated_count);
                  else
                    print_listed_file (!chunk_has_any_match);

                  slot->status = !chunk_has_any_match;
                  slot->quiet_exit = chunk_quiet_exit;
                  binary_message = (chunk_enc_error
                                    || (stream_bin_match
                                        && binary_files == BINARY_BINARY_FILES
                                        && !initial_out_quiet));
                }
              chunk_accumulated_count = 0;
              chunk_has_any_match = false;
              chunk_enc_error = false;
              chunk_quiet_exit = false;
            }
          else
            {
              if (count_matches || list_files != LISTFILES_NONE)
                slot->status = true;
            }
        }

      commit_output (slot->stdout_buf ? slot->stdout_buf : slot->inline_out,
                     slot->stdout_len, slot->stderr_buf, slot->stderr_len,
                     slot->big, slot->nbig, want_sep, slot->had_prline);

      if (slot->fatal_msg)
        {
          char *msg = slot->fatal_msg;
          slot->fatal_msg = nullptr;
          if (stdout_errno && slot->had_prline)
            die_write_error ();
          fflush (stdout);
          die (EXIT_TROUBLE, 0, "%s", msg);
        }

      /* Like single-threaded grep, report omitted lines once, after all
         the output of the file.  */
      if (binary_message)
        error (0, 0, _("%s: binary file matches"),
               slot->filename ? slot->filename : _("(standard input)"));

      if (line_buffered)
        fflush_errno ();

      if (stdout_errno && slot->had_prline)
        die_write_error ();

      overall_status &= slot->status;
      if (slot->errseen)
        errseen = true;

      bool quiet_exit = slot->quiet_exit;
      rob_free_slot_resources_locked (slot);
      commit_seq++;
      committed_any = true;

      if (exit_on_match && quiet_exit)
        {
          if (line_buffered)
            fflush_errno ();
          if (stdout_errno)
            die_write_error ();
          GREP_TEST_DELAY ("quiet_exit");
          atomic_store (&skip_clean_up_stdout, true);
          exit (EXIT_SUCCESS);
        }
    }

  filename = saved_outer_filename;
  buffering_enabled = saved_buffering;
  defer_fatal_errors = saved_defer;
  rob_committing = false;
  if (committed_any)
    {
      if (rob_space_waiters > 0)
        pthread_cond_broadcast (&rob_space_cv);
      if (rob_done_waiters > 0)
        pthread_cond_broadcast (&rob_done_cv);
    }
}

static void drain_queue_if_no_workers_locked (void);

void
rob_wait_inflight_locked (size_t max_inflight)
{
  while (next_seq - commit_seq >= max_inflight && !pool_terminate)
    {
      drain_queue_if_no_workers_locked ();
      rob_try_commit_locked ();
      if (next_seq - commit_seq < max_inflight)
        break;
      rob_space_waiters++;
      pthread_cond_wait (&rob_space_cv, &pool_mutex);
      rob_space_waiters--;
    }
}

uint64_t
producer_alloc_slot_locked (void)
{
  rob_wait_inflight_locked (ROB_CAP);

  uint64_t seq = next_seq++;
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  memset (slot, 0, sizeof *slot);
  slot->state = ROB_SLOT_IN_PROGRESS;
  return seq;
}

/* Wait until at least NEEDED slots are free in WORK_QUEUE, or
   POOL_TERMINATE is set.  POOL_MUTEX must be held.  Return true if
   space is available, false if terminating.  */
bool
work_queue_wait_space_locked (size_t needed)
{
  while (q_count + needed > WORK_QUEUE_CAP && !pool_terminate)
    {
      drain_queue_if_no_workers_locked ();
      rob_try_commit_locked ();
      if (q_count + needed <= WORK_QUEUE_CAP)
        break;
      pthread_cond_wait (&q_not_full_cv, &pool_mutex);
    }
  return !pool_terminate;
}

void
work_queue_push_locked (struct work_task const *task, bool signal_now)
{
  work_queue[q_tail] = *task;
  q_tail = (q_tail + 1) % WORK_QUEUE_CAP;
  q_count++;
  if (signal_now)
    pthread_cond_signal (&q_not_empty_cv);
}

void
work_queue_flush_locked (void)
{
  drain_queue_if_no_workers_locked ();
  pthread_cond_broadcast (&q_not_empty_cv);
}

/* Wait until all allocated ROB slots have been committed.
   POOL_MUTEX must be held.  */
static inline void
rob_wait_all_committed_locked (void)
{
  while (commit_seq < next_seq)
    {
      drain_queue_if_no_workers_locked ();
      rob_try_commit_locked ();
      if (commit_seq >= next_seq)
        break;
      rob_done_waiters++;
      pthread_cond_wait (&rob_done_cv, &pool_mutex);
      rob_done_waiters--;
    }
}

void
rob_wait_all_committed (void)
{
  pthread_mutex_lock (&pool_mutex);
  rob_wait_all_committed_locked ();
  pthread_mutex_unlock (&pool_mutex);
}


/* Populate ROB slot for TASK with the current worker's TLS output and
   status, then attempt to commit completed ROB slots in order.
   POOL_MUTEX must be held.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE void
rob_complete_worker_slot_locked (struct work_task const *task, bool status,
                                 intmax_t chunk_matched_cnt, bool enc_error,
                                 char *copy_out)
{
  if (task->release_locked)
    task->release_locked (task->release_arg);

  struct rob_slot *slot = &rob[task->seq % ROB_CAP];
  slot->status = status;
  slot->errseen = tls_errseen;
  slot->had_prtext = task_had_prtext;
  slot->had_prline = task_had_prline;
  slot->sep = task_sep;
  slot->quiet_exit = task_quiet_exit;
  slot->chunk_count = chunk_matched_cnt;
  slot->enc_error = enc_error;
  if (tls_big.len)
    {
      slot->big = ximemdup (tls_big.data, tls_big.len);
      slot->nbig = tls_big.len / (2 * sizeof (size_t));
    }
  if (task->run_slot)
    {
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
    }

  if (tls_out.len > 0)
    {
      if (tls_out.len <= sizeof slot->inline_out)
        {
          memcpy (slot->inline_out, tls_out.data, tls_out.len);
          slot->stdout_buf = nullptr;
          slot->stdout_len = tls_out.len;
          slot->stdout_cap = sizeof slot->inline_out;
          tls_out.len = 0;
        }
      else if (copy_out)
        {
          slot->stdout_buf = copy_out;
          slot->stdout_len = tls_out.len;
          slot->stdout_cap = tls_out.len;
          tls_out.len = 0;
        }
      else
        {
          slot->stdout_buf = tls_out.data;
          slot->stdout_len = tls_out.len;
          slot->stdout_cap = tls_out.cap;
          tls_out.data = nullptr;
          tls_out.len = 0;
          tls_out.cap = 0;
          membuf_init (&tls_out, 64 * 1024);
        }
    }

  slot->stderr_buf = nullptr;
  if (tls_err.len > 0)
    {
      slot->stderr_buf = tls_err.data;
      slot->stderr_len = tls_err.len;
      slot->stderr_cap = tls_err.cap;
      tls_err.data = nullptr;
      tls_err.len = 0;
      tls_err.cap = 0;
      membuf_init (&tls_err, 4096);
    }
  slot->fatal_msg = tls_fatal_msg;
  tls_fatal_msg = nullptr;

  slot->state = ROB_SLOT_DONE;
  if (slot->on_done_locked)
    slot->on_done_locked (slot->on_done_arg);
  rob_try_commit_locked ();
}

static void
worker_execute_task (struct work_task const *task)
{
  if (task->run_raw)
    {
      task->run_raw (task);
      pthread_mutex_lock (&pool_mutex);
      return;
    }

  task_reset ();

  bool status = true;
  intmax_t chunk_matched_cnt = 0;
  bool enc_error = false;

  if (task->run_slot)
    {
      if (task->run_slot (task, &status, &chunk_matched_cnt, &enc_error))
        return;
    }
  else
    {
      filename = task->filename;
      status = grepfile (AT_FDCWD, task->filename, task->follow,
                         task->command_line);
      free (task->filename);
      filename = nullptr;
    }

  char *copy_out = nullptr;
  if (tls_out.len > sizeof rob[0].inline_out && tls_out.len <= 32768)
    {
      copy_out = ximalloc (tls_out.len);
      memcpy (copy_out, tls_out.data, tls_out.len);
    }

  GREP_TEST_DELAY ("worker_complete");
  pthread_mutex_lock (&pool_mutex);
  rob_complete_worker_slot_locked (task, status, chunk_matched_cnt,
                                   enc_error, copy_out);
}

static void
drain_queue_if_no_workers_locked (void)
{
  while (atomic_load (&pool_nthreads) == 0 && q_count > 0 && !pool_terminate)
    {
      struct work_task task = work_queue[q_head];
      q_head = (q_head + 1) % WORK_QUEUE_CAP;
      q_count--;
      pthread_mutex_unlock (&pool_mutex);

      struct search_tls_state saved;
      save_search_tls (&saved);
      tls_out = tls_err = tls_big = (struct membuf) { .data = nullptr };
      tls_fatal_msg = nullptr;
      buffering_enabled = true;
      defer_fatal_errors = true;
      worker_execute_task (&task);
      membuf_free (&tls_out);
      membuf_free (&tls_err);
      membuf_free (&tls_big);
      free (tls_fatal_msg);
      tls_fatal_msg = nullptr;
      restore_search_tls (&saved);
    }
}

static void *
worker_thread_func (void *arg)
{
  (void) arg;

  compiled_pattern = clone_compiled_pattern ();
  buffering_enabled = true;
  defer_fatal_errors = true;
  membuf_init (&tls_out, 64 * 1024);
  membuf_init (&tls_err, 4096);

  void (*cleanups[POOL_MAX_WORKER_CLEANUPS]) (void);
  size_t ncleanups = 0;
  pthread_mutex_lock (&pool_mutex);

  while (true)
    {
      while (q_count == 0 && !pool_terminate)
        pthread_cond_wait (&q_not_empty_cv, &pool_mutex);

      if (pool_terminate && q_count == 0)
        {
          ncleanups = pool_worker_cleanup_count;
          for (size_t i = 0; i < ncleanups; i++)
            cleanups[i] = pool_worker_cleanups[i];
          pthread_mutex_unlock (&pool_mutex);
          break;
        }

      struct work_task task = work_queue[q_head];
      q_head = (q_head + 1) % WORK_QUEUE_CAP;
      q_count--;
      pthread_cond_signal (&q_not_full_cv);
      pthread_mutex_unlock (&pool_mutex);
      GREP_TEST_DELAY ("worker_dequeued");

      worker_execute_task (&task);
    }

  membuf_free (&tls_out);
  membuf_free (&tls_err);
  free (tls_fatal_msg);
  tls_fatal_msg = nullptr;
  free_worker_buffer ();
  for (size_t i = 0; i < ncleanups; i++)
    cleanups[i] ();
  membuf_free (&tls_big);
  if (compiled_pattern)
    {
      free_compiled_pattern (compiled_pattern);
      compiled_pattern = NULL;
    }
  return NULL;
}

struct producer_batch_item
{
  char *filename;
  bool follow;
  bool command_line;
};

static struct producer_batch_item producer_batch[PRODUCER_BATCH_SIZE];
static size_t producer_batch_count = 0;

void
producer_flush_batch (void)
{
  if (producer_batch_count == 0)
    return;
  ensure_pool ();

  pthread_mutex_lock (&pool_mutex);

  for (size_t i = 0; i < producer_batch_count; ++i)
    {
      if (pool_terminate)
        {
          for (size_t j = i; j < producer_batch_count; ++j)
            free (producer_batch[j].filename);
          producer_batch_count = 0;
          pthread_mutex_unlock (&pool_mutex);
          return;
        }
      uint64_t seq = producer_alloc_slot_locked ();
      if (!work_queue_wait_space_locked (1))
        {
          struct rob_slot *slot = &rob[seq % ROB_CAP];
          slot->status = true;
          slot->state = ROB_SLOT_DONE;
          rob_try_commit_locked ();
          for (size_t j = i; j < producer_batch_count; ++j)
            free (producer_batch[j].filename);
          producer_batch_count = 0;
          pthread_mutex_unlock (&pool_mutex);
          return;
        }

      struct work_task t = {
        .seq = seq,
        .filename = producer_batch[i].filename,
        .follow = producer_batch[i].follow,
        .command_line = producer_batch[i].command_line
      };
      work_queue_push_locked (&t, true);
    }

  producer_batch_count = 0;
  pthread_mutex_unlock (&pool_mutex);
}

void
producer_enqueue_file (char const *fname, bool follow, bool command_line)
{
  producer_batch[producer_batch_count].filename = xstrdup (fname);
  producer_batch[producer_batch_count].follow = follow;
  producer_batch[producer_batch_count].command_line = command_line;
  producer_batch_count++;

  if (producer_batch_count == PRODUCER_BATCH_SIZE)
    producer_flush_batch ();
}

void
producer_enqueue_stdin (void)
{
  producer_flush_batch ();
  if (pool_started)
    rob_wait_all_committed ();

  init_worker_buffer ();

  bool saved_buffering = buffering_enabled;
  bool saved_defer = defer_fatal_errors;
  buffering_enabled = false;
  defer_fatal_errors = false;
  out_quiet = initial_out_quiet;
  done_on_match = initial_done_on_match;
  file_used = false;

  bool status = grep_command_line_arg ("-");
  overall_status &= status;

  out_quiet = initial_out_quiet;
  done_on_match = initial_done_on_match;
  buffering_enabled = saved_buffering;
  defer_fatal_errors = saved_defer;
}

/* Store into SLOT the diagnostic error (0, ERRNUM, "%s", MSG) would
   output.  */
static void
slot_set_diagnostic (struct rob_slot *slot, int errnum, char const *msg)
{
  size_t len;
  char *text = diagnostic_text (errnum, msg, &len);
  struct membuf mb = { .data = nullptr };
  errrec_add (&mb, 0, false, text, len);
  free (text);
  slot->stderr_buf = mb.data;
  slot->stderr_len = mb.len;
  slot->stderr_cap = mb.cap;
}

void
producer_enqueue_error (int errnum, char const *fname)
{
  producer_flush_batch ();
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];

  slot->status = true;
  slot->errseen = true;
  slot->had_prtext = false;

  if (!suppress_errors)
    slot_set_diagnostic (slot, errnum, fname);

  slot->state = ROB_SLOT_DONE;
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}


void
producer_enqueue_msg (int errnum, char const *fmt, char const *fname)
{
  producer_flush_batch ();
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];

  slot->status = true;
  slot->errseen = false;
  slot->had_prtext = false;

  if (!suppress_errors)
    {
      char buf[1024];
      char *msg = format_message_l (buf, sizeof buf, fmt, fname);
      slot_set_diagnostic (slot, errnum, msg);
      if (msg != buf)
        free (msg);
    }

  slot->state = ROB_SLOT_DONE;
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

void
producer_enqueue_errseen (void)
{
  producer_flush_batch ();
  pthread_mutex_lock (&pool_mutex);
  uint64_t seq = producer_alloc_slot_locked ();
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  slot->status = true;
  slot->errseen = true;
  slot->had_prtext = false;
  slot->state = ROB_SLOT_DONE;
  rob_try_commit_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

/* Return the number of nodes in the binary-heap subtree rooted at ROOT
   among indices [0, TARGET).  */
static int _GL_ATTRIBUTE_CONST
pool_subtree_size (int root, int target)
{
  if (root >= target)
    return 0;
  return (1 + pool_subtree_size (2 * root + 1, target)
          + pool_subtree_size (2 * root + 2, target));
}

/* The size of a worker's stack: what the main thread usually has, because
   the matchers recurse.  Compiling a pattern goes deeper for each level of
   parentheses, and matching a repeated back-reference for each character
   of the line.  */
enum { WORKER_STACK_SIZE = 8 * 1024 * 1024 };

/* Spawn up to two binary-heap children for worker slot IDX, then enter
   the worker loop.  This cuts spawn depth from O(N) to O(log N) while
   keeping the main thread off the pthread_create critical path.  */
static void *
pool_spawner (void *arg)
{
  int idx = (int) (uintptr_t) arg;
  int target = pool_spawn_target;
  int left = 2 * idx + 1;
  if (left < target)
    {
      pthread_attr_t attr;
      pthread_attr_init (&attr);
      pthread_attr_setstacksize (&attr, WORKER_STACK_SIZE);
      int dropped = 0;
      for (int c = 0; c < 2; c++)
        {
          int child = left + c;
          if (child >= target)
            break;
          GREP_TEST_DELAY ("spawn");
          if (atomic_load_explicit (&pool_stop_spawning,
                                    memory_order_acquire))
            {
              dropped += pool_subtree_size (child, target);
              continue;
            }
          atomic_store_explicit (&pool_slot_created[child], true,
                                 memory_order_release);
          if (pthread_create (&pool_threads[child], &attr, pool_spawner,
                              (void *) (uintptr_t) child) != 0)
            {
              atomic_store_explicit (&pool_slot_created[child], false,
                                     memory_order_release);
              dropped += pool_subtree_size (child, target);
            }
        }
      pthread_attr_destroy (&attr);
      if (dropped > 0)
        {
          pthread_mutex_lock (&pool_mutex);
          atomic_fetch_sub (&pool_nthreads, dropped);
          pthread_cond_broadcast (&q_not_full_cv);
          pthread_mutex_unlock (&pool_mutex);
        }
    }
  return worker_thread_func (nullptr);
}

static void
start_worker_pool (int nthreads)
{
  pool_started = true;
  pool_spawn_target = nthreads;
  atomic_store (&pool_nthreads, nthreads);
  atomic_store (&pool_stop_spawning, false);
  pool_threads = xnmalloc (nthreads, sizeof *pool_threads);
  pool_slot_created = xcalloc (nthreads, sizeof *pool_slot_created);
  pool_terminate = false;

  pthread_attr_t attr;
  pthread_attr_init (&attr);
  pthread_attr_setstacksize (&attr, WORKER_STACK_SIZE);
  atomic_store_explicit (&pool_slot_created[0], true, memory_order_release);
  if (pthread_create (&pool_threads[0], &attr, pool_spawner, nullptr) != 0)
    {
      atomic_store_explicit (&pool_slot_created[0], false,
                             memory_order_release);
      atomic_store (&pool_nthreads, 0);
    }
  pthread_attr_destroy (&attr);
  GREP_TEST_DELAY ("pool_started");
}

/* Start the worker threads if they are not running yet.  */
void
ensure_pool (void)
{
  if (!pool_started)
    start_worker_pool (pool_target);
}

void
pool_recruit_workers (int max_workers, pool_raw_fn fn, uint64_t arg)
{
  pthread_mutex_lock (&pool_mutex);
  for (int i = 0; i < MIN (pool_worker_count (), max_workers); i++)
    {
      /* Wake a worker for each task now, not after the loop: if the
         queue fills up, only workers that take tasks make room.  */
      while (q_count >= WORK_QUEUE_CAP
             && i < MIN (pool_worker_count (), max_workers)
             && !pool_terminate)
        pthread_cond_wait (&q_not_full_cv, &pool_mutex);
      if (i >= MIN (pool_worker_count (), max_workers) || pool_terminate)
        break;
      struct work_task t = { .run_raw = fn, .seq = arg };
      work_queue_push_locked (&t, true);
    }
  pthread_mutex_unlock (&pool_mutex);
}

bool
pool_flush_for_fast_exit (void)
{
  if (!pool_started)
    return false;
  producer_flush_batch ();
  pthread_mutex_lock (&pool_mutex);
  rob_wait_all_committed_locked ();
  pthread_mutex_unlock (&pool_mutex);
  atomic_store_explicit (&pool_stop_spawning, true, memory_order_release);
  return true;
}

void
finish_worker_pool (void)
{
  producer_flush_batch ();
  if (pool_started)
    {
      pthread_mutex_lock (&pool_mutex);
      rob_wait_all_committed_locked ();

      pool_terminate = true;
      pthread_cond_broadcast (&q_not_empty_cv);
      pthread_cond_broadcast (&q_not_full_cv);
      pthread_cond_broadcast (&rob_space_cv);
      pthread_mutex_unlock (&pool_mutex);

      GREP_TEST_DELAY ("pool_join");
      /* Join in ascending slot order: every parent (i - 1) / 2 finishes
         and joins before its children's creation flags are inspected.  */
      atomic_store_explicit (&pool_stop_spawning, true, memory_order_release);
      for (int i = 0; i < pool_spawn_target; ++i)
        if (atomic_load_explicit (&pool_slot_created[i], memory_order_acquire))
          pthread_join (pool_threads[i], nullptr);

      free (pool_slot_created);
      pool_slot_created = nullptr;
      free (pool_threads);
      pool_threads = nullptr;
      pool_spawn_target = 0;
      atomic_store (&pool_nthreads, 0);
    }

  free_primary_compiled_pattern ();
}
