/* White-box unit tests for helpers in grep.c, parallel.c, chunksearch.c,
   lookahead.c, and walk.c.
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
   along with this program.  If not, see <https://www.gnu.org/licenses/>.  */

#include <config.h>

/* Include the modules whose static helpers are tested here without
   altering production linkage or inlining.  */
#include "options.c"
#include "pattern.c"
#include "output.c"
#include "filesearch.c"
#include "parallel.c"
#include "chunksearch.c"
#include "walk.c"
#if HAVE_PREADV2_NOWAIT
/* Let the lookahead read any file, also on tmpfs, and let a test hold up
   its threads.  */
# include <sys/uio.h>
# define preadv2(fd, iov, iovcnt, offset, flags) \
    pread (fd, (iov)->iov_base, (iov)->iov_len, offset)
static void look_delay (char const *site);
# undef GREP_TEST_DELAY
# define GREP_TEST_DELAY(site) look_delay (site)
#endif
#include "lookahead.c"

#include <sys/wait.h>

#define S(lit) (lit), (idx_t) (sizeof (lit) - 1)

static int failures;

#define CHECK(cond, ...)                                       \
  do                                                           \
    {                                                          \
      if (!(cond))                                             \
        {                                                      \
          fprintf (stderr, "FAIL: " __VA_ARGS__);              \
          fputc ('\n', stderr);                                \
          failures++;                                          \
        }                                                      \
    }                                                          \
  while (0)

/* Copy SRC[0..LEN) into an exact-sized heap buffer without any trailing
   sentinel so AddressSanitizer catches over-reads.  */
static char *
exact_dup (char const *src, idx_t len)
{
  if (len < 0)
    abort ();
  char *p = malloc (len ? (size_t) len : 1);
  if (!p)
    abort ();
  if (len > 0)
    memcpy (p, src, (size_t) len);
  else
    p[0] = 0;
  return p;
}

static idx_t
scalar_count_newlines (char const *beg, char const *lim, char eol)
{
  idx_t n = 0;
  for (char const *p = beg; p < lim; p++)
    if (*p == eol)
      n++;
  return n;
}

static bool
scalar_all_zeros (char const *buf, idx_t size)
{
  for (idx_t i = 0; i < size; i++)
    if (buf[i] != 0)
      return false;
  return true;
}

/* 1. SIMD vs scalar parity for count_newlines, all_zeros, and
   chunk_count_newlines.  */
static void
test_simd_helpers (void)
{
  char raw[320];
  char const eols[2] = { '\n', '\0' };

  for (int ei = 0; ei < 2; ei++)
    {
      eolbyte = eols[ei];
      char fill = eolbyte == '\n' ? 'a' : 'b';

      /* Sweep lengths 0..257 with periodic EOLs and exact-ASan slices.  */
      for (idx_t len = 0; len <= 257; len++)
        {
          for (idx_t i = 0; i < len; i++)
            raw[i] = ((i % 7 == 0) || (i % 31 == 13)) ? eolbyte : fill;
          char *buf = exact_dup (raw, len);
          idx_t got = count_newlines (buf, buf + len);
          idx_t exp = scalar_count_newlines (buf, buf + len, eolbyte);
          CHECK (got == exp, "count_newlines eol=%d len=%td got=%td exp=%td",
                 (int) eolbyte, len, got, exp);
          free (buf);
        }

      /* Sweep unaligned offsets 0..31 and single EOL at every lane.  */
      for (idx_t off = 0; off < 32; off++)
        {
          idx_t len = 257;
          memset (raw, fill, sizeof raw);
          for (idx_t pos = 0; pos < len; pos += (pos < 160 ? 1 : 7))
            {
              raw[off + pos] = eolbyte;
              char *buf = exact_dup (raw, off + len);
              idx_t got = count_newlines (buf + off, buf + off + len);
              CHECK (got == 1, "count_newlines off=%td pos=%td got=%td",
                     off, pos, got);
              free (buf);
              raw[off + pos] = fill;
            }
        }
    }

  /* all_zeros: lengths 0..257, all-zero and single non-zero at every lane.  */
  for (idx_t len = 0; len <= 257; len++)
    {
      memset (raw, 0, (size_t) len);
      char *buf = exact_dup (raw, len);
      CHECK (all_zeros (buf, len) == scalar_all_zeros (buf, len),
             "all_zeros zero len=%td", len);
      if (len > 0)
        {
          idx_t probes[6] = { 0, len / 4, len / 2, len - 1,
                              len > 33 ? 33 : 0, len > 130 ? 130 : 0 };
          for (int p = 0; p < 6; p++)
            {
              buf[probes[p]] = 1;
              CHECK (!all_zeros (buf, len),
                     "all_zeros nonzero len=%td pos=%td", len, probes[p]);
              buf[probes[p]] = 0;
            }
        }
      free (buf);
    }
  for (idx_t off = 0; off < 32; off++)
    {
      idx_t len = 257;
      memset (raw, 0, sizeof raw);
      for (idx_t pos = 0; pos < len; pos++)
        {
          raw[off + pos] = (char) ((pos & 127) | 1);
          char *buf = exact_dup (raw, off + len);
          CHECK (!all_zeros (buf + off, len),
                 "all_zeros lane off=%td pos=%td", off, pos);
          free (buf);
          raw[off + pos] = 0;
        }
    }

  /* chunk_count_newlines: NUL detection in AVX2 lanes and scalar tail,
     and skipping NUL detection under TEXT_BINARY_FILES or eolbyte=='\0'.  */
  eolbyte = '\n';
  binary_files = BINARY_BINARY_FILES;
  for (idx_t len = 0; len <= 257; len += (len < 160 ? 1 : 9))
    {
      struct chunk_file_state st;
      memset (&st, 0, sizeof st);
      atomic_init (&st.has_nul, false);
      for (idx_t i = 0; i < len; i++)
        raw[i] = (i % 19 == 0) ? '\n' : 'x';
      char *buf = exact_dup (raw, len);
      idx_t exp = scalar_count_newlines (buf, buf + len, '\n');
      idx_t got = chunk_count_newlines (buf, buf + len, &st);
      CHECK (got == exp && !atomic_load (&st.has_nul),
             "chunk_count_newlines clean len=%td", len);
      if (len > 0)
        {
          idx_t nul_pos[3] = { 0, len / 2, len - 1 };
          for (int k = 0; k < 3; k++)
            {
              char saved = buf[nul_pos[k]];
              buf[nul_pos[k]] = '\0';
              atomic_store (&st.has_nul, false);
              idx_t exp2 = scalar_count_newlines (buf, buf + len, '\n');
              idx_t got2 = chunk_count_newlines (buf, buf + len, &st);
              CHECK (got2 == exp2 && atomic_load (&st.has_nul),
                     "chunk_count_newlines nul len=%td pos=%td",
                     len, nul_pos[k]);
              buf[nul_pos[k]] = saved;
            }
        }
      free (buf);
    }

  /* TEXT_BINARY_FILES skips NUL noting.  */
  {
    struct chunk_file_state st;
    memset (&st, 0, sizeof st);
    atomic_init (&st.has_nul, false);
    memset (raw, 'x', 200);
    raw[10] = '\n';
    raw[150] = '\0';
    binary_files = TEXT_BINARY_FILES;
    idx_t got = chunk_count_newlines (raw, raw + 200, &st);
    CHECK (got == 1 && !atomic_load (&st.has_nul),
           "chunk_count_newlines TEXT_BINARY_FILES");
    binary_files = BINARY_BINARY_FILES;
  }
}

/* 2. Buffering, membuf, exact_stdout replay, errrec interleaving, and
   ROB slot ownership helpers.  */
