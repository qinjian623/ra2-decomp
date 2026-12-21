#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a real game over a private Ethernet bridge, one Linux network per seat."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True

# The scenario generator always prepares loopback addresses for self-tests.
# Switch them only in this test, immediately before executing the game in the
# seat's network. The native binary and its UDP/IPX code are unchanged.
CLIENT = r'''
import os
import sys

# Map inspection runs before seats receive their test addresses.
if sys.argv[1] == "--inspect-skirmish-map":
    os.execv(exe, [exe, *sys.argv[1:]])
ip, network = seats[os.environ["RA2_IPX_LOCAL"]]
peers = [seats[a][0] for a in os.environ["RA2_IPX_PEERS"].split(",")]
os.environ.update(RA2_IPX_LOCAL=ip, RA2_IPX_PEERS=",".join(peers))
os.execvp("nsenter", ["nsenter", "--net=" + network, "--", exe, *sys.argv[1:]])
'''


def ip(*args, network=None):
    prefix = ["nsenter", "--net=" + network, "--"] if network else []
    return subprocess.check_output([*prefix, "ip", *args], text=True, timeout=10)


def endpoint(stack, number):
    # Keep this otherwise empty network alive until the game exits. No
    # persistent names, mounts or changes to host interfaces are needed.
    keeper = stack.enter_context(subprocess.Popen(
        ["unshare", "--net", "--", sys.executable, "-B", "-c",
         "import sys; print('ready', flush=True); sys.stdin.read()"],
        text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE))
    stack.callback(keeper.stdin.close)
    if keeper.stdout.readline().strip() != "ready":
        raise RuntimeError(f"cannot create network for seat {number}")
    network = f"/proc/{keeper.pid}/ns/net"
    if os.path.samefile(network, "/proc/self/ns/net"):
        raise RuntimeError("the new seat still shares the bridge network")
    address, port = f"192.168.76.{number}", f"seat{number}"
    ip("link", "add", port, "type", "veth", "peer", "name", "game0", "netns", str(keeper.pid))
    ip("link", "set", port, "master", "lan0")
    ip("link", "set", port, "up")
    ip("link", "set", "lo", "up", network=network)
    ip("address", "add", address + "/24", "dev", "game0", network=network)
    ip("link", "set", "game0", "up", network=network)
    return address, network


def private_match(args):
    # The parent supplies its original namespace handle. Never touch any
    # device until unshare has given us a different, empty network.
    original = os.fstat(args.parent_fd)
    current = os.stat("/proc/self/ns/net")
    if os.path.samestat(original, current) or socket.if_nameindex() != [(1, "lo")]:
        raise RuntimeError("a new, empty network is required")
    os.close(args.parent_fd)
    from lan_group_test import match

    with ExitStack() as stack, TemporaryDirectory(prefix="private LAN ") as tmp:
        root = Path(tmp)
        ip("link", "set", "lo", "up")
        ip("link", "add", "lan0", "type", "bridge")
        ip("link", "set", "lan0", "up")
        seats = {f"127.82.66.{i}": endpoint(stack, i) for i in range(1, args.players + 1)}
        launcher = root / "seat"
        def prepare():
            launcher.write_text("#!/usr/bin/env python3\n" +
                                f"exe = {str(args.game)!r}\nseats = {seats!r}\n" + CLIENT, encoding="utf-8")
            launcher.chmod(0o700)

        prepare()
        if args.recover:
            from lan_save_test import repeated

            def reconnect():
                # All clients have exited. Change both virtual addresses
                # before the two players choose their previous F6 saves.
                for n, (key, (old, network)) in enumerate(seats.items(), 1):
                    new = f"192.168.76.{100 + n}"
                    ip("address", "del", old + "/24", "dev", "game0", network=network)
                    ip("address", "add", new + "/24", "dev", "game0", network=network)
                    seats[key] = new, network
                    print(f"{old} moved to {new}", flush=True)
                prepare()

            repeated(launcher, root / "recover", reconnect=reconnect)
        elif args.save:
            from lan_save_test import match as save_match
            save_match(launcher, root / "resume", ("--base-battle",), 3, follow=True)
        elif args.record:
            from lan_record_test import match as replay_match
            replay_match(launcher, root / "allies", 3, ("--base-battle", "--teams", "0", "1", "1", "--fog"))
        elif args.players == 8:
            from base_map_test import eight_starts
            field = root / "八人高原.yrm"
            field.write_bytes(eight_starts())
            match(launcher, root, 8, field, tuple(range(8, 0, -1)), teams=(1, 2, 3, 4, 1, 2, 3, 4))
        else:
            match(launcher, root, args.players, follow=args.follow, rejoin=args.rejoin)
        for address, network in seats.values():
            devices = json.loads(ip("-j", "-s", "link", "show", "dev", "game0", network=network))
            stats = devices[0]["stats64"]
            rx, tx = stats["rx"]["packets"], stats["tx"]["packets"]
            assert min(rx, tx) > 32, (address, rx, tx)
            print(f"{address} received {rx} and sent {tx} Ethernet packets")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="the ra2_bootstrap_test executable")
    parser.add_argument("--players", type=int, choices=[2, 3, 4, 8])
    parser.add_argument("--parent-fd", type=int, help=argparse.SUPPRESS)
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--rejoin", action="store_true", help="replace a disconnected guest before starting")
    action.add_argument("--follow", action="store_true", help="let the clients request the host's settings")
    action.add_argument("--save", action="store_true", help="save, exit and resume in new processes")
    action.add_argument("--record", action="store_true", help="record an allied game and compare replays")
    action.add_argument("--recover", action="store_true", help="recover the previous save after changing addresses")
    args = parser.parse_args()
    if args.players is None:
        args.players = 2 if args.recover else 3
    if (args.players == 2) != args.recover:
        parser.error("use two seats for --recover, or 3, 4 or 8 otherwise")
    if (args.rejoin or args.follow or args.save or args.record) and args.players != 3:
        parser.error("--rejoin, --follow, --save and --record require three seats")
    args.game = args.game.resolve(strict=True)
    if args.parent_fd is not None:
        private_match(args)
        return 0
    for command in ("unshare", "nsenter", "ip"):
        if not shutil.which(command):
            parser.error(f"missing {command}")
    fd = os.open("/proc/self/ns/net", os.O_RDONLY)
    try:
        return subprocess.call(["unshare", "--user", "--map-root-user", "--net", "--",
                                sys.executable, "-B", *sys.argv, "--parent-fd", str(fd)], pass_fds=(fd,))
    finally:
        os.close(fd)


if __name__ == "__main__":
    sys.exit(main())
