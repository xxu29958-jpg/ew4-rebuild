#include "rules/ai_combat_forecast.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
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

// Count ready units of this country already in firing range of `target` this turn.
// Under dynamic_battlefield, an already-positioned second standoff battery (distance > 1) can add
// partial crossfire without speculating on unmoved out-of-range melee units.
int ready_support_damage(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         int country, int lead, int target,
                         std::span<const std::uint8_t> visible) {
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(country)) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    int strongest = 0;
    int second_ranged = 0;
    for (int id : formation_tiles(position, country)) {
        const auto& ally = position.tiles[id].unit;
        if (id == lead || !ally || !commands_unit(position, country, id) ||
            !attack_range_allows(position, definitions, id, id, target)) continue;
        if (definitions.armies.at(ally->definition_index).type == 13) {
            const int side = rocket_splash_tile(position.grid, id, target);
            if (side >= 0 && is_tile_directly_visible(position, vis, side) &&
                position.tiles[side].unit &&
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
        const int avg = total / forecast_samples;
        const bool standoff = position.grid.distance(id, target) > 1;
        if (avg > strongest) {
            if (standoff || strongest > 0) {
                second_ranged = std::max(second_ranged, standoff ? strongest : 0);
            }
            strongest = avg;
        } else if (standoff && avg > second_ranged) {
            second_ranged = avg;
        }
    }
    return position.dynamic_battlefield ? (strongest + second_ranged / 3) : strongest;
}

int exchange_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int from, int target, int own_group, int supporting_damage,
                   std::span<const std::uint8_t> visible,
                   const TileRelocation* reloc) {
    const auto src_fc = relocated_force_country_at(position, from, reloc);
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty()) {
        if (src_fc && position.countries.contains(*src_fc)) {
            local_vis = compute_theater_visibility(position, definitions, *src_fc);
            vis = local_vis;
        }
    }
    const auto& attacker = *relocated_unit_at(position, from, reloc);
    const auto& defender = *relocated_unit_at(position, target, reloc);
    const auto& army = definitions.armies.at(attacker.definition_index);
    const auto exchange = resolve_damage_exchange(position, definitions, from, target, reloc);
    const CombatUnitSnapshot* side_unit = nullptr;
    std::optional<DamageExchangeInput> splash;
    int splash_weight = 0;
    if (army.type == 13) {
        const int side = rocket_splash_tile(position.grid, from, target);
        const auto* su = (side >= 0 && is_tile_directly_visible(position, vis, side))
                             ? relocated_unit_at(position, side, reloc)
                             : nullptr;
        if (su) {
            side_unit = su;
            splash = resolve_damage_exchange(position, definitions, from, side, reloc);
            const auto side_fc = relocated_force_country_at(position, side, reloc);
            const bool splash_hostile = (uses_theater_diplomacy(position) && src_fc && side_fc)
                ? countries_hostile(position, *src_fc, *side_fc)
                : (side_fc ? hostile(own_group, position.countries.at(*side_fc).relationship_group) : false);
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
        DoctrineWeightProfile wp{};
        if (position.city_industry && src_fc && position.countries.contains(*src_fc)) {
            wp = resolve_doctrine_profile(definitions, position.countries.at(*src_fc), *src_fc);
        }
        const auto& dst_tile = position.tiles[target];
        if ((army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy) &&
            dst_tile.installation && dst_tile.installation_durability >= 30) {
            const int raw = is_connected_trench_line(position, target) ? 16 : 10;
            base_score += (raw * wp.siege_concentration) / 100;
        }
        if (defender.turns_isolated > 0) {
            const int raw = std::min(12, 5 + 3 * defender.turns_isolated);
            base_score += (raw * wp.flank_maneuver) / 100;
        }
        // Napoleonic double-envelopment: opposite-hex pincer triggers morale drop & chaos across open field and cities.
        if (defender.morale_situation == 0 && !is_connected_trench_line(position, target)) {
            const auto nbrs = position.grid.neighbors(target);
            for (int d = 0; d < 6; ++d) {
                if (nbrs[static_cast<std::size_t>(d)] != from) continue;
                const int opp = nbrs[static_cast<std::size_t>((d + 3) % 6)];
                if (opp >= 0) {
                    const auto* ou = relocated_unit_at(position, opp, reloc);
                    const auto ofc = ou ? relocated_force_country_at(position, opp, reloc) : std::nullopt;
                    if (ou && ofc) {
                        const bool friendly_anvil = src_fc
                            ? (*ofc == *src_fc || countries_allied(position, *src_fc, *ofc))
                            : (position.countries.at(*ofc).relationship_group == own_group);
                        if (friendly_anvil) base_score += (5 * wp.flank_maneuver) / 100;
                    }
                }
                break;
            }
        }
        if (dst_tile.construction &&
            (army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy)) {
            const int dur_before = dst_tile.construction->durability;
            if (dur_before >= 30) {
                auto copy = dst_tile;
                const int avg_hit = static_cast<int>(sum_defender_damage / forecast_samples);
                apply_city_bombardment(copy, army, avg_hit);
                const int dur_after = copy.construction->durability;
                if ((dur_before >= 70 && dur_after < 70) || (dur_before >= 30 && dur_after < 30)) {
                    base_score += (12 * wp.siege_concentration) / 100;
                }
            }
        }
        // Weapon-Target Assignment (WTA) overkill prevention: avoid wasting long-range artillery salvos on
        // dying stragglers in open terrain when an unexhausted friendly melee unit is adjacent to finish.
        if (army.category == ArmyCategory::artillery && army.maximum_range >= 2 &&
            defender.strength <= 18 && !dst_tile.construction && defender.objective == 0) {
            if (src_fc) {
                for (int n : position.grid.neighbors(target)) {
                    if (n < 0 || n == from) continue;
                    const auto* nu = relocated_unit_at(position, n, reloc);
                    const auto nfc = nu ? relocated_force_country_at(position, n, reloc) : std::nullopt;
                    if (!nu || nfc != src_fc || !commands_unit(position, *src_fc, n)) continue;
                    const auto ncat = definitions.armies.at(nu->definition_index).category;
                    if ((ncat == ArmyCategory::infantry || ncat == ArmyCategory::cavalry) &&
                        !nu->attack_blocked && nu->fort_cooldown <= 0 && nu->morale != -3) {
                        base_score -= 12;
                        break;
                    }
                }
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
                          bool second_cavalry, const CombatUnitSnapshot& defender,
                          const TileRelocation* opener_reloc) {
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
                board, definitions, opener_tile, target_tile, finisher_cat, a.damage_to_defender, opener_reloc);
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

std::optional<AiPlan> better_opening_shot(const CombatSnapshot& current,
                                        const CombatDefinitions& definitions, int country, int lead,
                                        int landing, int target,
                                        std::span<const std::uint8_t> visible,
                                        const TileRelocation* lead_reloc) {
    if (definitions.ai_ablation.breach_disabled(country)) return {};
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (current.city_industry && vis.empty() && current.countries.contains(country)) {
        local_vis = compute_theater_visibility(current, definitions, country);
        vis = local_vis;
    }
    const auto& unit = *relocated_unit_at(current, landing, lead_reloc);
    const auto& army = definitions.armies.at(unit.definition_index);
    if (army.type == 13) return {}; // A rocket's second casualty is evaluated by the salvo planner.
    const auto& defender = *current.tiles[target].unit;
    const auto lead_shot = resolve_damage_exchange(current, definitions, landing, target, lead_reloc);
    const bool lead_cavalry = army.category == ArmyCategory::cavalry;
    DoctrineWeightProfile wp{};
    if (current.city_industry && current.countries.contains(country)) {
        wp = resolve_doctrine_profile(definitions, current.countries.at(country), country);
    }
    int best_gain = 8;
    std::optional<AiPlan> result;
    for (int id : formation_tiles(current, country)) {
        const auto& support = current.tiles[id].unit;
        if (id == lead || !support || !commands_unit(current, country, id) ||
            support->attack_blocked || support->fort_cooldown > 0 || support->morale == -3) continue;
        const auto& ally = definitions.armies.at(support->definition_index);
        if (ally.type == 13) continue;

        int fire_from = -1;
        bool support_moves = false;
        if (attack_range_allows(current, definitions, id, id, target)) {
            fire_from = id;
        } else if (current.dynamic_battlefield && lead == landing && support->movement > 0 && ally.maximum_range >= 2 &&
                   (ally.category == ArmyCategory::artillery || ally.category == ArmyCategory::navy) &&
                   army.category != ArmyCategory::artillery && army.category != ArmyCategory::navy &&
                   ((current.tiles[target].construction && current.tiles[target].construction->durability >= 70) ||
                    (current.tiles[target].installation && current.tiles[target].installation_durability >= 70)) &&
                   static_cast<std::int64_t>(current.grid.distance(id, target)) <=
                       static_cast<std::int64_t>(ally.maximum_range) + 3) {
            // Mobile Standoff Breach Sequencing (Justesen et al. IEEE CIG 2014; Churchill & Buro AIIDE 2012 [P04]):
            // Zero-copy TileRelocation eliminates multi-MB CombatSnapshot clones inside the candidate loop.
            const auto reach = query_movement(current, definitions, id,
                {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
            int best_standoff_score = -100000;
            for (int dst : reach.destinations) {
                if (dst == id || dst == landing || current.tiles[dst].unit || current.tiles[dst].fire > 0) continue;
                const int d = current.grid.distance(dst, target);
                if (d < std::max(2, ally.minimum_range) || !attack_range_allows(current, definitions, id, dst, target)) {
                    continue;
                }
                const TileRelocation check_reloc{id, dst, country, can_claim_territory(current, country, current.tiles[dst])};
                if (!compute_tactical_forecast(current, definitions, dst, target, vis, &check_reloc).breaches_tier) continue;
                const int screen_sc = artillery_screen_value(current, definitions, country, dst, ally.category, vis, &check_reloc) - d * 2;
                if (screen_sc > best_standoff_score) {
                    best_standoff_score = screen_sc;
                    fire_from = dst;
                    support_moves = true;
                }
            }
        }
        if (fire_from < 0) continue;

        const TileRelocation sup_reloc{
            id, fire_from, country,
            support_moves && can_claim_territory(current, country, current.tiles[fire_from])};
        const TileRelocation* sup_ptr = support_moves ? &sup_reloc : nullptr;

        const auto support_shot = resolve_damage_exchange(current, definitions, fire_from, target, sup_ptr);
        const bool ally_cavalry = ally.category == ArmyCategory::cavalry;
        const int lead_first = two_shot_value(current, definitions, landing, fire_from, target,
                                              lead_shot, unit, lead_cavalry, ally.category,
                                              support_shot, *support, ally_cavalry, defender, lead_reloc);
        int ally_first = two_shot_value(current, definitions, fire_from, landing, target,
                                        support_shot, *support, ally_cavalry, army.category,
                                        lead_shot, unit, lead_cavalry, defender, sup_ptr);
        if (current.dynamic_battlefield) {
            const bool fortified_or_walled =
                current.tiles[target].installation.has_value() || current.tiles[target].construction.has_value();
            const auto ally_forecast = compute_tactical_forecast(current, definitions, fire_from, target, vis, sup_ptr);
            const auto lead_forecast = compute_tactical_forecast(current, definitions, landing, target, vis, lead_reloc);
            if (fortified_or_walled) {
                const bool ally_siege =
                    ally.category == ArmyCategory::artillery || ally.category == ArmyCategory::navy || ally.type == 5;
                const bool lead_siege =
                    army.category == ArmyCategory::artillery || army.category == ArmyCategory::navy || army.type == 5;
                if (ally_siege && !lead_siege && ally_forecast.breaches_tier) {
                    ally_first += (16 * wp.siege_concentration) / 100;
                }
            }
            // Multi-action siege occupation ordering (Justesen et al. / Churchill & Buro PGS):
            // Let ranged support clear or soften a settlement/objective defender BEFORE mobile melee commits,
            // preserving `lead`'s movement so it can march straight into the vacated city on the next AI tick.
            const bool capturable_site =
                current.tiles[target].construction.has_value() || current.tiles[target].objective == 1;
            const bool ally_ranged_standoff = current.grid.distance(fire_from, target) > 1;
            const bool lead_mobile_melee =
                (army.category == ArmyCategory::infantry || army.category == ArmyCategory::cavalry) &&
                current.tiles[lead].unit && current.tiles[lead].unit->movement > 0 &&
                current.tiles[target].terrain_id != 1;
            if (capturable_site && ally_ranged_standoff && lead_mobile_melee) {
                if (ally_forecast.avg_dealt >= defender.strength) {
                    ally_first += (32 * wp.siege_concentration) / 100;
                } else if (ally_forecast.avg_dealt + lead_forecast.avg_dealt >= defender.strength) {
                    ally_first += (18 * wp.siege_concentration) / 100;
                }
            }
            // Portfolio Greedy Search role deferral: hold cavalry finisher across ALL dynamic_battlefield
            // engagements when non-cavalry support softens defender into cavalry blitz kill range.
            if (lead_cavalry && !ally_cavalry && ally_forecast.avg_dealt < defender.strength &&
                ally_forecast.avg_dealt + lead_forecast.avg_dealt >= (defender.strength * 4) / 5) {
                ally_first += (12 * wp.flank_maneuver) / 100;
            }
        }
        if (ally_first - lead_first > best_gain) {
            best_gain = ally_first - lead_first;
            result = support_moves
                         ? AiPlan{-1, id, fire_from, target, AiPlanKind::move_attack}
                         : AiPlan{-1, id, target, -1, AiPlanKind::attack};
        }
    }
    return result;
}

} // namespace ew4::rules