static void
test_buffering_and_commit (void)
{
  /* membuf_init / append / reset / free.  */
  struct membuf mb = { .data = nullptr };
  membuf_init (&mb, 16);
  membuf_append (&mb, "hello", 5);
  membuf_append (&mb, "ignored", 0);
  CHECK (mb.len == 5 && memcmp (mb.data, "hello", 5) == 0, "membuf basic");
  char big[200];
  memset (big, 'Z', sizeof big);
  membuf_append (&mb, big, sizeof big);
  CHECK (mb.len == 205 && mb.cap >= 205 && mb.data[204] == 'Z',
         "membuf grow");
  membuf_reset (&mb);
  CHECK (mb.len == 0, "membuf reset");
  membuf_free (&mb);
  CHECK (mb.data == nullptr && mb.len == 0 && mb.cap == 0, "membuf free");

  /* note_big_write threshold at BIG_WRITE_MIN (128).  */
  membuf_init (&tls_out, 64);
  membuf_init (&tls_big, 64);
  exact_stdout = false;
  note_big_write (BIG_WRITE_MIN);
  CHECK (tls_big.len == 0, "note_big_write disabled");
  exact_stdout = true;
  note_big_write (BIG_WRITE_MIN - 1);
  CHECK (tls_big.len == 0, "note_big_write below min");
  membuf_append (&tls_out, "abc", 3);
  note_big_write (BIG_WRITE_MIN);
  CHECK (tls_big.len == 2 * sizeof (size_t), "note_big_write at min");
  size_t rec[2];
  memcpy (rec, tls_big.data, sizeof rec);
  CHECK (rec[0] == 3 && rec[1] == BIG_WRITE_MIN, "note_big_write values");
  membuf_free (&tls_out);
  membuf_free (&tls_big);
  exact_stdout = false;

  /* format_message_l stack vs dynamic (>1024 B) & diagnostic_text.  */
  char sbuf[1024];
  char *m1 = format_message_l (sbuf, sizeof sbuf, "short %s", "msg");
  CHECK (m1 == sbuf && STREQ (m1, "short msg"), "format_message stack");
  char long_arg[1500];
  memset (long_arg, 'Q', sizeof long_arg - 1);
  long_arg[sizeof long_arg - 1] = '\0';
  char *m2 = format_message_l (sbuf, sizeof sbuf, "long:%s", long_arg);
  CHECK (m2 != sbuf && strlen (m2) == 5 + sizeof long_arg - 1,
         "format_message heap");
  free (m2);

  size_t dlen = 0;
  char *d0 = diagnostic_text (0, "plain msg", &dlen);
  CHECK (dlen == strlen (d0) && strstr (d0, ": plain msg\n") != nullptr,
         "diagnostic_text err=0");
  free (d0);
  char *d1 = diagnostic_text (ENOENT, "missing", &dlen);
  CHECK (dlen == strlen (d1) && strstr (d1, ": missing: ") != nullptr,
         "diagnostic_text err=ENOENT");
  free (d1);

  /* commit_stdout & commit_output via redirected temp files.  */
  FILE *f_out = tmpfile ();
  FILE *f_err = tmpfile ();
  CHECK (f_out != nullptr && f_err != nullptr, "tmpfile");
  if (f_out && f_err)
    {
      fflush (stdout);
      fflush (stderr);
      int saved_out = dup (STDOUT_FILENO);
      int saved_err = dup (STDERR_FILENO);
      CHECK (saved_out >= 0 && saved_err >= 0, "dup std");
      if (saved_out >= 0 && saved_err >= 0)
        {
          dup2 (fileno (f_out), STDOUT_FILENO);
          dup2 (fileno (f_err), STDERR_FILENO);

          /* Build payload > exact_piece_size() with interleaved big writes
             and errrec records (both after_sep=false and after_sep=true).  */
          size_t piece = exact_piece_size ();
          size_t small_len = piece + 50;
          size_t big_len = BIG_WRITE_MIN + 77;
          size_t total_out = small_len + big_len + 20;
          char *out_data = ximalloc (total_out);
          memset (out_data, 's', small_len);
          memset (out_data + small_len, 'B', big_len);
          memset (out_data + small_len + big_len, 't', 20);
          size_t big_arr[2] = { small_len, big_len };

          struct membuf err_mb = { .data = nullptr };
          errrec_add (&err_mb, 0, false, "E0\n", 3);
          errrec_add (&err_mb, small_len, true, "E1\n", 3);
          errrec_add (&err_mb, total_out, true, "E2\n", 3);

          buffering_enabled = false;
          exact_stdout = true;
          group_separator = SEP_STR_GROUP;
          sep_color = "";
          stdout_errno = 0;

          commit_output (out_data, total_out, err_mb.data, err_mb.len,
                         big_arr, 1, true, false);

          /* Also test stdout_errno short-circuit in exact mode.  */
          stdout_errno = ENOSPC;
          size_t bigi = 0;
          commit_stdout (out_data, 0, total_out, big_arr, 1, &bigi);
          CHECK (bigi == 0, "commit_stdout short-circuit on stdout_errno");
          stdout_errno = 0;
          exact_stdout = false;

          fflush (stdout);
          fflush (stderr);
          dup2 (saved_out, STDOUT_FILENO);
          dup2 (saved_err, STDERR_FILENO);
          close (saved_out);
          close (saved_err);

          rewind (f_out);
          rewind (f_err);
          size_t exp_out_len = 3 + total_out;
          char *got_out = ximalloc (exp_out_len + 16);
          size_t n_out = fread (got_out, 1, exp_out_len + 16, f_out);
          CHECK (n_out == exp_out_len
                 && memcmp (got_out, "--\n", 3) == 0
                 && memcmp (got_out + 3, out_data, total_out) == 0,
                 "commit_output stdout n=%zu exp=%zu", n_out, exp_out_len);
          char got_err[32];
          size_t n_err = fread (got_err, 1, sizeof got_err, f_err);
          CHECK (n_err == 9 && memcmp (got_err, "E0\nE1\nE2\n", 9) == 0,
                 "commit_output stderr n=%zu", n_err);

          free (got_out);
          free (out_data);
          membuf_free (&err_mb);
        }
    }
  if (f_out)
    fclose (f_out);
  if (f_err)
    fclose (f_err);

  /* rob_capture_tls_output (inline_out <= 1024 vs heap > 1024),
     rob_slot_move_output, and rob_slot_discard_output.  */
  struct rob_slot s1, s2;
  memset (&s1, 0, sizeof s1);
  memset (&s2, 0, sizeof s2);
  membuf_init (&tls_out, 64);
  membuf_init (&tls_err, 64);
  membuf_init (&tls_big, 64);
  membuf_append (&tls_out, "inline-data", 11);
  membuf_append (&tls_err, "err-data", 8);
  tls_errseen = true;
  task_had_prtext = true;
  task_had_prline = true;
  task_sep = true;
  rob_capture_tls_output (&s1);
  CHECK (s1.stdout_buf == nullptr && s1.stdout_len == 11
         && memcmp (s1.inline_out, "inline-data", 11) == 0
         && s1.stderr_len == 8 && s1.errseen && s1.had_prtext
         && s1.had_prline && s1.sep,
         "rob_capture inline_out");
  rob_slot_move_output (&s2, &s1);
  CHECK (s2.stdout_buf == nullptr && s2.stdout_len == 11
         && memcmp (s2.inline_out, "inline-data", 11) == 0
         && s2.stderr_len == 8,
         "rob_slot_move_output inline");
  rob_slot_discard_output (&s2);
  CHECK (s2.stdout_len == 0 && s2.stderr_buf == nullptr
         && !s2.errseen && !s2.had_prtext && !s2.sep,
         "rob_slot_discard_output inline");

  /* Heap stdout (> 1024 B).  */
  memset (&s1, 0, sizeof s1);
  memset (&s2, 0, sizeof s2);
  membuf_init (&tls_out, 2048);
  char large[1500];
  memset (large, 'H', sizeof large);
  membuf_append (&tls_out, large, sizeof large);
  size_t big_pair[2] = { 0, 1500 };
  membuf_append (&tls_big, big_pair, sizeof big_pair);
  rob_capture_tls_output (&s1);
  CHECK (s1.stdout_buf != nullptr && s1.stdout_len == 1500 && s1.nbig == 1,
         "rob_capture heap");
  rob_slot_move_output (&s2, &s1);
  rob_slot_discard_output (&s2);
  CHECK (s2.stdout_buf == nullptr && s2.big == nullptr && s2.nbig == 0,
         "rob_slot_discard_output heap");
}

/* 3. Walker pure data structures: walk_before, walk_task_before, walk_heap,
   walk_is_loop, walk_path_len, walk_shown_name, and walk_sort.  */
