/* LD_PRELOAD shim that perturbs thread scheduling and I/O for tests.

   Copyright (C) 2026 David Lin <dtwlin@gmail.com>

   Copying and distribution of this file, with or without modification,
   are permitted in any medium without royalty provided the copyright
   notice and this notice are preserved.

   Each probabilistic hook draws from a per-thread pseudo-random generator
   seeded from CHAOS_SEED, so that a run can be replayed as far as the
   scheduler allows.  Probabilities are decimal fractions.  Every hook is
   opt-in and disabled when its environment variable is unset.

     CHAOS_SEED=N                  seed (default 1)
     CHAOS_YIELD=P                 yield after mutex unlock / cond signal /
                                   broadcast / pthread_create with prob P
     CHAOS_SLEEP=P:USEC            sleep up to USEC us at the same points
     CHAOS_SPURIOUS=P              spurious pthread_cond_wait wakeups
     CHAOS_SHORT_READ=P            short read on non-regular fds
     CHAOS_SHORT_READ_REG=P        short read on regular fds
     CHAOS_EINTR=P                 read fails with EINTR with prob P
     CHAOS_FAIL_PTHREAD_AT=N       fail Nth+ pthread_create with EAGAIN
     CHAOS_FAIL_MMAP=MODE[:MINLEN] fail matching mmap with ENOMEM; MODE is
                                   anon, fixed, populate, noreserve,
                                   file_ro, or any
     CHAOS_READ_EIO_AT=N           fail Nth matching read with EIO
     CHAOS_READ_EIO_FD=FD          restrict READ_EIO / READ_MAX to FD
     CHAOS_READ_MAX=N              cap read length to N bytes
     CHAOS_PREAD_EINTR=P           pread fails with EINTR (capped retries)
     CHAOS_PREAD_SHORT=P[:MAX]     short pread (capped to MAX if given)
     CHAOS_PREAD_EIO_AT=N          fail Nth pread with EIO
     CHAOS_GETDENTS_EIO_AT=N       fail Nth getdents64 with EIO
     CHAOS_DT_UNKNOWN=1            rewrite getdents64 d_type to DT_UNKNOWN
     CHAOS_ZERO_INO=1              rewrite getdents64 d_ino to 0
     CHAOS_MUTATE_DIR_TO_FILE=NAME rewrite d_type of NAME to DT_DIR
     CHAOS_MUTATE_FILE_TO_DIR=NAME rewrite d_type of NAME to DT_REG
     CHAOS_FSTAT_FAIL_AT=N         fail Nth fstat (fd > 2) with EIO
     CHAOS_FSTATAT_FAIL_AT=N       fail Nth fstatat with EIO
     CHAOS_STALE_REOPEN=1|NAME     perturb st_ino on 2nd open of a dir
     CHAOS_WRITE_ENOSPC_AT=N       fail Nth+ stdout write/flush with ENOSPC
     CHAOS_FSTATFS_TYPE=HEX        override statfs.f_type in fstatfs

   The hooks act only on calls that go through the dynamic linker, so
   the C library's internal locking and I/O are left alone.  */

#undef _FORTIFY_SOURCE
#define _GNU_SOURCE 1
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#ifdef __linux__
# include <sys/vfs.h>
#endif
#include <unistd.h>

enum
{
  MMAP_FAIL_NONE = 0,
  MMAP_FAIL_ANON,
  MMAP_FAIL_FIXED,
  MMAP_FAIL_POPULATE,
  MMAP_FAIL_NORESERVE,
  MMAP_FAIL_FILE_RO,
  MMAP_FAIL_ANY,
  MAX_TRACKED_FD = 4096,
  MAX_SEEN_DIRS = 512
};

static double p_yield, p_sleep, p_spurious, p_short_read, p_short_read_reg;
static double p_eintr, p_pread_eintr, p_pread_short;
static unsigned int sleep_usec;
static uint64_t seed = 1;

static unsigned long fail_pthread_at;
static _Atomic unsigned long pthread_create_cnt;

static int fail_mmap_mode;
static size_t fail_mmap_minlen;

static unsigned long read_eio_at;
static int read_eio_fd = -1;
static size_t read_max;
static _Atomic unsigned long read_eio_cnt;

static unsigned long pread_eio_at;
static size_t pread_short_max;
static _Atomic unsigned long pread_cnt;

