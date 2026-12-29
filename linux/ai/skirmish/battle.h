// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace ra2::bot {
// Each process owns one offline game, including its temporary player profile.
int run(const char* directory, int argc, char** argv);
}
