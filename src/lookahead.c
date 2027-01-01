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

/* The reader in filesearch.c alone selects and prints lines.  When it
   has read a while, worker threads look for the first line that is not
   proved clean: one that matches, has a null byte, is not in the page
   cache, is too long, or lacks its newline.  The reader skips to that
   line and goes on as if it had read the lines before it.

   Workers claim blocks of the file in file order.  A block's lines are
   those that start in it.  The reader needs the blocks up to the first
   that is not clean, but some workers may already search later ones.
   Matching a line there can take very long, and without the lookahead
   grep might never look at it, so the reader does not wait for them, and
   grep exits without them.

   Nor does the reader wait for a slow worker before that line.  Each
   worker is slow at first, because it has to start, to compile the
   pattern and to fill its matcher's tables.  So the main thread helps
   with the first block that is not done, even if a worker has claimed
   it, unless the workers are faster.  */

#include <config.h>

#include "lookahead.h"

#if HAVE_PREADV2_NOWAIT

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdckdint.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#include "system.h"
#include "filesearch.h"
#include "grep-test-hooks.h"
#include "grep-tunables.h"
#include "matcher.h"
#include "options.h"
#include "output.h"
#include "parallel.h"
#include <search.h>
#include "xalloc.h"

/* How much to read at a time past the end of a block.  */
enum { LOOK_TAIL = 4096 };

struct look_block
{
  off_t beg, end;               /* the lines proved clean, or -1 if no
                                   line start was found */
  intmax_t lines;               /* how many they are, if OUT_LINE */
  bool done;                    /* the members above are final */
};

/* The lookahead.  There is at most one per run, and workers may still
   use it after look_ahead has returned.  */
static struct
{
  int fd;
  off_t beg, end;
  idx_t nblocks;

  /* The members below change only while MU is locked.  A thread that
     searches a block looks at NDONE and STOP without that, only to give
     up early.  */
  pthread_mutex_t mu;
  pthread_cond_t main_cv;       /* signaled when look_main_has_work () */
  struct look_block *blocks;
  idx_t next;                   /* next block to claim */
  idx_t last;                   /* last block that is done */
  _Atomic idx_t ndone;          /* how many blocks are done before the
                                   first that is not */
  _Atomic idx_t stop;           /* first block known to have a line that
                                   is not clean, or NBLOCKS */
} look = { .mu = PTHREAD_MUTEX_INITIALIZER,
           .main_cv = PTHREAD_COND_INITIALIZER };

static _Thread_local char *look_mem;

/* Return this thread's buffer.  It has a newline before and room for a
   uword after its LOOK_BUFSIZE bytes, as the matchers require.  */
static char *
look_buffer (void)
{
  if (!look_mem)
    {
      look_mem = ximalloc (1 + LOOK_BUFSIZE + uword_size);
      look_mem[0] = '\n';
    }
  return look_mem + 1;
}

static void
look_free_buffer (void)
{
  free (look_mem);
  look_mem = nullptr;
}

/* Read up to N bytes at OFF, but fail rather than wait for the disk.  */
static ssize_t
look_read (char *buf, idx_t n, off_t off)
{
#ifdef GREP_TEST_HOOKS
  if (0 <= test_look_cached)
    {
      if (off < test_look_cached)
        return pread (look.fd, buf, MIN (n, test_look_cached - off), off);
      errno = EAGAIN;
      return -1;
    }
#endif
  struct iovec iov = { .iov_base = buf, .iov_len = n };
  return preadv2 (look.fd, &iov, 1, off, RWF_NOWAIT);
}

static idx_t
look_ndone (void)
{
  return atomic_load_explicit (&look.ndone, memory_order_relaxed);
}

static idx_t
look_stop (void)
{
  return atomic_load_explicit (&look.stop, memory_order_relaxed);
}

/* Search block K, using BUF, and set *R to the lines that are clean.
   Return true if all its lines are.  */
