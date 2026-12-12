#include "content/combat_catalog.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace ew4::rules;
int read(std::istream &stream) {
    int v;
    if (!(stream >> v))
        throw std::runtime_error("Truncated production fixture");
    return v;
}
void require(bool v, const std::string &m) {
    if (!v)
        throw std::runtime_error(m);
}
void expect(std::istream &s, const char *token) {
    std::string v;
    s >> v;
    require(v == token, std::string("Expected ") + token + ", got " + v);
}
void equal(int actual, int expected, const std::string &label) {
    require(actual == expected,
            label + ": actual " + std::to_string(actual) + ", expected " + std::to_string(expected));
}

void original(const char *catalog_path, const char *matrix_path) {
    std::ifstream content(catalog_path), input(matrix_path);
    const auto catalog = ew4::content::read_combat_catalog(content);
    require(catalog.definitions.cards.size() == 47, "Frozen card definition count");
    expect(input, "EW4-PRODUCTION-PLAN");
    equal(read(input), 1, "Version");
    expect(input, "CASES");
    const int count = read(input);
    require(count > 0 && count <= 10000, "Invalid production case count");
    int plans = 0, top_plans = 0;
    std::map<int, int> success;
    for (int sample = 0; sample < count; ++sample) {
        try {
            expect(input, "CASE");
            equal(read(input), sample, "Case");
            const ResourceAmounts balance{read(input), read(input), read(input)};
            const int seed = read(input), group = read(input), left = read(input), top = read(input),
                      fort_built = read(input);
            auto definitions = catalog.definitions;
            CombatSnapshot position{{7, 7}, std::vector<CombatTileSnapshot>(49), {}};
            position.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
            position.countries.emplace(1, CombatCountrySnapshot{group, false, 0});
            for (auto &[id, country] : position.countries) {
                country.resources = balance;
                country.turn_flag78 = fort_built != 0;
            }
            for (auto &[type, levels] : definitions.construction_income)
                for (std::size_t level = 0; level < levels.size(); ++level)
                    levels[level] = {0, 0, (type + 1) * (static_cast<int>(level) + 1) * 3};
            expect(input, "COOLDOWNS");
            for (auto &cooldown : position.countries.at(0).card_cooldowns)
                cooldown = read(input);
            expect(input, "TECHNOLOGY");
            for (auto &technology : position.countries.at(0).army_technology)
                technology = read(input);
            for (int id = 0; id < 49; ++id) {
                expect(input, "TILE");
                equal(read(input), id, "Tile ID");
                auto &tile = position.tiles[id];
                tile.active = read(input) != 0;
                tile.terrain_id = read(input);
                tile.country = read(input);
                tile.movement_cost = 2;
                const int building = read(input), level = read(input), installation = read(input),
                          occupied = read(input);
                if (building >= 0)
                    tile.construction = ConstructionSnapshot{building, level};
                if (installation >= 0)
                    tile.installation = installation;
                const int type = read(input), category = read(input), grade = read(input), movement = read(input),
                          morale = read(input), veteran = read(input);
                const int blocked = read(input), cooldown = read(input), transport = read(input),
                          skill = read(input), consumption = read(input), behavior = read(input);
                const int strength = read(input), fire = read(input), used = read(input);
                tile.fire = fire;
                if (tile.construction)
                    tile.construction->used = used != 0;
                const auto definition_index = definitions.armies.size();
                definitions.armies.push_back(
                    {type, static_cast<ArmyCategory>(category), grade, 0, 0, 0, 1, 1, 100, 6, consumption});
                if (occupied) {
                    tile.unit = CombatUnitSnapshot{definition_index, strength, 300, morale, veteran, cooldown, {}};
                    auto &unit = *tile.unit;
                    unit.movement = movement;
                    unit.attack_blocked = blocked != 0;
                    unit.transported = transport != 0;
                    unit.behavior = behavior;
                    if (skill >= 0) {
                        require(
                            definitions.commanders.emplace(1000000 + id, CommanderDefinition{{skill, -1, -1, -1}})
                                .second,
                            "Fixture commander ID collision");
                        unit.commander = CommanderSnapshot{1000000 + id, {}, 1, {-1, -1}};
                    }
                }
            }
            for (int country = 0; country < 2; ++country) {
                expect(input, "ORDER");
                equal(read(input), country, "Country order");
                for (int id = read(input); id != -1; id = read(input))
                    position.countries.at(country).territory_order.push_back(id);
            }
            const auto availability = ai_production_availability(position, definitions, 0);
            expect(input, "AVAILABILITY");
            for (int i = 0; i < 6; ++i)
                equal(availability.category_flags[i], read(input), "Category flag");
            for (int i = 0; i < 22; ++i)
                equal(availability.recruitment[i], read(input), "Recruitment slot " + std::to_string(i));
            for (int i = 0; i < 3; ++i)
                equal(availability.installations[i], read(input), "Installation slot");
            equal(availability.transport, read(input), "Transport availability");
            PlatformRandom before(seed);
            expect(input, "RANDOM");
            equal(before.next(), read(input), "Availability consumes no random");
            expect(input, "ECONOMY");
            equal(country_income(position, definitions, 0).food, read(input), "Food income");
            equal(country_food_consumption(position, definitions, 0), read(input), "Food consumption");
            for (int branch = 0; branch < 6; ++branch)
                for (int trial = 0; trial < 12; ++trial) {
                    expect(input, "PLAN");
                    const int category = read(input), trial_seed = read(input), exists = read(input);
                    const int card = read(input), source = read(input), intermediate = read(input),
                              destination = read(input), kind = read(input), next = read(input);
                    PlatformRandom random(trial_seed);
                    const auto plan =
                        plan_ai_production_category(position, definitions, 0, {left, top, 7, 7}, availability,
                                                    static_cast<AiProductionCategory>(category), random);
                    const std::string label =
                        "Branch " + std::to_string(category) + " trial " + std::to_string(trial);
                    equal(plan.has_value(), exists, label + " presence");
                    if (plan) {
                        equal(plan->card, card, label + " card");
                        equal(plan->source, source, label + " source");
                        equal(plan->intermediate, intermediate, label + " intermediate");
                        equal(plan->destination, destination, label + " destination");
                        equal(static_cast<int>(plan->kind), kind, label + " kind");
                        ++plans;
                        ++success[category];
                    }
                    equal(random.next(), next, label + " random continuation");
                }

            for (auto &tile : position.tiles)
                if (tile.unit) {
                    tile.unit->movement = 0;
                    tile.unit->attack_blocked = true;
                }
            for (int trial = 0; trial < 12; ++trial) {
                expect(input, "TOP");
                const int trial_seed = read(input), exists = read(input);
                const int card = read(input), source = read(input), intermediate = read(input),
                          destination = read(input), kind = read(input), next = read(input);
                PlatformRandom random(trial_seed);
                const auto plan = plan_ai_action(position, definitions, BattleRulesContext{}, 0, {left, top, 7, 7}, random);
                const std::string label = "Weighted production trial " + std::to_string(trial);
                equal(plan.has_value(), exists, label + " presence");
                if (plan) {
                    equal(plan->card, card, label + " card");
                    equal(plan->source, source, label + " source");
                    equal(plan->intermediate, intermediate, label + " intermediate");
                    equal(plan->destination, destination, label + " destination");
                    equal(static_cast<int>(plan->kind), kind, label + " kind");
                    ++top_plans;
                }
                equal(random.next(), next, label + " random continuation");
            }

        } catch (const std::exception &error) {
            throw std::runtime_error("Production case " + std::to_string(sample) + ": " + error.what());
        }
    }
    expect(input, "END");
    std::string extra;
    require(!(input >> extra), "Trailing production observations");
    require(success.size() == 6, "Every production branch must produce successful plans");
    std::cout << count << " positions, " << count * 72 << " original plans and random continuations; " << plans
              << " successful plans matched\n";
    std::cout << count * 12 << " original weighted selections; " << top_plans << " successful plans matched\n";
    for (const auto &[category, total] : success)
        std::cout << "Branch " << category << ": " << total << " successful plans\n";
}

