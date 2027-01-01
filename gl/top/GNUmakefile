# Having a separate GNUmakefile lets me 'include' the dynamically
# generated rules created via cfg.mk (package-local configuration)
# as well as maint.mk (generic maintainer rules).
# This makefile is used only if you run GNU Make.
# It is necessary if you want to build targets usually of interest
# only to the maintainer.

# Copyright (C) 2001, 2003, 2006-2026 Free Software Foundation, Inc.
# Copyright (C) 2026 David Lin <dtwlin@gmail.com>

# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.

# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.

# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# If the user runs GNU make but has not yet run ./configure,
# give them a diagnostic.
_gl-Makefile := $(wildcard [M]akefile)
ifneq ($(_gl-Makefile),)

# Make tar archive easier to reproduce.
export TAR_OPTIONS = --owner=0 --group=0 --numeric-owner --sort=name

# Allow the user to add to this in the Makefile.
ALL_RECURSIVE_TARGETS =

include Makefile

# Some projects override e.g., _autoreconf here.
-include $(srcdir)/cfg.mk

# Allow cfg.mk to override these.
_build-aux ?= build-aux
_autoreconf ?= autoreconf -v

include $(srcdir)/maint.mk

# Ensure that $(VERSION) is up to date for dist-related targets, but not
# for others: rerunning autoreconf and recompiling everything isn't cheap.
# This is not part of the essential workflow with .tarball-version.  Rather,
# it is meant to help the maintainer who has changed the current version
# but not done a "make distclean".
_have-git-version-gen := \
  $(shell test -f $(srcdir)/$(_build-aux)/git-version-gen && echo yes)
ifeq ($(_have-git-version-gen)0,yes$(MAKELEVEL))
  _is-dist-target ?= $(filter-out %clean, \
    $(filter maintainer-% dist% alpha beta stable,$(MAKECMDGOALS)))
  _is-install-target ?= $(filter-out %check, $(filter install%,$(MAKECMDGOALS)))
  ifneq (,$(_is-dist-target)$(_is-install-target))
    _curr-ver := $(shell cd $(srcdir)				\
                   && $(_build-aux)/git-version-gen		\
                         .tarball-version			\
                         $(git-version-gen-tag-sed-script))
    ifneq ($(_curr-ver),$(VERSION))
      ifeq ($(_curr-ver),UNKNOWN)
        $(info WARNING: unable to verify if $(VERSION) is the correct version)
      else
        ifneq (,$(_is-install-target))
          # GNU Coding Standards state that 'make install' should not cause
          # recompilation after 'make all'.  But as long as changing the version
          # string alters config.h, the cost of having 'make all' always have an
          # up-to-date version is prohibitive.  So, as a compromise, we merely
          # warn when installing a version string that is out of date; the user
          # should run 'autoreconf' (or something like 'make distcheck') to
          # fix the version, 'make all' to propagate it, then 'make install'.
          $(info WARNING: version string $(VERSION) is out of date;)
          $(info run '$(MAKE) _version' to fix it)
        else
          $(info INFO: running autoreconf for new version string: $(_curr-ver))
GNUmakefile: _version
	touch GNUmakefile
        endif
      endif
    endif
  endif
endif

.PHONY: _version
_version:
	cd $(srcdir) && rm -rf autom4te.cache .version && $(_autoreconf)
	$(MAKE) $(AM_MAKEFLAGS) Makefile

else

# --- BEGIN Supercharged grep fresh-checkout 'make install' shortcut ---
_sc-is-git := $(and $(wildcard .git),$(if $(wildcard .tarball-version),,yes))
ifeq ($(MAKECMDGOALS):$(_sc-is-git),install:yes)

PATH_SEPARATOR ?= :
_sc-user-var = $(if $(filter undefined default,$(origin $(1))),,yes)

ifneq ($(call _sc-user-var,prefix),)
export _SC_HAS_PREFIX := yes
export _SC_USER_PREFIX := $(prefix)
endif
ifneq ($(call _sc-user-var,CC),)
export _SC_HAS_CC := yes
export _SC_USER_CC := $(CC)
endif
ifneq ($(call _sc-user-var,CFLAGS),)
export _SC_HAS_CFLAGS := yes
export _SC_USER_CFLAGS := $(CFLAGS)
endif
ifneq ($(call _sc-user-var,LDFLAGS),)
export _SC_HAS_LDFLAGS := yes
export _SC_USER_LDFLAGS := $(LDFLAGS)
endif
ifneq ($(call _sc-user-var,AR),)
export _SC_HAS_AR := yes
export _SC_USER_AR := $(AR)
endif
ifneq ($(call _sc-user-var,RANLIB),)
export _SC_HAS_RANLIB := yes
export _SC_USER_RANLIB := $(RANLIB)
endif
ifneq ($(call _sc-user-var,DESTDIR),)
export _SC_HAS_DESTDIR := yes
export _SC_USER_DESTDIR := $(DESTDIR)
endif
ifneq ($(call _sc-user-var,GNULIB_SRCDIR),)
export _SC_GNULIB_SRCDIR := $(GNULIB_SRCDIR)
endif

