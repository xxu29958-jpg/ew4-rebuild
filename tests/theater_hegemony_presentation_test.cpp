#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "presentation/battle_motion.hpp"
#include "runtime/battle_budget.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/battle_turn.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/theater_diplomacy.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;
using namespace presentation;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    d.armies.push_back({0, ArmyCategory::infantry, 0, 22, 28, 0, 1, 1, 160, 8, 5});
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}};
    d.capital_tax[0] = 40;
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.army_sets["fra"][{0, 0}] = {0};
    d.army_sets["aus"][{0, 0}] = {0};
    d.army_sets["rus"][{0, 0}] = {0};
    d.commanders[101] = CommanderDefinition{{1, 8, 0, 0}};
    return d;
}

runtime::GameState make_hegemony_state(bool global_entry) {
    runtime::GameState s;
    s.content_id = "hegemony-presentation-test/v1";
    s.position.grid = {24, 4};
    s.position.tiles.resize(96);
    s.position.city_industry = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 1, 40, global_entry ? 1 : 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24};
    s.position.player_sector = 0;
    s.bounds = {0, 0, 24, 4};

    CombatCountrySnapshot fra{1, false, 0.0f};
    fra.name = "fra";
    fra.army_country_name = "fra";
    fra.resources = {400, 140, 600};

    CombatCountrySnapshot aus{2, true, 0.0f};
    aus.name = "aus";
    aus.army_country_name = "aus";
    aus.resources = {320, 100, 500};

    CombatCountrySnapshot rus{2, true, 0.0f};
    rus.name = "rus";
    rus.army_country_name = "rus";
    rus.resources = {300, 100, 500};

    s.position.countries.emplace(0, fra);
    s.position.countries.emplace(1, aus);
    s.position.countries.emplace(2, rus);

    for (int id = 0; id < 96; ++id) {
        auto& cell = s.position.tiles[id];
        cell.active = true;
        cell.terrain_id = 0;
        const int col = id % 24;
        const int owner = col < 8 ? 0 : (col < 16 ? 1 : 2);
        cell.country = owner;
        s.position.countries[owner].territory_order.push_back(id);
        s.position.geographic_sectors.push_back(static_cast<std::uint8_t>(col / 8));
    }

    auto set_obj_city = [&](int tile, int cap_id) {
        auto& t = s.position.tiles[tile];
        t.construction = ConstructionSnapshot{0, 2, cap_id, false, 0};
        t.objective = 1;
        CombatUnitSnapshot u{};
        u.definition_index = 0;
        u.strength = 160;
        u.maximum_strength = 160;
        u.command_sector = tile % 24 / 8;
        u.identity = s.position.next_unit_identity++;
        if (tile == 2 + 1 * 24) {
            u.commander = CommanderSnapshot{101, {3, 3, 4, 2, 2, 2, 2}, 4, {-1, -1}, 2, 1, false, 0, 0, 0};
        }
        t.unit = u;
    };

    set_obj_city(2 + 1 * 24, 0);
    set_obj_city(11 + 1 * 24, 1);
    set_obj_city(20 + 1 * 24, 2);

    // Give each power a non-objective rear city so capturing objectives does not eliminate them prematurely.
    for (int rear_tile : {3 + 2 * 24, 12 + 2 * 24, 21 + 2 * 24}) {
        s.position.tiles[rear_tile].construction = ConstructionSnapshot{0, 1, -1, false, 0};
        s.position.tiles[rear_tile].objective = 0;
    }

    const auto defs = make_defs();
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    initialize_theater_hegemony(s.position, s.battle, global_entry, 2);
    return s;
}