static unsigned long getdents_eio_at;
static _Atomic unsigned long getdents_cnt;
static int dt_unknown;
static int zero_ino;
static char const *mutate_dir_to_file;
static char const *mutate_file_to_dir;

static unsigned long fstat_fail_at;
static _Atomic unsigned long fstat_cnt;
static unsigned long fstatat_fail_at;
static _Atomic unsigned long fstatat_cnt;

static char const *stale_reopen;
static int stale_reopen_any;
static pthread_mutex_t stale_mu = PTHREAD_MUTEX_INITIALIZER;
static struct
{
  dev_t dev;
  ino_t ino;
} seen_dirs[MAX_SEEN_DIRS];
static size_t seen_dirs_n;
static _Atomic unsigned char fd_stale[MAX_TRACKED_FD];

static unsigned long write_enospc_at;
static _Atomic unsigned long write_stdout_cnt;

static int fstatfs_override;
static unsigned long fstatfs_type;

static int (*real_mutex_lock) (pthread_mutex_t *);
static int (*real_mutex_unlock) (pthread_mutex_t *);
static int (*real_cond_signal) (pthread_cond_t *);
static int (*real_cond_broadcast) (pthread_cond_t *);
static int (*real_cond_wait) (pthread_cond_t *, pthread_mutex_t *);
static int (*real_create) (pthread_t *, pthread_attr_t const *,
                           void *(*) (void *), void *);
static ssize_t (*real_read) (int, void *, size_t);
static ssize_t (*real_pread) (int, void *, size_t, off_t);
static void *(*real_mmap) (void *, size_t, int, int, int, off_t);
static int (*real_open) (char const *, int, ...);
static int (*real_openat) (int, char const *, int, ...);
#ifdef __GLIBC__
static int (*real_open_2) (char const *, int);
static int (*real_openat_2) (int, char const *, int);
#endif
static int (*real_close) (int);
static int (*real_fstat) (int, struct stat *);
static int (*real_fstatat) (int, char const *, struct stat *, int);
static ssize_t (*real_write) (int, void const *, size_t);
static size_t (*real_fwrite) (void const *, size_t, size_t, FILE *);
static size_t (*real_fwrite_unlocked) (void const *, size_t, size_t, FILE *);
static int (*real_fputs_unlocked) (char const *, FILE *);
static int (*real_fputc) (int, FILE *);
static int (*real_fputc_unlocked) (int, FILE *);
static int (*real_fflush) (FILE *);
static int (*real_fflush_unlocked) (FILE *);
#if defined __linux__ && defined __GLIBC__ \
    && (2 < __GLIBC__ + (30 <= __GLIBC_MINOR__))
static ssize_t (*real_getdents64) (int, void *, size_t);
#endif
#ifdef __linux__
static int (*real_fstatfs) (int, struct statfs *);
#endif

static __thread uint64_t rng;
static __thread int is_main_thread;
static __thread int pread_eintr_streak;

static int
streq (char const *a, char const *b)
{
  size_t na = strlen (a);
  return na == strlen (b) && memcmp (a, b, na) == 0;
}

static char const *
path_base (char const *path)
{
  char const *s = strrchr (path, '/');
  return s ? s + 1 : path;
}

static double
env_prob (char const *name)
{
  char const *v = getenv (name);
  return v ? strtod (v, NULL) : 0;
}

static unsigned long
env_ulong (char const *name)
{
  char const *v = getenv (name);
  return (v && *v) ? strtoul (v, NULL, 10) : 0;
}

