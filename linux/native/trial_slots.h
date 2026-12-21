// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

namespace ra2::trial {
enum class SlotMode { none, save, load, erase };

struct SlotChoice {
    std::string name;
    bool overwrite = false;
    const char* error = nullptr;
    const char* key() const { return name == "/F6" ? nullptr : name.c_str(); }
};

int store_command(const char* operation, const char* name = nullptr, std::string* output = nullptr);
SlotMode options_menu(bool self_test, bool can_save);
SlotChoice choose_slot(SlotMode mode, bool self_test, const bool& closing);
} // namespace ra2::trial
