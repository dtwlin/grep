/* Worker pool and reorder buffer of grep.
   Copyright (C) 2026 David Lin <dtwlin@gmail.com>

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 3, or (at your option)
   any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.

   This file is #included by grep.c, so it is part of grep.c's
   translation unit and shares its static functions and variables.
   Do not compile it on its own.  Moving code between fragments can
   change inlining anywhere in the program; check every move with
   benchmarks/refactor/asmdiff.py.  */

/* Without GREP_THREADS, use as many threads as there are usable
   processors, but at most this many.  With 32 threads instead of 16,
   traversals of a Linux source tree took 5-21% less time and searches
   of a 1.4 GB file 14-19% less on a machine with 64 cores and 128
   hardware threads; on 32 of those cores (64 hardware threads) the
   savings were 18-24% and 9-14%.  More than 32 threads slowed
   traversals down on both.  */
enum { DEFAULT_MAX_THREADS = 32 };

/* Number of threads to use.  */
static int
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
  bool had_prline;              /* see TASK_HAD_PRLINE */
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

  /* If nonnull, the chunked file whose results this slot holds; the
     slot must not be committed until GATE->decided.  */
  struct chunk_file_state *gate;
  void (*cleanup_fn) (void *);
  void *cleanup_arg;
  char *filename;

  bool is_stream_chunk;
  intmax_t chunk_nls;
  char *stream_chunk_alloc;
  char *stream_chunk_data;
  size_t stream_chunk_len;
  char *stream_first_lbeg;
  intmax_t stream_first_rel_nl;
  off_t stream_totalcc;

  /* True if the slice has a null byte; the committer then searches it.  */
  bool stream_has_nul;
  /* True if stream_slicer_stdin appended a synthetic EOF eolbyte.  */
  bool stream_synthetic_eol;

  char inline_out[1024];
};

enum work_task_type
{
  TASK_TYPE_FILE,
  TASK_TYPE_CHUNK,
  TASK_TYPE_STREAM_CHUNK,
  TASK_TYPE_MMAP_SCAN,
  TASK_TYPE_WALK
};

enum chunk_mode
{
  CHUNK_MODE_STATELESS,
  CHUNK_MODE_COUNT,
  CHUNK_MODE_LINE_NUMBER
};

struct work_task
{
  enum work_task_type type;
  uint64_t seq;
  char *filename;
  bool follow;
  bool command_line;

