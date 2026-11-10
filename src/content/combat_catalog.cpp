#include "content/combat_catalog.hpp"

#include <algorithm>
#include <stdexcept>

namespace ew4::content {
namespace {

template<class T> T read(std::istream& stream) {
    T value;
    if (!(stream >> value)) throw std::invalid_argument("Truncated or malformed combat catalog");
    return value;
}

void expect(std::istream& stream, const char* value) {
    if (read<std::string>(stream) != value) {
        throw std::invalid_argument(std::string("Expected combat catalog section ") + value);
    }
}

int count(std::istream& stream) {
    const auto value = read<int>(stream);
    if (value < 0 || value > 100000) throw std::invalid_argument("Invalid combat catalog record count");
    return value;
}

int section(std::istream& stream, const char* value) {
    expect(stream, value);
    return count(stream);
}

void require(bool value, const char* message) {
    if (!value) throw std::invalid_argument(message);
}

rules::DefensePenalties read_penalties(std::istream& stream) {
    rules::DefensePenalties values;
    for (auto& value : values) value = read<int>(stream);
    return values;
}

} // namespace

const ArmyProfile* CombatCatalog::find_army(std::string_view country, std::int32_t type, std::int32_t grade) const {
    return rules::find_army(definitions, country, type, grade);
}

rules::CommanderSnapshot CombatCatalog::make_scenario_commander(std::int32_t id) const {
    const auto& profile = commander_profiles.at(id);
    const auto& skills = definitions.commanders.at(id).skills;
    const auto active = static_cast<std::int32_t>(std::count_if(skills.begin(), skills.end(), [](int skill) { return skill >= 0; }));
    // Original initializer counts nonnegative slots. Skill consumers then inspect
    // a prefix of that length; do not compact or reorder noncontiguous slots.
    return {id, profile.abilities, active, profile.items, profile.rank, profile.nobility_rank, false, profile.training};
}

CombatCatalog read_combat_catalog(std::istream& stream) {
    expect(stream, "EW4-COMBAT-CATALOG");
    require(read<int>(stream) == 7, "Combat catalog version 7 required (construction maximum levels)");
    CombatCatalog result;
    auto& definitions = result.definitions;
    for (int sets = section(stream, "ARMY_SETS"); sets > 0; --sets) {
        const auto name = read<std::string>(stream);
        CombatCatalog::ArmySet armies;
        for (int remaining = count(stream); remaining > 0; --remaining) {
            rules::ArmyDefinition army;
            army.type = read<int>(stream);
            const auto category = read<int>(stream);
            army.category = static_cast<rules::ArmyCategory>(category);
            army.grade = read<int>(stream);
            ArmyProfile profile;
            profile.definition_index = definitions.armies.size();
            army.base_strength = read<int>(stream);
            army.movement = read<int>(stream);
            army.minimum_attack = read<int>(stream);
            army.maximum_attack = read<int>(stream);
            army.weapon = read<int>(stream);
            army.minimum_range = read<int>(stream);
            army.maximum_range = read<int>(stream);
            army.consumption = read<int>(stream);
            require(army.type >= 0 && army.type < 22 && army.grade >= 0 && army.grade < 3,
                    "Invalid army type or grade in catalog");
            require(category >= 0 && category <= 4 && army.weapon >= 0 && army.weapon <= 5,
                    "Invalid army category or weapon in catalog");
            require(army.base_strength > 0 && army.movement >= 0 && army.consumption >= 0,
                    "Invalid army strength, movement or consumption in catalog");
            require(army.minimum_attack >= 0 && army.maximum_attack >= 0 && army.minimum_range >= 0
                    && army.maximum_range >= army.minimum_range, "Invalid army attack or range in catalog");
            require(armies.emplace(std::make_pair(army.type, army.grade), profile).second, "Duplicate army type/grade");
            definitions.armies.push_back(army);
        }
        require(!armies.empty(), "Empty army set");
        require(definitions.army_sets.emplace(name, std::move(armies)).second, "Duplicate army set name");
    }
    require(definitions.army_sets.contains("others"), "Missing original fallback army set");
    for (int remaining = section(stream, "ALIASES"); remaining > 0; --remaining) {
        const auto name = read<std::string>(stream);
        const auto target = read<std::string>(stream);
        require(!definitions.army_sets.contains(name), "Army alias shadows an explicit set");
        require(definitions.army_sets.contains(target), "Army alias references a missing explicit set");
        require(definitions.army_aliases.emplace(name, target).second, "Duplicate army alias");
    }
    for (int remaining = section(stream, "COMMANDERS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        CommanderProfile profile;
        profile.rank = read<int>(stream);
        profile.nobility_rank = read<int>(stream);
        profile.training = read<int>(stream);
        for (auto& value : profile.abilities) value = read<int>(stream);
        rules::CommanderDefinition commander;
        for (auto& value : commander.skills) value = read<int>(stream);
        for (auto& value : profile.items) value = read<int>(stream);
        require(id >= 0, "Negative commander ID");
        require(definitions.commanders.emplace(id, commander).second, "Duplicate commander ID");
        result.commander_profiles.emplace(id, profile);
    }
    for (int remaining = section(stream, "ITEMS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        rules::ItemDefinition item;
        item.function = read<int>(stream);
        item.value = read<int>(stream);
        item.target_category = read<int>(stream);
        require(id >= 0 && item.target_category >= -1 && item.target_category <= 4, "Invalid item ID or target");
        require(definitions.items.emplace(id, item).second, "Duplicate item ID");
    }
    for (int remaining = section(stream, "TERRAIN_TYPES"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        const auto movement = read<int>(stream);
        require(id >= 0 && id <= 6 && movement >= 0, "Invalid terrain type or movement cost");
        require(definitions.terrain_penalties.emplace(id, read_penalties(stream)).second, "Duplicate terrain type");
        result.definitions.terrain_movement.emplace(id, movement);
    }
    for (int remaining = section(stream, "TERRAIN_IDS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        const auto type = read<int>(stream);
        require(id >= 0 && definitions.terrain_penalties.contains(type), "Missing terrain type");
        require(definitions.terrain_type_by_id.emplace(id, type).second, "Duplicate terrain ID");
    }
    for (int remaining = section(stream, "TERRAIN_VARIANTS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        std::vector<std::int32_t> variants;
        for (int left = count(stream); left > 0; --left) variants.push_back(read<int>(stream));
        require(definitions.terrain_type_by_id.contains(id) && !variants.empty(), "Invalid terrain variants");
        require(result.terrain_variant_counts.emplace(id, std::move(variants)).second, "Duplicate terrain variants");
    }
    require(result.terrain_variant_counts.size() == definitions.terrain_type_by_id.size(), "Missing terrain variants");
    for (int remaining = section(stream, "CONSTRUCTIONS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        std::vector<std::int32_t> levels;
        for (int level = count(stream); level > 0; --level) levels.push_back(read<int>(stream));
        require(id >= 0 && id <= 4 && !levels.empty(), "Invalid construction type or empty levels");
        require(definitions.construction_avoid.emplace(id, std::move(levels)).second, "Duplicate construction type");
    }
    for (int remaining = section(stream, "CONSTRUCTION_SUPPLY"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        std::vector<std::int32_t> levels;
        for (int level = count(stream); level > 0; --level) levels.push_back(read<int>(stream));
        require(definitions.construction_avoid.contains(id)
                && levels.size() == definitions.construction_avoid.at(id).size(), "Supply levels differ from construction definition");
        require(definitions.construction_supply.emplace(id,std::move(levels)).second, "Duplicate construction supply type");
    }
    require(definitions.construction_supply.size() == definitions.construction_avoid.size(), "Missing construction supply");
    for (int remaining = section(stream, "CONSTRUCTION_INCOME"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        std::vector<rules::ResourceAmounts> levels;
        for (int left = count(stream); left > 0; --left) {
            const auto money = read<int>(stream);
            const auto industry = read<int>(stream);
            const auto food = read<int>(stream);
            levels.push_back({money,industry,food});
        }
        require(definitions.construction_avoid.contains(id)
                && levels.size() == definitions.construction_avoid.at(id).size(), "Income levels differ from construction definition");
        require(definitions.construction_income.emplace(id,std::move(levels)).second, "Duplicate construction income type");
    }
    require(definitions.construction_income.size() == definitions.construction_avoid.size(), "Missing construction income");
    for (int remaining = section(stream, "CAPITALS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        const auto tax = read<int>(stream);
        require(id >= 0 && definitions.capital_tax.emplace(id,tax).second, "Invalid or duplicate capital ID");
    }
    for (int remaining = section(stream, "INSTALLATIONS"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        require(id >= 0 && id <= 2, "Invalid installation ID");
        require(definitions.installation_penalties.emplace(id, read_penalties(stream)).second, "Duplicate installation ID");
    }
    for (int remaining = section(stream, "DIALOGUES"); remaining > 0; --remaining) {
        const auto id = read<int>(stream);
        const auto commander = read<int>(stream);
        const auto text = read<int>(stream);
        const auto left = read<int>(stream);
        require(id >= 0 && (left == 0 || left == 1), "Invalid dialogue ID or side");
        require(definitions.dialogues.emplace(id,rules::DialogueDefinition{commander,text,left != 0}).second,
                "Duplicate dialogue ID");
    }
    for (int remaining = section(stream,"CARDS"); remaining > 0; --remaining) {
        const int id=read<int>(stream),kind=read<int>(stream);
        rules::CardDefinition card{static_cast<rules::CardKind>(kind),read<int>(stream),read<int>(stream),
                                   read<int>(stream),read<int>(stream),read<int>(stream)};
        require(id>=0 && id<47 && kind>=0 && kind<4 && card.grade>=0 && card.grade<3
                && card.army_type>=-1 && card.army_type<22 && card.money>=0 && card.industry>=0 && card.build_rounds>=0,
                "Invalid card definition");
        require(kind>=2 || card.army_type>=0,"Recruitment card has no army type");
        require(definitions.cards.emplace(id,card).second,"Duplicate card ID");
    }
    for (int remaining = section(stream,"CONSTRUCTION_RECRUITS"); remaining > 0; --remaining) {
        const int type=read<int>(stream);
        std::vector<std::vector<rules::RecruitDefinition>> levels;
        for (int left=count(stream); left>0; --left) {
            std::vector<rules::RecruitDefinition> recruits;
            for (int entries=count(stream); entries>0; --entries) {
                const int army=read<int>(stream),grade=read<int>(stream);
                require(army>=0 && army<22 && grade>=0 && grade<3,"Invalid construction recruit");
                recruits.push_back({army,grade});
            }
            levels.push_back(std::move(recruits));
        }
        require(definitions.construction_avoid.contains(type)
                && levels.size()==definitions.construction_avoid.at(type).size(),"Recruit levels differ from construction definition");
        require(definitions.construction_recruits.emplace(type,std::move(levels)).second,"Duplicate construction recruits");
    }
    require(definitions.construction_recruits.size()==definitions.construction_avoid.size(),"Missing construction recruits");
    for (int remaining = section(stream, "CONSTRUCTION_MAXIMUM_LEVEL"); remaining > 0; --remaining) {
        const int type = read<int>(stream), maximum = read<int>(stream);
        const auto& levels = definitions.construction_recruits.at(type);
        require(maximum > 0 && static_cast<std::size_t>(maximum) <= levels.size(), "Invalid construction maximum level");
        require(definitions.construction_maximum_level.emplace(type, maximum).second, "Duplicate construction maximum level");
    }
    require(definitions.construction_maximum_level.size() == definitions.construction_recruits.size(), "Incomplete construction maximum levels");
    expect(stream, "END");
    std::string trailing;
    require(!(stream >> trailing), "Trailing combat catalog data");
    for (const auto& [id, profile] : result.commander_profiles) {
        (void)id;
        for (const auto item : profile.items) {
            require(item < 0 || definitions.items.contains(item), "Commander references a missing item");
        }
    }
    return result;
}

} // namespace ew4::content
