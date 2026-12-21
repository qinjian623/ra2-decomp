// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>

namespace ra2::game {
// Create after mounting the language MIX and before opening the first dialog.
class MenuText {
    struct Impl;
    std::unique_ptr<Impl> impl;

public:
    enum class Source { game, trial };
    explicit MenuText(Source source = Source::game);
    ~MenuText();
    bool loaded() const;
};
} // namespace ra2::game