  enum chunk_mode mode;
  char const *chunk_data;
  size_t chunk_len;
  intmax_t chunk_totalcc;
  intmax_t chunk_lineno_offset;
  bool chunk_free_data;
  bool is_last_chunk;
  size_t chunk_idx;
  void *shared_state;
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

/* Files searched in chunks are mapped at an address that is a multiple of
   CHUNK_MAP_ALIGN, the size of a PMD-level huge page on x86-64 and on
   arm64 with 4 KiB pages, so that the kernel can map each 2 MiB page
   cache folio of the file with a single page table entry.  */
enum { CHUNK_MAP_ALIGN = 2 * 1024 * 1024 };

static struct rob_slot rob[ROB_CAP];
static uint64_t next_seq;
static uint64_t commit_seq;

static struct work_task work_queue[WORK_QUEUE_CAP];
static size_t q_head;
static size_t q_tail;
static size_t q_count;

static pthread_mutex_t pool_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t q_not_empty_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t q_not_full_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t rob_space_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t rob_done_cv = PTHREAD_COND_INITIALIZER;

static size_t rob_space_waiters = 0;
static size_t rob_done_waiters = 0;

static bool pool_terminate;
static void rob_try_commit_locked (void);

static char *slice_freelist[SLICE_POOL_CAP];
static int slice_freelist_cnt = 0;
static pthread_cond_t slice_avail_cv = PTHREAD_COND_INITIALIZER;

static char *alloc_slice_buf_locked (void);
static void free_slice_buf_locked (char *ptr);
static char *grow_slice_buf (char *chunk_alloc, size_t used_len,
                             size_t new_cap);
static void cleanup_slice_freelist (void);

static atomic_int pool_nthreads;
static pthread_t *pool_threads;

/* The number of worker threads to use, and whether they have been
   started.  Workers start only when there is work for them; a
   directory traversal first runs on the main thread alone and recruits
   them only if it lasts long enough, so that small trees and early exits
   do not pay for starting and stopping threads.  */
static bool pool_started;

/* Target slot count, per-slot creation flags (for ascending-order
   joins matching the binary-tree spawner), and stop signal.  */
static int pool_spawn_target;
static atomic_bool *pool_slot_created;
static atomic_bool pool_stop_spawning;
static bool overall_status = true;

static intmax_t chunk_accumulated_count = 0;
static bool chunk_has_any_match = false;
static bool chunk_enc_error = false;
static bool chunk_quiet_exit = false;
static intmax_t stream_commit_totalnl = 0;

/* Whether the committed part of standard input read in slices contains
   a null byte, and whether a line matched after the point where
   single-threaded grep would have started treating it as binary.  */
static bool stream_binary;
static bool stream_binary_match;

/* How much a read of single-threaded grep would return from standard
   input, if the writer keeps the pipe full: its read size, or less if
   the pipe holds less.  */
static idx_t stream_readsize;

/* Output the group separator, as prtext does.  */
static void
print_group_separator (void)
{
  pr_sgr_start_if (sep_color);
  fputs_errno (group_separator);
  pr_sgr_end_if (sep_color);
  putchar_errno ('\n');
}

/* Return true if a task's output needs a leading group separator,
   given what has been output so far.  HAD_PRTEXT tells whether the task
   called prtext at all, and SEP whether its first call left the
   decision to the committer (see TASK_SEP).  Like the static variable
   USED of single-threaded grep, GLOBAL_USED becomes true after any
   prtext call, even one that output nothing.  */
static bool _GL_ATTRIBUTE_PURE
need_group_separator (bool had_prtext, bool sep)
{
  return (had_prtext && sep && (0 <= out_before || 0 <= out_after)
          && global_used && group_separator);
}

/* The size of the pieces in which exact mode replays small writes; see
   BIG_WRITE_MIN.  */
static size_t
exact_piece_size (void)
{
#ifdef __GLIBC__
  size_t bufsize = __fbufsize (stdout);
  if (BIG_WRITE_MIN <= bufsize)
    return bufsize - 1;
#endif
  return BIG_WRITE_MIN - 1;
}

/* Write OUT[FROM..TO) to standard output.  BIG[0..2*NBIG) are the
   large writes recorded while buffering, and *BIGI is the index of the
   first one not yet replayed.  */
static void
commit_stdout (char const *out, size_t from, size_t to,
               size_t const *big, size_t nbig, size_t *bigi)
{
  if (!exact_stdout)
    {
      if (from < to && !stdout_errno)
        fwrite_errno (out + from, 1, to - from);
      return;
    }
  while (from < to && !stdout_errno)
    {
      if (*bigi < nbig && big[2 * *bigi] == from)
        {
          size_t len = big[2 * *bigi + 1];
          fwrite_errno (out + from, 1, len);
          from += len;
          ++*bigi;
          continue;
        }
      size_t lim = *bigi < nbig ? MIN (to, big[2 * *bigi]) : to;
      size_t n = MIN (lim - from, exact_piece_size ());
      fwrite_errno (out + from, 1, n);
      from += n;
    }
}

/* Commit output captured by a worker: OUTLEN bytes of standard output
   at OUT, the diagnostic records ERR..ERR+ERRLEN (see struct errrec),
   and the large writes BIG[0..2*NBIG) recorded in exact mode.  Write
   each diagnostic after the output that preceded it, flushing standard
   output first, as error () does.  If SEP, output a group separator
   first.  Buffering must be disabled.  */
static void
commit_output (char const *out, size_t outlen, char const *err,
               size_t errlen, size_t const *big, size_t nbig, bool sep,
               bool had_prline)
{
  size_t pos = 0, bigi = 0;
  char const *lim = err + errlen;
  for (char const *p = err; p < lim; )
    {
      struct errrec h;
      memcpy (&h, p, sizeof h);
      char const *text = p + sizeof h;
      bool wrote_stdout = (sep && h.after_sep) || (h.outpos > pos);
      if (sep && h.after_sep)
        {
          print_group_separator ();
          sep = false;
        }
      commit_stdout (out, pos, h.outpos, big, nbig, &bigi);
      pos = h.outpos;
      if (wrote_stdout && stdout_errno && had_prline)
        die_write_error ();
      fflush (stdout);
      fwrite (text, 1, h.len, stderr);
      p = text + h.len;
    }
  bool tail_stdout = sep || (outlen > pos);
  if (sep)
    print_group_separator ();
  commit_stdout (out, pos, outlen, big, nbig, &bigi);
  if (tail_stdout && stdout_errno && had_prline)
    die_write_error ();
}

/* Reset the per-file state of the current thread before searching a
   file into its buffers.  */
static void
task_reset (void)
{
#define GREP_TLS_RESET(type, name, reset) reset;
  GREP_TASK_TLS_SAVED (GREP_TLS_RESET)
  GREP_TASK_TLS_UNSAVED (GREP_TLS_RESET)
#undef GREP_TLS_RESET
}

/* Saved thread-local search and buffering state when a thread
   temporarily switches to a nested search or stream-slice commit.  */
struct search_tls_state
{
#define GREP_TLS_FIELD(type, name, reset) type name;
  GREP_TASK_TLS_SAVED (GREP_TLS_FIELD)
#undef GREP_TLS_FIELD
};

static inline void
save_search_tls (struct search_tls_state *s)
{
#define GREP_TLS_SAVE(type, name, reset) s->name = name;
  GREP_TASK_TLS_SAVED (GREP_TLS_SAVE)
#undef GREP_TLS_SAVE
}

static inline void
restore_search_tls (struct search_tls_state const *s)
{
#define GREP_TLS_RESTORE(type, name, reset) name = s->name;
  GREP_TASK_TLS_SAVED (GREP_TLS_RESTORE)
#undef GREP_TLS_RESTORE
}

/* Free SLOT's standard output and the offsets of its big writes, and
   clear the flags that describe that output.  */
static void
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
static void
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
static void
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
static inline void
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

static struct rob_slot *stream_commit_slice_locked (struct rob_slot *slot);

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