static void
test_walk_helpers (void)
{
  /* Build a 28-level deep tree with 6 entries per level (6^28 >> 2^64,
     so key span collapses to 0 at deep levels).  */
  enum { DEPTH = 28, NENTS = 6 };
  struct walk_dir *chain[DEPTH + 1];
  chain[0] = walk_dir_new (nullptr, 0, "", 0);
  chain[0]->nents = NENTS;
  for (size_t d = 1; d <= DEPTH; d++)
    {
      chain[d] = walk_dir_new (chain[d - 1], 2, "x", 1);
      chain[d]->nents = NENTS;
      chain[d]->dev = 100 + d / 10;
      chain[d]->ino = 1000 + d;
    }
  struct walk_dir *sib_a = walk_dir_new (chain[DEPTH], 1, "a", 1);
  sib_a->nents = 4;
  struct walk_dir *sib_b = walk_dir_new (chain[DEPTH], 4, "b", 1);
  sib_b->nents = 4;
  CHECK (chain[DEPTH]->key_hi == chain[DEPTH]->key_lo,
         "expected span==0 key collapse at depth %d", DEPTH);

  /* Strict weak ordering on representative positions.  */
  struct { struct walk_dir *d; size_t i; } pts[] = {
    { chain[0], 0 },
    { chain[0], 2 },
    { chain[1], 0 },
    { chain[1], 2 },
    { chain[10], 1 },
    { chain[10], 2 },
    { chain[DEPTH], 0 },
    { chain[DEPTH], 1 },
    { sib_a, 0 },
    { sib_a, 3 },
    { chain[DEPTH], 2 },
    { chain[DEPTH], 4 },
    { sib_b, 0 },
    { chain[DEPTH], 5 },
    { chain[10], 3 },
    { chain[1], 5 },
    { chain[0], 5 },
  };
  size_t npts = sizeof pts / sizeof *pts;
  for (size_t a = 0; a < npts; a++)
    {
      CHECK (!walk_before (pts[a].d, pts[a].i, pts[a].d, pts[a].i),
             "walk_before irreflexive %zu", a);
      for (size_t b = a + 1; b < npts; b++)
        {
          CHECK (walk_before (pts[a].d, pts[a].i, pts[b].d, pts[b].i),
                 "walk_before order %zu < %zu", a, b);
          CHECK (!walk_before (pts[b].d, pts[b].i, pts[a].d, pts[a].i),
                 "walk_before antisym %zu > %zu", b, a);
        }
    }

  /* walk_heap push/pop over 500 tasks including key==0 collisions.  */
  struct walk_heap h = { .v = nullptr, .n = 0, .alloc = 0 };
  enum { NTASKS = 500 };
  struct walk_task tasks[NTASKS];
  uint32_t rng = 0x12345678u;
  for (size_t k = 0; k < NTASKS; k++)
    {
      rng = rng * 1664525u + 1013904223u;
      struct walk_dir *d = (k % 3 == 0) ? chain[DEPTH]
                         : (k % 3 == 1) ? sib_a : sib_b;
      size_t lo = rng % d->nents;
      tasks[k] = (struct walk_task) {
        .dir = d,
        .lo = lo,
        .hi = lo + 1,
        .key = d->key_lo,
        .read = false,
      };
      walk_heap_push (&h, &tasks[k]);
    }
  struct walk_task *prev = walk_heap_pop (&h);
  for (size_t k = 1; k < NTASKS; k++)
    {
      struct walk_task *cur = walk_heap_pop (&h);
      CHECK (!walk_task_before (cur, prev),
             "walk_heap monotonic at %zu", k);
      prev = cur;
    }
  CHECK (h.n == 0, "walk_heap drained");
  free (h.v);

  /* walk_is_loop: ancestor hit, cross-device non-hit, diff-ino non-hit.  */
  CHECK (walk_is_loop (chain[DEPTH], chain[1]->dev, chain[1]->ino),
         "walk_is_loop ancestor");
  CHECK (walk_is_loop (chain[DEPTH], chain[DEPTH]->dev, chain[DEPTH]->ino),
         "walk_is_loop self");
  CHECK (!walk_is_loop (chain[DEPTH], chain[1]->dev + 99, chain[1]->ino),
         "walk_is_loop cross-device");
  CHECK (!walk_is_loop (chain[DEPTH], chain[1]->dev, 999999),
         "walk_is_loop diff ino");
  CHECK (!walk_is_loop (chain[0], 0, 0), "walk_is_loop root holder");

  /* walk_path_len / walk_shown_name.  */
  struct walk_dir *p1 = walk_dir_new (nullptr, 0, "dir", 3);
  struct walk_dir *p2 = walk_dir_new (nullptr, 0, "dir/", 4);
  struct walk_dir *p3 = walk_dir_new (nullptr, 0, "/", 1);
  CHECK (STREQ (walk_path (p1, "f.txt"), "dir/f.txt"), "walk_path basic");
  CHECK (STREQ (walk_path (p2, "f.txt"), "dir/f.txt"), "walk_path slash");
  CHECK (STREQ (walk_path (p3, "f.txt"), "/f.txt"), "walk_path root");
  char long_name[5000];
  memset (long_name, 'n', sizeof long_name - 1);
  long_name[sizeof long_name - 1] = '\0';
  char *lp = walk_path_len (p1, long_name, sizeof long_name - 1);
  CHECK (strlen (lp) == 4 + sizeof long_name - 1, "walk_path_len grow");

  omit_dot_slash = false;
  CHECK (STREQ (walk_shown_name ("./a"), "./a"), "walk_shown_name keep");
  omit_dot_slash = true;
  CHECK (STREQ (walk_shown_name ("."), "."), "walk_shown_name dot");
  CHECK (STREQ (walk_shown_name ("./a"), "a"), "walk_shown_name strip");
  omit_dot_slash = false;

  /* walk_sort: direct test of threshold (<= WALK_INODE_SORT_MIN untouched)
     and multi-batch qsort (WALK_READDIR_BATCH sorted + tail untouched).  */
  walk.logical = true;
  {
    struct walk_dir *ds = walk_dir_new (nullptr, 0, "s", 1);
    size_t n_exact = WALK_INODE_SORT_MIN;
    ds->ents = xnmalloc (n_exact, sizeof *ds->ents);
    ds->nents = n_exact;
    for (size_t i = 0; i < n_exact; i++)
      {
        memset (&ds->ents[i], 0, sizeof ds->ents[i]);
        ds->ents[i].ino = n_exact - i;
      }
    walk_sort (ds, -1);
    CHECK (ds->ents[0].ino == n_exact
           && ds->ents[n_exact - 1].ino == 1,
           "walk_sort leaves <= WALK_INODE_SORT_MIN untouched");
    walk_unref (ds);
  }
  {
    struct walk_dir *dm = walk_dir_new (nullptr, 0, "m", 1);
    size_t tail = 37;
    size_t total = WALK_READDIR_BATCH + tail;
    dm->ents = xnmalloc (total, sizeof *dm->ents);
    dm->nents = total;
    for (size_t i = 0; i < total; i++)
      {
        memset (&dm->ents[i], 0, sizeof dm->ents[i]);
        dm->ents[i].ino = ((i * 2654435761u) % 1000003u) + 1u;
      }
    ino_t tail0 = dm->ents[WALK_READDIR_BATCH].ino;
    ino_t tail_last = dm->ents[total - 1].ino;
    walk_sort (dm, -1);
    bool sorted_ok = true;
    for (size_t i = 1; i < WALK_READDIR_BATCH; i++)
      if (dm->ents[i - 1].ino > dm->ents[i].ino)
        {
          sorted_ok = false;
          break;
        }
    CHECK (sorted_ok, "walk_sort batch 0 sorted ascending by ino");
    CHECK (dm->ents[WALK_READDIR_BATCH].ino == tail0
           && dm->ents[total - 1].ino == tail_last,
           "walk_sort small tail batch left unsorted");
    walk_unref (dm);
  }
  walk.logical = false;

  walk_unref (p1);
  walk_unref (p2);
  walk_unref (p3);
  sib_a->nents = 0;
  sib_b->nents = 0;
  walk_unref (sib_a);
  walk_unref (sib_b);
  for (size_t d = DEPTH + 1; d-- > 0; )
    {
      chain[d]->nents = 0;
      walk_unref (chain[d]);
    }
  walk_free_thread_buffers ();
}

/* 4. Pattern reduction and folding helpers.  */
static void
check_try_fgrep (char const *tag, int matcher, char const *pat,
                 bool icase, bool words, int exp_matcher,
                 char const *exp_keys)
{
  match_icase = icase;
  match_words = words;
  n_patterns = 1;
  if (icase)
    setup_ok_fold ();
  idx_t len = (idx_t) strlen (pat);
  char *buf = ximalloc (len + 2);
  memcpy (buf, pat, len);
  buf[len] = '\n';
  buf[len + 1] = '\0';
  int got = try_fgrep_pattern (matcher, buf, &len);
  CHECK (got == exp_matcher, "try_fgrep %s: got=%d exp=%d",
         tag, got, exp_matcher);
  if (got == F_MATCHER_INDEX && exp_keys)
    {
      idx_t elen = (idx_t) strlen (exp_keys);
      CHECK (len == elen && memcmp (buf, exp_keys, elen) == 0,
             "try_fgrep %s keys mismatch", tag);
    }
  free (buf);
}

