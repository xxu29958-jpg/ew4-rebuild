#pragma once
#include "rules/combat_inputs.hpp"
#include <istream>

namespace ew4::runtime {
struct CareerState;
struct AcademyOffer {
    std::int32_t commander = -1, medals = 0, badges = 0;
    bool operator==(const AcademyOffer &) const = default;
};
struct AcademyState {
    std::string content_id;
    std::array<std::array<AcademyOffer, 6>, 3> groups{};
    bool operator==(const AcademyState &) const = default;
};
struct AcademyDefinition {
    int stars, medals, badges;
};
struct AcademyCatalog {
    std::string content_id;
    std::map<int, AcademyDefinition> commanders;
};
enum class AcademyCurrency { medals, badges };
AcademyCatalog read_academy_catalog(std::istream &, std::string content_id);
bool initialize_academy(CareerState &, const AcademyCatalog &);
void validate_academy(const CareerState &, const rules::CombatDefinitions &);
bool refresh_academy(CareerState &, const AcademyCatalog &, int group);
bool academy_purchase_available(const CareerState &, const AcademyCatalog &, int group, int slot,
                                int expected_commander, AcademyCurrency);
bool buy_academy_commander(CareerState &, const rules::CombatDefinitions &, const AcademyCatalog &, int group,
                          int slot, int expected_commander, AcademyCurrency);
} // namespace ew4::runtime
