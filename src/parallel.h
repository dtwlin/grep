/* Worker pool, work queue, and reorder buffer of grep.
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

#ifndef GREP_PARALLEL_H
#define GREP_PARALLEL_H 1

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "grep-tunables.h"

struct rob_slot;
struct work_task;

typedef void (*pool_raw_fn) (struct work_task const *task);
typedef bool (*pool_slot_fn) (struct work_task const *task, bool *status_out,
                              intmax_t *chunk_matched_cnt_out,
                              bool *enc_error_out);
typedef struct rob_slot *(*rob_commit_fn) (struct rob_slot *slot, void *arg,
                                           bool *binary_match_out);

enum rob_slot_state
{
  ROB_SLOT_EMPTY = 0,
  ROB_SLOT_IN_PROGRESS,
  ROB_SLOT_DONE
};

struct rob_slot
{
  enum rob_slot_state state;
  bool status;
  bool errseen;
  bool had_prtext;
  bool had_prline;
  bool sep;
  bool quiet_exit;

  char *stdout_buf;
  size_t stdout_len;
  size_t stdout_cap;

  char *stderr_buf;
  size_t stderr_len;
  size_t stderr_cap;

  char *fatal_msg;

  size_t *big;
  size_t nbig;

  bool is_chunk;
  bool is_last_chunk;
  intmax_t chunk_count;

  /* True if the chunk's output omitted a line because of an encoding
     error, so that a "binary file matches" message must follow the
     output of the file's last chunk.  */
  bool enc_error;

  /* If nonnull, the slot is not committed until *GATE_DECIDED is true
     (read under POOL_MUTEX).  */
  bool const *gate_decided;
  void (*on_done_locked) (void *);
  void *on_done_arg;
  rob_commit_fn on_commit_locked;
  void *on_commit_arg;
  void (*cleanup_fn) (void *);
  void *cleanup_arg;
  char *filename;

  char inline_out[1024];
};

struct work_task
{
  pool_raw_fn run_raw;
  pool_slot_fn run_slot;
  void (*release_locked) (void *);
  void *release_arg;

  uint64_t seq;
  char *filename;
  bool follow;
  bool command_line;

  int mode;
  char const *chunk_data;
  size_t chunk_len;
  intmax_t chunk_totalcc;
  intmax_t chunk_lineno_offset;
  bool is_last_chunk;
  size_t chunk_idx;
  void *shared_state;
};

extern pthread_mutex_t pool_mutex;
extern bool pool_started;
extern struct rob_slot rob[ROB_CAP];
extern uint64_t commit_seq;

extern int get_num_threads (void);
extern int pool_worker_count (void);
extern void pool_add_worker_cleanup (void (*fn) (void));
extern void ensure_pool (void);
extern bool pool_flush_for_fast_exit (void);
extern void finish_worker_pool (void);
extern void pool_recruit_workers (int max_workers, pool_raw_fn fn,
                                  uint64_t arg);

extern bool work_queue_wait_space_locked (size_t needed);
extern void work_queue_push_locked (struct work_task const *task,
                                    bool signal_now);
extern void work_queue_flush_locked (void);

extern void rob_wait_inflight_locked (size_t max_inflight);
extern uint64_t producer_alloc_slot_locked (void);
extern void rob_try_commit_locked (void);
extern void rob_wait_all_committed (void);
extern void rob_slot_discard_stdout (struct rob_slot *slot);
extern void rob_slot_discard_output (struct rob_slot *slot);
extern void rob_slot_move_output (struct rob_slot *dst,
                                  struct rob_slot const *src);
extern void rob_capture_tls_output (struct rob_slot *slot);

extern void producer_flush_batch (void);
extern void producer_enqueue_file (char const *fname, bool follow,
                                   bool command_line);
extern void producer_enqueue_stdin (void);
extern void producer_enqueue_error (int errnum, char const *fname);
extern void producer_enqueue_msg (int errnum, char const *fmt,
                                  char const *fname);
extern void producer_enqueue_errseen (void);

#endif /* GREP_PARALLEL_H */