static void
test_pattern_helpers_c (void)
{
  init_localeinfo (&localeinfo);
  check_try_fgrep ("ere-lit", E_MATCHER_INDEX, "hello", false, false,
                   F_MATCHER_INDEX, "hello");
  check_try_fgrep ("ere-alt", E_MATCHER_INDEX, "foo|bar|baz", false, false,
                   F_MATCHER_INDEX, "foo\nbar\nbaz");
  check_try_fgrep ("bre-alt", G_MATCHER_INDEX, "foo\\|bar", false, false,
                   F_MATCHER_INDEX, "foo\nbar");
  check_try_fgrep ("bre-lits", G_MATCHER_INDEX, "a(b+c?d{e", false, false,
                   F_MATCHER_INDEX, "a(b+c?d{e");
  check_try_fgrep ("ere-esc", E_MATCHER_INDEX, "a\\.b\\(c\\)\\+\\?\\{1\\}",
                   false, false, F_MATCHER_INDEX, "a.b(c)+?{1}");
  check_try_fgrep ("bre-grp-fail", G_MATCHER_INDEX, "a\\(b\\)", false, false,
                   G_MATCHER_INDEX, nullptr);
  check_try_fgrep ("ere-empty-alt1", E_MATCHER_INDEX, "|foo", false, false,
                   E_MATCHER_INDEX, nullptr);
  check_try_fgrep ("ere-empty-alt2", E_MATCHER_INDEX, "foo|", false, false,
                   E_MATCHER_INDEX, nullptr);
  check_try_fgrep ("bre-empty-alt", G_MATCHER_INDEX, "foo\\|\\|bar",
                   false, false, G_MATCHER_INDEX, nullptr);
  check_try_fgrep ("single-w-c", G_MATCHER_INDEX, "word", false, true,
                   G_MATCHER_INDEX, nullptr);
  check_try_fgrep ("multi-w-c", E_MATCHER_INDEX, "foo|bar", false, true,
                   F_MATCHER_INDEX, "foo\nbar");
  check_try_fgrep ("trail-bs", E_MATCHER_INDEX, "abc\\", false, false,
                   E_MATCHER_INDEX, nullptr);
  check_try_fgrep ("bad-esc", E_MATCHER_INDEX, "abc\\d", false, false,
                   E_MATCHER_INDEX, nullptr);

  /* Regression tests for C1 (stray escapes), M4 (-z + NUL), and M5
     (unmatched ')' with -w/-x) parity between 1-pattern/alt and 2-pattern.  */
  {
    /* C1: 2-pattern stray escape converts to -F; 1-pattern & alt reject.  */
    match_icase = false;
    match_words = false;
    match_lines = false;
    eolbyte = '\n';

    n_patterns = 2;
    char k1[] = "a\\-b\nzz\n";
    idx_t l1 = (idx_t) (sizeof k1 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k1, &l1) == F_MATCHER_INDEX
           && l1 == 6 && memcmp (k1, "a-b\nzz", 6) == 0,
           "try_fgrep C1 2-pat bre stray escape");

    n_patterns = 1;
    char k2[] = "a\\-b\\|zz\n";
    idx_t l2 = (idx_t) (sizeof k2 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k2, &l2) == G_MATCHER_INDEX,
           "try_fgrep C1 1-pat bre alt stray escape rejects");

    n_patterns = 2;
    char k3[] = "foo\\tbar|qux\nbaz\n";
    idx_t l3 = (idx_t) (sizeof k3 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k3, &l3) == E_MATCHER_INDEX,
           "try_fgrep C1 2-pat ere alt stray escape rejects");

    /* M4: -z + embedded NUL rejects for 1-pattern & alt, converts for 2.  */
    eolbyte = '\0';
    n_patterns = 1;
    char k4[] = "foo\0bar\n";
    idx_t l4 = (idx_t) (sizeof k4 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k4, &l4) == G_MATCHER_INDEX,
           "try_fgrep M4 1-pat -z NUL rejects");

    n_patterns = 2;
    char k5[] = "foo\0bar\nzz\n";
    idx_t l5 = (idx_t) (sizeof k5 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k5, &l5) == F_MATCHER_INDEX,
           "try_fgrep M4 2-pat -z NUL converts");

    n_patterns = 2;
    char k6[] = "foo\0bar|cc\nzz\n";
    idx_t l6 = (idx_t) (sizeof k6 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k6, &l6) == E_MATCHER_INDEX,
           "try_fgrep M4 alt -z NUL rejects");
    eolbyte = '\n';

    /* M5: -E with -x/-w and unmatched ')' rejects for 1-pat/alt, converts
       for 2-pat and for escaped '\\)'.  */
    match_lines = true;
    n_patterns = 1;
    char k7[] = "a)b\n";
    idx_t l7 = (idx_t) (sizeof k7 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k7, &l7) == E_MATCHER_INDEX,
           "try_fgrep M5 1-pat -E -x rparen rejects");

    n_patterns = 2;
    char k8[] = "a)b\nzz\n";
    idx_t l8 = (idx_t) (sizeof k8 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k8, &l8) == F_MATCHER_INDEX,
           "try_fgrep M5 2-pat -E -x rparen converts");

    n_patterns = 1;
    char k9[] = "a\\)b\n";
    idx_t l9 = (idx_t) (sizeof k9 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k9, &l9) == F_MATCHER_INDEX,
           "try_fgrep M5 escaped rparen converts");

    n_patterns = 2;
    char k10[] = "a)b|cc\nzz\n";
    idx_t l10 = (idx_t) (sizeof k10 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k10, &l10) == E_MATCHER_INDEX,
           "try_fgrep M5 alt -E -x rparen rejects");
    match_lines = false;

    /* R2-C1: -w with -o or --color rejects for 1-pat/alt, converts 2-pat.  */
    match_words = true;
    only_matching = true;
    n_patterns = 1;
    char k11[] = "foo|!\n";
    idx_t l11 = (idx_t) (sizeof k11 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k11, &l11) == E_MATCHER_INDEX,
           "try_fgrep R2-C1 -E -w -o alt rejects");

    char k12[] = "foo\\|!\n";
    idx_t l12 = (idx_t) (sizeof k12 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k12, &l12) == G_MATCHER_INDEX,
           "try_fgrep R2-C1 -G -w -o alt rejects");

    n_patterns = 2;
    char k13[] = "foo\n!\n";
    idx_t l13 = (idx_t) (sizeof k13 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k13, &l13) == F_MATCHER_INDEX,
           "try_fgrep R2-C1 2-pat -E -w -o converts");

    only_matching = false;
    color_option = 1;
    n_patterns = 1;
    char k14[] = "foo|!\n";
    idx_t l14 = (idx_t) (sizeof k14 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, k14, &l14) == E_MATCHER_INDEX,
           "try_fgrep R2-C1 -E -w --color alt rejects");
    color_option = 0;

    match_lines = true;
    only_matching = true;
    n_patterns = 1;
    char k15[] = "foo\n";
    idx_t l15 = (idx_t) (sizeof k15 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k15, &l15) == G_MATCHER_INDEX,
           "try_fgrep R2-C1 -G -w -x -o 1-pat rejects");
    match_lines = false;
    only_matching = false;
    match_words = false;

    /* R2-C2: '\\}' in -G converts as literal '}' (matches upstream BRE).  */
    n_patterns = 2;
    char k16[] = "foo\n\\}\\a\n";
    idx_t l16 = (idx_t) (sizeof k16 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k16, &l16) == F_MATCHER_INDEX
           && l16 == 6 && memcmp (k16, "foo\n}a", 6) == 0,
           "try_fgrep R2-C2 2-pat -G escaped rbrace converts");

    match_words = true;
    only_matching = true;
    n_patterns = 2;
    char k17[] = "foo\n\\}\n";
    idx_t l17 = (idx_t) (sizeof k17 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, k17, &l17) == F_MATCHER_INDEX
           && l17 == 5 && memcmp (k17, "foo\n}", 5) == 0,
           "try_fgrep R2-C2 2-pat -G -w -o escaped rbrace converts");
    only_matching = false;
    match_words = false;
  }

  /* Deferred fatal error capture and first-error preservation.  */
  {
    defer_fatal_errors = true;
    free (tls_fatal_msg);
    tls_fatal_msg = nullptr;
    grep_fatal_error ("%s: first error %d", "f1", 42);
    grep_fatal_error ("%s: second error", "f2");
    CHECK (tls_fatal_msg != nullptr
           && STREQ (tls_fatal_msg, "f1: first error 42"),
           "grep_fatal_error deferred first-message capture");
    free (tls_fatal_msg);
    tls_fatal_msg = nullptr;
    defer_fatal_errors = false;
  }

  match_icase = false;
  match_words = false;

  /* fgrep_to_grep_pattern.  */
  {
    char const *src = "a$b*c.d[e\\f^g";
    idx_t len = (idx_t) strlen (src);
    char *keys = ximalloc (len + 1);
    memcpy (keys, src, len + 1);
    fgrep_to_grep_pattern (&keys, &len);
    char const *exp = "a\\$b\\*c\\.d\\[e\\\\f\\^g";
    CHECK (len == (idx_t) strlen (exp) && memcmp (keys, exp, len) == 0,
           "fgrep_to_grep_pattern C");
    free (keys);
  }

  /* setup_ok_fold / fgrep_icase_available in C locale.  */
  setup_ok_fold ();
  bool c_quirk = false;
  CHECK (fgrep_icase_available (S ("Hello_World_123"), &c_quirk) && !c_quirk,
         "fgrep_icase_available C");
  CHECK (fgrep_icase_available (S ("Hello_World_123"), nullptr),
         "fgrep_icase_available C null used_quirk");
}