static void
resolve (void)
{
  real_mutex_lock = dlsym (RTLD_NEXT, "pthread_mutex_lock");
  real_mutex_unlock = dlsym (RTLD_NEXT, "pthread_mutex_unlock");
  real_cond_signal = dlsym (RTLD_NEXT, "pthread_cond_signal");
  real_cond_broadcast = dlsym (RTLD_NEXT, "pthread_cond_broadcast");
  real_cond_wait = dlsym (RTLD_NEXT, "pthread_cond_wait");
  real_create = dlsym (RTLD_NEXT, "pthread_create");
  real_read = dlsym (RTLD_NEXT, "read");
  real_pread = dlsym (RTLD_NEXT, "pread");
  real_mmap = dlsym (RTLD_NEXT, "mmap");
  real_open = dlsym (RTLD_NEXT, "open");
  real_openat = dlsym (RTLD_NEXT, "openat");
#ifdef __GLIBC__
  real_open_2 = dlsym (RTLD_NEXT, "__open_2");
  real_openat_2 = dlsym (RTLD_NEXT, "__openat_2");
#endif
  real_close = dlsym (RTLD_NEXT, "close");
  real_fstat = dlsym (RTLD_NEXT, "fstat");
  real_fstatat = dlsym (RTLD_NEXT, "fstatat");
  real_write = dlsym (RTLD_NEXT, "write");
  real_fwrite = dlsym (RTLD_NEXT, "fwrite");
  real_fwrite_unlocked = dlsym (RTLD_NEXT, "fwrite_unlocked");
  real_fputs_unlocked = dlsym (RTLD_NEXT, "fputs_unlocked");
  real_fputc = dlsym (RTLD_NEXT, "fputc");
  real_fputc_unlocked = dlsym (RTLD_NEXT, "fputc_unlocked");
  real_fflush = dlsym (RTLD_NEXT, "fflush");
  real_fflush_unlocked = dlsym (RTLD_NEXT, "fflush_unlocked");
#if defined __linux__ && defined __GLIBC__ \
    && (2 < __GLIBC__ + (30 <= __GLIBC_MINOR__))
  real_getdents64 = dlsym (RTLD_NEXT, "getdents64");
#endif
#ifdef __linux__
  real_fstatfs = dlsym (RTLD_NEXT, "fstatfs");
#endif
}

static void
parse_fail_mmap (char const *v)
{
  if (!v || !*v)
    return;
  char mode[32];
  char const *colon = strchr (v, ':');
  size_t mlen = colon ? (size_t) (colon - v) : strlen (v);
  if (mlen >= sizeof mode)
    mlen = sizeof mode - 1;
  memcpy (mode, v, mlen);
  mode[mlen] = '\0';
  if (colon && colon[1])
    fail_mmap_minlen = strtoull (colon + 1, NULL, 10);

  if (streq (mode, "anon"))
    fail_mmap_mode = MMAP_FAIL_ANON;
  else if (streq (mode, "fixed"))
    fail_mmap_mode = MMAP_FAIL_FIXED;
  else if (streq (mode, "populate"))
    fail_mmap_mode = MMAP_FAIL_POPULATE;
  else if (streq (mode, "noreserve"))
    fail_mmap_mode = MMAP_FAIL_NORESERVE;
  else if (streq (mode, "file_ro"))
    fail_mmap_mode = MMAP_FAIL_FILE_RO;
  else if (streq (mode, "any"))
    fail_mmap_mode = MMAP_FAIL_ANY;
}

__attribute__ ((constructor)) static void
chaos_init (void)
{
  is_main_thread = 1;
  resolve ();
  char const *s = getenv ("CHAOS_SEED");
  if (s)
    seed = strtoull (s, NULL, 10);
  p_yield = env_prob ("CHAOS_YIELD");
  p_spurious = env_prob ("CHAOS_SPURIOUS");
  p_short_read = env_prob ("CHAOS_SHORT_READ");
  p_short_read_reg = env_prob ("CHAOS_SHORT_READ_REG");
  p_eintr = env_prob ("CHAOS_EINTR");
  char const *sl = getenv ("CHAOS_SLEEP");
  if (sl)
    {
      char *end;
      p_sleep = strtod (sl, &end);
      if (*end == ':')
        sleep_usec = strtoul (end + 1, NULL, 10);
    }

  fail_pthread_at = env_ulong ("CHAOS_FAIL_PTHREAD_AT");
  parse_fail_mmap (getenv ("CHAOS_FAIL_MMAP"));

  read_eio_at = env_ulong ("CHAOS_READ_EIO_AT");
  char const *rfd = getenv ("CHAOS_READ_EIO_FD");
  if (rfd && *rfd)
    read_eio_fd = (int) strtol (rfd, NULL, 10);
  read_max = env_ulong ("CHAOS_READ_MAX");

  p_pread_eintr = env_prob ("CHAOS_PREAD_EINTR");
  char const *ps = getenv ("CHAOS_PREAD_SHORT");
  if (ps && *ps)
    {
      char *end;
      p_pread_short = strtod (ps, &end);
      if (*end == ':')
        pread_short_max = strtoull (end + 1, NULL, 10);
    }
  pread_eio_at = env_ulong ("CHAOS_PREAD_EIO_AT");

  getdents_eio_at = env_ulong ("CHAOS_GETDENTS_EIO_AT");
  dt_unknown = env_ulong ("CHAOS_DT_UNKNOWN") != 0;
  zero_ino = env_ulong ("CHAOS_ZERO_INO") != 0;
  char const *md2f = getenv ("CHAOS_MUTATE_DIR_TO_FILE");
  if (md2f && *md2f)
    mutate_dir_to_file = md2f;
  char const *mf2d = getenv ("CHAOS_MUTATE_FILE_TO_DIR");
  if (mf2d && *mf2d)
    mutate_file_to_dir = mf2d;

  fstat_fail_at = env_ulong ("CHAOS_FSTAT_FAIL_AT");
  fstatat_fail_at = env_ulong ("CHAOS_FSTATAT_FAIL_AT");
  char const *sr = getenv ("CHAOS_STALE_REOPEN");
  if (sr && *sr)
    {
      stale_reopen = sr;
      stale_reopen_any = streq (sr, "1");
    }

  write_enospc_at = env_ulong ("CHAOS_WRITE_ENOSPC_AT");

  char const *fst = getenv ("CHAOS_FSTATFS_TYPE");
  if (fst && *fst)
    {
      fstatfs_override = 1;
      fstatfs_type = strtoul (fst, NULL, 16);
    }

  char const *pr = getenv ("CHAOS_PROBE_FILE");
  if (pr && *pr)
    {
      int fd = real_open (pr, O_WRONLY | O_CREAT | O_TRUNC, 0600);
      if (0 <= fd)
        real_close (fd);
    }
}

