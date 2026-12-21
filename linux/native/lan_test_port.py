# SPDX-License-Identifier: GPL-3.0-or-later
"""Find a shared UDP port on the engine tests' private loopback addresses."""
from contextlib import ExitStack
import errno
import socket
import time

_used = set()


def match_port():
    # A PID-derived number may already be bound by another process. Ask
    # Linux for a free port on seat one and check it on the other seats,
    # including the addresses used by duplicate-role and mixed-size tests.
    for _ in range(32):
        with ExitStack() as stack:
            port = 0
            try:
                for seat in range(1, 9):
                    sock = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
                    sock.bind((f"127.82.66.{seat}", port))
                    port = sock.getsockname()[1]
                    if port in _used:
                        break
                else:
                    _used.add(port)
                    return str(port)
            except OSError as exc:
                if exc.errno != errno.EADDRINUSE:
                    raise
    raise OSError("could not allocate a UDP port for the loopback match")


def wait_for_host(child, log):
    # A joining client requests the rules before reading its own map.
    # Give the host time to finish generating the field and open its socket.
    deadline = time.monotonic() + 35
    while "ready" not in log.read_text(errors="replace").splitlines():
        assert child.poll() is None and time.monotonic() < deadline, log.read_bytes()[-1000:]
        time.sleep(.06)
