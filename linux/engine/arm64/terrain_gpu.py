# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep the original clipping and CPU loops in the staged Apple build."""
from pathlib import Path
from textwrap import dedent, indent


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected one occurrence of {old!r} in the staged terrain code")
    return text.replace(old, new, 1)


def before(text, line, code):
    # Insert at the same indentation as a complete line of the staged source.
    index = text.index(line)
    prefix = text[text.rfind('\n', 0, index) + 1:index]
    if prefix.strip():
        raise ValueError(f"Not a complete source line: {line}")
    return once(text, prefix + line, indent(dedent(code).strip(), prefix) + '\n' + prefix + line)


def guarded_loop(text, start, stop, call):
    # A successful draw skips all scanlines. In comparison mode the dispatch
    # targets a copy and the existing loop continues on the live surface.
    first = text.index(start)
    first = text.rfind('\n', 0, first) + 1
    last = text.index(stop, first)
    last = text.rfind('\n', 0, last) + 1
    body = text[first:last]
    prefix = body[:len(body) - len(body.lstrip('\t'))]
    guard = ('ra2::gpu::Verify verify;\n'
             'if (!ra2::gpu::terrain::submitted(' + dedent(call).strip() + ')) {\n')
    return text[:first] + indent(guard, prefix) + indent(body, '\t') + prefix + '}\n' + text[last:]


def tiles(text):
    main = 'IsoDrawData.SurfacePitch = surface.Stride();'
    text = before(text, main, 'ra2::gpu::DrawLock tile_lock;')
    i = text.index('IsoDrawData.DepthBase = IsoDrawData.SrcDepth;')
    text = text[:i] + guarded_loop(text[i:], 'if (use_z) {', 'surface.Unlock();', '''
        ra2::gpu::terrain::blit(
            IsoDrawData, AlphaBuffer, DepthBuffer, drawer->IntensityLevels, surface.Stride(),
            use_z, 0, fill, depth_only, fog, use_z && fog && !fill && !depth_only && Rule->IsBlendedFog)
    ''')

    # A cliff may have only its rectangular upper extension on screen.
    extra = 'IsoDrawData.ImageRowStep = record->ExtraWidth - IsoDrawData.SpanWidth;'
    text = before(text, extra, 'ra2::gpu::DrawLock extra_lock;')
    end = 'IsoDrawData.SrcDepth = IsoDrawData.ClipTop * record->ExtraWidth + IsoDrawData.SrcDepth;'
    prefix = text[text.rfind('\n', 0, text.index(end)) + 1:text.index(end)][1:]
    text = once(text, end, end + '\n' + prefix + '}\n' + prefix + 'if (use_z) {')
    i = text.index(end)
    return text[:i] + guarded_loop(text[i:], 'if (use_z) {', 'surface.Unlock();', '''
        ra2::gpu::terrain::blit(
            IsoDrawData, AlphaBuffer, DepthBuffer, drawer->IntensityLevels, surface.Stride(),
            use_z, record->ExtraWidth)
    ''')


def masks(text):
    # The preceding shroud pass already fetched FOG.SHP. Use the same
    # resource for the second pass rather than keeping a second static cache.
    text = once(text, '''	static bool shapes_loaded = false;
	static SHPStruct const * shapes = NULL;

	if (!shapes_loaded) {
		shapes_loaded = true;
		shapes = (SHPStruct const *)FileSystem::LoadFile("FOG.SHP", false);
	}''', '''	if (!CellShroudShapesLoaded && !CellFogShapes)
		CellFogShapes = (SHPStruct const *)FileSystem::LoadFile("FOG.SHP", false);
	SHPStruct const *shapes = CellFogShapes;''')
    first = 'unsigned short * alphaptr = (unsigned short *)AlphaBuffer->Get_Buffer_Offset('
    text = before(text, first, '''
        if (inter_right <= inter_left || inter_bottom <= inter_top) return;
        ra2::gpu::DrawLock fog_lock;
    ''')
    return before(text, 'if (&alphaptr[inter_right - inter_left', '''
        ra2::gpu::Verify verify;
        if (ra2::gpu::terrain::submitted(ra2::gpu::terrain::apply_mask(
                ra2::gpu::terrain::Mask::fog, ra2::gpu::terrain::ring(AlphaBuffer, alphaptr),
                inter_right - inter_left, inter_bottom - inter_top, shapeptr, shaperect.Width))) return;
    ''')


