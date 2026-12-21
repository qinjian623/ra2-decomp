// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "bitfont.h"

namespace ra2::game {
// The original BitText constructor loads GAME.FNT into BitFont::Instance.
// A nested native view must leave the owning view's instances alive.
class ScopedText {
    std::unique_ptr<BitText> owned;

public:
    ScopedText()
    {
        if (!BitText::Instance) {
            owned = std::make_unique<BitText>();
            BitText::Instance = owned.get();
        }
    }

    ~ScopedText()
    {
        if (owned) BitText::Instance = nullptr;
    }

    bool loaded() const { return BitFont::Instance && BitFont::Instance->InternalPTR; }
};
} // namespace ra2::game