void guest_transport() {
    CombatDefinitions defs;
    defs.cards.emplace(46, CardDefinition{CardKind::special, -1, 0, 40, 5, 0});
    defs.armies.push_back({0, ArmyCategory::infantry, 0, 1, 2, 0, 1, 1, 100, 6, 3});
    defs.commanders.emplace(7, CommanderDefinition{{26, -1, -1, -1}});
    CombatSnapshot p{{3, 3}, std::vector<CombatTileSnapshot>(9), {}};
    p.city_industry = true;
    p.player_sector = 0;
    p.geographic_sectors.assign(9, 0);
    p.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
    p.countries.emplace(1, CombatCountrySnapshot{2, true, 0});
    p.diplomacy[{0, 1}].status = DiplomaticStatus::military_access;
    for (int id = 0; id < 9; ++id) {
        p.tiles[id].active = true;
        p.tiles[id].country = 1;
        p.countries.at(1).territory_order.push_back(id);
    }
    p.tiles[1].terrain_id = 1;
    p.tiles[4].unit = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, CommanderSnapshot{7, {}, 1, {-1, -1}}};
    p.tiles[4].unit->command_sector = 1;
    set_guest_country(p, 4, 0);
    auto& army = p.countries.at(0);
    army.resources = {20, 5, 0};
    army.sector_budgets[1] = army.resources;
    auto& host = p.countries.at(1);
    host.resources = {100, 20, 0};
    host.sector_budgets[0] = host.resources;
    PlatformRandom random(37);
    const auto initial = random.state();
    const auto availability = ai_production_availability(p, defs, 0);
    const auto plan = [&](int country, AiProductionAvailability quote) {
        const CandidateDecision active(country, true);
        return plan_ai_production_category(p, defs, country, {0, 0, 3, 3}, quote,
                                           AiProductionCategory::transport, random);
    };
    const auto before = p;
    const auto first = plan(0, availability);
    require(can_play_card(p, defs, 0, 46, 4) && first && first->source == 4 && first->card == 46,
            "Eligible guest missing from transport candidates");
    auto full_price = availability;
    full_price.transport = 0;
    require(plan(0, full_price).has_value(), "A full-price estimate hid an affordable commander discount");
    full_price.transport = 1;
    require(!plan(1, full_price) && p == before && random.state() == initial, "Host cannot order a guest");
    army.card_cooldowns[46] = 1;
    require(!plan(0, full_price), "Cooldown still blocks a new offer");
    army.card_cooldowns[46] = 0;
    army.sector_budgets[1].industry = 4;
    require(!plan(0, full_price), "Discount cannot draw on host industry");
    army.sector_budgets[1].industry = 5;
    army.ai_controlled = false;
    require(!plan(0, full_price), "Manual control cannot cross the assigned sector");
    p.delegated_turn = true;
    require(plan(0, full_price).has_value(), "Delegated sector must retain guest command");
    const auto purchase = execute_card_purchase(p, defs, 0, 46, 4);
    require(purchase.purchased && p.countries.at(1) == before.countries.at(1) &&
            p.countries.at(0).sector_budgets.at(1) == ResourceAmounts{} &&
            p.countries.at(0).resources == ResourceAmounts{} && p.tiles[4].unit->transported &&
            !plan(0, full_price), "Debit guest command once, leave host untouched");
}

