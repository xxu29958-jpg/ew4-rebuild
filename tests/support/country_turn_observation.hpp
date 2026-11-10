#pragma once
#include "rules/country_turn.hpp"
#include <bit>
#include <istream>
#include <stdexcept>

namespace ew4::test::country_turn_observation {
using namespace rules;
inline void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Truncated country turn observation");
    return value;
}
inline void expect(std::istream& input, const std::string& token) {
    require(read<std::string>(input) == token,"Expected " + token);
}
template<class T> void equal(T actual, T expected, const std::string& label) {
    require(actual == expected,label + ": got " + std::to_string(actual) + ", expected " + std::to_string(expected));
}
inline CombatDefinitions definitions() {
    CombatDefinitions result;
    const int types[]{0,6,13,15}, weapons[]{0,5,4,3};
    for (int i = 0; i < 4; ++i) {
        result.armies.push_back({types[i],static_cast<ArmyCategory>(i),0,2,16,weapons[i],1,2,100,6,10 + i * 5});
    }
    result.commanders = {{9000,{{23,-1,-1,-1}}},{9001,{{24,-1,-1,-1}}},
                         {9002,{{22,-1,-1,-1}}},{9003,{{3,-1,-1,-1}}}};
    result.items = {{901,{3,120,4}},{902,{3,210,4}},{903,{5,7,4}}};
    for (int type = 0; type < 5; ++type) {
        for (int level = 0; level < 6; ++level) {
            result.construction_income[type].push_back({(type + 1) * (level + 1) + 1,type + level,type == 4 ? 10 * (level + 1) : 0});
            result.construction_supply[type].push_back(level + 1);
        }
    }
    result.capital_tax = {{101,73}};
    return result;
}
struct ObservedState {
    CombatSnapshot position{{5,5},std::vector<CombatTileSnapshot>(25),{}};
    std::uint64_t random = 0;
};
inline ObservedState state(std::istream& input) {
    expect(input,"STATE");
    ObservedState result;
    result.random = read<std::uint64_t>(input);
    for (int id = 0; id < 2; ++id) {
        expect(input,"COUNTRY"); equal(read<int>(input),id,"Country order");
        CombatCountrySnapshot country{id,true,0};
        country.resources = {read<int>(input),read<int>(input),read<int>(input)};
        country.income_multiplier = std::bit_cast<float>(read<std::uint32_t>(input));
        country.income_technology = {read<int>(input),read<int>(input),read<int>(input)};
        country.morale_pressure = read<int>(input);
        country.turn_started = read<int>(input) != 0;
        country.turn_flag78 = read<int>(input) != 0;
        for (auto& cooldown : country.card_cooldowns) cooldown = read<int>(input);
        const int count = read<int>(input);
        require(count >= 0 && count <= 25,"Invalid territory count");
        for (int n = 0; n < count; ++n) country.territory_order.push_back(read<int>(input));
        result.position.countries.emplace(id,std::move(country));
    }
    for (int id = 0; id < 25; ++id) {
        expect(input,"TILE"); equal(read<int>(input),id,"Tile order");
        auto& tile = result.position.tiles.at(static_cast<std::size_t>(id));
        tile.active = read<int>(input) != 0; tile.terrain_id = read<int>(input);
        const int country = read<int>(input); if (country >= 0) tile.country = country;
        tile.objective = read<int>(input); tile.fire = read<int>(input);
        const int type = read<int>(input);
        if (type >= 0) tile.construction = ConstructionSnapshot{type,read<int>(input),read<int>(input),read<int>(input) != 0};
        if (read<int>(input)) {
            CombatUnitSnapshot unit{};
            unit.definition_index = read<std::size_t>(input);
            unit.strength = read<int>(input); unit.maximum_strength = read<int>(input); unit.movement = read<int>(input);
            unit.veteran_level = read<int>(input); unit.damage_experience = read<int>(input);
            unit.base_morale = read<int>(input); unit.morale_duration = read<int>(input); unit.morale = read<int>(input);
            unit.morale_situation = read<int>(input); unit.fire = read<int>(input); unit.fort_cooldown = read<int>(input);
            unit.behavior = read<int>(input); unit.pending_behavior = read<int>(input); unit.behavior_round = read<int>(input);
            unit.transported = read<int>(input) != 0; unit.attack_blocked = read<int>(input) != 0;
            unit.recovery_requested = read<int>(input) != 0; unit.attack_available_cached = read<int>(input) != 0;
            const int general = read<int>(input);
            if (general >= 0) {
                CommanderSnapshot commander{}; commander.definition_id = general;
                commander.rank = read<int>(input); commander.nobility_rank = read<int>(input);
                commander.abilities[6] = read<int>(input); commander.active_skill_count = read<int>(input);
                commander.items = {read<int>(input),read<int>(input)}; unit.commander = commander;
            }
            tile.unit = unit;
        }
    }
    validate_territory_order(result.position);
    return result;
}
inline std::vector<std::int64_t> unit_fields(const CombatUnitSnapshot& u) {
    std::vector<std::int64_t> values{static_cast<std::int64_t>(u.definition_index),u.strength,u.maximum_strength,u.movement,
        u.veteran_level,u.damage_experience,u.base_morale,u.morale_duration,u.morale,u.morale_situation,u.fire,u.fort_cooldown,
        u.behavior,u.pending_behavior,u.behavior_round,u.transported,u.attack_blocked,u.recovery_requested,u.attack_available_cached,
        u.commander ? u.commander->definition_id : -1};
    if (u.commander) {
        const auto& c = *u.commander;
        values.insert(values.end(),{c.rank,c.nobility_rank,c.abilities[6],c.active_skill_count,c.items[0],c.items[1]});
    }
    return values;
}
inline void compare(const CombatSnapshot& position, std::uint64_t random, const ObservedState& expected) {
    equal(random,expected.random,"Random state");
    for (const auto& [id,country] : expected.position.countries) {
        const auto& actual = position.countries.at(id);
        require(actual.resources == country.resources,"Country " + std::to_string(id) + " resource balance");
        equal(actual.morale_pressure,country.morale_pressure,"Food shortage");
        equal(actual.turn_started,country.turn_started,"Started flag");equal(actual.turn_flag78,country.turn_flag78,"Flag78");
        equal(std::bit_cast<std::uint32_t>(actual.income_multiplier),std::bit_cast<std::uint32_t>(country.income_multiplier),"Country multiplier");
        require(actual.income_technology == country.income_technology,"Technology changed");
        require(actual.card_cooldowns == country.card_cooldowns,"Card cooldowns differ");
        require(actual.territory_order == country.territory_order,"Territory visitation order differs");
    }
    for (std::size_t id = 0; id < position.tiles.size(); ++id) {
        const auto& actual = position.tiles[id]; const auto& wanted = expected.position.tiles[id];
        const auto label = "Tile " + std::to_string(id);
        equal(actual.active,wanted.active,label + " active");equal(actual.terrain_id,wanted.terrain_id,label + " terrain");
        require(actual.country == wanted.country,label + " owner");equal(actual.objective,wanted.objective,label + " objective");
        equal(actual.fire,wanted.fire,label + " fire");equal(actual.construction.has_value(),wanted.construction.has_value(),label + " building");
        if (actual.construction) {
            equal(actual.construction->type,wanted.construction->type,label + " building type");
            equal(actual.construction->level,wanted.construction->level,label + " building level");
            equal(actual.construction->capital_id,wanted.construction->capital_id,label + " capital");
            equal(actual.construction->used,wanted.construction->used,label + " building used");
        }
        equal(actual.unit.has_value(),wanted.unit.has_value(),label + " occupied");
        if (actual.unit) {
            const auto a = unit_fields(*actual.unit), e = unit_fields(*wanted.unit);
            equal(a.size(),e.size(),label + " unit fields");
            for (std::size_t field = 0; field < a.size(); ++field) equal(a[field],e[field],label + " unit field " + std::to_string(field));
        }
    }
}
}