static void
test_pattern_helpers_utf8 (void)
{
  init_localeinfo (&localeinfo);
  setup_ok_fold ();

  CHECK (ok_fold['i'] == 2 && ok_fold['I'] == 2, "ok_fold utf8 i/I == 2");
  CHECK (ok_fold['s'] == 2 && ok_fold['S'] == 2, "ok_fold utf8 s/S == 2");
  CHECK (ok_fold['a'] == 1 && ok_fold['k'] == 1, "ok_fold utf8 ascii");
  bool q = false;
  CHECK (fgrep_icase_available (S ("inside"), &q) && q,
         "fgrep_icase utf8 i/s sets used_quirk");
  CHECK (fgrep_icase_available (S ("inside"), nullptr),
         "fgrep_icase utf8 i/s null used_quirk");
  q = false;
  CHECK (fgrep_icase_available (S ("abc"), &q) && !q,
         "fgrep_icase utf8 ascii no quirk");
  q = false;
  CHECK (fgrep_icase_available (S ("\344\270\255"), &q) && !q,
         "fgrep_icase utf8 non-folding CJK");
  CHECK (!fgrep_icase_available (S ("\303\251"), nullptr),
         "fgrep_icase utf8 reject folding e-acute");
  CHECK (!fgrep_icase_available (S ("\377"), nullptr),
         "fgrep_icase utf8 reject invalid byte");
  check_try_fgrep ("utf8-icase-is", E_MATCHER_INDEX, "inside", true, false,
                   F_MATCHER_INDEX, "inside");
  check_try_fgrep ("utf8-icase-e-acute", E_MATCHER_INDEX, "\303\251",
                   true, false, E_MATCHER_INDEX, nullptr);

  /* R3-C2: multi-pattern -E -i/-G -i with UTF-8 quirk enforces all 4
     parity guards (stray escape, -z NUL, unmatched ')' with -w/-x,
     and -w with -o/--color).  */
  {
    match_icase = true;
    n_patterns = 2;

    char q1[] = "i\n\\-\n";
    idx_t lq1 = (idx_t) (sizeof q1 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, q1, &lq1) == E_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -E -i quirk stray escape rejects");

    char q2[] = "s\n\\a\n";
    idx_t lq2 = (idx_t) (sizeof q2 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, q2, &lq2) == G_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -G -i quirk stray escape rejects");

    match_lines = true;
    char q3[] = "a)b\ni\n";
    idx_t lq3 = (idx_t) (sizeof q3 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, q3, &lq3) == E_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -E -i -x quirk rparen rejects");
    match_lines = false;

    eolbyte = '\0';
    char q4[] = "a\0b\ni\n";
    idx_t lq4 = (idx_t) (sizeof q4 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, q4, &lq4) == E_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -E -i -z quirk NUL rejects");
    eolbyte = '\n';

    match_words = true;
    only_matching = true;
    char q5[] = "\ni\n";
    idx_t lq5 = (idx_t) (sizeof q5 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, q5, &lq5) == E_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -E -i -w -o quirk rejects");
    only_matching = false;
    color_option = 1;
    char q6[] = "foo\ns\n";
    idx_t lq6 = (idx_t) (sizeof q6 - 2);
    CHECK (try_fgrep_pattern (G_MATCHER_INDEX, q6, &lq6) == G_MATCHER_INDEX,
           "try_fgrep R3-C2 2-pat -G -i -w --color quirk rejects");
    color_option = 0;
    match_words = false;
    match_icase = false;
  }

  /* R2-C1 in UTF-8: 1-pat -E -w -o rejects while 1-pat -E -w converts.  */
  {
    match_icase = false;
    match_words = true;
    match_lines = false;
    n_patterns = 1;
    only_matching = true;
    char ku1[] = "foo\n";
    idx_t lu1 = (idx_t) (sizeof ku1 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, ku1, &lu1) == E_MATCHER_INDEX,
           "try_fgrep R2-C1 utf8 1-pat -E -w -o rejects");
    only_matching = false;
    color_option = 1;
    char ku2[] = "foo|!\n";
    idx_t lu2 = (idx_t) (sizeof ku2 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, ku2, &lu2) == E_MATCHER_INDEX,
           "try_fgrep R2-C1 utf8 alt -E -w --color rejects");
    color_option = 0;
    char ku3[] = "foo\n";
    idx_t lu3 = (idx_t) (sizeof ku3 - 2);
    CHECK (try_fgrep_pattern (E_MATCHER_INDEX, ku3, &lu3) == F_MATCHER_INDEX,
           "try_fgrep R2-C1 utf8 1-pat -E -w without -o/--color converts");
    match_words = false;
  }

  /* fgrep_to_grep_pattern with invalid & truncated UTF-8 bytes.  */
  {
    char const src[] = "\377a.\342\202";
    idx_t len = (idx_t) (sizeof src - 1);
    char *keys = exact_dup (src, len);
    fgrep_to_grep_pattern (&keys, &len);
    char const exp[] = "\377a\\.\342\202";
    CHECK (len == (idx_t) (sizeof exp - 1) && memcmp (keys, exp, len) == 0,
           "fgrep_to_grep_pattern utf8 invalid/truncated");
    free (keys);
  }

  /* Turkish locale check if installed on host and implements Turkic
     dotless/dotted-I folding (macOS BSD tr_TR.UTF-8 folds 'i' to 'I').  */
  char *saved_loc = xstrdup (setlocale (LC_ALL, nullptr));
  if (setlocale (LC_ALL, "tr_TR.UTF-8") || setlocale (LC_ALL, "tr_TR.utf8"))
    {
      init_localeinfo (&localeinfo);
      if (c32toupper ('i') != 'I' || c32tolower ('I') != 'i')
        {
          setup_ok_fold ();
          CHECK (ok_fold['i'] == -1 && ok_fold['I'] == -1,
                 "ok_fold tr_TR rejects i/I");
          CHECK (!fgrep_icase_available (S ("istanbul"), nullptr),
                 "fgrep_icase tr_TR rejects i");
          check_try_fgrep ("tr-icase-i", E_MATCHER_INDEX, "istanbul",
                           true, false, E_MATCHER_INDEX, nullptr);
        }
    }

  setlocale (LC_ALL, saved_loc);
  free (saved_loc);
  init_localeinfo (&localeinfo);
}

/* R3-C1: GB18030 uppercase ASCII trail bytes (e.g. \x81\x41) must be
   rejected by fgrep_icase_charlen under -i.  Run in a forked child
   before the parent calls mbrtoc32(), which caches is_locale_utf8()
   for the process under GNULIB_WCHAR_SINGLE_LOCALE.  */
static void
test_pattern_helpers_gb18030 (void)
{
  fflush (stdout);
  fflush (stderr);
  pid_t pid = fork ();
  CHECK (pid >= 0, "fork gb18030");
  if (pid < 0)
    return;
  if (pid == 0)
    {
      if (setlocale (LC_ALL, "zh_CN.GB18030")
          || setlocale (LC_ALL, "zh_CN.gb18030"))
        {
          init_localeinfo (&localeinfo);
          setup_ok_fold ();
          CHECK (!localeinfo.using_utf8 && localeinfo.multibyte,
                 "gb18030 locale active");
          CHECK (!fgrep_icase_available (S ("\201A"), nullptr),
                 "fgrep_icase gb18030 rejects uppercase trail byte");
          CHECK (!fgrep_icase_available (S ("\201a"), nullptr),
                 "fgrep_icase gb18030 rejects lowercase trail byte");
          CHECK (fgrep_icase_available (S ("\201@"), nullptr),
                 "fgrep_icase gb18030 allows non-case trail byte");
          check_try_fgrep ("gb18030-upper-trail", G_MATCHER_INDEX, "\201A",
                           true, false, G_MATCHER_INDEX, nullptr);
          check_try_fgrep ("gb18030-upper-trail-e", E_MATCHER_INDEX,
                           "\201A|foo", true, false, E_MATCHER_INDEX,
                           nullptr);
          check_try_fgrep ("gb18030-noncase-trail", G_MATCHER_INDEX, "\201@",
                           true, false, F_MATCHER_INDEX, "\201@");
        }
      fflush (stderr);
      _exit (failures ? EXIT_FAILURE : EXIT_SUCCESS);
    }
  int status = 0;
  CHECK (waitpid (pid, &status, 0) == pid
         && WIFEXITED (status) && WEXITSTATUS (status) == 0,
         "gb18030 child test");
}

/* 5. Pure formatting, encoding, pattern-table, color, exclude, separator,
   and match-comparison utilities.  */
