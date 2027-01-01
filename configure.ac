dnl
dnl autoconf input file for GNU grep
dnl
dnl Copyright (C) 1997-2006, 2009-2026 Free Software Foundation, Inc.
dnl Copyright (C) 2026 David Lin <dtwlin@gmail.com>
dnl
dnl This file is part of GNU grep.
dnl
dnl This program is free software; you can redistribute it and/or modify
dnl it under the terms of the GNU General Public License as published by
dnl the Free Software Foundation; either version 3, or (at your option)
dnl any later version.
dnl
dnl This program is distributed in the hope that it will be useful,
dnl but WITHOUT ANY WARRANTY; without even the implied warranty of
dnl MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
dnl GNU General Public License for more details.
dnl
dnl You should have received a copy of the GNU General Public License
dnl along with this program.  If not, see <https://www.gnu.org/licenses/>.

AC_INIT([GNU grep],
        [3.12],
        [dtwlin@gmail.com])

AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_SRCDIR([src/grep.c])
AC_DEFINE([GREP], 1, [We are building grep])
AC_PREREQ([2.64])
AC_CONFIG_MACRO_DIRS([m4])

dnl Automake stuff.
AM_INIT_AUTOMAKE([1.11 dist-xz color-tests parallel-tests
                  subdir-objects])
AM_SILENT_RULES([yes]) # make --enable-silent-rules the default.

AC_CONFIG_HEADERS([config.h:config.hin])

AC_DEFUN([gl_THREADLIB_DEFAULT_NO])

dnl Checks for programs.
AC_CANONICAL_HOST
AC_PROG_AWK
AC_PROG_INSTALL
AC_PROG_CC([clang gcc cc])
gl_EARLY
AC_PROG_RANLIB
PKG_PROG_PKG_CONFIG([0.9.0], [PKG_CONFIG=false])

# grep never invokes mbrtoc32 or mbrlen on empty input,
# so don't worry about this common bug,
# as working around it would merely slow grep down.
gl_cv_func_mbrtowc_empty_input='assume yes'
gl_cv_func_mbrlen_empty_input='assume yes'

