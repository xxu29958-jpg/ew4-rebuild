#include "rules/commander_progression.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace ew4::rules {
namespace {
constexpr std::array<int, 14> ranks{500,   800,   1200,  1900,  3000,  4800,   7500,
                                    12000, 19000, 30000, 48000, 76000, 120000, 200000};
constexpr std::array<int, 9> nobilities{100, 200, 300, 450, 675, 1000, 1500, 2250, 3375};
int word(std::uint32_t value) { return std::bit_cast<std::int32_t>(value); }
bool skill(const CommanderSnapshot &c, const CombatDefinitions &d, int id) {
    const auto &skills = d.commanders.at(c.definition_id).skills;
    if (c.active_skill_count < 0 || c.active_skill_count > 4)
        throw std::invalid_argument("Invalid active skill count");
    return std::find(skills.begin(), skills.begin() + c.active_skill_count, id) !=
           skills.begin() + c.active_skill_count;
}
int modified(const CommanderSnapshot &c, const CombatDefinitions &d, int amount, int function) {
    std::optional<int> item_value;
    for (int id : c.items)
        if (id >= 0) {
            const auto &item = d.items.at(id);
            if (item.function == function && (!item_value || item.value > *item_value))
                item_value = item.value;
        }
    if (item_value)
        return word(static_cast<std::uint32_t>(amount) * static_cast<std::uint32_t>(*item_value)) / 100;
    float multiplier = 1.0f;
    if (function == 2) {
        if (skill(c, d, 21))
            multiplier = 1.8f;
        else if (skill(c, d, 20))
            multiplier = 1.4f;
    } else if (skill(c, d, 19))
        multiplier = 1.5f;
    if (multiplier == 1.0f)
        return amount;
    const float value = static_cast<float>(amount) * multiplier;
    // cvttss2si produces INT_MIN for out-of-range finite values.
    if (value >= 2147483648.0f || value < -2147483648.0f)
        return INT32_MIN;
    return static_cast<int>(value);
}
template <std::size_t N> bool award(int &rank, int &experience, int amount, const std::array<int, N> &thresholds) {
    if (rank < 0 || rank > static_cast<int>(N))
        throw std::invalid_argument("Invalid commander rank");
    if (rank == static_cast<int>(N))
        return false;
    experience = word(static_cast<std::uint32_t>(experience) + static_cast<std::uint32_t>(amount));
    const int before = rank;
    while (rank < static_cast<int>(N) && experience >= thresholds[rank])
        experience -= thresholds[rank++];
    if (rank == static_cast<int>(N))
        experience = 0;
    return rank != before;
}
bool eligible(const CombatUnitSnapshot &u, int mode) {
    return mode != 3 && u.commander && u.commander->headquarters_owned;
}
} // namespace
CommanderLifetimeExperience commander_lifetime_experience(const CommanderSnapshot &c) {
    if (c.rank < 0 || c.rank > 14 || c.nobility_rank < 0 || c.nobility_rank > 9 || c.rank_experience < 0 ||
        c.nobility_experience < 0)
        throw std::invalid_argument("Invalid commander lifetime experience");
    return {word(300u + static_cast<std::uint32_t>(c.rank_experience) +
                 std::accumulate(ranks.begin(), ranks.begin() + c.rank, 0u)),
            word(60u + static_cast<std::uint32_t>(c.nobility_experience) +
                 std::accumulate(nobilities.begin(), nobilities.begin() + c.nobility_rank, 0u))};
}
int commander_promotion_cost(const CommanderSnapshot &c, CommanderPromotion promotion) {
    if (c.rank < 0 || c.rank > 14 || c.nobility_rank < 0 || c.nobility_rank > 9 || c.rank_experience < 0 ||
        c.nobility_experience < 0)
        throw std::invalid_argument("Invalid commander promotion state");
    const auto cost = [](int experience, int remaining, float rate) {
        return static_cast<int>(std::ceil(static_cast<float>(std::max(0, remaining - experience)) * rate));
    };
    switch (promotion) {
    case CommanderPromotion::rank:
        return c.rank == 14 ? 0 : cost(c.rank_experience, ranks[c.rank], .008f);
    case CommanderPromotion::nobility:
        return c.nobility_rank == 9 ? 0 : cost(c.nobility_experience, nobilities[c.nobility_rank], .2f);
    case CommanderPromotion::maximum:
        return std::min(3600,
                        cost(c.rank_experience, std::accumulate(ranks.begin() + c.rank, ranks.end(), 0), .008f) +
                            cost(c.nobility_experience,
                                 std::accumulate(nobilities.begin() + c.nobility_rank, nobilities.end(), 0), .2f));
    }
    throw std::invalid_argument("Unknown commander promotion");
}
bool purchase_commander_promotion(CommanderSnapshot &c, int &medals, CommanderPromotion promotion) {
    const int price = commander_promotion_cost(c, promotion);
    if (medals < price || (promotion == CommanderPromotion::rank && c.rank == 14) ||
        (promotion == CommanderPromotion::nobility && c.nobility_rank == 9))
        return false;
    if (promotion != CommanderPromotion::nobility) {
        c.rank = promotion == CommanderPromotion::maximum ? 14 : c.rank + 1;
        c.rank_experience = 0;
    }
    if (promotion != CommanderPromotion::rank) {
        c.nobility_rank = promotion == CommanderPromotion::maximum ? 9 : c.nobility_rank + 1;
        c.nobility_experience = 0;
    }
    medals -= price;
    return true;
}
bool award_commander_rank(CommanderSnapshot &c, const CombatDefinitions &d, int amount) {
    if (c.rank == 14)
        return false;
    return award(c.rank, c.rank_experience, modified(c, d, amount, 2), ranks);
}
CommanderSnapshot regrouped_commander(const CommanderSnapshot &recipient, const CommanderSnapshot &donor,
                                      const CombatDefinitions &definitions) {
    // Reuse the existing rank/experience validation before indexing the tables.
    (void)commander_promotion_cost(recipient, CommanderPromotion::maximum);
    (void)commander_promotion_cost(donor, CommanderPromotion::maximum);
    auto result = recipient;
    const int rank_total = word(300u + static_cast<std::uint32_t>(donor.rank_experience) +
                                std::accumulate(ranks.begin(), ranks.begin() + donor.rank, 0u));
    const int noble_total =
        word(60u + static_cast<std::uint32_t>(donor.nobility_experience) +
             std::accumulate(nobilities.begin(), nobilities.begin() + donor.nobility_rank, 0u));
    const int rank_gain = word(static_cast<std::uint32_t>(rank_total) * (100u - 3u * donor.rank)) / 100;
    const int noble_gain = word(static_cast<std::uint32_t>(noble_total) * (100u - 4u * donor.nobility_rank)) / 100;
    award(result.rank, result.rank_experience, rank_gain, ranks);
    award(result.nobility_rank, result.nobility_experience, noble_gain, nobilities);
    for (int i = 0; i < 7; ++i)
        if (skill(donor, definitions, 33 + i))
            result.abilities[i] = std::min(5, result.abilities[i] + 1);
    return result;
}
bool award_commander_nobility(CommanderSnapshot &c, const CombatDefinitions &d, int amount) {
    if (c.nobility_rank == 9)
        return false;
    return award(c.nobility_rank, c.nobility_experience, modified(c, d, amount, 1), nobilities);
}
bool credit_commander_attack(CombatUnitSnapshot &unit, const CombatDefinitions &d, int damage, int mode) {
    if (!eligible(unit, mode))
        return false;
    if (!award_commander_rank(*unit.commander, d, word(static_cast<std::uint32_t>(damage) * 2u)))
        return false;
    const int maximum = d.armies.at(unit.definition_index).base_strength + commander_strength_bonus(unit);
    if (maximum <= 0 || unit.maximum_strength <= 0)
        throw std::invalid_argument("Invalid commander strength");
    if (maximum != unit.maximum_strength) {
        unit.strength = word(static_cast<std::uint32_t>(unit.strength) * static_cast<std::uint32_t>(maximum)) /
                        unit.maximum_strength;
        unit.maximum_strength = maximum;
    }
    unit.strength = std::min(unit.strength, maximum);
    return true;
}
void credit_commander_kill(CombatUnitSnapshot *unit, const CombatDefinitions &d, int value, int mode) {
    if (unit && eligible(*unit, mode))
        (void)award_commander_nobility(*unit->commander, d, value);
}
void credit_commander_capture(CombatUnitSnapshot &unit, const CombatDefinitions &d,
                              const ConstructionSnapshot &building, int mode) {
    credit_commander_kill(&unit, d, building.type == 4 ? 1 : building.level, mode);
}
} // namespace ew4::rules