static void
test_utilities_c (void)
{
  /* format_intmax_width.  */
  char buf[32];
  size_t n = 0;
  char *p;
  p = format_intmax_width (buf, 0, 0, &n);
  CHECK (n == 1 && memcmp (p, "0", 1) == 0, "fmt 0 w=0");
  p = format_intmax_width (buf, 9, 4, &n);
  CHECK (n == 4 && memcmp (p, "   9", 4) == 0, "fmt 9 w=4");
  p = format_intmax_width (buf, 10, 2, &n);
  CHECK (n == 2 && memcmp (p, "10", 2) == 0, "fmt 10 w=2");
  p = format_intmax_width (buf, 42, 40, &n);
  CHECK (n == 32 && p == buf && memcmp (p + 30, "42", 2) == 0,
         "fmt width>32 clamp");
  p = format_intmax_width (buf, INTMAX_MAX, 0, &n);
  CHECK (n >= 10 && p[n - 1] >= '0' && p[n - 1] <= '9', "fmt INTMAX_MAX");

  /* compute_offset_width.  */
  align_tabs = false;
  CHECK (compute_offset_width (nullptr) == 0, "offset_width off");
  align_tabs = true;
  out_line = false;
  int maxw = compute_offset_width (nullptr);
  CHECK (maxw >= 10, "offset_width null=%d", maxw);
  struct stat st;
  memset (&st, 0, sizeof st);
  st.st_mode = S_IFIFO;
  CHECK (compute_offset_width (&st) == maxw, "offset_width fifo");
  st.st_mode = S_IFREG;
  st.st_size = 9;
  CHECK (compute_offset_width (&st) == 1, "offset_width reg 9 no -n");
  out_line = true;
  CHECK (compute_offset_width (&st) == 2, "offset_width reg 9 with -n");
  st.st_size = 0;
  CHECK (compute_offset_width (&st) == 1, "offset_width reg 0 with -n");
  st.st_size = 999;
  out_line = false;
  CHECK (compute_offset_width (&st) == 3, "offset_width reg 999");
  align_tabs = false;
  out_line = false;

  /* zap_nuls.  */
  {
    char zbuf[12] = "\0ab\0\0cd\0ef\0";
    zbuf[11] = '\n';
    zap_nuls (zbuf, zbuf + 11, '\n');
    CHECK (memcmp (zbuf, "\nab\n\ncd\nef\n", 11) == 0, "zap_nuls nl");
    char zbuf2[6] = "a\0b\0c";
    zap_nuls (zbuf2, zbuf2 + 5, '\0');
    CHECK (zbuf2[1] == '\0' && zbuf2[3] == '\0', "zap_nuls eol=0 noop");
  }

  /* update_patterns & pattern_file_name.  */
  {
    pattern_table = hash_initialize (0, nullptr, hash_pattern,
                                     compare_patterns, nullptr);
    n_patterns = 0;
    patloc = nullptr;
    patlocs_allocated = patlocs_used = 0;

    char keys[64];
    pattern_array = keys;
    memcpy (keys, "a\nb\na\n", 6);
    idx_t klen = update_patterns (keys, 0, 6, "f1");
    CHECK (klen == 4 && n_patterns == 2, "update_patterns f1");
    memcpy (keys + klen, "b\nc\nd\n", 6);
    klen = update_patterns (keys, klen, klen + 6, "f2");
    CHECK (klen == 8 && n_patterns == 4, "update_patterns f2");
    memcpy (keys + klen, "e\n", 2);
    klen = update_patterns (keys, klen, klen + 2, "-");
    CHECK (klen == 10 && n_patterns == 5, "update_patterns stdin");

    /* Call via volatile pointer because grep.c marks pattern_file_name
       _GL_ATTRIBUTE_PURE even though it writes *new_lineno.  */
    char const *(*volatile pfn) (idx_t, idx_t *) = pattern_file_name;
    idx_t fl = 0;
    CHECK (STREQ (pfn (0, &fl), "f1") && fl == 1, "patloc 0");
    CHECK (STREQ (pfn (1, &fl), "f1") && fl == 2, "patloc 1");
    CHECK (STREQ (pfn (2, &fl), "f2") && fl == 2, "patloc 2");
    CHECK (STREQ (pfn (3, &fl), "f2") && fl == 3, "patloc 3");
    CHECK (STREQ (pfn (4, &fl), "-") && fl == 1, "patloc 4");

    hash_free (pattern_table);
    pattern_table = nullptr;
    free (patloc);
    patloc = nullptr;
    patlocs_allocated = patlocs_used = 0;
    pattern_array = nullptr;
    n_patterns = 0;
  }

  /* parse_grep_colors (valid, rv, ne, mt, malformed, no leaks).  */
  {
    char const *sv_fn = filename_color;
    char const *sv_ln = line_num_color;
    char const *sv_ms = selected_match_color;
    char const *sv_mc = context_match_color;
    char const *sv_start = sgr_start;
    char const *sv_end = sgr_end;
    int sv_col = color_option;

    color_option = 1;
    setenv ("GREP_COLORS", "mt=01;33:fn=36:ln=32:rv:ne:zz=9::", 1);
    parse_grep_colors ();
    CHECK (STREQ (selected_match_color, "01;33")
           && STREQ (context_match_color, "01;33")
           && STREQ (filename_color, "36")
           && STREQ (line_num_color, "32")
           && color_option == -1
           && STREQ (sgr_end, "\33[m"),
           "parse_grep_colors valid");

    /* Reset before testing malformed / boolean-with-value / bare mt.  */
    filename_color = sv_fn;
    line_num_color = sv_ln;
    selected_match_color = sv_ms;
    context_match_color = sv_mc;
    sgr_start = sv_start;
    sgr_end = sv_end;
    color_option = 1;

    setenv ("GREP_COLORS", "ne=0", 1);
    parse_grep_colors ();
    CHECK (STREQ (sgr_end, sv_end), "parse_grep_colors ne=0 ignored");

    setenv ("GREP_COLORS", "rv=0", 1);
    parse_grep_colors ();
    CHECK (color_option == 1, "parse_grep_colors rv=0 ignored");

    setenv ("GREP_COLORS", "mc=34:mt", 1);
    parse_grep_colors ();
    CHECK (STREQ (context_match_color, "34"),
           "parse_grep_colors bare mt preserves mc");

    /* Malformed inputs must not crash, leak, or leave dangling pointers.  */
    setenv ("GREP_COLORS", "=31", 1);
    parse_grep_colors ();
    setenv ("GREP_COLORS", "ms=1=2", 1);
    parse_grep_colors ();
    setenv ("GREP_COLORS", "ms=bad!", 1);
    parse_grep_colors ();
    unsetenv ("GREP_COLORS");
    parse_grep_colors ();

    filename_color = sv_fn;
    line_num_color = sv_ln;
    selected_match_color = sv_ms;
    context_match_color = sv_mc;
    sgr_start = sv_start;
    sgr_end = sv_end;
    color_option = sv_col;
    free (grep_colors_buf);
    grep_colors_buf = nullptr;
  }

  /* walk_file_skipped (simple_includes vs excluded_patterns).  */
  {
    use_simple_includes = true;
    num_simple_includes = 2;
    simple_includes[0] = (struct simple_include) { ".c", 2 };
    simple_includes[1] = (struct simple_include) { ".h", 2 };
    CHECK (!walk_file_skipped ("foo.c", 5), "walk_file_skipped match .c");
    CHECK (!walk_file_skipped ("a.h", 3), "walk_file_skipped match .h");
    CHECK (walk_file_skipped ("x", 1), "walk_file_skipped shorter than suffix");
    CHECK (walk_file_skipped ("foo.o", 5), "walk_file_skipped miss");

    use_simple_includes = false;
    num_simple_includes = 0;
    excluded_patterns[0] = new_exclude ();
    add_exclude (excluded_patterns[0], "*.log", exclude_options (false));
    CHECK (walk_file_skipped ("a.log", 5), "walk_file_skipped exclude");
    CHECK (!walk_file_skipped ("a.txt", 5), "walk_file_skipped allow");
    free_exclude (excluded_patterns[0]);
    excluded_patterns[0] = nullptr;
  }

  /* need_group_separator truth table.  */
  {
    out_before = -1;
    out_after = -1;
    global_used = true;
    group_separator = SEP_STR_GROUP;
    CHECK (!need_group_separator (true, true), "need_sep no context");
    out_after = 0;
    CHECK (need_group_separator (true, true), "need_sep out_after=0");
    CHECK (!need_group_separator (false, true), "need_sep !had_prtext");
    CHECK (!need_group_separator (true, false), "need_sep !sep");
    global_used = false;
    CHECK (!need_group_separator (true, true), "need_sep !global_used");
    global_used = true;
    group_separator = nullptr;
    CHECK (!need_group_separator (true, true), "need_sep null sep");
    group_separator = SEP_STR_GROUP;
    out_after = -1;
    global_used = false;
  }

  /* count_lines_with_byte: AVX2 (64-byte) and scalar paths across lengths
     and carry boundaries.  */
  {
    char const empty[1] = "";
    idx_t tot = -1;
    CHECK (count_lines_with_byte (empty, empty, ';', &tot) == 0 && tot == 0,
           "count_lines_with_byte empty");
    uint32_t seed = 0x12345678u;
    for (idx_t len = 1; len <= 300; len += (len < 140 ? 1 : 7))
      {
        char *tbuf = malloc ((size_t) len);
        if (!tbuf)
          abort ();
        for (int mode = 0; mode < 4; mode++)
          {
            idx_t exp_tot = 0, exp_hit = 0;
            bool seen = false;
            for (idx_t i = 0; i + 1 < len; i++)
              {
                seed = seed * 1664525u + 1013904223u;
                unsigned int r = seed >> 24;
                char c;
                if (mode == 0)
                  c = (r < 40) ? '\n' : (r < 70 ? ';' : 'a');
                else if (mode == 1)
                  c = '\n';
                else if (mode == 2)
                  c = ';';
                else
                  c = (i == 0 || i == 31 || i == 32 || i == 63) ? ';' : 'x';
                tbuf[i] = c;
                if (c == '\n')
                  {
                    exp_tot++;
                    exp_hit += seen;
                    seen = false;
                  }
                else if (c == ';')
                  seen = true;
              }
            tbuf[len - 1] = '\n';
            exp_tot++;
            exp_hit += seen;
            idx_t got_tot = 0;
            idx_t got_hit = count_lines_with_byte (tbuf, tbuf + len, ';',
                                                   &got_tot);
            CHECK (got_tot == exp_tot && got_hit == exp_hit,
                   "count_lines_with_byte len=%td mode=%d", len, mode);
          }
        free (tbuf);
      }
  }

  /* Encoding helpers in C locale (unibyte_mask == 0).  */
  init_localeinfo (&localeinfo);
  initialize_unibyte_mask ();
  CHECK (unibyte_mask == 0, "unibyte_mask C == 0");
  char *c_bad = exact_dup (S ("\377\200"));
  CHECK (!buf_has_encoding_errors (c_bad, 2), "encoding C always false");
  CHECK (!contains_encoding_error (c_bad, 2), "contains_enc C always false");
  free (c_bad);
}