void transport_purchase() {
    if (CandidateDecision::built) guest_transport();
    CombatDefinitions definitions;
    definitions.cards.emplace(46, CardDefinition{CardKind::special, -1, 0, 40, 0, 0});
    definitions.armies.push_back({0, ArmyCategory::infantry, 0, 1, 2, 0, 1, 1, 100, 6, 3});
    definitions.terrain_type_by_id = {{0, 0}, {1, 1}};
    CombatSnapshot position{{3, 3}, std::vector<CombatTileSnapshot>(9), {}};
    position.countries.emplace(0, CombatCountrySnapshot{1, true, 0});
    auto &country = position.countries.at(0);
    country.resources = {40, 0, 0};
    country.territory_order = {4};
    for (auto &tile : position.tiles) {
        tile.active = true;
        tile.country = 0;
    }
    position.tiles[1].terrain_id = 1;
    position.tiles[4].unit = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, {}};
    position.tiles[4].unit->movement = 6;
    AiProductionAvailability availability;
    availability.recruitment.fill(-1);
    availability.installations.fill(-1);
    availability.transport = 1;
    PlatformRandom random(37), untouched(37);
    const auto plan = plan_ai_production_category(position, definitions, 0, {0, 0, 3, 3}, availability,
                                                  AiProductionCategory::transport, random);
    require(plan && plan->card == 46 && plan->source == 4 && plan->intermediate == 4 && plan->destination == 4,
            "Coastal transport plan");
    equal(random.next(), untouched.next(), "Transport planning does not draw random");
    require(!position.tiles[4].unit->transported && country.resources.money == 40,
            "Planning cannot purchase or debit");
    require(execute_card_purchase(position, definitions, 0, plan->card, plan->source).purchased,
            "Plan consumed by shared card command");
    require(position.tiles[4].unit->transported && position.countries.at(0).resources.money == 0,
            "Transport and debit committed together");
    require(position.tiles[4].unit->movement == 6 && !position.tiles[4].unit->attack_blocked,
            "Transport preserves remaining actions");
    require(!plan_ai_production_category(position, definitions, 0, {0, 0, 3, 3}, availability,
                                         AiProductionCategory::transport, random),
            "Transported unit must not be purchased twice");
    std::cout << "Production plan -> authoritative purchase -> next plan integration passed\n";
}

} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 1)
            transport_purchase();
        else if (argc == 3)
            original(argv[1], argv[2]);
        else
            throw std::runtime_error("Expected catalog and original production plan matrix");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
