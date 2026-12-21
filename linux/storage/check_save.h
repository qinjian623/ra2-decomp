// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>

namespace ra2::storage
{
enum class SaveCompatibility { unknown, linux_build, windows };

struct SaveDetails {
    std::string description, house, saved_at; // Local YYYY-MM-DD HH:MM:SS or empty.
    int version = 0, game_type = 0, campaign = -1, scenario = 0;
    unsigned internal_version = 0;
    SaveCompatibility compatibility = SaveCompatibility::unknown;
    std::string error; // Empty on success, including previews.
    bool verified = false;
    unsigned blocks = 0;
    std::uint64_t bytes = 0; // Unpacked bytes, available only after verification.
};

// Read metadata only unless the caller asks to validate the compressed game
// stream. Neither mode instantiates saved objects or changes the data root.
SaveDetails inspect_save(const char* name, bool verify_contents = false);
} // namespace ra2::storage

int check_save(const char* name);