static void
test_encoding_utf8 (void)
{
  init_localeinfo (&localeinfo);
  initialize_unibyte_mask ();
  CHECK (unibyte_mask != 0, "unibyte_mask utf8 nonzero");

  /* skip_easy_bytes_lim: unaligned offsets and high byte at every lane.  */
  char raw[64];
  memset (raw, 'a', sizeof raw);
  for (idx_t off = 0; off < 16; off++)
    {
      idx_t len = 33;
      for (idx_t pos = 0; pos < len; pos++)
        {
          raw[off + pos] = '\303';
          char *buf = exact_dup (raw, off + len);
          char const *got = skip_easy_bytes_lim (buf + off, buf + off + len);
          CHECK (got == buf + off + pos,
                 "skip_easy_bytes off=%td pos=%td", off, pos);
          free (buf);
          raw[off + pos] = 'a';
        }
    }

  static char const s_v1[] = "hello caf\303\251 \342\202\254 world";
  idx_t n_v1 = (idx_t) (sizeof s_v1 - 1);
  char *v1 = exact_dup (s_v1, n_v1);
  CHECK (!buf_has_encoding_errors (v1, n_v1), "buf_enc valid utf8");
  CHECK (!contains_encoding_error (v1, n_v1), "contains_enc valid utf8");
  free (v1);

  static char const s_e1[] = "0123456789abcdef\200tail";
  idx_t n_e1 = (idx_t) (sizeof s_e1 - 1);
  char *e1 = exact_dup (s_e1, n_e1);
  CHECK (buf_has_encoding_errors (e1, n_e1), "buf_enc orphan cont");
  CHECK (contains_encoding_error (e1, n_e1), "contains_enc orphan cont");
  free (e1);

  static char const s_e2[] = "prefix\342\202";
  idx_t n_e2 = (idx_t) (sizeof s_e2 - 1);
  char *e2 = exact_dup (s_e2, n_e2);
  CHECK (buf_has_encoding_errors (e2, n_e2), "buf_enc truncated at lim");
  CHECK (contains_encoding_error (e2, n_e2), "contains_enc truncated");
  free (e2);

  static char const s_e3[] = "\300\200";
  idx_t n_e3 = (idx_t) (sizeof s_e3 - 1);
  char *e3 = exact_dup (s_e3, n_e3);
  CHECK (buf_has_encoding_errors (e3, n_e3), "buf_enc overlong");
  free (e3);
}

#if HAVE_PREADV2_NOWAIT
/* A stand-in for the matcher: find the first line that has an 'X'.  */
static ptrdiff_t
find_x (_GL_UNUSED void *pattern, char const *buf, idx_t size,
        idx_t *match_size, _GL_UNUSED char const *start)
{
  char const *x = memchr (buf, 'X', size);
  if (!x)
    return -1;
  char const *nl = memrchr (buf, '\n', x - buf);
  char const *line = nl ? nl + 1 : buf;
  char const *end = memchr (x, '\n', buf + size - x);
  *match_size = end + 1 - line;
  return line - buf;
}

/* Start over with look.nblocks blocks of which none is done.  */
static void
reset_look (void)
{
  free (look.blocks);
  look.blocks = xcalloc (look.nblocks, sizeof *look.blocks);
  look.next = look.last = 0;
  atomic_store (&look.ndone, 0);
  atomic_store (&look.stop, look.nblocks);
}

/* Check look_scan_block on each block of a file that holds DATA[0..N)
   against a search of one line after the other.  */
static void
check_look_blocks (char const *name, char const *data, idx_t n)
{
  FILE *f = tmpfile ();
  if (!f || fwrite (data, 1, n, f) != n || fflush (f) != 0)
    {
      CHECK (false, "%s: tmpfile", name);
      return;
    }
  look.fd = fileno (f);
  look.beg = 0;
  look.end = n;
  look.nblocks = (n + LOOK_BLOCK - 1) / LOOK_BLOCK;
  reset_look ();
  for (idx_t k = 0; k < look.nblocks; k++)
    {
      idx_t b = k * LOOK_BLOCK;
      idx_t e = MIN (n, b + LOOK_BLOCK);

      /* Move P to the first line that starts in the block, and then past
         its clean lines.  */
      idx_t p = 0;
      if (0 < k)
        {
          idx_t lim = MIN (n, e + LOOK_BUFSIZE);
          char const *nl = memchr (data + b - 1, '\n', lim - (b - 1));
          p = nl ? nl + 1 - data : -1;
        }
      idx_t beg = p;
      bool clean = 0 <= p;
      intmax_t lines = 0;
      while (clean && p < e)
        {
          char const *nl = memchr (data + p, '\n', n - p);
          idx_t len = nl ? nl + 1 - (data + p) : 0;
          clean = (0 < len && len <= LOOK_BUFSIZE
                   && !memchr (data + p, '\0', len)
                   && !memchr (data + p, 'X', len));
          p += clean ? len : 0;
          lines += clean;
        }

      struct look_block r;
      bool got = look_scan_block (k, look_buffer (), &r);
      intmax_t got_beg = r.beg;
      intmax_t got_end = r.end;
      intmax_t got_lines = r.lines;
      CHECK (got == clean && got_beg == beg && got_end == p
             && got_lines == lines,
             "%s: block %td: got %d, %jd-%jd, %jd; want %d, %td-%td, %jd",
             name, k, got, got_beg, got_end, got_lines,
             clean, beg, p, lines);
    }
  fclose (f);
}

/* After it has started the workers, the main thread waits until they have
   claimed this many blocks, counting the first.  */
static idx_t look_claims;

static void
look_delay (char const *site)
{
  for (bool wait = STREQ (site, "look_main"); wait; )
    {
      pthread_mutex_lock (&look.mu);
      wait = look.next < look_claims;
      pthread_mutex_unlock (&look.mu);
      if (wait)
        usleep (100);
    }
}

/* A stand-in for the matcher that is slow in blocks with these letters:
   Z holds up every thread until UNSTUCK.
   W holds up workers until UNSTUCK.
   M holds up a worker until the main thread gets there, too, and the main
     thread until a worker has finished the block, which must be block 1.
   X matches, but only once a thread is stuck in a Z or W.  */
static pthread_mutex_t stuck_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t stuck_cv = PTHREAD_COND_INITIALIZER;
static bool stuck, unstuck, main_is_there;

static ptrdiff_t
find_x_or_wait (void *pattern, char const *buf, idx_t size,
                idx_t *match_size, char const *start)
{
  bool worker = buffering_enabled;
  bool m = memchr (buf, 'M', size);

  pthread_mutex_lock (&stuck_mu);
  if (memchr (buf, 'Z', size) || (worker && memchr (buf, 'W', size)))
    {
      stuck = true;
      pthread_cond_broadcast (&stuck_cv);
      while (!unstuck)
        pthread_cond_wait (&stuck_cv, &stuck_mu);
    }
  if (m && !worker)
    {
      main_is_there = true;
      pthread_cond_broadcast (&stuck_cv);
    }
  while ((m && !main_is_there) || (memchr (buf, 'X', size) && !stuck))
    pthread_cond_wait (&stuck_cv, &stuck_mu);
  pthread_mutex_unlock (&stuck_mu);

  if (m && !worker)
    while (look_ndone () < 2)
      usleep (100);
  return find_x (pattern, buf, size, match_size, start);
}