static bool
look_scan_block (idx_t k, char *buf, struct look_block *r)
{
  off_t b = k;
  b = look.beg + b * LOOK_BLOCK;
  off_t e = b + MIN (LOOK_BLOCK, look.end - b);
  bool check_nul = binary_files != TEXT_BINARY_FILES;

  /* The first line of block K > 0 follows the first newline at or after
     B - 1; the line with that newline belongs to an earlier block.  */
  bool synced = k == 0;
  off_t off = b - !synced;      /* next offset to read */
  idx_t len = 0;                /* length of the partial line in BUF */
  off_t beg = synced ? b : -1;
  *r = (struct look_block) { .beg = beg, .end = beg, .done = true };

  while (!synced || off < e || len)
    {
      /* Give up if the result is no longer needed.  */
      if (look_stop () < k || k < look_ndone ())
        return false;

      /* Read up to E, then a little at a time until the last line ends.  */
      off_t want = MIN (LOOK_BUFSIZE - len, off < e ? e - off : LOOK_TAIL);
      want = MIN (want, look.end - off);
      if (want <= 0 || (!synced && LOOK_BUFSIZE <= off - e))
        return false;
      ssize_t n;
      do
        n = look_read (buf + len, want, off);
      while (n < 0 && errno == EINTR);
      if (n <= 0)
        return false;
      off += n;

      char *p = buf;
      char *lim = buf + len + n;
      if (!synced)
        {
          char *nl = memchr (p, '\n', n);
          if (!nl)
            continue;
          synced = true;
          p = nl + 1;
          r->beg = r->end = off - (lim - p);
          if (e <= r->end)
            return true;
        }

      /* Search the complete lines from P on, or past E only the line
         that started before E, but nothing from a null byte on.  */
      bool past = e < off;
      char *end = (past ? memchr (buf + len, '\n', n)
                   : memrchr (p, '\n', lim - p));
      end = end ? end + 1 : p;
      char *nul = (check_nul
                   ? memchr (p, '\0', (past && p < end ? end : lim) - p)
                   : nullptr);
      if (nul && nul < end)
        {
          end = memrchr (p, '\n', nul - p);
          end = end ? end + 1 : p;
        }
      if (p < end)
        {
          memset (lim, 0, uword_size);
          idx_t size;
          ptrdiff_t m = execute (compiled_pattern, p, end - p, &size,
                                 nullptr);
          if (tls_fatal_msg)
            {
              free (tls_fatal_msg);
              tls_fatal_msg = nullptr;
              return false;
            }
          /* An empty match at END is not a line.  */
          bool match = 0 <= m && m < end - p;
          char *clean_end = match ? p + m : end;
          if (out_line)
            r->lines += count_newlines (p, clean_end);
          r->end += clean_end - p;
          if (match)
            return false;
        }
      if (nul)
        return false;
      if (past && p < end)
        return true;
      len = lim - end;
      memmove (buf, end, len);
    }

  return true;
}

/* Whether the first line that is not clean is known, or that there is
   none.  Call this with look.mu locked.  */
static bool
look_known (void)
{
  return look_stop () < look_ndone () || look_ndone () == look.nblocks;
}

/* Whether the main thread has something to do.  Either the first block
   that is not done has a slow worker, as the others have got a whole round
   ahead of it.  Or the workers have nothing left to claim, which is also
   true if look_known ().  Call this with look.mu locked.  */
static bool
look_main_has_work (void)
{
  return (pool_target <= look.last - look_ndone ()
          || look_stop () <= look.next);
}

/* Unlock look.mu after a change, and wake the main thread if it has
   something to do.  */
static void
look_unlock (void)
{
  if (look_main_has_work ())
    pthread_cond_signal (&look.main_cv);
  pthread_mutex_unlock (&look.mu);
}

/* Claim a block for a worker, and return it, or -1 if no block that the
   reader might need is left.  */
static idx_t
look_claim_block (void)
{
  pthread_mutex_lock (&look.mu);
  idx_t k = look.next < look_stop () ? look.next++ : -1;
  look_unlock ();
  return k;
}

/* Record the result R for block K, and whether all its lines are clean,
   unless another thread was faster.  Return true if none was.  */
