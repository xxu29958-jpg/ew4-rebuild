#include "rules/attack_action.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_progression.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/fire.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/morale.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace ew4::rules {
namespace {
int add_word(int left,int right) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}
bool local_country(const CombatCountrySnapshot& country,int mode) {
    return !country.ai_controlled && (mode != 3 || country.local_player);
}
bool faces_positive(const HexGrid& grid,int source,int target) {
    const int delta_x = grid.wrapped_column_delta(source, target);
    return delta_x > 0 || (delta_x == 0 && source / grid.width >= target / grid.width);
}
int kill_value(const CombatUnitSnapshot& unit,const CombatDefinitions& definitions) {
    return (definitions.armies.at(unit.definition_index).grade + 1) * (unit.commander ? 2 : 1);
}
void record_kill(CombatCountrySnapshot& country,int type) {
    if (type < 0) throw std::invalid_argument("Negative killed army type");
    if (type < static_cast<int>(country.kills_by_type.size())) {
        auto& count = country.kills_by_type.at(static_cast<std::size_t>(type));
        count = add_word(count,1);
    }
}
void award_refresh(const CombatCountrySnapshot& country,int mode,int amount,int country_id,int tile,
                   HeadquartersState& headquarters,AttackResult& result) {
    if (!local_country(country,mode) || country.last_command_instant) return;
    const int before = headquarters.refresh_progress;
    headquarters.refresh_progress = std::clamp(add_word(before,amount),0,450);
    if (headquarters.refresh_progress / 150 > before / 150) {
        result.awards.push_back({AttackAwardKind::refresh,country_id,tile});
    }
}
bool medal_roll(int damage,const CombatTileSnapshot& target,PlatformRandom& random) {
    int roll = random.draw(100); // Consumed even below the damage threshold.
    if (target.construction) {
        const auto& building = *target.construction;
        if (building.type == 0 || building.type == 3) roll += building.level * 2;
        else if (building.type == 1) roll += building.level * 3;
    }
    if (damage < 20) return false;
    if (damage < 25) return roll > 95;
    if (damage < 30) return roll > 91;
    if (damage < 35) return roll > 87;
    return roll > 82;
}