# Avoid passing command-line overrides already consumed by ./configure
# (e.g. CC=clang, where configure appends -std=gnu23) into sub-makes.
MAKEOVERRIDES =

define _sc-macos-env
ps='$(PATH_SEPARATOR)'; \
if test "$$(uname -s 2>/dev/null)" = Darwin \
   && command -v brew >/dev/null 2>&1; then \
  for pkg in gettext; do \
    p=$$(brew --prefix "$$pkg" 2>/dev/null || true); \
    if test -n "$$p" && test -d "$$p/bin"; then \
      case "$$ps$$PATH$$ps" in \
        *"$$ps$$p/bin$$ps"*) ;; \
        *) PATH="$$p/bin$$ps$$PATH" ;; \
      esac; \
    fi; \
  done; \
  p=$$(brew --prefix 2>/dev/null || true); \
  if test -n "$$p" && test -d "$$p/share/aclocal"; then \
    ac="$${ACLOCAL_PATH:-}"; \
    case "$$ps$$ac$$ps" in \
      *"$$ps$$p/share/aclocal$$ps"*) ;; \
      *) \
        if test -n "$$ac"; then \
          ACLOCAL_PATH="$$p/share/aclocal$$ps$$ac"; \
        else \
          ACLOCAL_PATH="$$p/share/aclocal"; \
        fi ;; \
    esac; \
    export ACLOCAL_PATH; \
  fi; \
  export PATH; \
fi;
endef

.PHONY: install _sc-bootstrap-configure

