#pragma once

#include "runtime/career_state.hpp"
#include <array>

namespace ew4::runtime {
enum class ProductGrantKind { medals, badges, commander_slot };
struct ProductGrant {
    ProductGrantKind kind;
    std::int32_t quantity;
};

// Frozen 1.4.50 grant payloads, indexed by the original zero-based result ID.
// This is a state transaction only; it neither performs nor certifies payment.
const std::array<ProductGrant, 8> &product_grants();
bool can_grant_product(const CareerState &career, int product);
bool grant_product(CareerState &career, int product);
} // namespace ew4::runtime