static uint64_t
chaos_rand (void)
{
  if (!rng)
    {
#ifdef SYS_gettid
      uint64_t tid = (uint64_t) syscall (SYS_gettid);
#else
      uint64_t tid = (uint64_t) (uintptr_t) pthread_self ();
#endif
      rng = (seed * 0x9E3779B97F4A7C15ull) ^ (tid * 0xBF58476D1CE4E5B9ull) ^ 1;
    }
  rng ^= rng << 13;
  rng ^= rng >> 7;
  rng ^= rng << 17;
  return rng;
}

static int
chaos_hit (double p)
{
  return 0 < p && (chaos_rand () >> 11) * 0x1.0p-53 < p;
}

static void
chaos_point (void)
{
  int saved_errno = errno;
  if (chaos_hit (p_sleep) && sleep_usec)
    {
      int fd = is_main_thread ? -1
               : real_open ("/dev/null", O_RDONLY | O_CLOEXEC);
      usleep (chaos_rand () % sleep_usec);
      if (0 <= fd)
        real_close (fd);
    }
  else if (chaos_hit (p_yield))
    sched_yield ();
  errno = saved_errno;
}

int
pthread_mutex_unlock (pthread_mutex_t *m)
{
  if (!real_mutex_unlock)
    resolve ();
  int r = real_mutex_unlock (m);
  chaos_point ();
  return r;
}

int
pthread_cond_signal (pthread_cond_t *c)
{
  if (!real_cond_signal)
    resolve ();
  int r = real_cond_signal (c);
  chaos_point ();
  return r;
}

int
pthread_cond_broadcast (pthread_cond_t *c)
{
  if (!real_cond_broadcast)
    resolve ();
  int r = real_cond_broadcast (c);
  chaos_point ();
  return r;
}

int
pthread_cond_wait (pthread_cond_t *c, pthread_mutex_t *m)
{
  if (!real_cond_wait)
    resolve ();
  if (chaos_hit (p_spurious))
    {
      /* A spurious wakeup: let others take the mutex, then return as if
         signaled.  Callers must check their condition again.  */
      real_mutex_unlock (m);
      sched_yield ();
      real_mutex_lock (m);
      return 0;
    }
  return real_cond_wait (c, m);
}

int
pthread_create (pthread_t *t, pthread_attr_t const *attr,
                void *(*fn) (void *), void *arg)
{
  if (!real_create)
    resolve ();
  if (fail_pthread_at)
    {
      unsigned long n = atomic_fetch_add (&pthread_create_cnt, 1) + 1;
      if (n >= fail_pthread_at)
        return EAGAIN;
    }
  int r = real_create (t, attr, fn, arg);
  chaos_point ();
  return r;
}