static bool
look_finish_block (idx_t k, struct look_block const *r, bool clean)
{
  pthread_mutex_lock (&look.mu);
  bool first = !look.blocks[k].done;
  if (first)
    {
      look.blocks[k] = *r;
      look.last = MAX (look.last, k);
      if (!clean && k < look_stop ())
        atomic_store_explicit (&look.stop, k, memory_order_relaxed);
      idx_t n = look_ndone ();
      while (n < look.nblocks && look.blocks[n].done)
        n++;
      atomic_store_explicit (&look.ndone, n, memory_order_relaxed);
    }
  look_unlock ();
  return first;
}

/* Return the first block that is not done, for the main thread to
   search, or -1 if the reader does not need it.  All lines before that
   block are clean.  If WAIT, first wait until the main thread has
   something to do.  */
static idx_t
look_needed_block (bool wait)
{
  pthread_mutex_lock (&look.mu);
  while (wait && !look_main_has_work ())
    pthread_cond_wait (&look.main_cv, &look.mu);
  idx_t k = look_known () ? -1 : look_ndone ();
  look.next = MAX (look.next, k + 1);
  pthread_mutex_unlock (&look.mu);
  return k;
}

static void
look_worker_entry (_GL_UNUSED struct work_task const *task)
{
  GREP_TEST_DELAY ("look_enter");
  char *buf = look_buffer ();
  for (idx_t k; 0 <= (k = look_claim_block ()); )
    {
      GREP_TEST_DELAY (k == 1 ? "look_second_block" : "look_block");
      struct look_block r;
      bool clean = look_scan_block (k, buf, &r);
      look_finish_block (k, &r, clean);
    }
}

/* Search the lines of FD, with status ST, from offset BEG on, which
   starts a line, with up to pool_target worker threads.  Set *RES to
   what is proved clean.  Return false if this was not tried.  FD's
   offset does not change.  */
bool
look_ahead (int fd, struct stat const *st, off_t beg,
            struct lookahead_result *res)
{
  if (! (S_ISREG (st->st_mode) && LOOK_FILE_MIN <= st->st_size
         && 2 * LOOK_BLOCK <= st->st_size - beg
         && !ckd_add (&look.nblocks,
                      (st->st_size - beg - 1) / LOOK_BLOCK, 1)))
    return false;

  /* Workers may outlast this function, so they get their own descriptor
     and never have to give back LOOK.BLOCKS.  */
  look.blocks = calloc (look.nblocks, sizeof *look.blocks);
  if (!look.blocks)
    return false;
  look.fd = fcntl (fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
  if (look.fd < 0)
    return false;
  look.beg = beg;
  look.end = st->st_size;
  atomic_store_explicit (&look.stop, look.nblocks, memory_order_relaxed);

  /* Search blocks here, too, as long as this thread is faster than the
     workers, and later when one of them is slow.  All lines before such a
     block are clean, so this thread never gets stuck past the match, and
     may report a fatal error at once: the reader would get to that line,
     too.  */
  char *buf = look_buffer ();
  bool first = true;
  for (idx_t k; 0 <= (k = look_needed_block (!first)); )
    {
      struct look_block r;
      bool clean = look_scan_block (k, buf, &r);
      first = look_finish_block (k, &r, clean);

      /* Starting threads would be a waste if the first block has the
         match or is not cached.  */
      if (clean && k == 0)
        {
          GREP_TEST_ROUTE (LOOKAHEAD, input_filename ());
          pool_add_worker_cleanup (look_free_buffer);
          ensure_pool ();
          pool_recruit_workers (pool_target, look_worker_entry, 0);
          GREP_TEST_DELAY ("look_main");
        }
    }
  look_free_buffer ();

  *res = (struct lookahead_result) { .resume = beg };
  pthread_mutex_lock (&look.mu);
  for (idx_t k = 0; k < look_ndone () && k <= look_stop (); k++)
    {
      /* Each block starts where the one before it ended, unless the
         file has changed between the two searches.  */
      struct look_block const *r = &look.blocks[k];
      if (r->beg != res->resume)
        break;
      res->resume = r->end;
      res->newlines += r->lines;
    }
  pthread_mutex_unlock (&look.mu);
  return true;
}

#endif /* HAVE_PREADV2_NOWAIT */
