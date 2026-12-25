#!/usr/bin/env python3
# Copyright (C) 2026 David Lin <dtwlin@gmail.com>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
"""Evict files and directories from the Linux kernel page cache.

Uses sync() and os.posix_fadvise(POSIX_FADV_DONTNEED) to evict page cache
without root privileges ("cold data, warm metadata").
Verifies eviction using `fincore -J -b` on a random sample of files.
"""

import argparse
import ctypes
import json
import mmap
import os
import random
import subprocess
import sys


def collect_files(paths):
    all_files = []
    for p in paths:
        if os.path.isfile(p):
            all_files.append(p)
        elif os.path.isdir(p):
            for root, dirs, files in os.walk(p):
                if ".git" in dirs:
                    dirs.remove(".git")
                for f in files:
                    all_files.append(os.path.join(root, f))
    return all_files


def evict_file(filepath):
    noatime = getattr(os, "O_NOATIME", 0)
    try:
        try:
            fd = os.open(filepath, os.O_RDONLY | noatime)
        except PermissionError:
            fd = os.open(filepath, os.O_RDONLY)
        try:
            os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
        finally:
            os.close(fd)
        return True
    except OSError:
        return False


def evict_paths(paths):
    os.sync()
    files = collect_files(paths)
    evicted = 0
    for f in files:
        if evict_file(f):
            evicted += 1
    os.sync()
    return evicted, len(files)


def _check_mincore_sample(sample, threshold=0.01):
    """Fallback page-cache residency check using Linux mincore(2)."""
    libc = ctypes.CDLL("libc.so.6", use_errno=True)
    libc.mmap.argtypes = [
        ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int,
        ctypes.c_int, ctypes.c_int, ctypes.c_longlong,
    ]
    libc.mmap.restype = ctypes.c_void_p
    libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    libc.munmap.restype = ctypes.c_int
    libc.mincore.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p]
    libc.mincore.restype = ctypes.c_int
    pagesize = mmap.PAGESIZE
    map_failed = ctypes.c_void_p(-1).value
    total_res = 0
    total_size = 0
    for path in sample:
        try:
            st = os.stat(path)
            size = st.st_size
            if size == 0:
                continue
            total_size += size
            with open(path, "rb") as fp:
                addr = libc.mmap(None, size, mmap.PROT_READ, mmap.MAP_PRIVATE, fp.fileno(), 0)
                if addr is None or addr == map_failed:
                    continue
                try:
                    n_pages = (size + pagesize - 1) // pagesize
                    vec = ctypes.create_string_buffer(n_pages)
                    if libc.mincore(ctypes.c_void_p(addr), size, vec) == 0:
                        res_pages = sum(1 for b in vec.raw if b & 1)
                        total_res += min(size, res_pages * pagesize)
                finally:
                    libc.munmap(ctypes.c_void_p(addr), size)
        except OSError:
            continue
    ratio = (total_res / total_size) if total_size > 0 else 0.0
    return (ratio <= threshold), total_res, total_size, ratio


def check_fincore_sample(paths, sample_size=200, threshold=0.01):
    files = collect_files(paths)
    if not files:
        return True, 0, 0, 0.0

    rnd = random.Random(42)
    sample = rnd.sample(files, min(sample_size, len(files)))

    cmd = ["fincore", "-J", "-b"] + sample
    try:
        res = subprocess.run(cmd, capture_output=True, text=True, check=True)
        data = json.loads(res.stdout)
        items = data.get("fincore", [])
        total_res = sum(item.get("res", 0) for item in items)
        total_size = sum(item.get("size", 0) for item in items)
        ratio = (total_res / total_size) if total_size > 0 else 0.0
        return (ratio <= threshold), total_res, total_size, ratio
    except Exception:
        try:
            return _check_mincore_sample(sample, threshold=threshold)
        except Exception as e:
            print(f"Warning: page-cache residency check failed: {e}", file=sys.stderr)
            return False, 0, 0, 1.0


def main():
    parser = argparse.ArgumentParser(description="Evict page cache via posix_fadvise.")
    parser.add_argument("paths", nargs="+", help="Files or directories to evict")
    parser.add_argument("--sample-size", type=int, default=200, help="Sample size for fincore verification")
    parser.add_argument("--threshold", type=float, default=0.01, help="Max resident page fraction (default 0.01)")
    parser.add_argument("--verify", action="store_true", help="Verify eviction using fincore")
    args = parser.parse_args()

    print(f"Evicting cache for {len(args.paths)} paths...")
    evicted, total = evict_paths(args.paths)
    print(f"Called posix_fadvise(DONTNEED) on {evicted}/{total} files.")

    if args.verify:
        passed, res, size, ratio = check_fincore_sample(args.paths, args.sample_size, args.threshold)
        print(f"fincore sample ({min(args.sample_size, total)} files): resident {res}/{size} bytes ({ratio*100:.2f}%)")
        if not passed:
            print(f"Warning: Eviction verification failed (resident ratio {ratio*100:.2f}% > {args.threshold*100:.2f}%)", file=sys.stderr)
            sys.exit(1)
        else:
            print("Eviction verified.")


if __name__ == "__main__":
    main()
