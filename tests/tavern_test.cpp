#include "content/combat_position.hpp"
#include "rules/ai_plan.hpp"
#include "rules/commander_assignment.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace ew4::rules;
void require(bool condition, const std::string &label) {
    if (!condition)
        throw std::runtime_error(label);
}
int number(std::istream &input) {
    int value;
    if (!(input >> value))
        throw std::runtime_error("Truncated tavern observations");
    return value;
}
void expect(std::istream &input, const char *word) {
    std::string value;
    input >> value;
    require(value == word, std::string("Expected ") + word + ", got " + value);
}
void equal(int actual, int expected, const char *label) {
    require(actual == expected,
            std::string(label) + ": " + std::to_string(actual) + " != " + std::to_string(expected));
}
TavernOffer offer(std::istream &input) {
    TavernOffer result;
    result.commander = number(input);
    result.money = number(input);
    result.industry = number(input);
    result.medals = number(input);
    result.available_round = number(input);
    return result;
}
CombatDefinitions definitions(int rank = 0) {
    CombatDefinitions result;
    for (int c = 0; c < 5; ++c)
        result.armies.push_back({c, static_cast<ArmyCategory>(c), 0, 1, 2, 0, 1, 1, 100, 4, 0});
    result.commanders[42] = {{6, -1, 18, -1}};
    result.commander_profiles[42] = {rank, 3, 4, {0, 1, 2, 0, 1, 2, 0}, {-1, -1}};
    return result;
}
CombatSnapshot position(int count) {
    CombatSnapshot result{{count, 1}, std::vector<CombatTileSnapshot>(count), {}};
    result.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
    for (int i = 0; i < count; ++i) {
        auto &tile = result.tiles[i];
        tile.active = true;
        tile.country = 0;
        tile.construction = ConstructionSnapshot{0, 1, -1, false, 3};
        tile.unit = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
        result.countries.at(0).territory_order.push_back(i);
    }
    return result;
}
void original(const char *path) {
    std::ifstream input(path);
    expect(input, "EW4-TAVERN");
    equal(number(input), 1, "version");
    int purchased = 0, free = 0, paid = 0, plans = 0;
    for (int sample = 0; sample < 720; ++sample) {
        try {
            expect(input, "ACTION");
            equal(number(input), sample, "sample");
            const int category = number(input), rank = number(input), hp = number(input), max = number(input),
                      move = number(input), blocked = number(input), existing = number(input),
                      present = number(input), building = number(input), facility = number(input),
                      ai = number(input), round = number(input), index = number(input), count = number(input),
                      money = number(input), industry = number(input), medals = number(input);
            auto defs = definitions(rank);
            auto p = position(1);
            auto &tile = p.tiles[0];
            CombatUnitSnapshot initial{static_cast<std::size_t>(category), hp, max, -1, 2, 0, {}};
            initial.movement = move;
            initial.attack_blocked = blocked != 0;
            initial.damage_experience = 23;
            if (existing)
                initial.commander = make_scenario_commander(defs, 42);
            tile.unit = present ? std::optional(initial) : std::nullopt;
            if (building)
                tile.construction->facility = facility;
            else
                tile.construction.reset();
            auto &country = p.countries.at(0);
            country.ai_controlled = ai != 0;
            country.resources = {money, industry, 77};
            BattleRulesContext battle;
            battle.round = round;
            battle.collected_medals = 51;
            battle.taverns.push_back({});
            auto &tavern = battle.taverns[0];
            tavern.tile = 0;
            tavern.count = count;
            for (auto &o : tavern.offers) {
                expect(input, "OFFER");
                o = offer(input);
            }
            expect(input, "READY");
            equal(ready_tavern_offers(tavern, round), number(input), "ready count");
            HeadquartersState hq{medals, 17};
            const bool eligible = can_purchase_tavern_commander(p, battle, hq, 0, index);
            const bool success = execute_tavern_purchase(p, defs, battle, hq, 0, index);
            equal(eligible, success, "inspection eligibility");
            if (success) {
                ++purchased;
                if (ai)
                    ++free;
                else
                    ++paid;
            }
            expect(input, "RESULT");
            const int expected_count = number(input);
            equal(tavern.count, expected_count, "remaining offers");
            equal(success, count != expected_count, "purchase result");
            const auto &actual = tile.unit ? *tile.unit : initial;
            equal(actual.strength, number(input), "strength");
            equal(actual.maximum_strength, number(input), "maximum");
            equal(actual.movement, number(input), "movement");
            equal(actual.commander ? actual.commander->definition_id : -1, number(input), "commander");
            equal(country.resources.money, number(input), "money");
            equal(country.resources.industry, number(input), "industry");
            equal(hq.medals, number(input), "profile medals");
            equal(hq.medals, number(input), "published medals");
            equal(actual.attack_blocked, number(input), "attack flag");
            equal(actual.morale, number(input), "morale");
            equal(actual.veteran_level, number(input), "veteran");
            equal(actual.damage_experience, number(input), "experience");
            equal(country.resources.food, 77, "food preserved");
            equal(battle.collected_medals, 51, "collected medals preserved");
            equal(hq.refresh_progress, 17, "HQ progress preserved");
            for (const auto &o : tavern.offers) {
                expect(input, "AFTER");
                require(o == offer(input), "Shifted or inactive offer bytes differ");
            }
        } catch (const std::exception &e) {
            throw std::runtime_error("Action " + std::to_string(sample) + ": " + e.what());
        }
    }
    for (int sample = 0; sample < 1200; ++sample) {
        expect(input, "PLAN");
        equal(number(input), sample, "plan sample");
        const int round = number(input), reverse = number(input);
        auto defs = definitions();
        auto p = position(3);
        BattleRulesContext battle;
        battle.round = round;
        for (int i = 0; i < 3; ++i) {
            expect(input, "TILE");
            const int category = number(input), terrain = number(input), hp = number(input),
                      building = number(input), present = number(input), commander = number(input),
                      active = number(input), facility = number(input), count = number(input);
            auto &tile = p.tiles[i];
            tile.terrain_id = terrain;
            tile.active = active != 0;
            if (building)
                tile.construction->facility = facility;
            else
                tile.construction.reset();
            tile.unit->definition_index = category;
            tile.unit->strength = hp;
            if (commander)
                tile.unit->commander = make_scenario_commander(defs, 42);
            if (!present)
                tile.unit.reset();
            TavernSnapshot tavern;
            tavern.tile = i;
            tavern.count = count;
            for (auto &o : tavern.offers)
                o.available_round = number(input);
            battle.taverns.push_back(tavern);
        }
        if (reverse)
            p.countries.at(0).territory_order = {2, 1, 0};
        const auto plan = plan_ai_commander(p, defs, battle, 0);
        expect(input, "SELECT");
        equal(plan.has_value(), number(input), "plan presence");
        equal(plan ? plan->card : -1, number(input), "card");
        equal(plan ? plan->source : -1, number(input), "source");
        equal(plan ? plan->intermediate : -1, number(input), "intermediate");
        equal(plan ? plan->destination : -1, number(input), "destination");
        equal(plan ? static_cast<int>(plan->kind) : 0x10000, number(input), "kind");
        if (plan)
            ++plans;
    }
    expect(input, "END");
    std::string extra;
    require(!(input >> extra), "Trailing tavern observations");
    require(paid > 0 && free > 0 && plans > 0, "Missing successful coverage");
    std::cout << "720 original command 9 cases (" << purchased << " purchases: " << free << " AI, " << paid
              << " player), 1200 commander plans (" << plans << " selected) matched\n";
}
void put(std::array<std::byte, 108> &bytes, int offset, int value) {
    for (int i = 0; i < 4; ++i)
        bytes[offset + i] = std::byte((static_cast<unsigned>(value) >> (8 * i)) & 255);
}
void embedded() {
    auto defs = definitions(2);
    auto p = position(1);
    BattleRulesContext battle;
    battle.round = 2;
    TavernSnapshot tavern;
    tavern.tile = 0;
    tavern.count = 2;
    tavern.offers[0] = {42, 10, 20, 30, 3};
    tavern.offers[1] = {42, 10, 20, 30, 1};
    battle.taverns.push_back(tavern);
    HeadquartersState hq{0, 0};
    const auto plan = plan_ai_commander(p, defs, battle, 0);
    require(plan && plan->kind == AiPlanKind::commander, "Ready later offer enables original plan");
    require(!execute_tavern_purchase(p, defs, battle, hq, 0, 0) && battle.taverns[0].count == 2,
            "AI's locked first offer must fail without skipping to the ready second");
    require(execute_tavern_purchase(p, defs, battle, hq, 0, 1),
            "Explicit ready offer must succeed for AI with no resources");
    require(p.tiles[0].unit->strength == 125 && hq.medals == 0 && battle.taverns[0].count == 1,
            "AI attachment result");
    require(!plan_ai_commander(p, defs, battle, 0), "Already commanded unit must not be selected again");
    p.tiles[0].unit->commander.reset();
    battle.round = 3;
    defs.commander_profiles.erase(42);
    bool rejected = false;
    try {
        execute_tavern_purchase(p, defs, battle, hq, 0, 0);
    } catch (const std::out_of_range &) {
        rejected = true;
    }
    require(rejected && battle.taverns[0].count == 1 && !p.tiles[0].unit->commander && hq.medals == 0,
            "Missing definition must not partially purchase");
    require(!execute_tavern_purchase(p, defs, battle, hq, 0, -1), "Negative offer rejected");
    reference::BattleData raw{};
    raw.unresolved_108.resize(3);
    for (int i = 0; i < 3; ++i) {
        auto &record = raw.unresolved_108[i];
        put(record, 100, 2);
        put(record, 104, i == 1 ? 9 : 4);
        for (int j = 0; j < 5; ++j) {
            put(record, j * 20, 42 + i + j);
            put(record, j * 20 + 4, 10 + i + j);
            put(record, j * 20 + 8, 20 + i + j);
            put(record, j * 20 + 12, 30 + i + j);
            put(record, j * 20 + 16, 40 + i + j);
        }
    }
    const auto loaded = content::initialize_battle_rules(raw, 1, 8);
    require(loaded.taverns.size() == 2 && loaded.taverns[0].tile == 4 && loaded.taverns[1].tile == 9,
            "Duplicate tavern must overwrite without reordering");
    require(loaded.taverns[0].count == 2 && loaded.taverns[0].offers[4] == TavernOffer{48, 16, 26, 36, 46},
            "Inactive offers lost or displaced on load");
    put(raw.unresolved_108[0], 100, 6);
    rejected = false;
    try {
        content::initialize_battle_rules(raw, 1, 1);
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected, "Invalid count accepted");
    PlatformRandom rng(71), unchanged = rng;
    require(!plan_ai_action(p, defs, battle, 99, {0, 0, 1, 1}, rng) && rng.next() == unchanged.next(),
            "Absent country must not consume RNG");
    std::cout << "Tavern load, failed-command preservation, free AI attachment and plan integration passed\n";
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 1)
            embedded();
        else if (argc == 2)
            original(argv[1]);
        else
            throw std::runtime_error("Expected optional original tavern matrix");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