# Reject system regex if it misses the empty match in tests/triple-backref.
# glibc 2.44 passes gnulib's m4/regex.m4 probes (e.g. "^(.?)(.?).?\\2\\1"
# matches "a" via the middle ".?"), yet still fails "(.?)(.?)(.?)\\3\\2\\1"
# on "a" when subexpression registers are requested.  Setting the cache var
# before gl_INIT makes gl_REGEX select the included lib/regex.c.
if test -z "$with_included_regex" \
   && test -z "$gl_cv_func_re_compile_pattern_working"; then
  AC_RUN_IFELSE(
    [AC_LANG_PROGRAM(
      [[#include <regex.h>]],
      [[regex_t re;
        regmatch_t pm[4];
        if (regcomp (&re, "(.?)(.?)(.?)\\\\3\\\\2\\\\1", REG_EXTENDED) != 0)
          return 1;
        int rc = regexec (&re, "a", 4, pm, 0);
        regfree (&re);
        return rc != 0;]])],
    [],
    [gl_cv_func_re_compile_pattern_working=no],
    [:])
fi

dnl Checks for typedefs, structures, and compiler characteristics.
gl_INIT

# Ensure VLAs are not used.
# Note -Wvla is implicitly added by gl_MANYWARN_ALL_GCC
AC_DEFINE([GNULIB_NO_VLA], [1], [Define to 1 to disable use of VLAs])

# Tell Gnulib to use optimizations for single-threaded programs,
# in addition to what unlocked-io and wchar-single already do.
AC_DEFINE([GNULIB_EXCLUDE_SINGLE_THREAD], [1],
  [Define to 1 as the 'exclude' module's functions
   are invoked from a single thread.])
AC_DEFINE([GNULIB_LOCALENAME_SINGLE_THREAD], [1],
  [Define to 1 as the 'localename' module's functions
   are invoked from a single thread.])
AC_DEFINE([GNULIB_MBRTOWC_SINGLE_THREAD], [1],
  [Define to 1 as the 'mbrtoc32' and 'regex' modules' functions
   are invoked from a single thread.])
AC_DEFINE([GNULIB_REGEX_SINGLE_THREAD], [1],
  [Define to 1 as the 'regex' module's functions
   are invoked from a single thread.])
AC_DEFINE([GNULIB_SIGPROCMASK_SINGLE_THREAD], [1],
  [Define to 1 if programs call functions like pthread_sigmask, signal,
   and sigaction from a single thread.])

# The test suite needs to know if we have a working perl.
AM_CONDITIONAL([HAVE_PERL], [test "$gl_cv_prog_perl" != no])

# gl_GCC_VERSION_IFELSE([major], [minor], [run-if-found], [run-if-not-found])
# ------------------------------------------------
# If $CPP is gcc-MAJOR.MINOR or newer, then run RUN-IF-FOUND.
# Otherwise, run RUN-IF-NOT-FOUND.
AC_DEFUN([gl_GCC_VERSION_IFELSE],
  [AC_PREPROC_IFELSE(
    [AC_LANG_PROGRAM(
      [[
#if ($1) < __GNUC__ || (($1) == __GNUC__ && ($2) <= __GNUC_MINOR__)
/* ok */
#else
# error "your version of gcc is older than $1.$2"
#endif
      ]]),
    ], [$3], [$4])
  ]
)

AC_ARG_ENABLE([gcc-warnings],
  [AS_HELP_STRING([--enable-gcc-warnings@<:@=TYPE@:>@],
    [control generation of GCC and Clang warnings.  The TYPE 'no' disables
     warnings (default for non-developer builds); 'yes' generates
     cheap warnings if available (default for developer builds);
     'expensive' in addition generates expensive-to-compute warnings
     if available.])],
  [case $enableval in
     no|yes|expensive) ;;
     *)      AC_MSG_ERROR([bad value $enableval for gcc-warnings option]) ;;
   esac
   gl_gcc_warnings=$enableval],
  [
   # GCC 4.6+ and Clang 10+ (Apple Clang 12+) provide fine-grained
   # diagnostic pragmas and fallthrough attributes.  Auto-enable
   # warnings when building from a git checkout.  Clang reports
   # __GNUC__ 4.2, so test it explicitly alongside GCC.
   gl_gcc_warnings=no
   if test -d "$srcdir"/.git && ! test -f "$srcdir"/.tarball-version; then
     gl_GCC_VERSION_IFELSE([4], [6], [gl_gcc_warnings=yes],
       [AC_PREPROC_IFELSE(
          [AC_LANG_PROGRAM([[
#if (defined __clang__                                             \
     && (defined __apple_build_version__                           \
         ? 12000000 <= __apple_build_version__                     \
         : 10 <= __clang_major__))
/* ok */
#else
# error "clang is older than 10 (or Apple clang older than 12)"
#endif
          ]])],
          [gl_gcc_warnings=yes])])
   fi]
)

