#pragma once
#include <cstdint>

namespace ew4::rules {
// Authoritative profile values currently consumed by battle settlement.
// Original storage obfuscation is an import detail, not a second state owner.
// Inventory, commander ownership and original profile loading are not yet modeled.
struct HeadquartersState {
    bool operator==(const HeadquartersState&) const = default;
    std::int32_t medals = 0;
    std::int32_t refresh_progress = 0; // 0..450; one refresh award per 150 points.
};
}
