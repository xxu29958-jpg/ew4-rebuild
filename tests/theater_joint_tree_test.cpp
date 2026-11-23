#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    // 0: infantry (move 8), 1: cavalry (move 12)
    d.armies.push_back({0, ArmyCategory::infantry, 0, 20, 26, 0, 1, 1, 160, 8, 5});
    d.armies.push_back({6, ArmyCategory::cavalry, 0, 24, 30, 0, 1, 1, 180, 12, 6});
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}, {75, 20, 0}, {90, 24, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 10, 0}, {35, 15, 0}};
    d.capital_tax[0] = 40;
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.army_sets["fra"][{0, 0}] = {0};
    d.army_sets["fra"][{6, 0}] = {1};
    d.army_sets["others"][{0, 0}] = {0};
    d.army_sets["others"][{6, 0}] = {1};
    return d;
}

// Builds a 24x4 grid with 3 theaters centered at (2,1), (11,1), (20,1):
// Sector 0 = human theater (player_sector = 0) unless ai_player=true.
// Sector 1 = northern sister theater, Sector 2 = southern/eastern sister theater.
runtime::GameState make_multi_theater_state(bool ai_controlled = true) {
    runtime::GameState s;
    s.content_id = "joint-tree-test/v1";
    s.position.grid = {24, 4};
    s.position.tiles.resize(96);
    s.position.city_industry = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 1, 50, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24};
    s.position.player_sector = 0;
    s.bounds = {0, 0, 24, 4};

    CombatCountrySnapshot friendly{1, ai_controlled, 0.0f};
    friendly.name = "fra";
    friendly.army_country_name = "fra";
    friendly.resources = {400, 140, 600};
    CombatCountrySnapshot enemy{2, true, 0.0f};
    enemy.name = "aus";
    enemy.army_country_name = "others";
    enemy.resources = {300, 100, 500};
    s.position.countries.emplace(0, friendly);
    s.position.countries.emplace(1, enemy);

    s.position.geographic_sectors.resize(96);
    for (int i = 0; i < 96; ++i) {
        auto& tile = s.position.tiles[i];
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
        const int d0 = s.position.grid.distance(i, s.battle.command_centers[0]);
        const int d1 = s.position.grid.distance(i, s.battle.command_centers[1]);
        const int d2 = s.position.grid.distance(i, s.battle.command_centers[2]);
        const std::uint8_t sec = (d0 <= d1 && d0 <= d2) ? 0 : (d1 <= d2 ? 1 : 2);
        s.position.geographic_sectors[i] = sec;
    }
    return s;
}

std::uint64_t place_unit(runtime::GameState& s, int country, int tile, std::size_t def_idx, int strength, int sector) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
    CombatUnitSnapshot u{};
    u.definition_index = def_idx;
    u.strength = strength;
    u.maximum_strength = strength;
    u.movement = def_idx == 1 ? 12 : 8;
    u.identity = allocate_unit_identity(s.position);
    u.command_sector = sector;
    cell.unit = u;
    return u.identity;
}

void place_city(runtime::GameState& s, int country, int tile, int level, int capital_id = -1, int objective = 0) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    cell.construction = ConstructionSnapshot{0, level, capital_id, false, 0};
    cell.objective = objective;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
}