void test_hegemony_hold_and_invalidation() {
    auto s = make_hegemony_state(false);
    expect(s.battle.entry_mode == ConquestEntryMode::hegemony_objectives, "Expected hegemony entry mode");
    expect(s.battle.hegemony.required_tiles.size() == 3, "Expected 3 objective tiles");

    auto p1 = evaluate_hegemony_progress(s.position, s.battle);
    expect(p1.controlled == 1 && p1.total == 3 && !p1.all_controlled, "Initial control should be 1/3");

    // Capture all remaining objectives + check round-by-round hold (must survive even if temporary dip resets streak).
    change_territory_owner(s.position, 11 + 1 * 24, 0);
    change_territory_owner(s.position, 20 + 1 * 24, 0);
    p1 = evaluate_hegemony_progress(s.position, s.battle);
    expect(p1.controlled == 3 && p1.all_controlled, "Control should now be 3/3");

    // Round 2 -> hold 1/2 (not yet won).
    s.battle.round = 2;
    expect(!refresh_battle_result(s.position, s.battle), "Must not win on first held round");
    expect(s.battle.hegemony.hold_rounds_current == 1 && !s.battle.player_won, "Should record hold_current = 1");

    // Enemy takes back objective tile 20+24 mid-round -> streak must reset to 0 and NOT defeat alive player!
    change_territory_owner(s.position, 20 + 1 * 24, 2);
    expect(!refresh_battle_result(s.position, s.battle), "Temporary loss resets streak without mechanical defeat");
    expect(s.battle.hegemony.hold_rounds_current == 0 && !s.battle.player_won, "Losing objective must reset hold streak to 0");

    // Retake objective tile -> Round 3 gives 1/2, Round 4 gives 2/2 -> Hegemony Victory!
    change_territory_owner(s.position, 20 + 1 * 24, 0);
    s.battle.round = 3;
    expect(!refresh_battle_result(s.position, s.battle) && s.battle.hegemony.hold_rounds_current == 1,
           "Hold after recapture should restart at 1");
    s.battle.round = 4;
    expect(refresh_battle_result(s.position, s.battle) && s.battle.player_won == true,
           "Two continuous held rounds must trigger hegemony victory");
    expect(s.battle.hegemony.achieved && s.battle.hegemony.achieved_round == 4,
           "Achieved flag and round 4 must be recorded");
    expect(settle_hegemony_achievement(s.position, s.battle), "Should issue hegemony achievement honor");
    expect(!settle_hegemony_achievement(s.position, s.battle), "Achievement honor must settle at most once");
    expect(std::count_if(s.position.national_honors.begin(), s.position.national_honors.end(),
                         [](const NationalHonorAward& h) {
                             return h.award_id == "orig_hegemony_laurel" &&
                                    h.provenance == HonorProvenance::game_original;
                         }) == 1,
           "Must award exact single game_original orig_hegemony_laurel");
}

void test_hegemony_truce_not_ally() {
    auto s = make_hegemony_state(false);
    const auto defs = make_defs();
    change_territory_owner(s.position, 11 + 1 * 24, 0);
    // Country 2 owns 20+24. Sign truce (0 <-> 2) and check hegemony does NOT treat truce as allied control!
    expect(apply_diplomatic_change(s.position, defs, &s.ai, 0, 2, DiplomaticStatus::truce, 1, "test_truce", 5),
           "Truce transition should succeed");
    auto p = evaluate_hegemony_progress(s.position, s.battle);
    expect(p.controlled == 2 && !p.all_controlled, "Truce partner territory must NOT count as allied hegemony control");

    // Formal alliance DOES count.
    expect(apply_diplomatic_change(s.position, defs, &s.ai, 0, 2, DiplomaticStatus::allied, 1, "test_ally", 0),
           "Alliance transition should succeed");
    p = evaluate_hegemony_progress(s.position, s.battle);
    expect(p.controlled == 3 && p.all_controlled, "Formal ally territory counts toward hegemony coalition control");
}

void test_hegemony_continue_and_save_idempotency() {
    auto s = make_hegemony_state(false);
    const auto defs = make_defs();
    change_territory_owner(s.position, 11 + 1 * 24, 0);
    change_territory_owner(s.position, 20 + 1 * 24, 0);
    s.battle.round = 2;
    expect(!refresh_battle_result(s.position, s.battle), "Hold 1");
    s.battle.round = 3;
    expect(refresh_battle_result(s.position, s.battle), "Hold 2 victory");
    expect(settle_hegemony_achievement(s.position, s.battle), "Settle laurel");

    // Save/load before continue.
    const auto encoded1 = encode_game_save(s, 1, defs);
    const auto decoded1 = decode_game_save(encoded1, s.content_id, defs);
    expect(decoded1.format_version == current_game_format && current_game_format >= 22,
           "Expected current save schema with hegemony support");
    expect(decoded1.state == s, "v22 hegemony achieved state must roundtrip cleanly");

    // Continue playing -> clears player_won, marks continuing_after_victory, never double-awards honor.
    expect(continue_after_hegemony_victory(s.position, s.battle), "Continue after hegemony must succeed");
    expect(!s.battle.player_won.has_value() && s.battle.hegemony.continuing_after_victory &&
               s.battle.hegemony.achieved,
           "Continue state must clear player_won while retaining achieved");
    s.battle.round = 4;
    expect(!refresh_battle_result(s.position, s.battle),
           "Must not re-trigger hegemony victory while hostile nations still stand in global continuation");
    expect(!settle_hegemony_achievement(s.position, s.battle),
           "Must not re-settle hegemony honor after continue");

    const auto encoded2 = encode_game_save(s, 2, defs);
    const auto decoded2 = decode_game_save(encoded2, s.content_id, defs);
    expect(decoded2.state == s, "v22 continuing state must roundtrip cleanly");

    // Eliminate surviving enemies (1 and 2) -> now wins global continuation!
    transfer_defeated_country(s.position, 1, 0);
    transfer_defeated_country(s.position, 2, 0);
    expect(refresh_battle_result(s.position, s.battle) && s.battle.player_won == true,
           "Defeating remaining opposition in continuation should achieve global conquest victory");
}

