#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fortification_mechanics.hpp"
#include <algorithm>

namespace ew4::rules {

std::optional<SteadyAttack> preferred_ai_attack(const DamageExchangeInput& exchange) {
    auto profile = steady_attack_profile(exchange);
    if (profile && profile->steady_kill_chance > profile->ordinary_kill_chance + 0.000001) return profile;
    return {};
}

namespace {
// Scores use hit points as their base unit. Removing a unit also removes its
// future attacks; losing an objective unit can decide the battle immediately.
int casualty_cost(const CombatUnitSnapshot& unit, int damage) {
    if (damage < unit.strength) return damage;
    int cost = unit.strength + 36 + unit.maximum_strength / 5;
    if (unit.commander) cost += 55;
    if (unit.objective == 1) cost += 180;
    return cost;
}

constexpr int forecast_samples = 6;
BattleRandom forecast_draws(int index) {
    BattleRandom sample;
    sample.restore_state(UINT64_C(0x9e3779b97f4a7c15) * (index + 1));
    return sample;
}

} // namespace

// Count only a second unit of this country that can actually attack now.
// Pick its best single follow-up, without spending its order or assuming allies
// in another country's turn will cooperate.
int ready_support_damage(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         int country, int lead, int target) {
    int strongest = 0;
    for (int id : formation_tiles(position, country)) {
        const auto& ally = position.tiles[id].unit;
        if (id == lead || !ally || !commands_unit(position, country, id) ||
            !attack_range_allows(position, definitions, id, id, target)) continue;
        if (definitions.armies.at(ally->definition_index).type == 13) {
            const int side = rocket_splash_tile(position.grid, id, target);
            if (side >= 0 && position.tiles[side].unit &&
                !tile_hostile_to(position, country, position.tiles[side])) continue;
        }
        const auto exchange = resolve_damage_exchange(position, definitions, id, target);
        const auto steady = preferred_ai_attack(exchange);
        int total = 0;
        for (int i = 0; i < forecast_samples; ++i) {
            auto sample = forecast_draws(i);
            const auto hit = calculate_damage(exchange, sample, steady ? &*steady : nullptr);
            if (hit.damage_to_attacker < ally->strength) total += hit.damage_to_defender;
        }
        strongest = std::max(strongest, total / forecast_samples);
    }
    return strongest;
}

int exchange_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int from, int target, int own_group, int supporting_damage) {
    const auto& attacker = *position.tiles[from].unit;
    const auto& defender = *position.tiles[target].unit;
    const auto& army = definitions.armies.at(attacker.definition_index);
    const auto exchange = resolve_damage_exchange(position, definitions, from, target);
    const CombatUnitSnapshot* side_unit = nullptr;
    std::optional<DamageExchangeInput> splash;
    int splash_weight = 0;
    if (army.type == 13) {
        const int side = rocket_splash_tile(position.grid, from, target);
        if (side >= 0 && position.tiles[side].unit) {
            side_unit = &*position.tiles[side].unit;
            splash = resolve_damage_exchange(position, definitions, from, side);
            const auto& origin = position.tiles[from];
            const bool splash_hostile = (uses_theater_diplomacy(position) && origin.country)
                ? tile_hostile_to(position, *origin.force_country(), position.tiles[side])
                : hostile(own_group, group_of(position, position.tiles[side]));
            splash_weight = splash_hostile ? 1 : -2;
        }
    }

    // Compare every choice on the same six independent draws. Neither live
    // random stream is an input. The game rolls the real attack on submission.
    const auto steady = preferred_ai_attack(exchange);
    std::int64_t total = 0;
    std::int64_t sum_defender_damage = 0;
    for (int i = 0; i < forecast_samples; ++i) {
        auto sample = forecast_draws(i);
        if (splash) {
            const int side_damage = rocket_splash_damage(calculate_damage(*splash, sample).damage_to_defender);
            total += splash_weight * casualty_cost(*side_unit, side_damage);
        }
        const auto damage = calculate_damage(exchange, sample, steady ? &*steady : nullptr);
        sum_defender_damage += std::min(damage.damage_to_defender, defender.strength);
        total += casualty_cost(defender, damage.damage_to_defender);
        const int own_loss = casualty_cost(attacker, damage.damage_to_attacker);
        total -= own_loss;
        if (attacker.commander && damage.damage_to_attacker >= attacker.strength &&
            damage.damage_to_defender < defender.strength) total -= 90;
        if (std::int64_t{attacker.strength} * 3 <= attacker.maximum_strength) total -= own_loss / 3;
        const int taken = std::min(damage.damage_to_defender, defender.strength);
        if (defender.objective == 1) total += taken / 2;
        else if (defender.commander) total += taken / 5;
        const int remaining = defender.strength - taken;
        if (remaining > 0 && supporting_damage >= remaining && supporting_damage < defender.strength)
            total += 36 + defender.maximum_strength / 6;
        if (army.category == ArmyCategory::cavalry && damage.damage_to_defender >= defender.strength &&
            damage.damage_to_attacker < attacker.strength) total += 28;
    }
    int base_score = static_cast<int>(total / forecast_samples);
    if (position.dynamic_battlefield) {
        const auto& dst_tile = position.tiles[target];
        if ((army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy) &&
            dst_tile.installation && dst_tile.installation_durability >= 30) {
            base_score += is_connected_trench_line(position, target) ? 16 : 10;
        }
        if (defender.turns_isolated > 0) {
            base_score += std::min(12, 5 + 3 * defender.turns_isolated);
        }
        const bool strongpoint_or_isolated = dst_tile.installation.has_value() ||
                                             (dst_tile.construction && dst_tile.construction->durability < 65) ||
                                             defender.turns_isolated > 0;
        if (strongpoint_or_isolated && defender.morale_situation == 0 &&
            !is_connected_trench_line(position, target)) {
            const auto nbrs = position.grid.neighbors(target);
            const auto& origin = position.tiles[from];
            const auto src_country = origin.force_country();
            for (int d = 0; d < 6; ++d) {
                if (nbrs[static_cast<std::size_t>(d)] != from) continue;
                const int opp = nbrs[static_cast<std::size_t>((d + 3) % 6)];
                if (opp >= 0) {
                    const auto& ot = position.tiles[static_cast<std::size_t>(opp)];
                    if (ot.unit && ot.force_country()) {
                        const bool friendly_anvil = src_country
                            ? (*ot.force_country() == *src_country ||
                               countries_allied(position, *src_country, *ot.force_country()))
                            : (group_of(position, ot) == own_group);
                        if (friendly_anvil) base_score += 9;
                    }
                }
                break;
            }
        }
        if (dst_tile.construction &&
            (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
            const int dur_before = dst_tile.construction->durability;
            if (dur_before >= 30 && dur_before < 65) {
                auto copy = dst_tile;
                const int avg_hit = static_cast<int>(sum_defender_damage / forecast_samples);
                apply_city_bombardment(copy, army, avg_hit);
                const int dur_after = copy.construction->durability;
                if (dur_after < 30) base_score += 10;
            }
        }
    }
    return base_score;
}

// Two legal shots are evaluated in both orders. Under dynamic_battlefield, an opening shot
// (e.g. heavy artillery or sappers) can crack trench/city durability thresholds and increase
// follow-up damage, letting combined-arms sequences emerge naturally.
static int two_shot_value(const CombatSnapshot& board, const CombatDefinitions& definitions,
                          int opener_tile, int finisher_tile, int target_tile,
                          const DamageExchangeInput& first, const CombatUnitSnapshot& opener,
                          bool first_cavalry, ArmyCategory finisher_cat,
                          const DamageExchangeInput& second, const CombatUnitSnapshot& finisher,
                          bool second_cavalry, const CombatUnitSnapshot& defender) {
    const auto first_mode = preferred_ai_attack(first);
    int total = 0;
    for (int i = 0; i < forecast_samples; ++i) {
        auto first_draws = forecast_draws(i);
        const auto a = calculate_damage(first, first_draws, first_mode ? &*first_mode : nullptr);
        total -= casualty_cost(opener, a.damage_to_attacker);
        if (a.damage_to_defender >= defender.strength) {
            total += casualty_cost(defender, a.damage_to_defender) + 12;
            if (first_cavalry && a.damage_to_attacker < opener.strength) total += 28;
            continue;
        }
        auto followup = second;
        followup.defender.strength = defender.strength - a.damage_to_defender;
        if (board.dynamic_battlefield) {
            (void)finisher_tile;
            followup.attack.target_defense_reduction = target_defense_reduction_after_hit(
                board, definitions, opener_tile, target_tile, finisher_cat, a.damage_to_defender);
        }
        const auto second_mode = preferred_ai_attack(followup);
        const auto b = calculate_damage(followup, first_draws, second_mode ? &*second_mode : nullptr);
        total -= casualty_cost(finisher, b.damage_to_attacker);
        total += casualty_cost(defender, a.damage_to_defender + b.damage_to_defender);
        if (second_cavalry && b.damage_to_attacker < finisher.strength &&
            b.damage_to_defender >= followup.defender.strength) total += 28;
    }
    return total / forecast_samples;
}

std::optional<AiPlan> better_opening_shot(const CombatSnapshot& current, const CombatSnapshot& firing_board,
                                        const CombatDefinitions& definitions, int country, int lead,
                                        int landing, int target) {
    const auto& unit = *firing_board.tiles[landing].unit;
    const auto& army = definitions.armies.at(unit.definition_index);
    if (army.type == 13) return {}; // A rocket's second casualty is evaluated by the salvo planner.
    const auto& defender = *current.tiles[target].unit;
    const auto lead_shot = resolve_damage_exchange(firing_board, definitions, landing, target);
    const bool lead_cavalry = army.category == ArmyCategory::cavalry;
    int best_gain = 8;
    std::optional<AiPlan> result;
    for (int id : formation_tiles(current, country)) {
        const auto& support = current.tiles[id].unit;
        if (id == lead || !support || !commands_unit(current, country, id) ||
            !attack_range_allows(current, definitions, id, id, target)) continue;
        const auto& ally = definitions.armies.at(support->definition_index);
        if (ally.type == 13) continue;
        const auto support_shot = resolve_damage_exchange(current, definitions, id, target);
        const bool ally_cavalry = ally.category == ArmyCategory::cavalry;
        const int lead_first = two_shot_value(firing_board, definitions, landing, id, target,
                                              lead_shot, unit, lead_cavalry, ally.category,
                                              support_shot, *support, ally_cavalry, defender);
        int ally_first = two_shot_value(current, definitions, id, landing, target,
                                        support_shot, *support, ally_cavalry, army.category,
                                        lead_shot, unit, lead_cavalry, defender);
        const bool fortified_or_walled = current.tiles[target].installation.has_value() ||
                                         (current.tiles[target].construction &&
                                          current.tiles[target].construction->durability < 65);
        if (current.dynamic_battlefield && fortified_or_walled) {
            const bool ally_siege = ally.category == ArmyCategory::artillery || ally.type == 5;
            const bool lead_siege = army.category == ArmyCategory::artillery || army.type == 5;
            if (ally_siege && !lead_siege) {
                const auto forecast = compute_tactical_forecast(current, definitions, id, target);
                if (forecast.breaches_tier) ally_first += 14;
            }
            // Portfolio Greedy Search role deferral: hold cavalry finisher when support softens defender into kill range.
            if (lead_cavalry && !ally_cavalry) {
                ally_first += 10;
            }
        }
        if (ally_first - lead_first > best_gain) {
            best_gain = ally_first - lead_first;
            result = AiPlan{-1, id, target, -1, AiPlanKind::attack};
        }
    }
    return result;
}

} // namespace ew4::rules