/* Check that look_ahead finds the 'X', if any, in a file with one block
   for each letter in BLOCKS, if two workers have claimed blocks up to
   CLAIMS - 1 before the main thread goes on after block 0.  If a stuck
   worker held up the main thread, this would wait until the alarm.  */
static void
check_lookahead_stuck (char const *blocks, idx_t claims)
{
  execute = find_x_or_wait;
  stuck = unstuck = main_is_there = false;

  idx_t n = strlen (blocks) * LOOK_BLOCK;
  char *data = ximalloc (n);
  for (idx_t j = 0; j < n; j++)
    data[j] = j % 64 == 63 ? '\n' : '.';
  for (idx_t k = 0; blocks[k]; k++)
    data[k * LOOK_BLOCK + 640] = blocks[k];
  char const *x = strchr (blocks, 'X');
  off_t match = x ? (x - blocks) * LOOK_BLOCK + 640 : n;
  FILE *f = tmpfile ();
  if (!f || fwrite (data, 1, n, f) != n || fflush (f) != 0)
    CHECK (false, "%s: tmpfile", blocks);
  else
    {
      /* The file ends early, which only means that later lines are not
         proved clean.  */
      struct stat st = { .st_mode = S_IFREG, .st_size = LOOK_FILE_MIN };
      struct lookahead_result res;
      reset_look ();
      free (look.blocks);
      pool_target = 2;
      look_claims = claims;
      alarm (60);
      CHECK (look_ahead (fileno (f), &st, 0, &res)
             && res.resume == match && res.newlines == match / 64,
             "%s: resume", blocks);
      alarm (0);
      look_claims = 0;
    }

  pthread_mutex_lock (&stuck_mu);
  unstuck = true;
  pthread_cond_broadcast (&stuck_cv);
  pthread_mutex_unlock (&stuck_mu);
  finish_worker_pool ();
  pool_started = false;
  if (f)
    fclose (f);
  free (data);
}

static void *
claim_later (_GL_UNUSED void *arg)
{
  usleep (20000);
  look_claim_block ();
  return nullptr;
}

/* Check that the main thread wakes up when a worker claims the last block,
   as nothing else happens then if the other workers have finished.  */
static void
test_look_claim_wakes (void)
{
  struct look_block r = { .done = true };
  look.nblocks = 2;
  reset_look ();
  pool_target = 2;
  look_claim_block ();
  look_finish_block (0, &r, true);
  pthread_t thread;
  CHECK (pthread_create (&thread, nullptr, claim_later, nullptr) == 0,
         "claim: pthread_create");
  alarm (60);
  CHECK (look_needed_block (true) == 1, "claim: block");
  alarm (0);
  pthread_join (thread, nullptr);
}

static void
test_lookahead (void)
{
  execute_fp_t saved_execute = execute;
  execute = find_x;
  eolbyte = '\n';
  binary_files = BINARY_BINARY_FILES;
  out_line = true;

  idx_t n = 3 * LOOK_BLOCK + 12345;
  char *data = ximalloc (n);

  /* Lines of 64 bytes, so that blocks start and end with a line, with
     one thing changed at each of the places below.  */
  idx_t const at[] = { 0, LOOK_BLOCK - 1, LOOK_BLOCK, LOOK_BLOCK + 1,
                       2 * LOOK_BLOCK - 2, 2 * LOOK_BLOCK - 1,
                       2 * LOOK_BLOCK, 3 * LOOK_BLOCK + 100, n - 1 };
  idx_t const sizes[] = { 0, 1, 64, LOOK_TAIL, LOOK_TAIL + 1,
                          LOOK_BUFSIZE - 1, LOOK_BUFSIZE, LOOK_BUFSIZE + 1,
                          LOOK_BLOCK, LOOK_BLOCK + LOOK_BUFSIZE + 64 };
  for (int i = 0; i < sizeof at / sizeof *at; i++)
    {
      for (int c = 0; c < 4; c++)
        {
          for (idx_t j = 0; j < n; j++)
            data[j] = j % 64 == 63 ? '\n' : '.';
          data[at[i]] = "X\n.\0"[c];
          check_look_blocks ("byte", data, n);
        }

      /* A line of each size that starts there.  */
      for (int s = 0; s < sizeof sizes / sizeof *sizes; s++)
        {
          idx_t end = MIN (n, at[i] + sizes[s]);
          for (idx_t j = 0; j < n; j++)
            data[j] = j % 64 == 63 ? '\n' : '.';
          if (0 < at[i])
            data[at[i] - 1] = '\n';
          if (at[i] < end)
            {
              memset (data + at[i], '.', end - at[i]);
              data[end - 1] = '\n';
            }
          check_look_blocks ("line", data, n);
        }
    }
  free (data);

  /* The first line that is not clean is known once all blocks before it
     are done, in whatever order.  Only the first result counts.  */
  struct look_block r = { .beg = 7, .done = true };
  look.nblocks = 5;
  reset_look ();
  look_finish_block (3, &r, false);
  look_finish_block (4, &r, false);
  look_finish_block (0, &r, true);
  CHECK (look_stop () == 3 && look_needed_block (false) == 1,
         "look_known: too early");
  CHECK (look_finish_block (1, &r, false), "look_finish_block: not first");
  CHECK (look_stop () == 1 && look_known () && look_needed_block (true) < 0,
         "look_known: too late");
  look_finish_block (2, &r, true);
  CHECK (look_stop () == 1 && look_known (), "look_known: raised");
  r.beg = 8;
  CHECK (!look_finish_block (0, &r, false) && look_stop () == 1
         && look.blocks[0].beg == 7, "look_finish_block: overwritten");
  reset_look ();
  for (idx_t k = look.nblocks; 0 < k--; )
    {
      CHECK (!look_known (), "look_known: %td blocks left", k + 1);
      look_finish_block (k, &r, true);
    }
  CHECK (look_stop () == look.nblocks && look_known (), "look_known: clean");

  /* Files that are small, almost read or not regular are left alone.  */
  struct lookahead_result res;
  struct stat st = { .st_mode = S_IFREG, .st_size = LOOK_FILE_MIN - 1 };
  CHECK (!look_ahead (-1, &st, LOOK_PREFIX, &res), "look_ahead: small file");
  st.st_size = LOOK_FILE_MIN;
  CHECK (!look_ahead (-1, &st, st.st_size - 2 * LOOK_BLOCK + 1, &res),
         "look_ahead: almost read");
  st.st_mode = S_IFIFO;
  CHECK (!look_ahead (-1, &st, LOOK_PREFIX, &res), "look_ahead: FIFO");

  look_free_buffer ();
  test_look_claim_wakes ();

  /* Each worker compiles this pattern, although the stand-in ignores it.  */
  static char *keys;
  keys = xstrdup ("X[0-9]\n");
  init_localeinfo (&localeinfo);
  compile_matcher_and_patterns (-1, keys, strlen (keys) - 1);

  /* Workers get stuck past the match, or at once, or after one of them was
     faster than the main thread.  Then the other gets a round ahead, finds
     a match, or finds nothing left to search.  */
  check_lookahead_stuck (".XZZZ", 2);
  check_lookahead_stuck (".WWXZ", 3);
  check_lookahead_stuck (".MW..WX", 2);
  check_lookahead_stuck (".MWX", 2);
  char whole[LOOK_FILE_MIN / LOOK_BLOCK + 1];
  memset (whole, '.', sizeof whole - 1);
  whole[1] = 'M';
  whole[sizeof whole - 2] = 'W';
  whole[sizeof whole - 1] = '\0';
  check_lookahead_stuck (whole, 2);
  execute = saved_execute;
  out_line = false;
}
#endif

int
main (int argc, char **argv)
{
  if (argc == 2 && STREQ (argv[1], "--utf8"))
    {
      test_pattern_helpers_gb18030 ();
      if ((!setlocale (LC_ALL, "en_US.UTF-8") || MB_CUR_MAX <= 1)
          && (!setlocale (LC_ALL, "C.UTF-8") || MB_CUR_MAX <= 1))
        {
          fprintf (stderr, "SKIP: UTF-8 locale unavailable\n");
          return 77;
        }
      test_pattern_helpers_utf8 ();
      test_encoding_utf8 ();
    }
  else
    {
      setlocale (LC_ALL, "C");
      test_simd_helpers ();
      test_buffering_and_commit ();
      test_walk_helpers ();
      test_pattern_helpers_c ();
      test_utilities_c ();
#if HAVE_PREADV2_NOWAIT
      test_lookahead ();
#endif
    }

  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