void test_global_conquest_and_classic_protection() {
    auto s = make_hegemony_state(true);
    expect(s.battle.entry_mode == ConquestEntryMode::global_conquest, "Expected global_conquest entry mode");
    change_territory_owner(s.position, 11 + 1 * 24, 0);
    change_territory_owner(s.position, 20 + 1 * 24, 0);
    s.battle.round = 2;
    expect(!refresh_battle_result(s.position, s.battle), "Global conquest must not end merely from holding objectives");
    s.battle.round = 5;
    expect(!refresh_battle_result(s.position, s.battle), "Still must defeat remaining hostile AI countries");

    // Classic battle rules remain untouched under ConquestEntryMode::classic.
    BattleRulesContext classic{1, 1, 10, 0, {}};
    expect(classic.entry_mode == ConquestEntryMode::classic, "Default BattleRulesContext must remain classic");

    // Strict distinction between Coalition Hegemony Victory and Complete Global Unification:
    // Even if all hostile enemies (country 1) are defeated and transferred to player (0),
    // as long as an allied country (country 2, both same relationship_group and DiplomaticStatus::allied)
    // still holds independent territory, global_conquest (and continuing_after_victory) MUST NOT declare victory.
    auto s_ally = make_hegemony_state(true);
    const auto defs = make_defs();
    s_ally.position.countries.at(2).relationship_group = s_ally.position.countries.at(0).relationship_group;
    expect(apply_diplomatic_change(s_ally.position, defs, &s_ally.ai, 0, 2, DiplomaticStatus::allied, 1, "coalition_ally", 0),
           "Setting country 2 as formal ally must succeed");
    transfer_defeated_country(s_ally.position, 1, 0);
    expect(!s_ally.position.countries.at(2).territory_order.empty(),
           "Allied country 2 still owns independent territory");
    expect(!refresh_battle_result(s_ally.position, s_ally.battle) && !s_ally.battle.player_won.has_value(),
           "Global conquest must NOT declare victory while an allied nation still owns independent territory");

    // Even if allied country 2 loses its units and cities (defeated == true) but its independent territory tiles
    // have not yet been unified/transferred, global conquest must still wait until territory is unified.
    for (int tid : s_ally.position.countries.at(2).territory_order) {
        s_ally.position.tiles[tid].unit.reset();
        s_ally.position.tiles[tid].construction.reset();
    }
    expect(country_is_defeated(s_ally.position, 2) && !s_ally.position.countries.at(2).territory_order.empty(),
           "Allied country 2 has no units/buildings but still holds independent territory");
    expect(!refresh_battle_result(s_ally.position, s_ally.battle) && !s_ally.battle.player_won.has_value(),
           "Global conquest must NOT declare victory while untransferred independent territory remains");

    auto continued = s_ally.battle;
    continued.entry_mode = ConquestEntryMode::hegemony_objectives;
    continued.hegemony.achieved = true;
    continued.hegemony.continuing_after_victory = true;
    expect(!refresh_battle_result(s_ally.position, continued) && !continued.player_won,
           "Continuing after coalition victory must preserve the independent ally");
    // Once country 2's territory is unified into player country 0, global conquest completes.
    transfer_defeated_country(s_ally.position, 2, 0);
    expect(refresh_battle_result(s_ally.position, s_ally.battle) && s_ally.battle.player_won == true,
           "Global conquest must declare victory only after all independent territories are unified");
}