if test $gl_gcc_warnings != no; then
  gl_WARN_ADD([-Werror], [WERROR_CFLAGS])
  AC_SUBST([WERROR_CFLAGS])

  ew=
  AS_IF([test $gl_gcc_warnings != expensive],
    [# -fanalyzer and related options slow GCC considerably.
     ew="$ew -fanalyzer -Wno-analyzer-double-free -Wno-analyzer-malloc-leak"
     ew="$ew -Wno-analyzer-null-dereference -Wno-analyzer-use-after-free"])

  nw=$ew
  # This, $nw, is the list of warnings we disable.
  nw="$nw -Wvla"                    # suppress a warning in regexec.h
  nw="$nw -Winline"                 # suppress warnings from streq.h's streq5
  nw="$nw -Wsystem-headers"         # Don't let system headers trigger warnings
  nw="$nw -Wstack-protector"        # generates false alarms for useful code
  nw="$nw -Wunused-macros"          # probed below without confdefs -Werror

  gl_MANYWARN_ALL_GCC([ws])
  gl_MANYWARN_COMPLEMENT([ws], [$ws], [$nw])
  for w in $ws; do
    gl_WARN_ADD([$w])
  done

  # m4/warnings.m4 probes AC_LANG_PROGRAM with bare -Werror, so Clang
  # rejects -Wunused-macros on unused HAVE_* macros in confdefs.h.
  gl_saved_uw=$gl_unknown_warnings_are_errors
  case $gl_saved_uw in
    *-Wunknown-warning-option*)
      gl_unknown_warnings_are_errors='-Werror=unknown-warning-option' ;;
  esac
  gl_WARN_ADD([-Wunused-macros])
  gl_unknown_warnings_are_errors=$gl_saved_uw

  # gl_MANYWARN_ALL_GCC probes several options only in GCC-suffixed form
  # (=N or =strict) or bare -fstrict-flex-arrays, which Clang rejects.
  # Add the Clang forms only when the stricter GCC form was not accepted.
  case " $WARN_CFLAGS " in
    *" -Wimplicit-fallthrough="*) ;;
    *) gl_WARN_ADD([-Wimplicit-fallthrough]) ;;
  esac
  case " $WARN_CFLAGS " in
    *" -Wcast-align="*) ;;
    *) gl_WARN_ADD([-Wcast-align]) ;;
  esac
  case " $WARN_CFLAGS " in
    *" -Wunused-const-variable="*) ;;
    *) gl_WARN_ADD([-Wunused-const-variable]) ;;
  esac
  case " $WARN_CFLAGS " in
    *" -fstrict-flex-arrays"*) ;;
    *) gl_WARN_ADD([-fstrict-flex-arrays=3]) ;;
  esac

  # Additional high-signal Clang diagnostics not in gl_MANYWARN_ALL_GCC
  # (rejected cleanly on GCC by gl_WARN_ADD).
  for w in \
    -Warray-bounds-pointer-arithmetic \
    -Wassign-enum \
    -Wbitfield-enum-conversion \
    -Wduplicate-enum \
    -Wformat-type-confusion \
    -Wloop-analysis \
    -Wnon-literal-null-conversion \
    -Wnull-pointer-arithmetic \
    -Wnull-pointer-subtraction \
    -Wshift-sign-overflow \
    -Wstring-conversion \
    -Wunreachable-code-break \
    -Wunreachable-code-return
  do
    gl_WARN_ADD([$w])
  done
  gl_WARN_ADD([-Wtrailing-whitespace]) # This project's coding style
  gl_WARN_ADD([-Wno-missing-field-initializers]) # We need this one
  gl_WARN_ADD([-Wno-sign-compare])     # Too many warnings for now
  gl_WARN_ADD([-Wno-unused-parameter]) # Too many warnings for now
  gl_WARN_ADD([-Wno-cast-function-type]) # sig-handler.h's sa_handler_t cast
  gl_WARN_ADD([-Wno-deprecated-declarations]) # clang complains about sprintf
  gl_WARN_ADD([-Wno-keyword-macro])

  # In spite of excluding -Wlogical-op above, it is enabled, as of
  # gcc 4.5.0 20090517, and it provokes warnings in cat.c, dd.c, truncate.c
  gl_WARN_ADD([-Wno-logical-op])

  AC_SUBST([WARN_CFLAGS])

  AC_DEFINE([lint], [1], [Define to 1 if the compiler is checking for lint.])
  AC_DEFINE([GNULIB_PORTCHECK], [1], [enable some gnulib portability checks])
  AH_VERBATIM([GNULIB_PORTCHECK_FORTIFY_SOURCE],
  [/* Enable compile-time and run-time bounds-checking, and some warnings,
      without upsetting glibc 2.15+. */
   #if (defined GNULIB_PORTCHECK && !defined _FORTIFY_SOURCE \
        && defined __OPTIMIZE__ && __OPTIMIZE__)
   # define _FORTIFY_SOURCE 2
   #endif
  ])

  # We use a slightly smaller set of warning options for lib/.
  # Remove the following and save the result in GNULIB_WARN_CFLAGS.
  nw=
  nw="$nw -Wunused-macros"
  nw="$nw -Wstring-conversion"      # lib/dfa.c uses assert (!"...")
  gl_WARN_ADD([-Wno-format-nonliteral])
  gl_MANYWARN_COMPLEMENT([GNULIB_WARN_CFLAGS], [$WARN_CFLAGS], [$nw])
  AC_SUBST([GNULIB_WARN_CFLAGS])

  # For gnulib-tests, the set is slightly smaller still.
  # It's not worth being this picky about test programs.
  nw=
  nw="$nw -Wformat-truncation=2"    # False alarm in strerror_r.c
  nw="$nw -Wmissing-declarations"
  nw="$nw -Wmissing-prototypes"
  nw="$nw -Wmissing-variable-declarations"
  nw="$nw -Wnull-dereference"
  nw="$nw -Wold-style-definition"
  nw="$nw -Wstrict-prototypes"
  nw="$nw -Wsuggest-attribute=cold"
  nw="$nw -Wsuggest-attribute=const"
  nw="$nw -Wsuggest-attribute=format"
  nw="$nw -Wsuggest-attribute=pure"
  nw="$nw -Wunreachable-code-return" # test-xalloc-die.c after xalloc_die

  # Disable to avoid warnings in e.g., test-intprops.c and test-limits-h.c
  # due to overlong expansions like this:
  # test-intprops.c:147:5: error: string literal of length 9531 exceeds \
  # maximum length 4095 that ISO C99 compilers are required to support
  nw="$nw -Woverlength-strings"

  gl_MANYWARN_COMPLEMENT([GNULIB_TEST_WARN_CFLAGS],
                         [$GNULIB_WARN_CFLAGS], [$nw])
  gl_WARN_ADD([-Wno-return-type], [GNULIB_TEST_WARN_CFLAGS])
  AC_SUBST([GNULIB_TEST_WARN_CFLAGS])