AttackResult settle(CombatSnapshot& position,const CombatDefinitions& definitions,const AttackCommand& command,
                    BattleRulesContext& battle,HeadquartersState& headquarters,BattleRandom& random,PlatformRandom& platform) {
    AttackResult result{AttackStatus::applied};
    const auto origin = [&]() -> CombatTileSnapshot& { return position.tiles.at(static_cast<std::size_t>(command.source)); };
    const auto target = [&]() -> CombatTileSnapshot& { return position.tiles.at(static_cast<std::size_t>(command.target)); };
    const int attacking_country = *origin().force_country();
    const int defending_country = *target().force_country();
    const auto attacker_country = [&]() -> CombatCountrySnapshot& { return position.countries.at(attacking_country); };
    const auto defender_country = [&]() -> CombatCountrySnapshot& { return position.countries.at(defending_country); };
    attacker_country().last_command_instant = command.instant;
    origin().unit->facing_positive = faces_positive(position.grid,command.source,command.target);
    target().unit->facing_positive = !origin().unit->facing_positive;
    const auto attacker = *origin().unit;
    const auto defender = *target().unit;
    const auto& attack_type = definitions.armies.at(attacker.definition_index);
    const auto& defend_type = definitions.armies.at(defender.definition_index);
    const int attacking_general = attacker.commander ? attacker.commander->definition_id : -1;
    const int defending_general = defender.commander ? defender.commander->definition_id : -1;
    if (attack_type.type == 13) {
        const int side = rocket_splash_tile(position.grid, command.source, command.target);
        if (side >= 0 && position.tiles.at(static_cast<std::size_t>(side)).unit) {
            result.side_tile = side;
            const auto side_exchange = calculate_combat(position,definitions,command.source,side,random);
            result.side_damage = rocket_splash_damage(side_exchange.damage_to_defender);
        }
    }
    const auto exchange = resolve_damage_exchange(position,definitions,command.source,command.target);
    std::optional<SteadyAttack> profile;
    if (command.steady) {
        profile = steady_attack_profile(exchange);
        if (!profile) return {AttackStatus::illegal_target};
    }
    result.main_damage = calculate_damage(exchange,random,profile ? &*profile : nullptr);
    if (position.city_industry) {
        if (origin().unit && origin().unit->battles_fought < 65535u) ++origin().unit->battles_fought;
        if (target().unit && target().unit->battles_fought < 65535u) ++target().unit->battles_fought;
    }
    const int dealt = result.main_damage.damage_to_defender;
    const int counter = result.main_damage.damage_to_attacker;
    const auto damage_tile = [&](int id,int damage,int country,int general) {
        const auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit;
        AttackDamageStep step{id, damage, {}};
        if (unit) {
            step.unit_identity = unit->identity;
            step.battles_fought = unit->battles_fought;
            step.cities_captured = unit->cities_captured;
        }
        auto removal = apply_tile_damage(position,definitions,{id,damage,country,general,command.active_country,command.instant},
                                         battle,random,platform,&headquarters);
        if (removal.status == TileDamageStatus::headquarters_lifecycle_required) return false;
        if (removal.status != TileDamageStatus::applied) throw std::invalid_argument("Attack settlement target disappeared");
        const bool died = removal.died;
        step.result = std::move(removal);
        result.damage_steps.push_back(std::move(step));
        if (died && !position.tiles.at(static_cast<std::size_t>(id)).unit) {
            (void)update_neighbor_morale(position,definitions,id);
        }
        return true;
    };
    const auto credit_experience = [&](int tile,int damage) {
        auto& unit = position.tiles.at(static_cast<std::size_t>(tile)).unit;
        if (!unit) throw std::invalid_argument("Surviving experience recipient disappeared");
        if (const auto upgrade = award_damage_experience(*unit,definitions,damage)) result.upgrades.push_back({tile,*upgrade});
    };
    if (exchange.counterattack_eligible) (void)apply_weapon_fire(origin(),definitions,defend_type.weapon,random);
    if (!damage_tile(command.source,counter,defending_country,defending_general)) {
        return {AttackStatus::headquarters_commander_required};
    }
    const bool attacker_died = result.damage_steps.back().result.died;
    if (attacker_died) {
        record_kill(defender_country(),attack_type.type);
        credit_commander_kill(target().unit ? &*target().unit : nullptr,definitions,kill_value(attacker,definitions),battle.game_mode);
        award_refresh(defender_country(),battle.game_mode,kill_value(attacker,definitions),defending_country,
                      command.target,headquarters,result);
    } else {
        credit_experience(command.source,add_word(dealt,result.side_damage));
        (void)credit_commander_attack(*origin().unit,definitions,add_word(dealt,result.side_damage),battle.game_mode);
    }
    (void)apply_weapon_fire(target(),definitions,attack_type.weapon,random);
    if (!damage_tile(command.target,dealt,attacking_country,attacking_general)) {
        return {AttackStatus::headquarters_commander_required};
    }
    const bool defender_died = result.damage_steps.back().result.died;
    if (position.dynamic_battlefield && dealt > 0) {
        auto& dst = target();
        if (dst.construction) {
            apply_city_bombardment(dst, attack_type, dealt);
        } else if (dst.installation) {
            apply_fortification_combat_wear(dst, &attacker, definitions, dealt);
        }
    }
    if (defender_died) {
        record_kill(attacker_country(),defend_type.type);
        refresh_country_attack_cache(position,definitions,attacking_country);
        credit_commander_kill(origin().unit ? &*origin().unit : nullptr,definitions,kill_value(defender,definitions),battle.game_mode);
        award_refresh(attacker_country(),battle.game_mode,kill_value(defender,definitions),attacking_country,
                      command.source,headquarters,result);
        if (position.city_industry && countries_hostile(position, attacking_country, defending_country)) {
            bool recorded = false;
            if (defender.commander || defend_type.grade >= 2 || defender.maximum_strength >= 140) {
                const int pts = defender.commander ? 16 : 10;
                const std::string suffix = defender.identity > 0
                    ? ("u" + std::to_string(defender.identity))
                    : ("t" + std::to_string(command.target) + ":r" + std::to_string(battle.round));
                if (record_war_merit(position, MeritEntry{
                        battle.round, attacking_country, attacking_general, attacker.identity,
                        MeritEventKind::major_victory, command.target, pts,
                        "kill:" + std::to_string(attacking_country) + ":" + suffix,
                        site_sector(position, command.target), defending_country, -1})) {
                    recorded = true;
                }
            }
            int nearest_city = -1;
            int best_dist = 3;
            for (const int city_tile : attacker_country().territory_order) {
                const auto& ct = position.tiles.at(static_cast<std::size_t>(city_tile));
                if (!ct.construction || ct.construction->type != 0) continue;
                if (ct.objective != 1 && ct.construction->capital_id < 0 && ct.construction->level < 2) continue;
                const int dist = position.grid.distance(command.target, city_tile);
                if (dist <= 2 && dist < best_dist) {
                    best_dist = dist;
                    nearest_city = city_tile;
                }
            }
            if (nearest_city >= 0 &&
                record_war_merit(position, MeritEntry{
                    battle.round, attacking_country, attacking_general, attacker.identity,
                    MeritEventKind::city_relieved, nearest_city, 15,
                    "relief:" + std::to_string(attacking_country) + ":" + std::to_string(nearest_city) + ":r" +
                        std::to_string(battle.round),
                    site_sector(position, nearest_city), defending_country, -1})) {
                recorded = true;
            }
            if (recorded) {
                evaluate_national_honors(position, attacking_country, battle.round);
            }
        }
    } else {
        credit_experience(command.target,counter);
    }
    if (!attacker_died) {
        if (!origin().unit) throw std::invalid_argument("Attack source removed by an intervening country defeat");
        if (!defender_died || attack_type.category != ArmyCategory::cavalry) {
            origin().unit->attack_blocked = true;
            origin().unit->movement = 0;
        }
    }
    if (!target().unit) {
        if (!position.dynamic_battlefield && random.draw(100) <= 34) target().installation.reset();
        if (!attacker_died && random.draw(100) <= 29) set_morale(*origin().unit,definitions,1);
    } else if (attack_type.category == ArmyCategory::cavalry
               && (defend_type.category == ArmyCategory::infantry || defend_type.category == ArmyCategory::artillery)
               && target().unit->morale != -3 && random.draw(100) <= 24) {
        add_morale(*target().unit,definitions,-1);
    }
    if (result.side_tile && result.side_damage > 0) {
        const int id = *result.side_tile;
        auto& side = position.tiles.at(static_cast<std::size_t>(id));
        if (!side.unit) throw std::invalid_argument("Side target removed by preceding settlement");
        const int side_type = definitions.armies.at(side.unit->definition_index).type;
        const int side_value = kill_value(*side.unit,definitions);
        if (!damage_tile(id,result.side_damage,attacking_country,attacking_general)) {
            return {AttackStatus::headquarters_commander_required};
        }
        if (position.dynamic_battlefield) {
            auto& post_side = position.tiles.at(static_cast<std::size_t>(id));
            if (post_side.construction) apply_city_bombardment(post_side, attack_type, result.side_damage);
            else if (post_side.installation) apply_fortification_combat_wear(post_side, &attacker, definitions, result.side_damage);
        }
        if (result.damage_steps.back().result.died) {
            record_kill(attacker_country(),side_type);
            credit_commander_kill(origin().unit ? &*origin().unit : nullptr,definitions,side_value,battle.game_mode);
            // Original uses the MAIN defender's value for this HQ counter.
            award_refresh(attacker_country(),battle.game_mode,kill_value(defender,definitions),attacking_country,
                          command.source,headquarters,result);
            if (!position.dynamic_battlefield && random.draw(100) <= 34) position.tiles.at(static_cast<std::size_t>(id)).installation.reset();
        }
    }
    if (battle.game_mode != 3) {
        if (!command.instant) {
            const auto medals = [&](const CombatCountrySnapshot& country,int id,int tile,int damage) {
                if (country.ai_controlled || !medal_roll(damage,target(),platform)) return;
                if (local_country(country,battle.game_mode)) {
                    headquarters.medals = std::max(0,add_word(headquarters.medals,1));
                    battle.collected_medals = add_word(battle.collected_medals,1);
                }
                result.awards.push_back({AttackAwardKind::medal,id,tile});
            };
            medals(attacker_country(),attacking_country,command.source,dealt);
            medals(defender_country(),defending_country,command.target,counter); // Same target building for both rolls.
        }
        if (!uses_theater_diplomacy(position) && !attacker_country().ai_controlled && defender_country().relationship_group == 4) {
            int notice = 2;
            if (defender_country().capture_warning_issued && random.draw(100) <= 49) {
                int group = attacker_country().relationship_group + (random.draw(100) <= 49 ? 1 : 2);
                if (group >= 4) group -= 3;
                defender_country().relationship_group = group;
                notice = 3;
            }
            defender_country().capture_warning_issued = true;
            result.diplomacy_notice = notice;
            result.diplomacy_quote = diplomacy_quote(position, defending_country, command.active_country, notice, platform);
        }
    }
    return result;
}
}