void test_physical_presentation_motion_invariants() {
    // 1. Naval movement with harbor berth vs open-water turning.
    const std::vector<PathTile> open_turn{
        {map_center(0, 12), true, 0, false},
        {map_center(1, 12), true, 0, false},
        {map_center(1 + 12, 12), true, 0, false},
    };
    const auto light_hull = movement_track(open_turn, 14);
    const auto heavy_hull = movement_track(open_turn, 17);
    expect(!light_hull.empty() && light_hull.size() == heavy_hull.size(), "Track sizes must match");
    expect(std::abs(light_hull.front().at.x - open_turn.front().center.x) < 1e-4f &&
               std::abs(light_hull.back().at.x - open_turn.back().center.x) < 1e-4f,
           "Track endpoints must match exact start/end tile centers");
    expect(std::abs(light_hull.front().roll) < 1e-4f && std::abs(light_hull.back().roll) < 1e-4f,
           "Track roll must start and settle at 0");

    // Compare middle-step curve deflection between light and heavy hull.
    const float mid_dx_light = std::abs(light_hull[path_substeps].at.x - open_turn[1].center.x);
    const float mid_dx_heavy = std::abs(heavy_hull[path_substeps].at.x - open_turn[1].center.x);
    expect(mid_dx_light > 0.f && mid_dx_heavy > 0.f, "Open water turn should smooth corner");

    // 2. Port berth damps corner-cutting & roll cleanly.
    std::vector<PathTile> harbor_enter = open_turn;
    harbor_enter.back().port_berth = true;
    const auto harbor_track = movement_track(harbor_enter, 16);
    expect(std::abs(harbor_track[path_substeps].at.x - harbor_enter[1].center.x) < 1e-4f,
           "Entering port berth must keep vessel on safe channel center without cutting corners");
    expect(std::abs(harbor_track[path_substeps + 1].roll) < 1e-4f,
           "Entering port berth must damp roll smoothly to 0");

    // 2b. Dry-land march gently rounds sharp hex corners with strictly zero roll.
    const std::vector<PathTile> land_turn{
        {map_center(0, 12), false, 0, false},
        {map_center(1, 12), false, 0, false},
        {map_center(1 + 12, 12), false, 0, false},
    };
    const auto land_track = movement_track(land_turn, -1);
    expect(std::abs(land_track[path_substeps].at.x - land_turn[1].center.x) > 0.f,
           "Multi-hex dry-land march must gently fillet sharp hex corner");
    for (const auto& samp : land_track) {
        expect(std::abs(samp.roll) < 1e-5f, "Dry-land march must never induce hull roll");
    }

    // 3. Shot track profiles per ShotKind.
    const Point from{100.f, 100.f};
    const Point to{280.f, 100.f};
    const auto art = shot_track(from, to, true, ShotKind::artillery);
    const auto brd = shot_track(from, to, true, ShotKind::broadside);
    const auto frt = shot_track(from, to, true, ShotKind::fort);
    expect(art.samples.size() == 17 && brd.samples.size() == 17 && frt.samples.size() == 17,
           "Shot tracks should have 17 interpolated frames");
    expect(art.recoil > brd.recoil && brd.recoil > frt.recoil,
           "Recoil hierarchy artillery > broadside > fort must hold");
    // Apex Y is smallest screen Y at midpoint frame 8.
    expect(art.samples[8].at.y < frt.samples[8].at.y && frt.samples[8].at.y < brd.samples[8].at.y,
           "Artillery arc must loft higher than fort and broadside trajectories");
}

void test_player_budget_during_other_turns() {
    using runtime::battle_budget;
    const auto defs = make_defs();
    for (bool global : {false, true}) {
        auto s = make_hegemony_state(global);
        auto& board = s.position;
        auto& home = board.countries.at(0);
        home.sector_budgets[0] = {7, 9, 0};
        home.sector_budgets[1] = {90, 81, 0};
        home.last_food_paid = 23;
        board.countries.at(1).last_food_paid = 70;
        const auto saved = s;
        for (int actor : {0, 1, 2}) {
            auto view = battle_budget(board, actor, 0);
            expect(view.sector && view.owner == 0 && view.funds == ResourceAmounts{7, 9, home.resources.food},
                   "Theater HUD followed the acting treasury instead of the player's sector");
            const auto [opening, paid] = view.economy(board, defs, 1);
            expect(opening == home.resources && paid == 23, "Opening economy mixed budget and treasury");
            const auto [income, spent] = view.economy(board, defs, 2);
            expect(income == country_income(board, defs, 0) && spent == 23, "Outcome economy followed the last actor");
        }
        expect(saved == s, "Budget presentation changed game state");
        board.delegated_turn = true;
        board.countries.at(1).resources = {900, 800, 700};
        expect(battle_budget(board, 0, 0).funds == ResourceAmounts{7, 9, home.resources.food},
               "Delegation changed the player's view");
        board.delegated_turn = false;
        board.player_sector = 1;
        expect(battle_budget(board, 1, 0).funds == ResourceAmounts{90, 81, home.resources.food},
               "Sector switch retained a stale balance");
        board.city_industry = false;
        expect(battle_budget(board, 1, 0).funds == board.countries.at(1).resources,
               "Classic funds changed");
    }
}
} // namespace

int main() {
    try {
        test_hegemony_hold_and_invalidation();
        test_hegemony_truce_not_ally();
        test_hegemony_continue_and_save_idempotency();
        test_global_conquest_and_classic_protection();
        test_physical_presentation_motion_invariants();
        test_player_budget_during_other_turns();
        std::cout << "theater-hegemony-presentation: 6/6 passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