void test_multi_reserve_cross_theater_allocation(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state(true);
    // Sector 1 threatened city at tile 35 (11,1); Sector 2 threatened city at tile 44 (20,1)
    place_city(s, 0, 35, 4, 0, 1);
    place_city(s, 0, 44, 3, -1, 1);
    // Sector 0 has a player-free central reserve pool + Sector 1/2 mobile units
    const auto r1 = place_unit(s, 0, 33, 1, 220, 0); // cavalry near sector 1
    const auto r2 = place_unit(s, 0, 39, 1, 210, 1); // cavalry between sector 1 & 2
    const auto r3 = place_unit(s, 0, 42, 1, 200, 2); // cavalry near sector 2
    // Threaten both sectors
    place_unit(s, 1, 37, 0, 260, 1);
    place_unit(s, 1, 38, 0, 200, 1);
    place_unit(s, 1, 46, 0, 240, 2);
    place_city(s, 1, 47, 3, -1, 1);

    const auto rng_before = s.battle_random.state();
    const auto trace = apply_theater_joint_plan(s.position, defs, s.battle, 0);
    expect(s.battle_random.state() == rng_before, "Joint tree evaluation must not consume BattleRandom");
    expect(!trace.fell_back_to_local && trace.chosen_candidate_id >= 0, "Expected feasible joint candidate");
    expect(trace.candidates.size() >= 3, "Expected multiple candidate COAs compared");

    // Verify no unit identity duplicated across any directives, and >1 reserves can exist overall.
    std::set<std::uint64_t> seen;
    int total_assigned = 0;
    for (const auto& [sec, dir] : s.position.countries.at(0).theater_directives) {
        (void)sec;
        for (const auto rid : dir.assigned_reserves) {
            expect(seen.insert(rid).second, "Reserve unit identity duplicated across theaters");
            ++total_assigned;
        }
    }
    expect(total_assigned >= 2 && (seen.contains(r1) || seen.contains(r2) || seen.contains(r3)),
           "Expected multiple distinct reserves organized across nation without artificial 1-reserve cap");
}

void test_single_reserve_contention_scenario(const CombatDefinitions& defs) {
    // Controlled scenario with exactly ONE mobile reserve unit competing between Sector 1 and Sector 2.
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 4, 0, 1);  // Sector 1 capital at x=10
    place_city(s, 0, 45, 3, -1, 1); // Sector 2 fortress city at x=21
    const auto only_reserve = place_unit(s, 0, 39, 1, 220, 1); // Midway x=15 (reachable to both)

    // Case A: Heavy enemy threat at Sector 1 -> single reserve must go to Sector 1.
    place_unit(s, 1, 36, 0, 350, 1);
    place_unit(s, 1, 37, 0, 280, 1);
    place_unit(s, 1, 46, 0, 110, 2);
    const auto trace_a = apply_theater_joint_plan(s.position, defs, s.battle, 0);
    expect(!trace_a.fell_back_to_local, "Case A must select feasible plan");
    const auto* cand_split = [&]() -> const JointCandidate* {
        for (const auto& c : trace_a.candidates)
            if (c.label == "multi_theater_split_reserves") return &c;
        return nullptr;
    }();
    expect(cand_split != nullptr, "Single-reserve split candidate shows opportunity cost tradeoff");

    // Count occurrences of `only_reserve`: never more than once in any candidate.
    for (const auto& cand : trace_a.candidates) {
        int count = 0;
        for (const auto& d : cand.directives)
            for (auto rid : d.assigned_reserves)
                if (rid == only_reserve) ++count;
        expect(count <= 1, "Single reserve duplicated in candidate");
    }
    const auto& dirs_a = s.position.countries.at(0).theater_directives;
    expect(dirs_a.contains(1) && std::find(dirs_a.at(1).assigned_reserves.begin(),
                                           dirs_a.at(1).assigned_reserves.end(), only_reserve) !=
                                     dirs_a.at(1).assigned_reserves.end(),
           "Controlled contention Case A must commit the single reserve to threatened Sector 1");
    expect(!dirs_a.contains(2) || dirs_a.at(2).assigned_reserves.empty(),
           "Controlled contention Case A must leave Sector 2 without the single reserve");
}

