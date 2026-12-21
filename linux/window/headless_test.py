#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run SDL input tests in an isolated headless Sway session with Xwayland."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def stop(process):
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def run(root, binaries, drivers, scale=1, renderer="software", render_node=None, require_warp=False):
    # Do not inherit DISPLAY, WAYLAND_DISPLAY, SWAYSOCK, XAUTHORITY, or a
    # session bus. This compositor has a private runtime directory and no
    # physical input devices or outputs.
    env = dict(PATH=os.environ['PATH'], LANG='C.UTF-8', HOME=str(root),
               XDG_RUNTIME_DIR=str(root), XDG_CONFIG_HOME=str(root),
               WLR_BACKENDS='headless', WLR_RENDERER='pixman',
               WLR_HEADLESS_OUTPUTS='1', WLR_LIBINPUT_NO_DEVICES='1',
               LIBGL_ALWAYS_SOFTWARE='1', RA2_CONFIG_READONLY='1')
    if renderer == 'opengl':
        env.pop('LIBGL_ALWAYS_SOFTWARE')
        env.update(LP_NUM_THREADS='1', OMP_NUM_THREADS='1')
        if render_node:
            env.update(WLR_RENDERER='gles2', WLR_RENDER_DRM_DEVICE=str(render_node))
    config = root / 'sway.conf'
    addresses = root / 'addresses'
    script = root / 'report-sockets'
    script.write_text('printf "%s %s\\n" "$WAYLAND_DISPLAY" "$DISPLAY" > "$XDG_RUNTIME_DIR/addresses"\n')
    config.write_text(f'xwayland force\noutput * mode {int(1440 * scale)}x{int(900 * scale)} scale {scale:g}\ndefault_border none\n'
                      'focus_follows_mouse no\nfor_window [app_id=".*"] floating enable\n'
                      'for_window [class=".*"] floating enable\n'
                      'for_window [title="Window test"] floating enable\n'
                      'for_window [title="Focus test"] focus\n'
                      f'exec /bin/sh {script}\n')
    log = root / 'sway.log'
    with log.open('w') as output:
        sway = subprocess.Popen(['sway', '-c', config], cwd=root, env=env,
                                stdout=output, stderr=output, start_new_session=True)
        keyboard = None
        try:
            deadline = time.monotonic() + 6
            while time.monotonic() < deadline and sway.poll() is None:
                if addresses.exists() and addresses.stat().st_size:
                    break
                time.sleep(.05)
            else:
                raise RuntimeError(f'No private display: {log.read_text()[:1000]}')
            wayland, *displays = addresses.read_text().split()
            x11 = displays[0] if displays else ''
            if not (root / wayland).is_socket() or ('x11' in drivers and not x11.startswith(':')):
                raise RuntimeError('Missing private Wayland or X11 socket')
            env.update(WAYLAND_DISPLAY=wayland, DISPLAY=x11)
            # A Wayland seat needs a keyboard for focus events. Keep a virtual
            # keyboard present without sending any keystrokes.
            keyboard = subprocess.Popen(['wtype', '-s', '120000'], env=env, cwd=root)
            time.sleep(.15)
            if renderer == 'opengl':
                # Configure the i386 client only, after launching the host compositor.
                env['RA2_TEST_GL_SCALE'] = str(scale)
                if require_warp:
                    env['RA2_TEST_GL_WARP'] = '1'
                default_deps = Path(__file__).resolve().parents[2] / 'build/linux-deps'
                deps = Path(os.getenv('RA2_LINUX_DEPS') or default_deps).resolve()
                lib = deps / 'multilib/usr/lib32'
                if (lib / 'mesa.json').is_file():
                    env.update(__EGL_VENDOR_LIBRARY_FILENAMES=str(lib / 'mesa.json'),
                               LIBGL_DRIVERS_PATH=str(lib / 'dri'))
            for driver in drivers:
                env.update(SDL_VIDEODRIVER=driver, SDL_VIDEO_DRIVER=driver,
                           SDL_RENDER_DRIVER=renderer,
                           SDL_AUDIODRIVER='dummy')
                for index, binary in enumerate(binaries):
                    if keyboard.poll() is not None or sway.poll() is not None:
                        raise RuntimeError('Private desktop or virtual keyboard stopped')
                    args = [binary] if index else [binary, driver]
                    subprocess.run(args, cwd=root, env=env, timeout=20, check=True)
        finally:
            stop(keyboard)
            stop(sway)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--driver', choices=('wayland', 'x11'), help='Test only one video driver')
    parser.add_argument('--scale', type=float, choices=(1, 1.5, 2), default=1, help='Private output scale')
    parser.add_argument('--renderer', choices=('software', 'opengl'), default='software',
                        help='Select software rendering or check native OpenGL RGB565 uploads')
    parser.add_argument('--render-node', type=Path,
                        help='Run the private compositor on this GPU, e.g. /dev/dri/renderD128')
    parser.add_argument('--require-warp', action='store_true',
                        help='Fail if OpenGL compute shaders cannot draw the RGB565 time warp')
    parser.add_argument('desktop_test', type=Path)
    parser.add_argument('additional_tests', type=Path, nargs='*')
    args = parser.parse_args()
    if args.require_warp and args.renderer != 'opengl':
        parser.error('--require-warp requires --renderer opengl')
    if args.render_node:
        if args.renderer != 'opengl':
            parser.error('--render-node requires --renderer opengl')
        args.render_node = args.render_node.resolve()
        if not args.render_node.is_char_device():
            parser.error(f'Not a render device: {args.render_node}')
    for tool in ('sway', 'Xwayland', 'wtype'):
        if not shutil.which(tool):
            parser.error(f'Missing {tool}')
    binaries = [test.resolve(strict=True) for test in [args.desktop_test, *args.additional_tests]]
    with tempfile.TemporaryDirectory(prefix='ra2-desktop-', dir='/tmp') as tmp:
        run(Path(tmp), binaries, [args.driver] if args.driver else ('wayland', 'x11'),
            args.scale, args.renderer, args.render_node, args.require_warp)


if __name__ == '__main__':
    main()
