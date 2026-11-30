#include "rules/battle_turn.hpp"
#include "content/combat_position.hpp"
#include "file_bytes.hpp"
#include "support/country_turn_observation.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
using namespace ew4::rules;
using namespace ew4::test::country_turn_observation;

void original_scheduler(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-BATTLE-TURN"); equal(read<int>(input),1,"Format");
    expect(input,"CASES"); equal(read<int>(input),144,"Case count");
    const auto defs = definitions();
    for (int index = 0; index < 144; ++index) {
        try {
            expect(input,"CASE"); equal(read<int>(input),index,"Case index");
            const int round = read<int>(input), mode = read<int>(input), limit = read<int>(input);
            const int current = read<int>(input); const bool skip_ai = read<int>(input) != 0;
            auto before = state(input);
            before.position.countries.at(0).relationship_group = 1;
            before.position.countries.at(0).ai_controlled = false;
            before.position.countries.at(0).elimination_reported = true;
            before.position.countries.at(1).relationship_group = 2;
            before.position.countries.at(1).elimination_reported = skip_ai;
            BattleRulesContext battle{mode,round,limit,1,{}};
            BattleTurnCursor cursor{current};
            BattleRandom random(static_cast<std::int32_t>(before.random));
            const auto result = advance_battle_turn(before.position,defs,battle,cursor,random);
            expect(input,"RESULT");
            const int expected_round = read<int>(input), expected_country = read<int>(input);
            const bool ended = read<int>(input) != 0, won = read<int>(input) != 0;
            equal(battle.round,expected_round,"Round"); equal(cursor.current_country,expected_country,"Current country");
            equal(battle.player_won.has_value(),ended,"Ended");
            if (ended) equal(*battle.player_won,won,"Winner");
            equal(result.round_advanced,expected_round != round,"Wrap report");
            equal(result.country_start.has_value(),!ended,"Start after wrap outcome");
            require(cursor.prompt == TurnPrompt::none,"AI turn acquired a round prompt");
            compare(before.position,random.state(),state(input));
            require(before.position.countries.at(0).elimination_reported
                    && before.position.countries.at(1).elimination_reported == skip_ai,"Scheduler changed elimination notification");
        } catch (const std::exception& error) {
            throw std::runtime_error("Scheduler case " + std::to_string(index) + ": " + error.what());
        }
    }
    expect(input,"END"); std::string extra; require(!(input >> extra),"Trailing scheduler observations");
    std::cout << "144 original outer scheduler calls matched full country/tile/unit state and RNG\n";
}

void event_state(std::istream& input, CombatSnapshot& position, BattleRulesContext& battle,
                 BattleRandom& random, bool initialize) {
    expect(input,"STATE");
    const auto rng = read<std::uint64_t>(input);
    if (initialize) random = BattleRandom(static_cast<std::int32_t>(rng));
    else equal(random.state(),rng,"Event RNG");
    for (auto& event : battle.events) {
        const bool consumed = read<int>(input) != 0;
        equal(event.consumed,consumed,"Event consumed");
    }
    for (auto& tile : position.tiles) {
        const int fire = read<int>(input), base = read<int>(input), duration = read<int>(input), morale = read<int>(input);
        if (initialize) {
            tile.fire = fire; tile.unit->base_morale = base;
            tile.unit->morale_duration = duration; tile.unit->morale = morale;
        } else {
            equal(tile.fire,fire,"Event tile fire"); equal(tile.unit->base_morale,base,"Event base morale");
            equal(tile.unit->morale_duration,duration,"Event morale duration"); equal(tile.unit->morale,morale,"Event effective morale");
        }
    }
}