static int
mmap_should_fail (size_t length, int prot, int flags, int fd)
{
  if (!fail_mmap_mode || length < fail_mmap_minlen)
    return 0;
  switch (fail_mmap_mode)
    {
    case MMAP_FAIL_ANON:
      {
        int mask = MAP_ANONYMOUS | MAP_FIXED;
#ifdef MAP_NORESERVE
        mask |= MAP_NORESERVE;
#endif
#ifdef MAP_POPULATE
        mask |= MAP_POPULATE;
#endif
        return (flags & mask) == MAP_ANONYMOUS;
      }
    case MMAP_FAIL_FIXED:
      return (flags & MAP_FIXED) != 0 && fd >= 0;
    case MMAP_FAIL_POPULATE:
#ifdef MAP_POPULATE
      return (flags & MAP_POPULATE) != 0;
#else
      return 0;
#endif
    case MMAP_FAIL_NORESERVE:
#ifdef MAP_NORESERVE
      return (flags & MAP_NORESERVE) != 0;
#else
      return 0;
#endif
    case MMAP_FAIL_FILE_RO:
      return (fd >= 0 && !(flags & (MAP_ANONYMOUS | MAP_FIXED))
              && prot == PROT_READ);
    case MMAP_FAIL_ANY:
      return 1;
    default:
      return 0;
    }
}

void *
mmap (void *addr, size_t length, int prot, int flags, int fd, off_t offset)
{
  if (!real_mmap)
    resolve ();
  if (mmap_should_fail (length, prot, flags, fd))
    {
      errno = ENOMEM;
      return MAP_FAILED;
    }
  return real_mmap (addr, length, prot, flags, fd, offset);
}

ssize_t
read (int fd, void *buf, size_t n)
{
  if (!real_read)
    resolve ();
  if (read_eio_at)
    {
      int match = (read_eio_fd >= 0 ? fd == read_eio_fd : !isatty (fd));
      if (match)
        {
          unsigned long c = atomic_fetch_add (&read_eio_cnt, 1) + 1;
          if (c == read_eio_at)
            {
              errno = EIO;
              return -1;
            }
        }
    }
  if (read_max && n > read_max
      && (read_eio_fd < 0 || fd == read_eio_fd))
    n = read_max;
  if (chaos_hit (p_eintr))
    {
      errno = EINTR;
      return -1;
    }
  if (1 < n && (0 < p_short_read || 0 < p_short_read_reg))
    {
      struct stat st;
      double p = (real_fstat (fd, &st) == 0 && S_ISREG (st.st_mode)
                  ? p_short_read_reg : p_short_read);
      if (chaos_hit (p))
        n = 1 + chaos_rand () % (n - 1);
    }
  return real_read (fd, buf, n);
}

ssize_t
pread (int fd, void *buf, size_t n, off_t offset)
{
  if (!real_pread)
    resolve ();
  if (pread_eio_at)
    {
      unsigned long c = atomic_fetch_add (&pread_cnt, 1) + 1;
      if (c == pread_eio_at)
        {
          errno = EIO;
          return -1;
        }
    }
  if (0 < p_pread_eintr && pread_eintr_streak < 3
      && (p_pread_eintr >= 1.0 || chaos_hit (p_pread_eintr)))
    {
      pread_eintr_streak++;
      errno = EINTR;
      return -1;
    }
  pread_eintr_streak = 0;
  if (1 < n && 0 < p_pread_short
      && (p_pread_short >= 1.0 || chaos_hit (p_pread_short)))
    {
      if (pread_short_max && n > pread_short_max)
        n = pread_short_max;
      else
        n = 1 + chaos_rand () % (n - 1);
    }
  return real_pread (fd, buf, n, offset);
}

#if defined __linux__ && defined __GLIBC__ \
    && (2 < __GLIBC__ + (30 <= __GLIBC_MINOR__))