void test_player_sovereignty_and_reactive_replan(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state(false); // human player commands sector 0
    place_city(s, 0, 26, 4, 0, 1);           // Sector 0 human city
    place_city(s, 0, 35, 3, -1, 1);          // Sector 1 sister city
    place_city(s, 0, 44, 3, -1, 0);          // Sector 2 sister city
    const auto human_unit = place_unit(s, 0, 27, 0, 200, 0);  // Player-owned!
    const auto sis1 = place_unit(s, 0, 36, 1, 180, 1);        // Sister theater 1 reserve
    const auto sis2 = place_unit(s, 0, 43, 1, 180, 2);        // Sister theater 2 reserve
    place_unit(s, 1, 31, 0, 200, 0);                          // Hostile unit right outside human sector
    place_unit(s, 1, 37, 0, 220, 1);
    place_city(s, 1, 47, 3, -1, 1);

    (void)sis1;
    (void)sis2;
    const auto trace1 = apply_theater_joint_plan(s.position, defs, s.battle, 0);
    expect(!trace1.fell_back_to_local, "Expected valid human+sister plan");
    const auto& dirs = s.position.countries.at(0).theater_directives;
    expect(!dirs.contains(0) || dirs.at(0).assigned_reserves.empty(), "Human sector must have no AI reserve directive");
    expect(!unit_reserved_in_directives(s.position.countries.at(0), human_unit),
           "Human sector unit must never be seized into assigned_reserves");

    // Verify player-owned summary tracks live front proximity when player advances to tile 30!
    int p1 = 0;
    for (const auto& sum : trace1.summaries)
        if (sum.player_owned) p1 = sum.player_advance_pressure;

    s.position.tiles[30].unit = std::move(s.position.tiles[27].unit);
    s.position.tiles[30].country = 0;
    s.position.tiles[27].unit.reset();
    auto& order = s.position.countries.at(0).territory_order;
    std::replace(order.begin(), order.end(), 27, 30);

    const auto trace2 = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    int p2 = 0;
    for (const auto& sum : trace2.summaries)
        if (sum.player_owned) p2 = sum.player_advance_pressure;
    expect(p2 > p1, "Moving player formation closer to front must increase observed player_advance_pressure");
}

void test_node_budget_exhaustion_fallback(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 35, 4, 0, 1);
    place_unit(s, 0, 34, 0, 180, 1);
    place_unit(s, 1, 37, 0, 200, 1);
    s.position.countries.at(0).theater_directives[1] =
        TheaterDirective{1, FrontMission::defend, 35, 90, {30, 10, 0}, 1, 1, {}};

    JointSearchConfig tiny{};
    tiny.max_node_budget = 1;
    const auto trace = apply_theater_joint_plan(s.position, defs, s.battle, 0, tiny);
    expect(trace.fell_back_to_local && trace.fallback_reason == "node_budget_exhausted",
           "Expected node budget exhaustion fallback");
    expect(s.position.countries.at(0).theater_directives.contains(1) &&
               s.position.countries.at(0).theater_directives.at(1).mission == FrontMission::defend,
           "Fallback must preserve valid existing defending commitment");
}

void test_save_roundtrip_and_invariants(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state(false);
    place_city(s, 0, 26, 4, 0, 1);
    place_city(s, 0, 35, 3, -1, 1);
    place_city(s, 0, 44, 3, -1, 1);
    const auto u_player = place_unit(s, 0, 27, 0, 160, 0);
    const auto u_sis1 = place_unit(s, 0, 34, 1, 180, 1);
    const auto u_sis2 = place_unit(s, 0, 43, 1, 180, 2);
    place_unit(s, 1, 37, 0, 200, 1);
    place_unit(s, 1, 46, 0, 200, 2);

    (void)apply_theater_joint_plan(s.position, defs, s.battle, 0);
    const auto bytes = encode_game_save(s, 7, defs);
    const auto decoded = decode_game_save(bytes, s.content_id, defs);
    expect(decoded.format_version == current_game_format && decoded.state == s,
           "v20 save roundtrip must preserve theater_directives identically");

    // Invariant 1: Duplicate reserve identity across 2 theaters must fail validation.
    auto dup = s;
    dup.position.countries.at(0).theater_directives[1].assigned_reserves = {u_sis1};
    dup.position.countries.at(0).theater_directives[2].assigned_reserves = {u_sis1};
    bool rejected_dup = false;
    try {
        validate_game_state(dup, defs);
    } catch (const SaveError&) {
        rejected_dup = true;
    }
    expect(rejected_dup, "Duplicate reserve identity across directives must fail validate_game_state");

    // Invariant 2: Putting player-sector unit into a sister directive's reserves must fail validation.
    auto usurp = s;
    usurp.position.countries.at(0).theater_directives[1].assigned_reserves = {u_player};
    (void)u_sis2;
    bool rejected_usurp = false;
    try {
        validate_game_state(usurp, defs);
    } catch (const SaveError&) {
        rejected_usurp = true;
    }
    expect(rejected_usurp, "Usurping player-sector unit in theater directive must fail validate_game_state");

    // Invariant 3: Targetless country (no owned cities, no reachable enemy targets) must keep front.sector == -1.
    auto targetless = make_multi_theater_state(true);
    targetless.position.tiles[33].country = 0;
    targetless.position.countries.at(0).territory_order = {33};
    (void)apply_theater_joint_plan(targetless.position, defs, targetless.battle, 0);
    expect(targetless.position.countries.at(0).front.target == -1 &&
               targetless.position.countries.at(0).front.sector == -1,
           "Targetless theater joint plan must clear front.sector to -1");
    validate_game_state(targetless, defs);
}