int rocket_splash_tile(const HexGrid& grid, int source, int target) {
    return grid.neighbors(target)[faces_positive(grid, source, target) ? 0 : 3];
}

int rocket_splash_damage(int damage) {
    if (damage <= 0) return 0;
    const auto scaled = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(damage) * 40u);
    return std::max(1, scaled / 100);
}

AttackResult execute_attack(CombatSnapshot& position,const CombatDefinitions& definitions,
                            const AttackCommand& command,BattleRulesContext& battle,
                            HeadquartersState& headquarters,BattleRandom& random,PlatformRandom& platform) {
    validate_territory_order(position);
    position.grid.require_tile(command.source);
    position.grid.require_tile(command.target);
    if (!position.countries.contains(command.active_country)) throw std::invalid_argument("Unknown attacking country");
    const auto& origin = position.tiles.at(static_cast<std::size_t>(command.source));
    const auto& target = position.tiles.at(static_cast<std::size_t>(command.target));
    if (!origin.active || !target.active) return {AttackStatus::inactive_tile};
    if (!origin.unit || !target.unit) return {AttackStatus::no_unit};
    if (!commands_unit(position, command.active_country, command.source)) return {AttackStatus::wrong_country};
    const auto targets = attack_targets(position,definitions,command.source);
    if (std::find(targets.begin(),targets.end(),command.target) == targets.end()) return {AttackStatus::illegal_target};
    std::vector<int> participants{command.source,command.target};
    if (definitions.armies.at(origin.unit->definition_index).type == 13) {
        const int id = rocket_splash_tile(position.grid, command.source, command.target);
        if (id >= 0) participants.push_back(id);
    }
    for (int id : participants) {
        const auto& unit = position.tiles.at(static_cast<std::size_t>(id)).unit;
        if (unit && unit->commander && unit->commander->headquarters_owned
            && (!owns_commander(headquarters,unit->commander->definition_id)
                || headquarters.reserve_commanders.contains(unit->commander->definition_id))) {
            return {AttackStatus::headquarters_commander_required};
        }
    }
    auto next = position;
    auto next_battle = battle;
    auto next_headquarters = headquarters;
    auto next_random = random;
    auto next_platform = platform;
    auto result = settle(next,definitions,command,next_battle,next_headquarters,next_random,next_platform);
    if (result.status != AttackStatus::applied) return result;
    validate_territory_order(next);
    position = std::move(next);
    battle = std::move(next_battle);
    headquarters = next_headquarters;
    random = next_random;
    platform = next_platform;
    return result;
}
}
