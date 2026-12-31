# SPDX-License-Identifier: GPL-3.0-or-later
"""Perform preview conversions once per surface, retaining the game loops for CPU use."""
from pathlib import Path
from textwrap import indent


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected one preview.cpp match for {old!r}")
    return text.replace(old, new)


def convert(text, anchor, lock, call):
    first = text.index('\t' + lock + 'Lock();', text.index(anchor))
    end = lock + 'Unlock();'
    last = text.index(end, first) + len(end)
    return (text[:first] + '\tif (!ra2::gpu::preview::' + call + ') {\n'
            + indent(text[first:last], '\t') + '\n\t}' + text[last:])


def apply(tree: Path):
    path = tree / 'src/preview.cpp'
    text = path.read_bytes().decode('latin1')
    text = once(text, '#include "preview.h"',
                '#include "preview.h"\n#include "preview/preview_gpu.h"\n#include "surface_ops.h"')

    # Collect a cell pair per map coordinate. Complete the map before
    # drawing the start markers so their original paint order is retained.
    text = once(text, '\tSurfacePtr->Lock();\n\twhile (cptr != NULL) {',
                '\tra2::gpu::preview::Grid grid(*SurfacePtr);\n'
                '\tra2::gpu::lock_for_draw(*SurfacePtr);\n\twhile (cptr != NULL) {')
    text = once(text, 'bool hasradarcolor = false;', 'bool hasradarcolor = false, ore = false;')
    text = once(text, 'packedcolor =\n\t\t\t\t\t\tDSurface::Blend_Pixel(radarcolor, packedcolor, level);',
                'ore = true;\n\t\t\t\t\tif (!grid.active())\n'
                '\t\t\t\t\t\tpackedcolor = DSurface::Blend_Pixel(radarcolor, packedcolor, level);')
    first = text.index('\t\t\tint highcolor = packedcolor')
    end = 'area.Bottom_Right(), highcolor, SurfacePtr->Get_Rect());'
    last = text.index(end, first) + len(end)
    text = (text[:first] + '\t\t\tif (grid.active()) {\n'
            '\t\t\t\tgrid.add(area.X, area.Y, packedcolor, radarcolor, hasradarcolor ? level : 0, ore);\n'
            '\t\t\t} else {\n' + indent(text[first:last], '\t') + '\n\t\t\t}' + text[last:])
    markers = '\tfor (int i = 0; i < FACING_COUNT; i++) {\n\t\tif (Scen->Is_Valid_Waypoint(i))'
    text = once(text, markers, '\tgrid.draw();\n' + markers)

    # The LZO compressor, INI encoding and the short read result remain in
    # the engine. Only conversion between RGB triples and RGB565 is batched.
    text = convert(text, 'comp.Put_To(&bpipe);', 'SurfacePtr->', 'write_rgb(*SurfacePtr, comp, total)')
    text = once(text, 'uncomp.Get_From(&bstraw);', '''uncomp.Get_From(&bstraw);
			bool complete = false;
			if (ra2::gpu::preview::read_rgb(*SurfacePtr, uncomp, complete)) {
				AlternateSurface->Unlock();
				AlternateSurface->Unlock();
				return complete;
			}''')

    # Keep the original frequency sort and tie-breaking order. Small
    # previews can have fewer distinct colors than the saved palette size.
    text = convert(text, 'int colorsused = 0;', 'surf.', 'histogram(surf, counts)')
    text = once(text, 'new unsigned short[colorcount];', 'new unsigned short[colorcount]();')
    text = convert(text, 'unsigned char *indexptr = indexbuf;', 'surf.',
                   'nearest(surf, palette, colorcount, indexbuf)')
    start = 'unsigned char * indexptr = (unsigned char *)buffer + offset;'
    text = once(text, start, start + '\n\tif (ra2::gpu::preview::read_indexed('
                '*SurfacePtr, palette + 2, colorcount, indexptr)) return;')
    path.write_bytes(text.encode('latin1'))

    pcx_reader(tree / 'src/pcx.cpp')
    pcx_writer(tree / 'src/writepcx.cpp')


def pcx_reader(path):
    text = path.read_bytes().decode('latin1')
    text = once(text, '#include "pcx.h"', '#include "pcx.h"\n#include "preview/preview_gpu.h"')
    # Keep the RLE state and file buffering untouched. In CPU mode the
    # original conversion reuses a single RGB row. In Metal mode decompress
    # into the final padded plane layout and convert all rows together.
    first = text.index('\t\t\tunsigned char * line = new unsigned char [in_line];')
    last = text.index('\t\t\t\ti = 0;', first)
    text = text[:first] + '''			if (header.byte_per_line < width || !in_line) {
				pic->Unlock();
				delete pic;
				file_handle.Close();
				return NULL;
			}
			ra2::gpu::preview::Planes planes(*pic, header.byte_per_line);
			std::vector<unsigned char> scratch(planes ? 0 : in_line);
			for (j = 0; j < height; ++j) {
				unsigned char* line = planes ? planes.row(j) : scratch.data();
''' + text[last:]
    # A run must fit in the current scanline, including its padding.
    marker = 'color = READ_CHAR ();\n\t\t\t\t\t\tdo {'
    text = once(text, marker, '''if (!rle || rle > in_line - i) {
							pic->Unlock();
							delete pic;
							file_handle.Close();
							return NULL;
						}
						''' + marker)
    text = once(text, 'unsigned i = 0;\n\t\t\t\tunsigned green',
                'if (planes) continue;\n\t\t\t\tunsigned i = 0;\n\t\t\t\tunsigned green')
    text = once(text, 'delete [] line;', 'if (planes) planes.to_surface();')
    path.write_bytes(text.encode('latin1'))


def pcx_writer(path):
    text = path.read_bytes().decode('latin1')
    text = once(text, '#include "pcx.h"', '#include "pcx.h"\n#include "preview/preview_gpu.h"')
    first = text.index('\t\tunsigned char *line1 = new')
    last = text.index('\t\tunsigned char *file_ptr = new', first)
    text = text[:first] + '''		ra2::gpu::preview::Planes planes(pic, pic.Get_Width());
		bool encoded = planes.from_surface();
		std::vector<unsigned char> scratch(encoded ? 0 : 3 * pic.Get_Width());
''' + text[last:]
    first = text.index('\t\t\tunsigned short * buffer = (unsigned short *)pic.Lock(')
    last = text.index('\t\t\tint size = 0;', first)
    text = text[:first] + '''			unsigned char* line1 = encoded ? planes.row(line) : scratch.data();
			unsigned char* line2 = line1 + pic.Get_Width();
			unsigned char* line3 = line2 + pic.Get_Width();
			if (!encoded) {
''' + indent(text[first:last], '\t') + '\t\t\t}\n' + text[last:]
    text = once(text, '\t\tdelete [] line1;\n\t\tdelete [] line2;\n\t\tdelete [] line3;\n', '')
    path.write_bytes(text.encode('latin1'))
