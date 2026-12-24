# SPDX-License-Identifier: GPL-3.0-or-later
"""Start a single desktop session. The host passes fixed choices, never shell text."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import time

ROOT = Path("/opt/ra2")
DISPLAY = ":0"
STATE = Path("/state")
MEDIA = Path("/media")


def run(*cmd, timeout=30, **kwargs):
    return subprocess.run(cmd, timeout=timeout, check=True, **kwargs)


def wait_for(description, probe, seconds=12):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for {description}")


def arguments():
    return dict(item[4:].split("=", 1) for item in Path("/proc/cmdline").read_text().split()
                if item.startswith("ra2.") and "=" in item)


def mount(tag, target, flags):
    run("mount", "-t", "virtiofs", "-o", flags + ",nosuid,nodev,noexec", tag, target)


def setup_files(args):
    if args.get("volatile") != "1":
        mount("state", STATE, "rw")
    if args.get("media") == "1":
        mount("media", MEDIA, "ro")
    if args.get("mode") in ("test", "original-test"):
        marker = STATE / "probe.txt"
        marker.write_text("ra2-mac\n")
        if marker.read_text() != "ra2-mac\n":
            raise RuntimeError("Cannot read back the save directory")
    if platform.machine() == "aarch64":
        # Match little-endian ELF32 EM_386 executables (ET_EXEC or ET_DYN).
        # Register inside this VM only. Python and Xorg remain arm64 processes.
        run("modprobe", "binfmt_misc")
        path = Path("/proc/sys/fs/binfmt_misc")
        run("mount", "-t", "binfmt_misc", "binfmt_misc", path)
        magic = "7f454c4601010100000000000000000002000300"
        mask = "ffffffffffffff00fffffffffffffffffeffffff"
        def escaped(s):
            return "".join("\\x" + s[i:i+2] for i in range(0, len(s), 2))
        (path / "register").write_text(f":i386:M::{escaped(magic)}:{escaped(mask)}:/usr/bin/qemu-i386:")
    run(ROOT / "ra2", "--version")


def devices():
    result = {}
    # No udev service in the initramfs. Event numbers vary with USB probe order.
    for event in sorted(Path("/sys/class/input").glob("event*")):
        device = event / "device"
        bits = int((device / "capabilities/ev").read_text(), 16)
        # Linux prints one variable-width hexadecimal field per machine word.
        keys = 0
        for word in (device / "capabilities/key").read_text().split():
            keys = (keys << 64) | int(word, 16)
        if keys & (1 << 30):  # KEY_A
            result["Keyboard"] = event.name
        if bits & (1 << 3) and keys & (1 << 272):  # EV_ABS + BTN_LEFT
            result["Pointer"] = event.name
    if len(result) == 2:
        return result
    return None


def audio():
    # On arm64 the translated i386 client cannot issue ALSA's native ioctls.
    # A guest-local socket lets the native sound service own the device.
    wait_for("the Mac sound output", lambda: Path("/dev/snd/pcmC0D0p").exists())
    if platform.machine() != "aarch64":
        Path("/etc/asound.conf").write_text('pcm.!default { type plug slave.pcm "hw:0,0" }\n')
        os.environ["SDL_AUDIO_DRIVER"] = "alsa"
        return
    Path("/run/pulse").mkdir(mode=0o700)
    os.environ.update(PULSE_RUNTIME_PATH="/run/pulse", PULSE_STATE_PATH="/run/pulse",
                      PULSE_COOKIE="/run/pulse/auth", PULSE_SERVER="unix:/run/pulse/native",
                      SDL_AUDIO_DRIVER="pulseaudio")
    run("pulseaudio", "-n", "--daemonize=yes", "--fail=yes", "--log-target=stderr",
        "--exit-idle-time=-1", "--disable-shm=yes", "--realtime=no", "--high-priority=no",
        "--use-pid-file=no", "--log-level=error",
        "--load=module-alsa-sink device=hw:0,0 sink_name=output rate=48000",
        "--load=module-native-protocol-unix socket=/run/pulse/native auth-cookie=/run/pulse/auth",
        "--load=module-suspend-on-idle timeout=2")
    run("pactl", "list", "short", "sinks")


def desktop():
    inputs = wait_for("USB keyboard and absolute pointer", devices)
    wait_for("virtio graphics", lambda: list(Path("/dev/dri").glob("card*")))
    print("RA2VM input", inputs)
    config = """
Section "ServerFlags"
    Option "AutoAddDevices" "false"
    Option "AutoAddGPU" "false"
    Option "AllowMouseOpenFail" "false"
    Option "BlankTime" "0"
    Option "StandbyTime" "0"
    Option "SuspendTime" "0"
    Option "OffTime" "0"
