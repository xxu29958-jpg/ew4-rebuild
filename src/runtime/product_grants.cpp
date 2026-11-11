#include "runtime/product_grants.hpp"
#include <limits>

namespace ew4::runtime {
const std::array<ProductGrant, 8> &product_grants() {
    // Existing original callback/bridge observations: 0x2d5e0 and 0x1b4f80.
    // See BRIDGE-QUALIFICATION.md; no original executable code is used here.
    static constexpr std::array<ProductGrant, 8> grants{{
        {ProductGrantKind::medals, 385}, {ProductGrantKind::medals, 1200},
        {ProductGrantKind::medals, 3600}, {ProductGrantKind::medals, 10000},
        {ProductGrantKind::badges, 5}, {ProductGrantKind::badges, 10},
        {ProductGrantKind::badges, 30}, {ProductGrantKind::commander_slot, 1},
    }};
    return grants;
}

bool can_grant_product(const CareerState &career, int product) {
    if (product < 0 || product >= static_cast<int>(product_grants().size())) return false;
    const auto &grant = product_grants()[product];
    if (grant.kind == ProductGrantKind::commander_slot)
        return career.unlocked_commander_slots >= 0 && career.unlocked_commander_slots < 12;
    const auto balance = grant.kind == ProductGrantKind::medals ? headquarters(career).medals : career.badges;
    return balance >= 0 && balance <= std::numeric_limits<std::int32_t>::max() - grant.quantity;
}

bool grant_product(CareerState &career, int product) {
    if (!can_grant_product(career, product)) return false;
    const auto &grant = product_grants()[product];
    switch (grant.kind) {
    case ProductGrantKind::medals: headquarters(career).medals += grant.quantity; break;
    case ProductGrantKind::badges: career.badges += grant.quantity; break;
    case ProductGrantKind::commander_slot: career.unlocked_commander_slots += grant.quantity; break;
    }
    return true;
}
} // namespace ew4::runtime
