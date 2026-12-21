#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the unmodified game command queue across a private pair of PTYs."""
import os
from pathlib import Path
import select
import sys
from tempfile import TemporaryDirectory
import termios
import tty

sys.dont_write_bytecode = True


class Cable:
    # Hosts may choose completely different ports. The device names are
    # supplied only to these two test processes, never read from the user.
    ports = ("COM1", "COM4")

    def __init__(self):
        self.masters = []
        self.slaves = []
        self.pending = [bytearray(), bytearray()]
        self.transferred = [0, 0]
        self.saved = []
        for _ in range(2):
            master, slave = os.openpty()
            self.masters.append(master)
            self.slaves.append(slave)
            os.set_blocking(master, False)
            tty.setraw(slave)
            self.saved.append(termios.tcgetattr(slave))

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        try:
            if not exc[0]:
                assert self.saved == [termios.tcgetattr(fd) for fd in self.slaves]
        finally:
            for fd in self.masters + self.slaves:
                os.close(fd)

    def environment(self, env, seat):
        clean = {k: v for k, v in env.items() if not k.startswith("RA2_COM")}
        clean["RA2_" + self.ports[seat]] = os.ttyname(self.slaves[seat])
        return clean

    def pump(self):
        writes = [fd for i, fd in enumerate(self.masters) if self.pending[i]]
        ready, writable, _ = select.select(self.masters, writes, [], .02)
        for i, fd in enumerate(self.masters):
            if fd in ready:
                data = os.read(fd, 4096)
                self.pending[1 - i].extend(data)
                self.transferred[i] += len(data)
            if fd in writable:
                # Split a large message across multiple reads.
                n = os.write(fd, self.pending[i][:137])
                del self.pending[i][:n]


def check(exe, root, modes):
    import lan_view_test
    import lan_lobby_test
    import network_menu_test
    for mode in modes:
        work = root / mode
        work.mkdir()
        if mode == "lobby":
            lan_lobby_test.check(exe, work, cable_factory=Cable)
            continue
        with Cable() as link:
            if mode == "menu":
                network_menu_test.play(exe, work, "bases", link)
            else:
                lan_view_test.play(exe, work, bases=mode in ("bases", "strait"), cable=link, strait=mode == "strait")
            assert min(link.transferred) > 1000, link.transferred
            print(f"Serial {mode}: {link.transferred} bytes, COM1 to COM4", flush=True)


if __name__ == "__main__":
    with TemporaryDirectory(prefix="Serial games ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp), sys.argv[2:] or ["scouts", "bases"])