  if (slot->stream_chunk_alloc)
    {
      free_slice_buf_locked (slot->stream_chunk_alloc);
      slot->stream_chunk_alloc = nullptr;
      slot->stream_chunk_data = nullptr;
    }

  slot->state = ROB_SLOT_EMPTY;
}

static bool rob_committing = false;

static void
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
      if (slot->gate && !slot->gate->decided)
        break;

      filename = slot->filename;

      /* Group separator logic across files */
      bool want_sep = need_group_separator (slot->had_prtext, slot->sep);
      if (slot->had_prtext)
        global_used = true;

      if (slot->is_stream_chunk)
        slot = stream_commit_slice_locked (slot);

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
                                    || (stream_binary_match
                                        && binary_files == BINARY_BINARY_FILES
                                        && !initial_out_quiet));
                }
              chunk_accumulated_count = 0;
              chunk_has_any_match = false;
              chunk_enc_error = false;
              chunk_quiet_exit = false;
              stream_commit_totalnl = 0;
              stream_binary = stream_binary_match = false;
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

static uint64_t
producer_alloc_slot_locked (void)
{
  while (next_seq - commit_seq >= ROB_CAP && !pool_terminate)
    {
      drain_queue_if_no_workers_locked ();
      rob_try_commit_locked ();
      if (next_seq - commit_seq < ROB_CAP)
        break;
      rob_space_waiters++;
      pthread_cond_wait (&rob_space_cv, &pool_mutex);
      rob_space_waiters--;
    }

  uint64_t seq = next_seq++;
  struct rob_slot *slot = &rob[seq % ROB_CAP];
  memset (slot, 0, sizeof *slot);
  slot->state = ROB_SLOT_IN_PROGRESS;
  return seq;
}

