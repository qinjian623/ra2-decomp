# SPDX-License-Identifier: GPL-3.0-or-later
"""Dispatch specialized lines after DSurface has clipped both endpoints."""
from pathlib import Path
import re
from textwrap import indent


def insert(text, marker, code):
    if text.count(marker) != 1:
        raise ValueError(f"Expected one DSurface line marker: {marker}")
    position = text.index(marker)
    start = text.rfind('\n', 0, position) + 1
    prefix = text[start:position]
    if prefix.strip():
        raise ValueError(f"Not a line start: {marker}")
    return text[:start] + indent(code, prefix) + '\n' + text[start:]


def hook(text, name, call, *, coverage=True, depth=True, at='int abs_dz = abs(dz);',
         delta='dz', dashed=False):
    begin = text.index('DSurface::' + name + '(')
    end = text.index('\n}', begin)
    body = text[begin:end]
    # Masked lines fetch A before locking the output. The other line types
    # lock the surface first. Suppress CPU waits only inside these operations.
    lock = 'Point2D point = start;' if name.startswith('Draw_Masked') else 'void * buffer = Lock(start);'
    body = insert(body, lock, 'ra2::gpu::DrawLock draw_lock;')
    if name.startswith('Draw_Masked'):
        # On a rising line the next row can underflow, but the subsequent
        # horizontal step still advances. At a ring boundary both ends
        # must be checked before the CPU fallback dereferences the result.
        body, count = re.subn(
            r'(abuffer\+\+;\n\s*abuffer = \(unsigned short \*\))'
            r'(AlphaBuffer->Wrap_Underflow\(\(std::uintptr_t\)abuffer\));',
            r'\1AlphaBuffer->Wrap_Overflow(\2);', body)
        if count != 4:
            raise ValueError(f"Expected four masked horizontal steps in {name}")

    fields = ['buffer, Stride(), end.X - start.X, end.Y - start.Y',
              '{RedLeft, RedRight, GreenLeft, GreenRight, BlueLeft, BlueRight}']
    if coverage or depth:
        fields.append('ra2::gpu::terrain::ring(AlphaBuffer, abuffer)' if coverage else '{}')
    if depth:
        fields.append(f'ra2::gpu::terrain::ring(DepthBuffer, zbuffer), z, {delta}')
    state = ',\n        '.join(fields)
    done = 'return true;'
    if dashed:
        # The original increments after its last pixel and normalizes before
        # the next one. Thus a reverse dash can return -1, a forward one 16.
        done = '''int dy = abs(line.dy);
        int length = MAX(line.dx, dy) + (!line.dx || !dy);
        return ((offset + (length - 1) * pattern_step) & 15) + pattern_step;'''
    code = f'''ra2::gpu::Verify verify;
if (ra2::gpu::active()) {{
    const ra2::gpu::lines::Line line{{
        {state}
    }};
    if (ra2::gpu::lines::submitted(ra2::gpu::lines::{call})) {{
        Unlock();
        {done}
    }}
}}'''
    body = insert(body, at, code)
    return text[:begin] + body + text[end:]


def apply(tree: Path):
    path = tree / 'src/dsurface.cpp'
    text = path.read_bytes().decode('latin1')
    text = insert(text, 'bool DSurface::Draw_Depth_Glow_Line(', '#include "lines/lines.h"\n')
    text = hook(text, 'Draw_Depth_Glow_Line', 'glow(line, glow_strength, write_depth)', coverage=False)
    text = hook(text, 'Draw_Depth_Antialiased_Line',
                '''antialias(
            line, {red, green, blue}, write_depth, blend_red | (blend_green << 1) | (blend_blue << 2),
            intensity, GradientTable)''',
                at='// The depth gradient changes faster', delta='adelta')
    text = hook(text, 'DrawRGBMultiplyingLine', 'multiply(line, {r, g, b})')
    text = hook(text, 'Draw_Trail_Line', 'trail(line, {red, green, blue}, inv_alpha)')
    text = hook(text, 'Draw_Ping_Pong_Gradient_Line',
                '''gradient(
            line, {start_color.Get_Red(), start_color.Get_Green(), start_color.Get_Blue()},
            {end_color.Get_Red(), end_color.Get_Green(), end_color.Get_Blue()},
            gradient_step, gradient_position)''',
                at='if (start.Y == end.Y)', coverage=False, depth=False)
    text = hook(text, 'Draw_Depth_Shaded_Line', 'shade(line, color, write_depth)')
    text = hook(text, 'Draw_Masked_Dashed_Line',
                'mask(line, color, draw_on_zero_alpha, pattern, offset, pattern_step)',
                at='if (draw_on_zero_alpha)', depth=False, dashed=True)
    text = hook(text, 'Draw_Masked_Line', 'mask(line, color, draw_on_zero_alpha)',
                at='if (draw_on_zero_alpha)', depth=False)
    path.write_bytes(text.encode('latin1'))