void test_forward_rollout_flank_risk_and_counteraction(const CombatDefinitions& defs) {
    // Sector 1 (urgent target) vs Sector 2 (threatened by enemy 260 against 220 own reserve):
    // Stripping Sector 2's reserve to reinforce Sector 1 causes Sector 2's city to fall in Ply 2
    // (`exploit_thinned_flank`), so the 3-ply rollout must prefer keeping a reserve / splitting across sectors.
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 4, 0, 1);  // Sector 1 capital
    place_city(s, 0, 44, 4, 1, 1);  // Sector 2 capital
    place_unit(s, 0, 33, 1, 220, 1);
    place_unit(s, 0, 43, 1, 220, 2); // Sector 2 garrison/reserve near front
    place_unit(s, 1, 36, 0, 320, 1);
    place_unit(s, 1, 46, 0, 260, 2);
    place_city(s, 1, 38, 2, -1, 0);

    JointSearchConfig limited;
    limited.max_node_budget = 12;
    const auto limited_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, limited);
    expect(limited_trace.chosen() && limited_trace.nodes_evaluated <= limited.max_node_budget,
           "A constrained search must return a legal choice within its actual node limit");
    for (const auto& candidate : limited_trace.candidates) {
        expect(!candidate.feasible || !candidate.doctrine_tag.empty(),
               "A feasible root with available budget must receive a friendly rollout");
    }
    const auto rng_before = s.battle_random.state();
    const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    expect(s.battle_random.state() == rng_before, "3-ply forward rollout must consume zero RNG");
    expect(!trace.fell_back_to_local && trace.chosen() != nullptr, "Expected chosen feasible candidate");

    const JointCandidate* cand_concentrate = nullptr;
    for (const auto& c : trace.candidates) {
        if (c.label == "concentrate_primary_defend_secondary") cand_concentrate = &c;
    }
    expect(cand_concentrate != nullptr, "Expected concentrate_primary_defend_secondary COA present");
    expect(trace.chosen()->label != "concentrate_primary_defend_secondary",
           "3-ply forward rollout must avoid stripping threatened Sector 2 into over-concentrated Sector 1");
    expect(!trace.chosen()->counteraction_kind.empty() && trace.chosen()->counteraction_kind != "uncontested",
           "Chosen COA must record real Ply 3 counteraction outcome");
    expect(cand_concentrate->adversary_penalty > 0,
           "Stripping Sector 2 must incur real mutated-state Ply 2 adversary penalty");
    expect(cand_concentrate->anticipated_counter.actor_unit_id != 0 &&
               cand_concentrate->anticipated_counter.from_tile >= 0 &&
               cand_concentrate->anticipated_counter.to_tile >= 0 &&
               cand_concentrate->anticipated_counter.eta_rounds >= 1,
           "Ply 2 anticipated adversary reaction must bind concrete hostile unit, route, and ETA");
    expect(trace.chosen()->counter_unit_id != 0 && trace.chosen()->counter_from_tile >= 0 &&
               trace.chosen()->counter_to_tile >= 0 && trace.chosen()->counter_eta_rounds >= 1,
           "Ply 3 friendly counteraction must bind concrete friendly unit, route, and ETA");
    const auto& response = cand_concentrate->anticipated_counter;
    expect(!response.path.empty() && response.path.front() == response.from_tile,
           "Opponent route starts at the observed actor");
    for (std::size_t i = 1; i < response.path.size(); ++i)
        expect(s.position.grid.distance(response.path[i-1], response.path[i]) == 1, "Route edges are contiguous");
    auto divided = make_multi_theater_state(true);
    place_city(divided, 0, 34, 4, 0, 1);
    place_unit(divided, 0, 34, 1, 180, 1);
    place_unit(divided, 1, 38, 0, 260, 1);
    for (int tile = 12; tile < 96; tile += 24) divided.position.tiles[tile].active = false;
    const auto blocked = evaluate_theater_joint_tree(divided.position, defs, divided.battle, 0);
    for (const auto& c : blocked.candidates)
        expect(c.anticipated_counter.to_tile != 34 || c.anticipated_counter.actor_unit_id == 0,
               "A visible enemy across impassable tiles must never bind a route to our city");
    expect(trace.chosen()->execution_bindings.find("ply2:") != std::string::npos &&
               trace.chosen()->execution_bindings.find("ply3:") != std::string::npos,
           "Chosen candidate must format Ply 2 and Ply 3 execution bindings");
}

