#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Exercise the same kernel, initrd and i386 engine without a Mac or /dev/kvm.
set -euo pipefail
if (( $# != 3 )); then
    echo "Usage: $0 arm64|amd64 GUEST_DIR ENGINE.cpio.gz" >&2
    exit 64
fi
case "$1" in
    arm64) qemu=(qemu-system-aarch64 -machine virt) ;;
    amd64) qemu=(qemu-system-x86_64 -machine q35 -vga none) ;;
    *) echo "Unsupported guest: $1" >&2; exit 64 ;;
esac
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
python3 "$(dirname "$0")/../image.py" boot "$2/rootfs.cpio.gz" "$3" "$work/initrd"
# Match the Mac devices. Keep state in RAM, with no disk, network or shared host folder.
timeout 360 "${qemu[@]}" -accel tcg -cpu max -smp 2 -m 3072 \
    -nodefaults -no-reboot -nographic -nic none \
    -kernel "$2/Image" -initrd "$work/initrd" \
    -append 'rdinit=/init console=hvc0 panic=-1 ra2.mode=smoke ra2.volatile=1' \
    -chardev stdio,id=cons -device virtio-serial-pci -device virtconsole,chardev=cons \
    -device virtio-gpu-pci,xres=1280,yres=800 -device qemu-xhci -device usb-kbd -device usb-tablet \
    -audiodev driver=none,id=audio -device virtio-sound-pci,audiodev=audio \
    2>&1 | tr -d '\r' | tee "$work/console"
# A poweroff or a kernel panic can both terminate QEMU with a zero exit status.
for marker in 'RA2VM ready' 'ra2: KeyboardClass received Escape' 'RA2VM tested' 'RA2VM exit 0'; do
    grep -Fxq "$marker" "$work/console" || { echo "Missing $1 guest output: $marker" >&2; exit 1; }
done