def lights(text):
    # Draw_In_Area uses an additional diamond mask. Preserve the game's
    # mask_skip, which depends on r4 before clipping to the SHP frame.
    pos = text.index('void AlphaShapeClass::Draw_All(')
    parts = []
    for i, part in enumerate((text[:pos], text[pos:])):
        pointer = ('unsigned short *alphaptr =' if i == 0 else 'unsigned short * alphaptr =')
        part = before(part, pointer, '''
            if (right <= left || bottom <= top) continue;
            ra2::gpu::DrawLock light_lock;
        ''')
        extra = ', maskptr, right - left + mask_skip' if i == 0 else ''
        part = before(part, 'if (&alphaptr[', '''
            ra2::gpu::Verify verify;
            if (ra2::gpu::terrain::submitted(ra2::gpu::terrain::apply_mask(
                    ra2::gpu::terrain::Mask::brightness, ra2::gpu::terrain::ring(AlphaBuffer, alphaptr),
                    right - left, bottom - top, shapeptr, shape_rect.Width, BrightnessTable[0]''' +
                      extra + '))) continue;')
        parts.append(part)
    return ''.join(parts)


def planes(text, name):
    # During construction the base of the shared allocation must be known
    # before the initial clear, including for a zero scroll offset.
    color = name.upper() + '_COLOR'
    text = once(text, f'\tFill({color});\n\n', '')
    init = f'ScrollOffset = {name.upper()}_MAX;\n\n\tSurfacePtr->Unlock();'
    text = once(text, init, init + f'\n\tFill({color});')
    text = before(text, 'unsigned short *surfbuffptr =', 'ra2::gpu::DrawLock copy_lock;')
    text = guarded_loop(text, 'if (surfbuffptr != NULL)', 'surface->Unlock();', '''
        ra2::gpu::terrain::copy(
            ra2::gpu::terrain::ring(this, pixptr), rect.Width, rect.Height, surfbuffptr, surface->Stride())
    ''')

    # Pan uses Set on entire runs, Update calls it once or twice per row.
    # Keep Set unchanged so a fallback or comparison never redispatches it.
    begin = text.index(f'void {name}::Pan(')
    end = text.index(f'bool {name}::Fill(', begin)
    pan = text[begin:end].replace('Set(BufferStart', 'clear_run(BufferStart')
    pan = before(pan, 'int target_col;', '''
        auto clear_run = [this](std::uintptr_t address, int count, unsigned short color) {
            if (!count) return;
            ra2::gpu::Verify verify;
            if (!ra2::gpu::terrain::submitted(ra2::gpu::terrain::clear_run(
                    ra2::gpu::terrain::ring(this, (unsigned short *)address), count, color)))
                Set(address, count, color);
        };
    ''')
    text = text[:begin] + pan + text[end:]
    text = once(text, 'return(SurfacePtr->Fill_Rect(Rect(0, 0, BufferWidth, BufferHeight), value));',
                'return Fill(value, Rect(0, 0, BufferWidth, BufferHeight));')
    text = before(text, 'return(SurfacePtr->Fill_Rect(rect, value));', '''
        if (rect.Width <= 0 || rect.Height <= 0) return false;
        ra2::gpu::Verify verify;
        if (rect.X >= 0 && rect.Y >= 0 && rect.X <= BufferWidth - rect.Width &&
            rect.Y <= BufferHeight - rect.Height) {
            auto first = (unsigned short *)BufferStart + rect.Y * BufferWidth + rect.X;
            if (ra2::gpu::terrain::submitted(ra2::gpu::terrain::clear(
                    ra2::gpu::terrain::ring(this, first), rect.Width, rect.Height, value, false))) return true;
        } else {
            ra2::gpu::fallback(ra2::gpu::Family::terrain);
        }
    ''')
    text = before(text, 'std::uintptr_t buffptr = Get_Buffer_Offset(', '''
        if (rect.Width <= 0 || rect.Height <= 0) return;
        ra2::gpu::DrawLock update_lock;
    ''')
    start = text.index(f'void {name}::Update(')
    return text[:start] + before(text[start:], 'for (int i = 0; i < rect.Height; ++i)', f'''
        ra2::gpu::Verify verify;
        if (ra2::gpu::terrain::submitted(ra2::gpu::terrain::clear(
                ra2::gpu::terrain::ring(this, (unsigned short *)buffptr),
                rect.Width, rect.Height, {color}, true))) return;
    ''')


def apply(tree: Path):
    for name in ('ABuffer', 'ZBuffer'):
        header = tree / 'include' / (name.lower() + '.h')
        text = header.read_text()
        header.write_text(before(text, 'std::uintptr_t Get_Buffer_End(void) const',
                                 'std::uintptr_t Get_Buffer_Start(void) const { return BufferStart; }'))
    edits = {'isotype': tiles, 'cell': masks, 'alphashp': lights,
             'abuffer': lambda s: planes(s, 'ABuffer'), 'zbuffer': lambda s: planes(s, 'ZBuffer')}
    for file, edit in edits.items():
        path = tree / 'src' / (file + '.cpp')
        text = path.read_bytes().decode('utf-8', 'surrogateescape')
        text = once(text, '#include "always.h"', '#include "always.h"\n#include "terrain/terrain.h"')
        path.write_bytes(edit(text).encode('utf-8', 'surrogateescape'))