fi

# By default, argmatch should fail calling usage (2) (EXIT_TROUBLE).
AC_DEFINE([ARGMATCH_DIE], [usage (2)],
          [Define to the function xargmatch calls on failures.])
AC_DEFINE([ARGMATCH_DIE_DECL], [void usage (int _e)],
          [Define to the declaration of the xargmatch failure function.])

AC_CHECK_FUNCS_ONCE([setlocale memrchr])

dnl src/lookahead.c needs reads that fail rather than wait for the disk.
AC_CACHE_CHECK([for preadv2 with RWF_NOWAIT],
  [grep_cv_func_preadv2_nowait],
  [AC_LINK_IFELSE(
     [AC_LANG_PROGRAM([[#include <sys/uio.h>]],
        [[struct iovec iov = { 0 };
          return preadv2 (0, &iov, 1, 0, RWF_NOWAIT) < 0;]])],
     [grep_cv_func_preadv2_nowait=yes],
     [grep_cv_func_preadv2_nowait=no])])
if test "$grep_cv_func_preadv2_nowait" = yes; then
  AC_DEFINE([HAVE_PREADV2_NOWAIT], [1],
            [Define to 1 if preadv2 and RWF_NOWAIT exist.])
fi

dnl I18N feature
AM_GNU_GETTEXT_VERSION([0.18.2])
AM_GNU_GETTEXT([external])

dnl Some installers want to be informed if we do not use our regex.
dnl For example, if the host platform uses dynamic linking and the installer
dnl knows that the grep may be invoked on other hosts with buggy libraries,
dnl then the installer should configure --with-included-regex.
AM_CONDITIONAL([USE_INCLUDED_REGEX], [test "$ac_use_included_regex" = yes])
if test "$ac_use_included_regex" = no; then
  AC_MSG_WARN([Included lib/regex.c not used])
else
  AC_DEFINE([USE_INCLUDED_REGEX], 1, [building with included regex code])
fi

gl_FUNC_PCRE
AM_CONDITIONAL([USE_PCRE], [test $use_pcre = yes])

dnl Skip thread-pool teardown at exit only in uninstrumented release builds.
case " $CFLAGS $LDFLAGS " in
  *--coverage*|*-fprofile-arcs*|*-ftest-coverage*|\
  *-fprofile-generate*|*-fcs-profile-generate*|\
  *-fprofile-instr-generate*|*-fcoverage-mapping*|\
  *-fsanitize=*|*-pg*)
    ;;
  *)
    AC_DEFINE([GREP_ALLOW_FAST_EXIT], [1],
              [Define to 1 to skip thread-pool join and free at exit.])
    ;;
esac

case $host_os in
  mingw*) suffix=w32 ;;
  *) suffix=posix ;;
esac
COLORIZE_SOURCE=colorize-$suffix.c
AC_SUBST([COLORIZE_SOURCE])

AC_CONFIG_FILES([
  Makefile
  lib/Makefile
  src/Makefile
  tests/Makefile
  po/Makefile.in
  doc/Makefile
  gnulib-tests/Makefile
])
AC_OUTPUT