static void walk_participate (unsigned int);
static void walk_free_thread_buffers (void);

static void chunk_slot_done_locked (struct chunk_file_state *state);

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

/* Wait until at least NEEDED slots are free in WORK_QUEUE, or
   POOL_TERMINATE is set.  POOL_MUTEX must be held.  Return true if
   space is available, false if terminating.  */
static inline bool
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

static inline void
work_queue_push_locked (struct work_task const *task)
{
  work_queue[q_tail] = *task;
  q_tail = (q_tail + 1) % WORK_QUEUE_CAP;
  q_count++;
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

static inline void
rob_wait_all_committed (void)
{
  pthread_mutex_lock (&pool_mutex);
  rob_wait_all_committed_locked ();
  pthread_mutex_unlock (&pool_mutex);
}

/* Execute a Pass-1 mmap scan task for a single file chunk.  */
static inline void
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
                  size_t prev = atomic_fetch_add_explicit (
                    &state->match_total, 1, memory_order_relaxed);
                  if (prev >= state->match_cap)
                    {
                      atomic_store_explicit (&state->match_overflow, true,
                                             memory_order_relaxed);
                      break;
                    }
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

/* Execute a TASK_TYPE_STREAM_CHUNK task.  Return true if the ROB slot
   was directly completed under POOL_MUTEX (which remains held on
   return); return false if normal slot completion should proceed.  */
static inline bool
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
      struct rob_slot *slot = &rob[task->seq % ROB_CAP];
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
      slot->is_stream_chunk = true;
      slot->stream_has_nul = true;
      slot->stream_chunk_alloc = (char *) (task->chunk_data - 1);
      slot->stream_chunk_data = bufbeg;
      slot->stream_chunk_len = task->chunk_len;
      slot->stream_totalcc = task->chunk_totalcc;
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
              struct rob_slot *slot = &rob[task->seq % ROB_CAP];
              slot->is_chunk = true;
              slot->is_last_chunk = task->is_last_chunk;
              slot->is_stream_chunk = true;
              slot->chunk_nls = chunk_nls;
              slot->stream_chunk_alloc = nullptr;
              slot->stream_chunk_data = nullptr;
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
      struct rob_slot *slot = &rob[task->seq % ROB_CAP];
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
      slot->is_stream_chunk = true;
      slot->chunk_nls = chunk_nls;
      slot->stream_chunk_alloc = (char *) (task->chunk_data - 1);
      slot->stream_chunk_data = bufbeg;
      slot->stream_chunk_len = task->chunk_len;
      slot->stream_first_lbeg = lbeg;
      slot->stream_first_rel_nl = first_rel_nl;
      slot->stream_totalcc = task->chunk_totalcc;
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

/* Execute a TASK_TYPE_CHUNK task on a regular file mmap slice.  */
static inline void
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
}

/* Populate ROB slot for TASK with the current worker's TLS output and
   status, then attempt to commit completed ROB slots in order.
   POOL_MUTEX must be held.  */