# Keep setup out of any recipe referencing MAKE so 'make -n install'
# performs no downloads, bootstrap, configuration, or installation.
_sc-bootstrap-configure:
	@set -eu; \
	for f in config.status config.cache config.h src/Makefile; do \
	  if test -e "$$f"; then \
	    echo "GNUmakefile: partial configuration ($$f exists)." 1>&2; \
	    echo "Clean build files or run ./configure manually." 1>&2; \
	    exit 1; \
	  fi; \
	done; \
	if test "$${_SC_HAS_PREFIX:-}" = yes; then \
	  sc_prefix="$$_SC_USER_PREFIX"; \
	  case "$$sc_prefix" in \
	    /*) ;; \
	    *) echo "GNUmakefile: prefix must be absolute." 1>&2; exit 1 ;; \
	  esac; \
	else \
	  case "$${HOME:-}" in \
	    /*) \
	      if test ! -d "$$HOME"; then \
		echo "GNUmakefile: HOME dir does not exist." 1>&2; \
		exit 1; \
	      fi ;; \
	    *) \
	      echo "GNUmakefile: set HOME or pass prefix=/path." 1>&2; \
	      exit 1 ;; \
	  esac; \
	  sc_prefix="$$HOME/.local"; \
	fi; \
	$(_sc-macos-env) \
	if test "$${_SC_HAS_CC:-}" = yes; then \
	  sc_probe_cc="$$_SC_USER_CC"; \
	  set -- $$sc_probe_cc; \
	  if test $$# -eq 0 || ! command -v "$$1" >/dev/null 2>&1; then \
	    echo "GNUmakefile: C compiler not found: $$sc_probe_cc" 1>&2; \
	    exit 1; \
	  fi; \
	elif command -v clang >/dev/null 2>&1; then \
	  sc_probe_cc=clang; \
	elif command -v gcc >/dev/null 2>&1; then \
	  sc_probe_cc=gcc; \
	elif command -v cc >/dev/null 2>&1; then \
	  sc_probe_cc=cc; \
	else \
	  echo "GNUmakefile: no C compiler found on PATH." 1>&2; \
	  echo "Install the prerequisites in README.md and retry." 1>&2; \
	  exit 1; \
	fi; \
	if test ! -x ./configure || test ! -f ./Makefile.in \
	   || test ! -f ./maint.mk; then \
	  missing=; \
	  for t in autoconf automake autopoint gettext git gperf gzip \
	      m4 perl tar wget xz; do \
	    command -v "$$t" >/dev/null 2>&1 || missing="$$missing $$t"; \
	  done; \
	  if test -n "$$missing"; then \
	    echo "GNUmakefile: missing build tool(s):$$missing" 1>&2; \
	    echo "Install the prerequisites in README.md and retry." 1>&2; \
	    exit 1; \
	  fi; \
	  if test -n "$${_SC_GNULIB_SRCDIR:-}"; then \
	    if test ! -f "$$_SC_GNULIB_SRCDIR/gnulib-tool"; then \
	      echo "GNUmakefile: invalid GNULIB_SRCDIR." 1>&2; \
	      exit 1; \
	    fi; \
	    GNULIB_SRCDIR="$$_SC_GNULIB_SRCDIR" \
	      ./bootstrap --no-git --skip-po; \
	  else \
	    sub_st=$$(git submodule status -- gnulib); \
	    case "$$sub_st" in \
	      -*) \
		if test -d gnulib \
		   && test -n "$$(ls -A gnulib 2>/dev/null)"; then \
		  echo "GNUmakefile: gnulib/ is non-empty." 1>&2; \
		  echo "Clean gnulib/ or set GNULIB_SRCDIR." 1>&2; \
		  exit 1; \
		fi; \
		./bootstrap --skip-po ;; \
	      ' '*) \
		if test -n "$$(git -C gnulib status --porcelain \
		    2>/dev/null)"; then \
		  echo "GNUmakefile: gnulib has local changes." 1>&2; \
		  echo "Clean gnulib/ or run ./bootstrap manually." 1>&2; \
		  exit 1; \
		fi; \
		if test ! -f gnulib/gnulib-tool; then \
		  echo "GNUmakefile: gnulib/gnulib-tool missing." 1>&2; \
		  exit 1; \
		fi; \
		GNULIB_SRCDIR=gnulib ./bootstrap --no-git --skip-po ;; \
	      *) \
		echo "GNUmakefile: gnulib is not at pinned commit." 1>&2; \
		echo "Update gnulib or set GNULIB_SRCDIR." 1>&2; \
		exit 1 ;; \
	    esac; \
	  fi; \
	fi; \
	sc_ldflags=; \
	sc_ar=; \
	sc_ranlib=; \
	if test "$${_SC_HAS_CFLAGS:-}" = yes; then \
	  sc_cflags="$$_SC_USER_CFLAGS"; \
	else \
	  sc_cc_kind=other; \
	  sc_defs=$$($$sc_probe_cc -dM -E - </dev/null 2>/dev/null || true); \
	  case "$$sc_defs" in \
	    *"#define __clang__ "*) sc_cc_kind=clang ;; \
	    *"#define __GNUC__ "*) sc_cc_kind=gcc ;; \
	  esac; \
	  sc_os=$$(uname -s 2>/dev/null || echo unknown); \
	  sc_arch=$$(uname -m 2>/dev/null || echo unknown); \
	  case "$$sc_os:$$sc_arch:$$sc_cc_kind" in \
	    Linux:x86_64:clang|Linux:amd64:clang) \
	      if test "$${_SC_HAS_LDFLAGS:-}" != yes \
	         && test "$${_SC_HAS_AR:-}" != yes \
	         && test "$${_SC_HAS_RANLIB:-}" != yes \
	         && command -v ld.lld >/dev/null 2>&1 \
	         && command -v llvm-ar >/dev/null 2>&1 \
	         && command -v llvm-ranlib >/dev/null 2>&1; then \
		sc_cflags='-O3 -march=native -flto=thin -fno-plt'; \
		sc_cflags="$$sc_cflags -fomit-frame-pointer"; \
		sc_cflags="$$sc_cflags -falign-functions=32"; \
		sc_ldflags='-O3 -march=native -flto=thin -fuse-ld=lld'; \
		sc_ldflags="$$sc_ldflags -Wl,-O2 -Wl,--gc-sections"; \
		sc_ldflags="$$sc_ldflags -Wl,--as-needed"; \
		sc_ldflags="$$sc_ldflags -Wl,-z,relro,-z,now"; \
		sc_ar=llvm-ar; \
		sc_ranlib=llvm-ranlib; \
	      else \
		sc_cflags='-O3 -march=native'; \
		if test "$${_SC_HAS_LDFLAGS:-}" != yes \
		   && test "$${_SC_HAS_AR:-}" != yes \
		   && test "$${_SC_HAS_RANLIB:-}" != yes; then \
		  echo "GNUmakefile: lld/llvm-ar/llvm-ranlib missing;" \
		       "building without ThinLTO." 1>&2; \
		fi; \
	      fi ;; \
	    Linux:x86_64:gcc|Linux:amd64:gcc) \
	      sc_cflags='-O3 -march=native -flto=auto'; \
	      if test "$${_SC_HAS_LDFLAGS:-}" != yes; then \
		sc_ldflags='-O3 -march=native -flto=auto'; \
	      fi ;; \
	    *) \
	      sc_cflags='-O3' ;; \
	  esac; \
	fi; \
	if test "$${_SC_HAS_LDFLAGS:-}" = yes; then \
	  sc_ldflags="$$_SC_USER_LDFLAGS"; \
	fi; \
	if test "$${_SC_HAS_AR:-}" = yes; then \
	  sc_ar="$$_SC_USER_AR"; \
	fi; \
	if test "$${_SC_HAS_RANLIB:-}" = yes; then \
	  sc_ranlib="$$_SC_USER_RANLIB"; \
	fi; \
	set -- --prefix="$$sc_prefix" --disable-gcc-warnings \
	  "CC=$$sc_probe_cc" "CFLAGS=$$sc_cflags"; \
	if test -n "$$sc_ldflags" || test "$${_SC_HAS_LDFLAGS:-}" = yes; then \
	  set -- "$$@" "LDFLAGS=$$sc_ldflags"; \
	fi; \
	if test -n "$$sc_ar"; then \
	  set -- "$$@" "AR=$$sc_ar"; \
	fi; \
	if test -n "$$sc_ranlib"; then \
	  set -- "$$@" "RANLIB=$$sc_ranlib"; \
	fi; \
	./configure "$$@"

install: _sc-bootstrap-configure
	@set -eu; \
	if test -f Makefile; then \
	  $(_sc-macos-env) \
	  jobs=$$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null \
	      || echo 1); \
	  case "$$jobs" in ''|*[!0-9]*|0) jobs=1 ;; esac; \
	  case " $$MAKEFLAGS " in \
	    *" --jobserver-"*|*" -j"[0-9]*) jflag= ;; \
	    *) jflag="-j$$jobs" ;; \
	  esac; \
	  $(MAKE) $$jflag all; \
	  if test "$${_SC_HAS_DESTDIR:-}" = yes; then \
	    $(MAKE) DESTDIR="$$_SC_USER_DESTDIR" install; \
	  else \
	    $(MAKE) install; \
	  fi; \
	  if test -z "$${_SC_USER_DESTDIR:-}"; then \
	    sc_pfx=$$(sed -n 's/^prefix = //p' Makefile | head -n 1); \
	    sc_bin="$$sc_pfx/bin"; \
	    cur_grep=$$(command -v grep 2>/dev/null || true); \
	    if test "$$cur_grep" != "$$sc_bin/grep"; then \
	      echo "Installed grep to $$sc_bin/grep."; \
	      echo "To use it now: export PATH=\"$$sc_bin$$ps\$$PATH\""; \
	    fi; \
	  fi; \
	fi

else

.DEFAULT_GOAL := abort-due-to-no-makefile
srcdir = .
abs_top_srcdir ?= .

ifneq ($(wildcard ./maint.mk),)
# The package can override .DEFAULT_GOAL to run actions like autoreconf.
-include ./cfg.mk

# Allow cfg.mk to override these.
_build-aux ?= build-aux
_autoreconf ?= autoreconf -v

include ./maint.mk
endif

ifeq ($(.DEFAULT_GOAL),abort-due-to-no-makefile)
$(filter-out abort-due-to-no-makefile,$(MAKECMDGOALS)): abort-due-to-no-makefile
endif

.PHONY: abort-due-to-no-makefile
abort-due-to-no-makefile:
	@if test -f ./configure; then \
	  echo 'There seems to be no Makefile in this directory.' 1>&2; \
	  echo 'You must run ./configure before running make.' 1>&2; \
	elif test '$(_sc-is-git)' = yes; then \
	  echo 'There seems to be no Makefile in this directory.' 1>&2; \
	  echo "Run 'make install' to install under ~/.local," 1>&2; \
	  echo "or run './bootstrap', './configure', and 'make'." 1>&2; \
	else \
	  echo 'There seems to be no Makefile or ./configure here.' 1>&2; \
	  echo 'Run make from a Git clone or an extracted tarball.' 1>&2; \
	fi
	@exit 1

endif
# --- END Supercharged grep fresh-checkout 'make install' shortcut ---

endif

# Tell version 3.79 and up of GNU make to not build goals in this
# directory in parallel, in case someone tries to build multiple
# targets, and one of them can cause a recursive target to be invoked.

# Only set this if Automake doesn't provide it.
AM_RECURSIVE_TARGETS ?= $(RECURSIVE_TARGETS:-recursive=) \
  $(RECURSIVE_CLEAN_TARGETS:-recursive=) \
  dist distcheck tags ctags

ALL_RECURSIVE_TARGETS += $(AM_RECURSIVE_TARGETS)

ifneq ($(word 2, $(MAKECMDGOALS)), )
ifneq ($(filter $(ALL_RECURSIVE_TARGETS), $(MAKECMDGOALS)), )
.NOTPARALLEL:
endif
endif