void original_events(const char* path) {
    std::ifstream input(path);
    expect(input,"EW4-ROUND-EVENTS"); equal(read<int>(input),1,"Event format");
    expect(input,"CASES"); equal(read<int>(input),96,"Event cases");
    CombatDefinitions defs;
    defs.armies.push_back({0,ArmyCategory::infantry,0,0,0,0,0,0,100,0,0});
    defs.dialogues.emplace(700,DialogueDefinition{42,123,true});
    for (int profile = 0; profile < 96; ++profile) {
        try {
            expect(input,"CASE"); equal(read<int>(input),profile,"Event case index");
            BattleRulesContext battle{1,read<int>(input),50,1,{}};
            CombatSnapshot position{{3,3},std::vector<CombatTileSnapshot>(9),{}};
            for (int id = 0; id < 3; ++id) {
                CombatCountrySnapshot country{id + 1,id != 0,0};
                country.name = "C" + std::to_string(id); country.morale_pressure = (id + profile) % 5;
                position.countries.emplace(id,std::move(country));
            }
            for (int id = 0; id < 9; ++id) {
                auto& tile = position.tiles.at(static_cast<std::size_t>(id));
                tile.active = true; tile.country = id % 3; tile.terrain_id = (id + profile) % 5 == 0 ? 1 : 0;
                tile.unit = CombatUnitSnapshot{0,100,100,0,0,0,{}};
                position.countries.at(id % 3).territory_order.push_back(id);
            }
            for (int n = 0; n < 7; ++n) {
                expect(input,"EVENT"); TriggerEventSnapshot event;
                event.id = read<int>(input); event.trigger_kind = read<int>(input); event.effect = read<int>(input);
                event.condition_word = read<int>(input); event.dialogue_id = read<int>(input); event.target_tile = read<int>(input);
                const auto name = read<std::string>(input); require(name.size() < event.country_name.size(),"Event name too long");
                std::copy(name.begin(),name.end(),event.country_name.begin()); event.consumed = read<int>(input) != 0;
                battle.events.push_back(event);
            }
            BattleRandom random; event_state(input,position,battle,random,true);
            for (int step = 0; step < 7; ++step) {
                const auto before = battle.events;
                const auto result = process_round_events(position,defs,battle,random);
                event_state(input,position,battle,random,false);
                std::vector<int> newly_consumed;
                std::optional<int> dialogue;
                for (std::size_t n = 0; n < before.size(); ++n) {
                    if (!before[n].consumed && battle.events[n].consumed) {
                        newly_consumed.push_back(before[n].id);
                        if (before[n].dialogue_id == 700) dialogue = 700;
                    }
                }
                require(result.consumed_events == newly_consumed && result.dialogue == dialogue,"Event publication differs from observed state");
            }
        } catch (const std::exception& error) {
            throw std::runtime_error("Events case " + std::to_string(profile) + ": " + error.what());
        }
    }
    expect(input,"REPORTS"); equal(read<int>(input),96,"Report cases");
    for (int profile = 0; profile < 96; ++profile) {
        expect(input,"REPORT"); equal(read<int>(input),profile,"Report index");
        BattleRulesContext battle{read<int>(input),1,50,1,{}};
        const bool instant = read<int>(input) != 0;
        CombatSnapshot position{{3,3},std::vector<CombatTileSnapshot>(9),{}};
        for (int id = 0; id < 3; ++id) {
            expect(input,"COUNTRY"); CombatCountrySnapshot country{read<int>(input),read<int>(input) != 0,0};
            const bool occupied = read<int>(input) != 0;
            country.elimination_reported = read<int>(input) != 0;
            country.income_multiplier = std::bit_cast<float>(read<std::uint32_t>(input));
            if (occupied) { country.territory_order.push_back(id); position.tiles.at(static_cast<std::size_t>(id)).country = id; }
            position.countries.emplace(id,std::move(country));
        }
        for (int step = 0; step < 4; ++step) {
            const auto before = position.countries;
            const auto reported = report_next_elimination(position,battle,instant);
            expect(input,"NOTIFIED");
            std::optional<int> expected_report;
            for (auto& [id,country] : position.countries) {
                const bool flag = read<int>(input) != 0;
                equal(country.elimination_reported,flag,"Elimination flag");
                equal(std::bit_cast<std::uint32_t>(country.income_multiplier),read<std::uint32_t>(input),"Ally income bits");
                if (flag && !before.at(id).elimination_reported) {
                    require(!expected_report,"Multiple notifications in one update"); expected_report = id;
                }
            }
            require(reported == expected_report,"Wrong notification country");
        }
    }
    expect(input,"END"); std::string extra; require(!(input >> extra),"Trailing event observations");
    std::cout << "96 original event sequences and 96 elimination update sequences matched\n";
}