void test_reconnaissance_fog_of_war_and_uncertainty(const CombatDefinitions& defs) {
    // Deep-rear enemy force at tile 47 (col 23, row 1, Sector 2) is 13+ hexes away from friendly city at tile 34
    // (col 10, row 1, Sector 1): must NOT be omnisciently visible until a friendly scout enters recon range.
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 4, 0, 1);  // Sector 1 friendly capital (col 10, row 1)
    place_city(s, 0, 40, 2, -1, 2); // Sector 2 friendly rear town (col 16, row 1, dist 7 from col 23)
    place_unit(s, 0, 33, 0, 180, 1);
    place_unit(s, 1, 47, 0, 280, 2); // Deep enemy rear unit at col 23, row 1 (dist 7 from tile 40 -> shadow only, 0 direct)

    const auto blind_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const TheaterSummary* sec2_blind = nullptr;
    for (const auto& sum : blind_trace.summaries) {
        if (sum.sector == 2) sec2_blind = &sum;
    }
    expect(sec2_blind != nullptr, "Expected Sector 2 summary");
    expect(sec2_blind->observed_enemy_units == 0 && sec2_blind->estimated_enemy_threat == 0 && sec2_blind->intel_confidence < 100,
           "Enemy unit outside direct recon radius must not be counted as directly observed (intel_confidence < 100)");

    // Now move enemy unit even deeper (or remove tile 40 city and place a friendly tile at 41 without building/unit)
    auto deep = make_multi_theater_state(true);
    place_city(deep, 0, 25, 4, 0, 0);  // col 1, row 1
    place_unit(deep, 0, 33, 0, 180, 1); // col 9, row 1 (dist 14 from tile 47)
    deep.position.tiles[42].country = 0;
    deep.position.countries.at(0).territory_order.push_back(42);
    place_unit(deep, 1, 47, 0, 280, 2); // col 23, row 1 (dist 14 > shadow_radius 8 -> strictly hidden in deep rear!)

    const auto deep_trace = evaluate_theater_joint_tree(deep.position, defs, deep.battle, 0);
    for (const auto& sum : deep_trace.summaries) {
        expect(sum.observed_enemy_units == 0 && sum.enemy_units == 0,
               "Deep-rear enemy unit beyond shadow radius must remain completely invisible to build_sector_summaries");
    }

    // Deploy a cavalry scout (definition 1, movement 4, direct_radius 6) at tile 42 (col 18, row 1, dist 5 from tile 47):
    place_unit(deep, 0, 42, 1, 160, 2);
    const auto scouted_trace = apply_theater_joint_plan(deep.position, defs, deep.battle, 0);
    const TheaterSummary* sec2_scouted = nullptr;
    for (const auto& sum : scouted_trace.summaries) {
        if (sum.sector == 2) sec2_scouted = &sum;
    }
    expect(sec2_scouted != nullptr && sec2_scouted->observed_enemy_units == 1 &&
               sec2_scouted->enemy_threat == 280 && sec2_scouted->intel_confidence == 100,
           "Cavalry scout within direct recon radius must reveal exact enemy unit and restore 100% intel confidence");
    // The scout retreats. Only the observation already made may influence the next review.
    deep.position.tiles[42].unit.reset();
    place_city(deep, 0, 40, 2, -1, 2);
    ++deep.battle.round;
    const auto saved = encode_game_save(deep, 3, defs);
    const auto restored = decode_game_save(saved, deep.content_id, defs);
    auto hidden = restored.state;
    const auto before = evaluate_theater_joint_tree(hidden.position, defs, hidden.battle, 0);
    expect(before.contacts.size() == 1 && before.contacts.begin()->second.strength == 280,
           "Last sighting must survive save/load");
    hidden.position.tiles[47].unit->strength = 1;
    const auto after = evaluate_theater_joint_tree(hidden.position, defs, hidden.battle, 0);
    expect(before.summaries == after.summaries && before.candidates == after.candidates &&
               before.contacts == after.contacts, "Unseen strength changes must not reach any forecast");
    expect(std::any_of(after.summaries.begin(), after.summaries.end(), [](const auto& sector) {
        return sector.estimated_enemy_threat > 0 && sector.observed_enemy_units == 0;
    }), "An unseen last-known contact must contribute uncertainty");
    // Apply the decision on each copy. The stored orders must also be independent
    // of the hidden enemy's current strength, including after a cold restore.
    auto strong = restored.state;
    auto weak = hidden;
    (void)apply_theater_joint_plan(strong.position, defs, strong.battle, 0);
    (void)apply_theater_joint_plan(weak.position, defs, weak.battle, 0);
    const auto& orders = strong.position.countries.at(0).theater_directives;
    expect(!orders.empty() && orders == weak.position.countries.at(0).theater_directives,
           "Identical sightings and memory must yield identical committed orders");

    // Now review from the opponent's seat. The hidden friendly formation and
    // its exact strength must not leak through the other country's perspective.
    auto enemy_view = restored.state;
    auto altered = enemy_view;
    altered.position.tiles[33].unit->strength = 1;
    const auto enemy_before = apply_theater_joint_plan(enemy_view.position, defs, enemy_view.battle, 1);
    const auto enemy_after = apply_theater_joint_plan(altered.position, defs, altered.battle, 1);
    expect(!enemy_before.candidates.empty() && enemy_before.candidates == enemy_after.candidates &&
           enemy_view.position.countries.at(1).theater_directives == altered.position.countries.at(1).theater_directives,
           "The opposing country's own review must use its own sightings");
    hidden.battle.round += 5;
    expect(evaluate_theater_joint_tree(hidden.position, defs, hidden.battle, 0).contacts.empty(),
           "Expired observations must stop contributing");
    place_unit(deep, 0, 42, 1, 160, 2);
    deep.position.tiles[47].unit.reset();
    expect(evaluate_theater_joint_tree(deep.position, defs, deep.battle, 0).contacts.empty(),
           "Reobserving an empty tile must invalidate its old sighting");
}

} // namespace

int main() {
    try {
        const auto defs = make_defs();
        test_multi_reserve_cross_theater_allocation(defs);
        test_single_reserve_contention_scenario(defs);
        test_player_sovereignty_and_reactive_replan(defs);
        test_node_budget_exhaustion_fallback(defs);
        test_save_roundtrip_and_invariants(defs);
        test_forward_rollout_flank_risk_and_counteraction(defs);
        test_reconnaissance_fog_of_war_and_uncertainty(defs);
        std::cout << "All 7 theater joint coordination tree tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