EndSection
Section "Device"
    Identifier "Virtio"
    Driver "modesetting"
    Option "AccelMethod" "none"
    Option "SWcursor" "true"
EndSection
Section "Screen"
    Identifier "Game"
    Device "Virtio"
    DefaultDepth 24
EndSection
Section "ServerLayout"
    Identifier "Guest"
    Screen "Game"
    InputDevice "Keyboard" "CoreKeyboard"
    InputDevice "Pointer" "CorePointer"
EndSection
"""
    for role, event in inputs.items():
        config += f"""
Section "InputDevice"
    Identifier "{role}"
    Driver "evdev"
    Option "Device" "/dev/input/{event}"
EndSection
"""
    Path("/etc/X11").mkdir(exist_ok=True)
    Path("/etc/X11/xorg.conf").write_text(config)
    os.environ.update(DISPLAY=DISPLAY, SDL_VIDEO_DRIVER="x11", SDL_RENDER_DRIVER="software",
                      RA2_TRIAL_FULLSCREEN="1")
    server = subprocess.Popen(["/usr/lib/xorg/Xorg", DISPLAY, "vt1", "-noreset",
                               "-nolisten", "tcp", "-extension", "GLX", "-logfile", "/tmp/X.log"])
    def ready():
        if server.poll() is not None:
            raise RuntimeError("Xorg exited")
        return subprocess.call(["xdpyinfo"], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL) == 0
    try:
        wait_for("the X11 display", ready)
    except Exception:
        if Path("/tmp/X.log").exists():
            print(Path("/tmp/X.log").read_text()[-5000:])
        raise
    run("xrandr", "--current")
    run("xinput", "--list", "--short")
    run("xsetroot", "-solid", "#12181f")
    wm = subprocess.Popen(["matchbox-window-manager", "-use_titlebar", "no"])
    time.sleep(0.3)
    if wm.poll() is not None:
        raise RuntimeError("Window manager exited")


def windows():
    result = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "."],
                            stdout=subprocess.PIPE, timeout=3)
    return set(result.stdout.splitlines())


def play(command):
    previous = windows()
    child = subprocess.Popen(command)

    def visible():
        if child.poll() is not None:
            raise RuntimeError(f"Game exited before opening its window ({child.returncode})")
        return windows() - previous

    wait_for("a game window", visible, seconds=60)
    print("RA2VM ready")
    code = child.wait()
    if code:
        raise RuntimeError(f"Game exited with code {code}")


def game_arguments(mode, resolution):
    # The original game and the tools menu each keep their own video settings.
    if mode == "original":
        return ["--game-dir", MEDIA, "--original-menu"]
    if mode == "tools":
        return ["--tools"]
    trial = {"battle": "--base-battle", "river": "--river"}[mode]
    return ["--mission-test", trial, "--resolution", resolution]


def main():
    args = arguments()
    setup_files(args)
    mode = args.get("mode", "original")
    language = "en" if args.get("lang") == "en" else "zh"
    if mode in ("original", "original-test", "check") and args.get("media") != "1":
        raise RuntimeError("Choose an installation folder")
    os.chdir(STATE)
    launcher = ROOT / "ra2"
    if mode == "check":
        run(launcher, "--game-dir", MEDIA, "--check-install", timeout=300)
        return
    desktop()
    audio()
    if mode == "original-test":
        run("xdotool", "mousemove", "27", "113")
        print("RA2VM ready")
        run(launcher, "--game-dir", MEDIA, "--original-menu", "--self-test", timeout=300)
        print("RA2VM tested")
        return
    if mode in ("test", "smoke"):
        run("ffmpeg", "-version", stdout=subprocess.DEVNULL)
        run("xdotool", "mousemove", "27", "113")
        point = run("xdotool", "getmouselocation", "--shell", stdout=subprocess.PIPE, text=True)
        if not {"X=27", "Y=113"}.issubset(point.stdout.splitlines()):
            raise RuntimeError("Pointer coordinates are inconsistent")
        print("RA2VM ready")
        # Under software emulation the timed menu and battle tests can be
        # slower than their input deadlines. Run those on the actual Mac.
        run(launcher, "--self-test", timeout=180 if mode == "smoke" else 90)
        if mode == "test":
            run(launcher, "--language", language, "--tools", "--self-test", timeout=90)
            run(launcher, "--mission-test", "--language", language, "--self-test", timeout=180)
        print("RA2VM tested")
        return
    play([launcher, "--language", language, *game_arguments(mode, args.get("resolution", "1280x800"))])


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        # Keep the engine's own error in the launcher's short console excerpt.
        print(f"RA2VM: {error}", file=sys.stderr)
        sys.exit(1)