void embedded() {
    CombatDefinitions defs;
    defs.dialogues.emplace(700,DialogueDefinition{42,123,true});
    defs.construction_income[0] = {{17,3,9}};
    defs.construction_supply[0] = {0};
    CombatSnapshot position{{2,1},std::vector<CombatTileSnapshot>(2),{}};
    position.countries.emplace(0,CombatCountrySnapshot{1,false,0});
    position.countries.emplace(1,CombatCountrySnapshot{2,true,0});
    for (int id = 0; id < 2; ++id) {
        auto& tile = position.tiles.at(static_cast<std::size_t>(id));
        tile.active = true; tile.country = id; tile.construction = ConstructionSnapshot{0,1};
        position.countries.at(id).territory_order.push_back(id);
        position.countries.at(id).name = "C" + std::to_string(id);
    }
    BattleRulesContext battle{1,2,10,1,{}};
    battle.events = {{1,2,4,2,700,-1,{},false},{2,2,4,2,700,-1,{},false},{3,2,4,2,-1,-1,{},false}};
    BattleTurnCursor cursor{0}; BattleRandom random(17);
    (void)begin_battle_turn(position,defs,battle,cursor,random);
    require(cursor.prompt == TurnPrompt::round_notice && !battle.events[0].consumed,"Events ran before round notice");
    require(position.countries.at(0).resources == ResourceAmounts{17,3,9},"Country start income");
    bool rejected = false;
    try { (void)advance_battle_turn(position,defs,battle,cursor,random); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected,"Advanced through round notice");
    (void)acknowledge_turn_prompt(position,defs,battle,cursor,random);
    require(cursor.prompt == TurnPrompt::dialogue && battle.events[0].consumed && !battle.events[1].consumed,"First dialogue gate");
    (void)acknowledge_turn_prompt(position,defs,battle,cursor,random);
    require(cursor.prompt == TurnPrompt::dialogue && battle.events[1].consumed && !battle.events[2].consumed,"Second dialogue gate");
    (void)acknowledge_turn_prompt(position,defs,battle,cursor,random);
    require(cursor.prompt == TurnPrompt::none && battle.events[2].consumed,"Events did not drain");
    require(position.countries.at(0).resources == ResourceAmounts{17,3,9},"Acknowledgement repeated income");
    (void)advance_battle_turn(position,defs,battle,cursor,random);
    require(cursor.current_country == 1 && battle.round == 2 && cursor.prompt == TurnPrompt::none,"AI start order");
    (void)advance_battle_turn(position,defs,battle,cursor,random);
    require(cursor.current_country == 0 && battle.round == 3 && cursor.prompt == TurnPrompt::round_notice,"Human wrap order");
    require(position.countries.at(0).resources == ResourceAmounts{34,6,18},"Second human income");
    (void)acknowledge_turn_prompt(position,defs,battle,cursor,random);
    battle.round_limit = 3;
    (void)advance_battle_turn(position,defs,battle,cursor,random);
    (void)advance_battle_turn(position,defs,battle,cursor,random);
    require(battle.round == 4 && battle.player_won == false && !position.countries.at(0).turn_started,"Round limit did not stop before start");

    // A malformed later event must not commit an earlier fire/RNG/consumption.
    battle.player_won.reset(); battle.events = {{7,2,5,4,-1,0,{},false},{8,2,0,4,-1,-1,{},false}};
    battle.events[1].country_name.fill('x');
    const auto seed = random.state(); rejected = false;
    try { (void)process_round_events(position,defs,battle,random); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && random.state() == seed && !battle.events[0].consumed && position.tiles[0].fire == 0,"Event rollback failed");
    battle.game_mode = 3; rejected = false;
    try { (void)advance_battle_turn(position,defs,battle,cursor,random); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected,"Unimplemented multiplayer silently accepted");
    ew4::reference::SavedBattle saved{};
    saved.battle.countries.resize(2); saved.header.current_country_index = 1;
    equal(ew4::content::initialize_battle_turn_cursor(saved).current_country,1,"Saved country cursor");
    saved.header.current_country_index = 2; rejected = false;
    try { (void)ew4::content::initialize_battle_turn_cursor(saved); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected,"Invalid saved country cursor accepted");
    std::cout << "Turn prompt, sequential dialogue, wrap, outcome and atomicity checks passed\n";
}

void natural(char** argv) {
    std::ifstream observed(argv[1]), catalog_input(argv[2]);
    const auto catalog = ew4::content::read_combat_catalog(catalog_input);
    const auto saved = ew4::reference::read_saved_battle(ew4::tools::read_file(argv[4]));
    const auto world = ew4::reference::read_world_map(ew4::tools::read_file(argv[3]));
    const auto position = ew4::content::initialize_combat_snapshot(saved.battle,world,catalog);
    const auto cursor = ew4::content::initialize_battle_turn_cursor(saved);
    expect(observed,"EW4-NATURAL-BATTLE-TURN"); equal(read<int>(observed),1,"Natural format");
    expect(observed,"CURSOR"); equal(cursor.current_country,read<int>(observed),"Natural current country");
    equal(saved.header.game_round,read<std::uint32_t>(observed),"Natural round");
    expect(observed,"COUNTRIES"); equal(read<int>(observed),5,"Natural countries");
    for (int id = 0; id < 5; ++id) {
        equal(read<int>(observed),id,"Natural country index");
        equal(position.countries.at(id).elimination_reported,read<int>(observed) != 0,"Loaded elimination flag");
    }
    expect(observed,"DIALOGUES"); equal(read<int>(observed),336,"Natural dialogue count");
    equal(catalog.definitions.dialogues.size(),std::size_t{336},"Catalog dialogue count");
    for (int row = 0; row < 336; ++row) {
        const auto& dialogue = catalog.definitions.dialogues.at(read<int>(observed));
        equal(dialogue.commander,read<int>(observed),"Dialogue commander");
        equal(dialogue.text_id,read<int>(observed),"Dialogue text ID");
        equal(dialogue.left,read<int>(observed) != 0,"Dialogue side");
    }
    expect(observed,"END"); std::string extra; require(!(observed >> extra),"Trailing natural observations");
    std::cout << "336 original dialogue definitions, saved cursor and five elimination flags matched\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) embedded();
        else if (argc == 3) { original_scheduler(argv[1]); original_events(argv[2]); }
        else if (argc == 5) natural(argv);
        else throw std::invalid_argument("Expected scheduler and event observations");
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
