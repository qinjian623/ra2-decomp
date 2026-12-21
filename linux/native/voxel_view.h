// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include "../map/voxel/model.h"

namespace ra2::game {
// Load the companion HVA if present. Static VXL files use an identity transform.
std::unique_ptr<voxel::Model> load_model(const char* name);
int voxel_view(const char* name, bool self_test);
} // namespace ra2::game
