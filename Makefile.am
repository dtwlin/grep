# Process this file with automake to create Makefile.in
#
# Copyright 1997-1998, 2005-2026 Free Software Foundation, Inc.
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 3, or (at your option)
# any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
AUTOMAKE_OPTIONS = foreign 1.12

SUBDIRS = po lib doc src tests gnulib-tests

EXTRA_DIST =		\
  AUTHORS		\
  COPYING		\
  README.md		\
  build-aux/sc-version-gen \
  cfg.mk		\
  m4/gnulib-cache.m4

# Shortcut targets to make it easier to run expensive tests.
.PHONY: check-expensive
check-expensive:
	$(MAKE) check RUN_EXPENSIVE_TESTS=yes
.PHONY: check-very-expensive
check-very-expensive: check-expensive

# Run syntax-check rules before creating a distribution tarball.
.PHONY: run-syntax-check
run-syntax-check: all
	$(AM_V_GEN)test ! -d .git || $(MAKE) syntax-check

# Arrange so that .tarball-version appears only in the distribution
# tarball, and never in a checked-out repository.
dist-hook: run-syntax-check
	$(AM_V_GEN)echo $(VERSION) > $(distdir)/.tarball-version
	$(AM_V_GEN)$(SHELL) $(top_srcdir)/build-aux/sc-version-gen \
	  $(top_srcdir) > $(distdir)/.sc-version
