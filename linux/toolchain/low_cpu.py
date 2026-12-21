#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep a build, a test suite or a game and its children on one logical CPU."""
import os
import sys


def launch(command):
    # Stay inside the CPU set chosen by the caller, container or service.
    allowed = os.sched_getaffinity(0)
    os.sched_setaffinity(0, {max(allowed)})
    priority = os.nice(0)
    if priority < 19:
        os.nice(19 - priority)
    for key in ("CMAKE_BUILD_PARALLEL_LEVEL", "CTEST_PARALLEL_LEVEL",
                "LP_NUM_THREADS", "OMP_NUM_THREADS", "OMP_THREAD_LIMIT", "OPENBLAS_NUM_THREADS"):
        os.environ[key] = "1"
    os.execvp(command[0], command)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(f"Usage: {sys.argv[0]} COMMAND [ARG ...]")
    try:
        launch(sys.argv[1:])
    except OSError as exc:
        raise SystemExit(f"ra2: cannot start low-CPU command: {exc}")