static inline _GL_ATTRIBUTE_ALWAYS_INLINE void
rob_complete_worker_slot_locked (struct work_task const *task, bool status,
                                 intmax_t chunk_matched_cnt, bool enc_error,
                                 char *copy_out)
{
  if (task->chunk_free_data)
    free_slice_buf_locked ((char *) (task->chunk_data - 1));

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
  if (task->type == TASK_TYPE_CHUNK || task->type == TASK_TYPE_STREAM_CHUNK)
    {
      slot->is_chunk = true;
      slot->is_last_chunk = task->is_last_chunk;
      slot->is_stream_chunk = task->type == TASK_TYPE_STREAM_CHUNK;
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
  if (slot->gate)
    chunk_slot_done_locked (slot->gate);
  rob_try_commit_locked ();
}

static void
worker_execute_task (struct work_task const *task)
{
  if (task->type == TASK_TYPE_WALK)
    {
      walk_participate (task->seq);
      pthread_mutex_lock (&pool_mutex);
      return;
    }

  if (task->type == TASK_TYPE_MMAP_SCAN)
    {
      worker_run_mmap_scan (task);
      pthread_mutex_lock (&pool_mutex);
      return;
    }

  task_reset ();

  bool status = true;
  intmax_t chunk_matched_cnt = 0;
  bool enc_error = false;

  if (task->type == TASK_TYPE_FILE)
    {
      filename = task->filename;
      status = grepfile (AT_FDCWD, task->filename, task->follow,
                         task->command_line);
      free (task->filename);
      filename = nullptr;
    }
  else if (task->type == TASK_TYPE_STREAM_CHUNK)
    {
      if (worker_run_stream_chunk (task, &status, &chunk_matched_cnt,
                                   &enc_error))
        return;
    }
  else if (task->type == TASK_TYPE_CHUNK)
    {
      worker_run_file_chunk (task, &status, &chunk_matched_cnt,
                             &enc_error);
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

  pthread_mutex_lock (&pool_mutex);

  while (true)
    {
      while (q_count == 0 && !pool_terminate)
        pthread_cond_wait (&q_not_empty_cv, &pool_mutex);

      if (pool_terminate && q_count == 0)
        {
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
  walk_free_thread_buffers ();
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

static void ensure_pool (void);

static void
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
        .type = TASK_TYPE_FILE,
        .seq = seq,
        .filename = producer_batch[i].filename,
        .follow = producer_batch[i].follow,
        .command_line = producer_batch[i].command_line
      };
      work_queue_push_locked (&t);
      pthread_cond_signal (&q_not_empty_cv);
    }

  producer_batch_count = 0;
  pthread_mutex_unlock (&pool_mutex);
}

static void
producer_enqueue_file (char const *fname, bool follow, bool command_line)
{
  producer_batch[producer_batch_count].filename = xstrdup (fname);
  producer_batch[producer_batch_count].follow = follow;
  producer_batch[producer_batch_count].command_line = command_line;
  producer_batch_count++;

  if (producer_batch_count == PRODUCER_BATCH_SIZE)
    producer_flush_batch ();
}

static void
producer_enqueue_stdin (void)
{
  producer_flush_batch ();
  if (pool_started)
    rob_wait_all_committed ();

  if (!buffer)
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

static void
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

/* Like format_message, but with a variable argument list.  */
static char * _GL_ATTRIBUTE_FORMAT_PRINTF_STANDARD (3, 4)
format_message_l (char *buf, size_t bufsize, char const *fmt, ...)
{
  va_list ap;
  va_start (ap, fmt);
  char *msg = format_message (buf, bufsize, fmt, ap);
  va_end (ap);
  return msg;
}

static void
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

static void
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
      pthread_attr_setstacksize (&attr, 1024 * 1024);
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
  pthread_attr_setstacksize (&attr, 1024 * 1024);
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
static void
ensure_pool (void)
{
  if (!pool_started)
    start_worker_pool (pool_target);
}

static void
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
      pthread_cond_broadcast (&slice_avail_cv);
      pthread_mutex_unlock (&pool_mutex);

      GREP_TEST_DELAY ("pool_join");
      /* Join in ascending slot order: every parent (i - 1) / 2 finishes
         and joins before its children's creation flags are inspected.  */
      atomic_store_explicit (&pool_stop_spawning, true, memory_order_release);
      for (int i = 0; i < pool_spawn_target; ++i)
        if (atomic_load_explicit (&pool_slot_created[i], memory_order_acquire))
          pthread_join (pool_threads[i], nullptr);

      cleanup_slice_freelist ();

      free (pool_slot_created);
      pool_slot_created = nullptr;
      free (pool_threads);
      pool_threads = nullptr;
      pool_spawn_target = 0;
      atomic_store (&pool_nthreads, 0);
    }

  free_compiled_pattern (primary_compiled_pattern);
  primary_compiled_pattern = nullptr;
  compiled_pattern = nullptr;
}
