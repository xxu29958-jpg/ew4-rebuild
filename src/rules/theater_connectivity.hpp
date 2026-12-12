#pragma once

#include "rules/theater_scsa.hpp"

#include <memory>

namespace ew4::rules {

// Public map connectivity only. Movement cost, crossings, sight, control and
// supply are evaluated separately against each decision's board and rules.
struct TheaterConnectivity {
    std::vector<int> land;
    SeaTopology sea;
};

std::shared_ptr<const TheaterConnectivity> theater_connectivity(const CombatSnapshot& board);

} // namespace ew4::rules