ssize_t
getdents64 (int fd, void *buf, size_t count)
{
  if (!real_getdents64)
    resolve ();
  if (getdents_eio_at)
    {
      unsigned long c = atomic_fetch_add (&getdents_cnt, 1) + 1;
      if (c == getdents_eio_at)
        {
          errno = EIO;
          return -1;
        }
    }
  ssize_t n = real_getdents64 (fd, buf, count);
  if (0 < n && (dt_unknown || zero_ino
                || mutate_dir_to_file || mutate_file_to_dir))
    {
      char *p = buf;
      char *lim = p + n;
      while (p + offsetof (struct dirent64, d_name) < lim)
        {
          unsigned short reclen;
          memcpy (&reclen, p + offsetof (struct dirent64, d_reclen),
                  sizeof reclen);
          if (reclen == 0 || p + reclen > lim)
            break;
          char const *nm = p + offsetof (struct dirent64, d_name);
          if (dt_unknown)
            {
              unsigned char t = DT_UNKNOWN;
              memcpy (p + offsetof (struct dirent64, d_type), &t, sizeof t);
            }
          if (zero_ino)
            {
              ino64_t z = 0;
              memcpy (p + offsetof (struct dirent64, d_ino), &z, sizeof z);
            }
          if (mutate_dir_to_file && streq (nm, mutate_dir_to_file))
            {
              unsigned char t = DT_DIR;
              memcpy (p + offsetof (struct dirent64, d_type), &t, sizeof t);
            }
          if (mutate_file_to_dir && streq (nm, mutate_file_to_dir))
            {
              unsigned char t = DT_REG;
              memcpy (p + offsetof (struct dirent64, d_type), &t, sizeof t);
            }
          p += reclen;
        }
    }
  return n;
}
#endif

static void
track_dir_open (int fd, char const *path, int flags)
{
  if (!stale_reopen || fd < 0 || fd >= MAX_TRACKED_FD)
    return;
  atomic_store (&fd_stale[fd], 0);
  if (!(flags & O_DIRECTORY))
    return;
  int saved_errno = errno;
  struct stat st;
  if (real_fstat (fd, &st) == 0 && S_ISDIR (st.st_mode))
    {
      int seen = 0;
      real_mutex_lock (&stale_mu);
      for (size_t i = 0; i < seen_dirs_n; i++)
        if (seen_dirs[i].dev == st.st_dev && seen_dirs[i].ino == st.st_ino)
          {
            seen = 1;
            break;
          }
      if (!seen && seen_dirs_n < MAX_SEEN_DIRS)
        {
          seen_dirs[seen_dirs_n].dev = st.st_dev;
          seen_dirs[seen_dirs_n].ino = st.st_ino;
          seen_dirs_n++;
        }
      real_mutex_unlock (&stale_mu);
      if (seen && (stale_reopen_any
                   || streq (path_base (path), stale_reopen)))
        atomic_store (&fd_stale[fd], 1);
    }
  errno = saved_errno;
}

int
open (char const *path, int flags, ...)
{
  if (!real_open)
    resolve ();
  int fd;
  int need_mode = (flags & O_CREAT) != 0;
#ifdef O_TMPFILE
  need_mode |= (flags & O_TMPFILE) == O_TMPFILE;
#endif
  if (need_mode)
    {
      va_list ap;
      va_start (ap, flags);
      mode_t mode = va_arg (ap, mode_t);
      va_end (ap);
      fd = real_open (path, flags, mode);
    }
  else
    fd = real_open (path, flags);
  if (stale_reopen)
    track_dir_open (fd, path, flags);
  return fd;
}

int
openat (int dirfd, char const *path, int flags, ...)
{
  if (!real_openat)
    resolve ();
  int fd;
  int need_mode = (flags & O_CREAT) != 0;
#ifdef O_TMPFILE
  need_mode |= (flags & O_TMPFILE) == O_TMPFILE;
#endif
  if (need_mode)
    {
      va_list ap;
      va_start (ap, flags);
      mode_t mode = va_arg (ap, mode_t);
      va_end (ap);
      fd = real_openat (dirfd, path, flags, mode);
    }
  else
    fd = real_openat (dirfd, path, flags);
  if (stale_reopen)
    track_dir_open (fd, path, flags);
  return fd;
}

#ifdef __GLIBC__
/* Intercept glibc _FORTIFY_SOURCE redirects (e.g. under
   --enable-gcc-warnings, which defines GNULIB_PORTCHECK).  */
int
__open_2 (char const *path, int flags)
{
  if (!real_open_2)
    resolve ();
  int fd = real_open_2 (path, flags);
  if (stale_reopen)
    track_dir_open (fd, path, flags);
  return fd;
}

int
__openat_2 (int dirfd, char const *path, int flags)
{
  if (!real_openat_2)
    resolve ();
  int fd = real_openat_2 (dirfd, path, flags);
  if (stale_reopen)
    track_dir_open (fd, path, flags);
  return fd;
}

