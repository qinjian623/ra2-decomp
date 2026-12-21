// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>

namespace ra2::game {
// Each entry point owns the engine globals for the lifetime of one process.
int check_install();
int check_startup();
int run_installed_engine(bool audio, const std::function<int()>& play);
int run_trial_engine(bool audio, const std::function<void()>& bind_effects, const std::function<int()>& play);
}
