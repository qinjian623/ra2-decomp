// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class BitFont;

namespace ra2::trial {
// For generated scenarios and the standalone player when GAME.FNT is absent.
bool install_font(BitFont& font);
}

#ifdef RA2_MENU_CHINESE
namespace ra2::i18n {
// Convert the 14px menu mask to one-bit, MSB-first lines for the engine.
int game_glyph(unsigned code, unsigned char* rows);
}
#endif