ssize_t
__read_chk (int fd, void *buf, size_t n, size_t buflen)
{
  if (n > buflen)
    abort ();
  return read (fd, buf, n);
}

ssize_t
__pread_chk (int fd, void *buf, size_t n, off_t offset, size_t buflen)
{
  if (n > buflen)
    abort ();
  return pread (fd, buf, n, offset);
}
#endif

int
close (int fd)
{
  if (!real_close)
    resolve ();
  if (stale_reopen && 0 <= fd && fd < MAX_TRACKED_FD)
    atomic_store (&fd_stale[fd], 0);
  return real_close (fd);
}

int
fstat (int fd, struct stat *st)
{
  if (!real_fstat)
    resolve ();
  if (fstat_fail_at && fd > STDERR_FILENO)
    {
      unsigned long c = atomic_fetch_add (&fstat_cnt, 1) + 1;
      if (c == fstat_fail_at)
        {
          errno = EIO;
          return -1;
        }
    }
  int r = real_fstat (fd, st);
  if (r == 0 && stale_reopen && 0 <= fd && fd < MAX_TRACKED_FD
      && atomic_exchange (&fd_stale[fd], 0))
    st->st_ino ^= 1;
  return r;
}

int
fstatat (int dirfd, char const *path, struct stat *st, int flags)
{
  if (!real_fstatat)
    resolve ();
  if (fstatat_fail_at)
    {
      unsigned long c = atomic_fetch_add (&fstatat_cnt, 1) + 1;
      if (c == fstatat_fail_at)
        {
          errno = EIO;
          return -1;
        }
    }
  return real_fstatat (dirfd, path, st, flags);
}

static int
stdout_enospc_hit (void)
{
  unsigned long c = atomic_fetch_add (&write_stdout_cnt, 1) + 1;
  return c >= write_enospc_at;
}

ssize_t
write (int fd, void const *buf, size_t count)
{
  if (!real_write)
    resolve ();
  if (write_enospc_at && fd == STDOUT_FILENO && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return -1;
    }
  return real_write (fd, buf, count);
}

#undef fwrite
#undef fwrite_unlocked
#undef fputs_unlocked
#undef fputc
#undef fputc_unlocked
#undef fflush
#undef fflush_unlocked

size_t
fwrite (void const *ptr, size_t size, size_t nmemb, FILE *stream)
{
  if (!real_fwrite)
    resolve ();
  if (write_enospc_at && stream == stdout && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return 0;
    }
  return real_fwrite (ptr, size, nmemb, stream);
}

size_t
fwrite_unlocked (void const *ptr, size_t size, size_t nmemb, FILE *stream)
{
  if (!real_fwrite_unlocked)
    resolve ();
  if (write_enospc_at && stream == stdout && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return 0;
    }
  return real_fwrite_unlocked (ptr, size, nmemb, stream);
}

int
fputs_unlocked (char const *s, FILE *stream)
{
  if (!real_fputs_unlocked)
    resolve ();
  if (write_enospc_at && stream == stdout && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return EOF;
    }
  return real_fputs_unlocked (s, stream);
}

int
fputc (int c, FILE *stream)
{
  if (!real_fputc)
    resolve ();
  if (write_enospc_at && stream == stdout && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return EOF;
    }
  return real_fputc (c, stream);
}

int
fputc_unlocked (int c, FILE *stream)
{
  if (!real_fputc_unlocked)
    resolve ();
  if (write_enospc_at && stream == stdout && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return EOF;
    }
  return real_fputc_unlocked (c, stream);
}

int
fflush (FILE *stream)
{
  if (!real_fflush)
    resolve ();
  if (write_enospc_at && (stream == stdout || stream == NULL)
      && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return EOF;
    }
  return real_fflush (stream);
}

int
fflush_unlocked (FILE *stream)
{
  if (!real_fflush_unlocked)
    resolve ();
  if (write_enospc_at && (stream == stdout || stream == NULL)
      && stdout_enospc_hit ())
    {
      errno = ENOSPC;
      return EOF;
    }
  return real_fflush_unlocked (stream);
}

#ifdef __linux__
int
fstatfs (int fd, struct statfs *buf)
{
  if (!real_fstatfs)
    resolve ();
  int r = real_fstatfs (fd, buf);
  if (r == 0 && fstatfs_override)
    buf->f_type = (typeof (buf->f_type)) fstatfs_type;
  return r;
}
#endif
