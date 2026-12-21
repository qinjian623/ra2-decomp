// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production.h"
#include <memory>

class BuildingTypeClass;
class FactoryClass;
class HouseClass;
template<class T> class DynamicVectorClass;

namespace ra2::simulation::production {
// Constructors register types in engine arrays. The field frees both new
// definitions and those reconstructed by COM when it closes.
template<class T>
T& field_type(bool restore, DynamicVectorClass<T*>& types, int index, const char* name)
{
    return restore ? *types[index] : *new T(name);
}

bool legal_site(BuildingTypeClass& type, HouseClass& owner, int x, int y);
void release_unit(HouseClass& owner, FactoryClass* factory);

// The test opponent uses the original factories and team scripts. It borrows
// the field's houses, unit types and building types until the field closes.
struct Layout;
struct Opponent {
    Opponent(BuildingTypeClass& yard, BuildingTypeClass& barracks, BuildingTypeClass& workshop,
             bool restore=false);
    ~Opponent();
    bool init(const Layout& layout);
    void tick(bool on_map);

    Outcome result = Outcome::running;
    int squads = 0, next_infantry = 0, next_vehicle = 0;

private:
    struct Orders;
    std::unique_ptr<Orders> orders;
};
} // namespace ra2::simulation::production
