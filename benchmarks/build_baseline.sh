#! /bin/sh
# Build the upstream GNU grep baseline binary from this repository's exact
# fork-base upstream commit using git archive into a temporary directory.
#
# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.

set -eu

rev="e187ca53198c7aafb28da64da86d1bd59244c3cc"
out=""
gnulib="${GNULIB_SRCDIR:-}"
cflags="-O2"
configure_args=""
jobs=""

usage ()
{
  cat <<'EOF'
Usage: benchmarks/build_baseline.sh [OPTIONS]

Build the stock upstream GNU grep baseline from the fork-base commit.

Options:
  --out PATH             output binary path (default: benchmarks/grep-baseline)
  --gnulib DIR           gnulib checkout directory (default: ./gnulib)
  --cflags FLAGS         CFLAGS for baseline build (default: -O2)
  --configure-args ARGS  extra arguments passed to ./configure
  --jobs N               parallel make jobs (default: CPU count)
  --rev COMMIT           upstream git commit (default: fork base)
  -h, --help             show this help and exit
EOF
}

while test $# -gt 0; do
  case $1 in
    --out)
      test $# -ge 2 || { echo "error: --out requires an argument" >&2; exit 2; }
      out=$2; shift 2 ;;
    --out=*)
      out=${1#--out=}; shift ;;
    --gnulib)
      test $# -ge 2 || { echo "error: --gnulib requires a dir" >&2; exit 2; }
      gnulib=$2; shift 2 ;;
    --gnulib=*)
      gnulib=${1#--gnulib=}; shift ;;
    --cflags)
      test $# -ge 2 || { echo "error: --cflags requires flags" >&2; exit 2; }
      cflags=$2; shift 2 ;;
    --cflags=*)
      cflags=${1#--cflags=}; shift ;;
    --configure-args)
      test $# -ge 2 || {
        echo "error: --configure-args requires an argument" >&2; exit 2;
      }
      configure_args=$2; shift 2 ;;
    --configure-args=*)
      configure_args=${1#--configure-args=}; shift ;;
    --jobs|-j)
      test $# -ge 2 || { echo "error: --jobs requires a number" >&2; exit 2; }
      jobs=$2; shift 2 ;;
    --jobs=*)
      jobs=${1#--jobs=}; shift ;;
    --rev)
      test $# -ge 2 || { echo "error: --rev requires a commit" >&2; exit 2; }
      rev=$2; shift 2 ;;
    --rev=*)
      rev=${1#--rev=}; shift ;;
    -h|--help)
      usage; exit 0 ;;
    *)
      echo "error: unknown option: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

abs_path ()
{
  case $1 in
    /*) printf '%s\n' "$1" ;;
    *) printf '%s/%s\n' "$PWD" "$1" ;;
  esac
}

repo=$(git rev-parse --show-toplevel)
if test -z "$out"; then
  out="$repo/benchmarks/grep-baseline"
else
  out=$(abs_path "$out")
fi

if test -z "$gnulib"; then
  gnulib="$repo/gnulib"
else
  gnulib=$(abs_path "$gnulib")
fi

if test ! -x "$gnulib/gnulib-tool"; then
  echo "error: gnulib directory lacks gnulib-tool: $gnulib" >&2
  exit 1
fi

if ! git -C "$repo" cat-file -e "$rev^{commit}" 2>/dev/null; then
  echo "error: upstream commit not found in git history: $rev" >&2
  echo "hint: ensure full git history is fetched (fetch-depth: 0)" >&2
  exit 1
fi

if test -z "$jobs"; then
  if command -v nproc >/dev/null 2>&1; then
    jobs=$(nproc)
  elif command -v sysctl >/dev/null 2>&1; then
    jobs=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
  else
    jobs=4
  fi
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/grep-baseline.XXXXXX")
cleanup ()
{
  rm -rf "$tmp"
}
trap cleanup EXIT INT TERM

echo "Extracting upstream commit $rev into $tmp ..." >&2
git -C "$repo" archive "$rev" | tar -x -C "$tmp"
printf '3.12-upstream\n' > "$tmp/.tarball-version"

cd "$tmp"
echo "Bootstrapping upstream grep with gnulib=$gnulib ..." >&2
GNULIB_SRCDIR="$gnulib" ./bootstrap --no-git --skip-po --copy

echo "Configuring upstream grep (CFLAGS=$cflags) ..." >&2
# Intentional word splitting for caller-supplied --configure-args.
# shellcheck disable=SC2086
./configure \
  --disable-gcc-warnings \
  --disable-nls \
  CFLAGS="$cflags" \
  $configure_args

echo "Building upstream src/grep (-j$jobs) ..." >&2
make -C lib -j"$jobs"
make -C src -j"$jobs" grep

ver=$("$tmp/src/grep" --version)
if printf '%s\n' "$ver" | grep -q 'Supercharged grep'; then
  echo "error: baseline binary unexpectedly reports Supercharged grep:" >&2
  printf '%s\n' "$ver" >&2
  exit 1
fi

out_dir=$(dirname "$out")
mkdir -p "$out_dir"
stage="$out.tmp.$$"
cp "$tmp/src/grep" "$stage"
chmod 755 "$stage"
mv -f "$stage" "$out"

echo "Built upstream baseline: $out" >&2
"$out" --version | head -n 1 >&2
