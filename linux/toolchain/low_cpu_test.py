#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the single-CPU launcher, including a grandchild and a failed command."""
from pathlib import Path
import os
import subprocess
import sys


def probe():
    assert len(os.sched_getaffinity(0)) == 1
    assert os.nice(0) == 19
    for key in ("CMAKE_BUILD_PARALLEL_LEVEL", "CTEST_PARALLEL_LEVEL",
                "LP_NUM_THREADS", "OMP_NUM_THREADS", "OMP_THREAD_LIMIT", "OPENBLAS_NUM_THREADS"):
        assert os.environ[key] == "1", key


if __name__ == "__main__":
    if sys.argv[1:] == ["child", "part 2"]:
        probe()
        subprocess.run([sys.executable, __file__, "grandchild"], check=True)
        sys.exit(23)
    if sys.argv[1:] == ["grandchild"]:
        probe()
        sys.exit()
    before = os.sched_getaffinity(0), os.nice(0)
    wrapper = Path(__file__).with_name("low_cpu.py")
    proc = subprocess.run([sys.executable, wrapper, sys.executable, __file__, "child", "part 2"],
                          env=dict(os.environ, CMAKE_BUILD_PARALLEL_LEVEL="4", LP_NUM_THREADS="4", OMP_THREAD_LIMIT="4"),
                          timeout=10)
    assert proc.returncode == 23
    assert (os.sched_getaffinity(0), os.nice(0)) == before
    print("Single CPU, priority, inherited limits, arguments and return code OK")
