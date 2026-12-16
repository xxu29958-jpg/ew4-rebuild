#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_oep_tactics.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/theater_belief.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/supply_projection.hpp"
#include "rules/territory.hpp"
#include "rules/movement_action.hpp"
#include "rules/unit_turn.hpp"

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
    d.construction_avoid[0] = {10, 15, 20, 25, 30, 35};
    d.construction_avoid[3] = {5, 10, 15};
    d.construction_maximum_level[0] = 6;
    d.construction_maximum_level[3] = 3;
    d.construction_recruits[0] = {{{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}}, {{0, 0}}};
    d.construction_recruits[3] = {{}, {}, {}};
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

// Restoring one link is a condition, not a commitment to issue the order.
int interruption(const runtime::GameState& state, const CombatDefinitions& defs, bool searching = true) {
    using namespace theater_joint_detail;
    const CandidateDecision active(0, searching);
    const auto& b = state.position;
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto belief = build_theater_belief_state(b, defs, state.battle, 0, vis);
    const auto pool = collect_reserve_pool(b, defs, 0, vis, b.countries.at(0).theater_directives);
    theater_search::ReachabilityCache cache(b, defs, vis, JointSearchConfig{}.reserve_reach_turns);
    const auto links = theater_connectivity(b);
    const auto summaries = build_sector_summaries(b, defs, state.battle, 0, pool, vis, belief, cache, *links);
    for (const auto& sec : summaries)
        if (sec.summary.sector == 1) return sec.has_interrupted_link ? sec.interrupted_link_tile : -1;
    throw std::logic_error("No summary for the affected sector");
}

void test_reconnection(CombatDefinitions defs) {
    defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    // Two visible cuts at distance two. From 10 the first incoming
    // route via 11 crosses water. The route via 34 costs one less.
    auto s = make_multi_theater_state();
    auto& b = s.position;
    for (auto& t : b.tiles) t.active = false;
    for (int i : {9, 10, 11, 34, 35, 36, 37, 38}) b.tiles[i].active = true;
    place_city(s, 0, 9, 2);
    place_city(s, 0, 38, 2);
    place_unit(s, 0, 35, 0, 130, 1);
    for (int i : {10, 37}) {
        b.tiles[i].country = 1;
        b.countries.at(1).territory_order.push_back(i);
    }
    b.tiles[11].river_edges = 1 << 1;
    b.tiles[35].river_edges = 1 << 4;
    settle_theater_support(b, defs, 0);
    expect(b.tiles[35].unit->turns_isolated == 1, "Both routes must start closed");
    for (int cut : {10, 37}) {
        auto copy = b;
        change_territory_owner(copy, cut, 0);
        settle_theater_support(copy, defs, 0);
        expect(copy.tiles[35].unit->supply_cost == 3, "Equal restoration costs did not reach settlement");
    }
    const int first = interruption(s, defs);
    b.tiles[34].active = false;
    const int second = interruption(s, defs);
    // Working hub on the formation's own tile. Last turn's isolation
    // marker alone cannot prove there is still a cut.
    place_city(s, 0, 35, 2);
    const int third = interruption(s, defs);
    auto copy = b;
    settle_theater_support(copy, defs, 0);
    expect(copy.tiles[35].unit->supply_cost == 0, "Home hub must supply its own tile");
    if (CandidateDecision::built) {
        expect(first == 10 && second == 37, "First arrival changed the cost tie or ignored a cheaper cut");
        expect(third < 0, "Stale isolation suppressed a live source on the target");
    }

    // A transit treaty grants passage, not sight. Keep the visible cut and
    // public hub fixed as a hidden fire moves onto the route.
    auto f = make_multi_theater_state();
    auto& world = f.position;
    for (auto& t : world.tiles) t.active = false;
    for (int i = 27; i <= 34; ++i) world.tiles[i].active = true;
    world.tiles[47].active = true;
    world.countries.emplace(2, CombatCountrySnapshot{3, true, 0.0f});
    world.diplomacy[{0, 1}].status = DiplomaticStatus::war;
    world.diplomacy[{0, 2}].status = DiplomaticStatus::military_access;
    world.diplomacy[{1, 2}].status = DiplomaticStatus::neutral;
    place_city(f, 0, 47, 2);
    place_city(f, 2, 27, 2);
    place_unit(f, 0, 34, 0, 125, 1);
    world.tiles[32].country = 1;
    world.countries.at(1).territory_order.push_back(32);
    settle_theater_support(world, defs, 0);
    const auto sight = compute_theater_visibility(world, defs, 0);
    expect(!sight.at(27) && !sight.at(28) && sight.at(30) && sight.at(32), "Invalid treaty sight boundary");
    const int ordinary = interruption(f, defs);
    world.tiles[28].fire = 2;
    const int hidden = interruption(f, defs);
    const int outside_search = interruption(f, defs, false);
    world.tiles[28].fire = 0;
    world.tiles[27].industry_disrupted = true;
    const int hidden_hub = interruption(f, defs);
    world.tiles[27].industry_disrupted = false;
    world.tiles[30].fire = 2;
    const int visible = interruption(f, defs);
    if (CandidateDecision::built) {
        expect(ordinary == 32 && hidden == ordinary && hidden_hub == ordinary,
               "Unobserved events changed reconnection candidates");
        expect(outside_search == ordinary, "Feature collection used an unauthorized field");
        expect(visible < 0, "An observed fire must still close a route");
    }
}

void test_joint_clearance_conditions(const CombatDefinitions& defs) {
    // Two adjacent screeners. Removing either one does not remove the other.
    auto s = make_multi_theater_state();
    auto& b = s.position;
    for (auto& tile : b.tiles) tile.active = false;
    for (int i = 27; i <= 35; ++i) b.tiles[i].active = true;
    b.tiles[10].active = b.tiles[58].active = true;
    place_city(s, 0, 27, 2);
    place_unit(s, 0, 35, 0, 125, 1);
    place_unit(s, 1, 10, 0, 130, 0);
    place_unit(s, 1, 58, 0, 130, 0);
    auto compare = [&](const CombatSnapshot& board, int target, int expected, int best) {
        const auto vis = compute_theater_visibility(board, defs, 0);
        const auto rows = supply::estimate_restorations(board, defs, 0, vis, target);
        expect(rows.front().clear_tile < 0 && rows.front().cost < 0, "Control route unexpectedly open");
        expect(static_cast<int>(rows.size()) == expected + 1, "A visible alternative vanished");
        for (auto [cut, cost] : rows) {
            auto copy = board;
            if (cut >= 0) {
                copy.tiles[cut].unit.reset();
                change_territory_owner(copy, cut, 0);
            }
            settle_theater_support(copy, defs, 0);
            expect(copy.tiles[target].unit->supply_cost == cost, "Joint condition differed from settlement");
            expect((cost >= 0) == (cut >= 0 && cut == best), "A single removal bypassed another obstacle");
        }
    };
    compare(b, 35, 2, -1);
    b.tiles[58].unit.reset();
    compare(b, 35, 2, 10);

    // Removing a hostile guest does not grant a right of passage through
    // a neutral host. Nothing here instructs the guest to leave.
    auto guest = make_multi_theater_state();
    auto& neutral = guest.position;
    for (auto& t : neutral.tiles) t.active = false;
    for (int i = 32; i <= 35; ++i) neutral.tiles[i].active = true;
    neutral.countries.emplace(2, CombatCountrySnapshot{3, true, 0.0f});
    neutral.diplomacy[{0, 1}].status = DiplomaticStatus::war;
    neutral.diplomacy[{0, 2}].status = DiplomaticStatus::neutral;
    neutral.diplomacy[{1, 2}].status = DiplomaticStatus::allied;
    place_city(guest, 0, 32, 2);
    place_unit(guest, 0, 35, 0, 120, 1);
    place_unit(guest, 2, 34, 0, 125, 0);
    set_guest_country(neutral, 34, 1);
    const auto sight = compute_theater_visibility(neutral, defs, 0);
    const auto options = supply::estimate_restorations(neutral, defs, 0, sight, 35);
    expect(options.size() == 2 && options.back().clear_tile == 34 && options.back().cost < 0,
           "A departing guest granted passage through the host");
    neutral.tiles[34].unit.reset();
    set_guest_country(neutral, 34, std::nullopt);
    settle_theater_support(neutral, defs, 0);
    expect(neutral.tiles[35].unit->supply_cost < 0, "The host should still deny passage");
    neutral.diplomacy[{0, 2}].status = DiplomaticStatus::military_access;
    settle_theater_support(neutral, defs, 0);
    expect(neutral.tiles[35].unit->supply_cost == 3, "Transit treaty failed to open the route");

    // Two damaged docks still allow transit, neither is an active source.
    auto c = make_multi_theater_state();
    auto& coast = c.position;
    for (auto& tile : coast.tiles) tile.active = false;
    for (int i = 30; i <= 35; ++i) coast.tiles[i].active = true;
    place_city(c, 0, 30, 2);
    place_unit(c, 0, 35, 0, 125, 1);
    for (int dock : {31, 33}) {
        place_city(c, 0, dock, 2);
        coast.tiles[dock].construction->type = 3;
        coast.tiles[dock].industry_disrupted = true;
        coast.tiles[dock].terrain_id = 1;
    }
    coast.tiles[32].terrain_id = 1;
    change_territory_owner(coast, 34, 1);
    compare(coast, 35, 1, 34);
    coast.tiles[32].sea_blocked_edges = 1;
    compare(coast, 35, 1, -1);
    coast.tiles[32].sea_blocked_edges = 0;
    coast.tiles[31].construction.reset();
    compare(coast, 35, 1, -1);
}

void test_multiple_condition_batches(const CombatDefinitions& defs) {
    // Exactly one way through, after more than 64 other visible, legal
    // interventions. The centre has a unique length-eight horizontal route.
    auto s = make_multi_theater_state();
    auto& b = s.position;
    b.grid = {24, 24, true};
    b.tiles.resize(576);
    b.geographic_sectors.resize(576, 1);
    constexpr int target = 12 * 24 + 2;
    int hub = target;
    for (int k = 0; k < 8; ++k) hub = b.grid.neighbors(hub)[3];
    const int cut = b.grid.neighbors(hub)[0];
    for (int i = 0; i < 576; ++i) {
        b.tiles[i].active = true;
        if (b.grid.distance(i, target) <= 8 &&
            (i == cut || b.grid.distance(i, hub) + b.grid.distance(i, target) != 8))
            change_territory_owner(b, i, 1);
    }
    place_city(s, 0, hub, 2);
    place_unit(s, 0, target, 0, 120, 1);
    const std::vector<std::uint8_t> observation(b.tiles.size(), 1);
    const auto rows = supply::estimate_restorations(b, defs, 0, observation, target);
    expect(rows.size() == b.countries.at(1).territory_order.size() + 1, "Batched proposal count changed");
    std::set<int> seen;
    int hit = -1;
    for (auto row : rows) {
        expect(seen.insert(row.clear_tile).second, "A candidate identity was duplicated");
        if (row.cost < 0) continue;
        expect(row.clear_tile == cut && row.cost == 8, "A different condition unlocked the gate");
        hit = static_cast<int>(seen.size()) - 1;
    }
    expect(hit >= 64, "The only opening beyond the first batch was lost");
    change_territory_owner(b, cut, 0);
    settle_theater_support(b, defs, 0);
    expect(b.tiles[target].unit->supply_cost == 8, "Wrapped route did not settle");
    bool rejected = false;
    try { supply::estimate_restorations(b, defs, 0, {}, target); }
    catch (const std::invalid_argument&) { rejected = true; }
    expect(rejected, "An incomplete observation silently closed all options");
}

void test_tied_national_lead(const CombatDefinitions& defs) {
    using namespace theater_joint_detail;
    const CandidateDecision enabled(0, true);
    auto s = make_multi_theater_state();
    s.battle.round = 2;
    JointCandidate first;
    for (int i = 0; i < 3; ++i) {
        const int tile = s.battle.command_centers[i];
        place_city(s, 0, tile, 2);
        place_unit(s, 0, tile, 0, 160, i);
        first.directives.push_back(TheaterDirective{i, FrontMission::defend, tile, i < 2 ? 90 : 50, {}, 1, 2, {}});
    }
    place_city(s, 1, 7, 2);
    place_unit(s, 1, 7, 0, 140, 0);
    auto second = first;
    std::swap(second.directives[0], second.directives[1]);
    auto alias = first;
    alias.label = "same binding";
    std::swap(alias.directives[1], alias.directives[2]);
    const auto ab = commitment_signature(first);
    const auto ba = commitment_signature(second);
    expect(ab != ba && ab == commitment_signature(alias), "Identity must preserve the first tied national order");
    auto no_tie = first;
    no_tie.directives[1].priority -= 1;
    auto reversed = no_tie;
    std::reverse(reversed.directives.begin(), reversed.directives.end());
    expect(commitment_signature(no_tie) == commitment_signature(reversed),
           "A uniquely ranked leader cannot depend on directive storage order");
    const auto unique = theater_search::deduplicate_root_candidates({first, alias, second});
    expect(unique.size() == 2, "Generated proposals must retain both national fronts");
    const auto committed = [&](const JointDecisionTrace& trace) {
        auto copy = s.position;
        commit_theater_joint_candidate(copy, defs, s.battle, 0, trace);
        const auto& nation = copy.countries.at(0);
        expect(nation.theater_directives.size() == 3, "All three sector directives must be committed");
        return std::pair{nation.front.sector, nation.front.target};
    };
    const auto batch = evaluate_theater_joint_batch(s.position, defs, s.battle, 0, false,
        {{{first}, 1}, {{second}, 1}, {{first, second}, 2}, {{second, first}, 2}, {{first, alias, second}, 3}});
    const auto& logs = batch.supplied;
    expect(committed(logs[0]) == std::pair{0, 26} && committed(logs[1]) == std::pair{1, 35},
           "Standalone proposals must bind different national targets");
    if constexpr (!CandidateDecision::built) return;
    const auto compare = [&](const JointDecisionTrace& a, const JointDecisionTrace& b) {
        expect(a.chosen() && b.chosen() && a.nodes_evaluated == b.nodes_evaluated &&
               a.nodes_evaluated <= 96 && a.screen_nodes_spent == 2 && b.screen_nodes_spent == 2 &&
               committed(a) == committed(b), "Reordering a pool changed the budget or national order");
        for (const auto& x : a.candidates) {
            const auto it = std::ranges::find_if(b.candidates, [&](const auto& y) {
                return y.feasible && commitment_signature(x) == commitment_signature(y);
            });
            expect(x.feasible && x.nodes_evaluated > 0 && it != b.candidates.end() &&
                   static_cast<const search::Assessment&>(*it) == static_cast<const search::Assessment&>(x),
                   "Allocation, sampling or score depends on tied proposal order");
        }
    };
    compare(logs[2], logs[3]);
    compare(logs[2], logs[4]);
    const auto& filtered = logs[4].candidates.at(1);
    expect(!filtered.feasible && filtered.nodes_evaluated == 0 && filtered.infeasibility_reason == "duplicate_proposal",
           "Non-leading order must not buy another root");
}

void test_public_connectivity_reuse() {
    CombatSnapshot board{};
    board.grid = {4, 1};
    board.tiles.resize(4);
    for (auto& t : board.tiles) t.active = true;
    board.tiles[1].terrain_id = board.tiles[2].terrain_id = 1;
    const auto open = theater_connectivity(board);
    auto other = board;
    other.tiles[0].terrain_id = 257;
    other.tiles[0].movement_cost = 9;
    other.tiles[0].river_edges = 1;
    other.tiles[2].country = 9;
    other.tiles[2].unit = CombatUnitSnapshot{};
    other.geographic_sectors = {1, 1, 0, 0};
    expect(theater_connectivity(other) == open, "Only component inputs should invalidate connectivity");
    expect(open->land[0] != open->land[3] && open->sea.comp[1] == open->sea.comp[2], "Open geometry");

    board.tiles[2].sea_blocked_edges = 1 << 3;
    const auto directed = theater_connectivity(board);
    expect(directed->sea.has_asymmetric && !sea_can_reach_tile(board, directed->sea, 1, 2) &&
               sea_can_reach_tile(board, directed->sea, 2, 1), "One-way sea entry was reused as open");
    board.tiles[1].sea_blocked_edges = 1;
    const auto closed = theater_connectivity(board);
    expect(closed->sea.comp == directed->sea.comp && !closed->sea.has_asymmetric &&
               !sea_can_reach_tile(board, closed->sea, 2, 1), "Second closure retained directed entry");
    board.grid.wrap_east_west = true;
    const auto wrapped = theater_connectivity(board);
    expect(wrapped->land[0] == wrapped->land[3], "Wrap did not connect opposite coasts");
    board.tiles[2].terrain_id = 257;
    const auto dry = theater_connectivity(board);
    expect(dry->land[2] == dry->land[3] && dry->sea.comp[2] == -1, "Truncated terrain reused water");
    board.tiles[2].active = false;
    const auto inactive = theater_connectivity(board);
    expect(inactive->land[2] == -1, "Deactivated tile retained a land component");
    board.grid = {2, 2, true};
    const auto reshaped = theater_connectivity(board);
    expect(reshaped != inactive && reshaped->land == compute_dry_land_components(board) &&
               reshaped->sea.comp == compute_sea_topology(board).comp, "Same-size map reshaped");
    expect(open->land[0] != open->land[3] && open->sea.comp[1] == open->sea.comp[2] &&
               directed->sea.has_asymmetric, "A later map mutated a live decision's geometry");
}

void test_transport_capable_land_formations(const CombatDefinitions& defs) {
    const CandidateDecision scope(0, true);
    // The same directive, first with a plain infantryman, then with transport
    // unlocked. A nearer formation at sea and a player unit must not count.
    auto s = make_multi_theater_state(false);
    auto& b = s.position;
    place_city(s, 0, 33, 2);
    place_city(s, 1, 38, 2);
    place_unit(s, 0, 35, 0, 160, 1);
    place_unit(s, 0, 36, 0, 160, 1);
    b.tiles[36].terrain_id = 1;
    b.tiles[36].unit->transported = true;
    place_unit(s, 0, 37, 0, 160, 0);
    auto& prior = b.countries.at(0).front;
    prior.mission = FrontMission::advance;
    prior.target = 38;
    prior.sector = 1;
    prior.approach = 4;
    prior.stalled = 2;
    prior.reviewed_round = 1;
    s.battle.round = 2;
    JointCandidate intent;
    intent.directives.push_back(TheaterDirective{1, FrontMission::advance, 38, 60, {}, 1, 2, {}});
    const auto commit = [&](bool transport, bool hold_distance = false) {
        auto copy = s;
        copy.position.tiles[35].unit->transported = transport;
        if (hold_distance) copy.position.countries.at(0).front.approach = b.grid.distance(35, 38);
        commit_theater_joint_candidate(copy.position, defs, copy.battle, 0, {}, &intent);
        const auto& order = copy.position.countries.at(0).front;
        expect(order.reviewed_round == 2 && order.target == 38, "Fixed advance was not committed");
        return order;
    };
    const auto plain = commit(false);
    const auto equipped = commit(true);
    expect(plain.approach == b.grid.distance(35, 38) && plain.stalled == 0,
           "Approach counted a player formation or a unit still at sea");

    auto advisor = make_multi_theater_state(false);
    place_city(advisor, 0, 24, 2);
    place_city(advisor, 1, 29, 2);
    place_unit(advisor, 0, 26, 0, 160, 0);
    const auto advise = [&] { return plan_player_sector_front(advisor.position, defs, advisor.battle, 0); };
    const auto foot = advise();
    advisor.position.tiles[26].unit->transported = true;
    const auto land = advise();
    advisor.position.tiles[26].terrain_id = 1;
    const auto sea = advise();
    expect(foot.target == 29 && foot.mission == FrontMission::advance && sea.target != 29,
           "Inland advisor control confused land and sea");

    // Single land corridor with a visible cut. A stronger isolated unit at
    // sea must not displace the land formation during the strongest-unit scan.
    auto cut = make_multi_theater_state();
    auto& board = cut.position;
    for (auto& tile : board.tiles) tile.active = false;
    for (int tile : {33, 34, 35, 36, 37, 38}) board.tiles[tile].active = true;
    place_city(cut, 0, 33, 2);
    board.tiles[35].country = 1;
    board.countries.at(1).territory_order.push_back(35);
    place_unit(cut, 0, 37, 0, 130, 1);
    place_unit(cut, 0, 38, 0, 180, 1);
    board.tiles[38].terrain_id = 1;
    board.tiles[38].unit->transported = true;
    settle_theater_support(board, defs, 0);
    expect(board.tiles[37].unit->turns_isolated && board.tiles[38].unit->turns_isolated,
           "Supply fixture did not isolate both formations");
    const auto detects_cut = [&] {
        const auto trace = evaluate_theater_joint_tree(board, defs, cut.battle, 0);
        return std::any_of(trace.summaries.begin(), trace.summaries.end(), [](const auto& sec) {
            return sec.sector == 1 && sec.suggested_mission == FrontMission::restore_supply && sec.target_tile == 35;
        });
    };
    expect(detects_cut(), "Plain land unit did not expose the supply cut");
    board.tiles[37].unit->transported = true;
    const bool equipped_cut = detects_cut();
    board.tiles[35].country.reset();
    board.countries.at(1).territory_order.clear();
    settle_theater_support(board, defs, 0);
    expect(board.tiles[37].unit->supply_cost == 4 && !board.tiles[37].unit->turns_isolated && !detects_cut(),
           "Opening the corridor did not retire the land supply objective");

    if (CandidateDecision::built) {
        expect(equipped.approach == plain.approach && equipped.stalled == 0,
               "Transport on land erased real advance progress");
        expect(commit(true, true).stalled == prior.stalled + 1,
               "Unchanged distance must still advance the stall counter");
        expect(land.target == foot.target && land.approach == foot.approach && land.mission == foot.mission,
               "Transport on land hid an inland objective from the advisor");
        expect(equipped_cut, "Transport on land hid a visible supply cut");
    } else {
        expect(equipped.approach == b.grid.tile_count() && land.target != foot.target && !equipped_cut,
               "The disabled reference build changed its treatment of transport");
    }
}

void test_reserve_probe_budget(const CombatDefinitions& defs) {
    using namespace theater_search;
    auto state = make_multi_theater_state();
    auto& board = state.position;
    std::vector<std::uint8_t> visible(board.tiles.size(), 1);
    std::vector<ReserveUnit> pool;
    auto add = [&](int tile, int score) {
        const auto id = place_unit(state, 0, tile, 0, 100, 1);
        pool.push_back({tile, id, 1, ArmyCategory::infantry, 100, 8, false, score});
        return id;
    };
    auto pick = [&](int seat, std::size_t limit, std::set<std::uint64_t> used = {}) {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = seat;
        trial.ai_ablation.operator_trial.reclaim_radius_probes = seat >= 0;
        ReachabilityCache cache(board, trial, visible, 4);
        theater_joint_detail::ReserveBackfill fill;
        auto picked = theater_joint_detail::pick_reachable_reserves(board, pool, cache, 0, 1, limit, used, &trial, 0, &fill);
        fill.claim(1, 0, picked, used, pool.size());
        return picked;
    };

    // All first twenty units are beyond even the optimistic distance bound.
    for (int row = 0; row < 4; ++row)
        for (int x = 19; x <= 23; ++x) add(24 * row + x, 200);
    const auto near = add(1, 100);
    const auto second = add(24, 80);
    expect(pick(-1, 1).empty() && pick(1, 1).empty(), "probe correction must stay seat-local and opt-in");
    expect(pick(0, 1) == std::vector<std::uint64_t>{near}, "distance rejections crowded out a reachable reserve");
    expect(pick(0, 1, {near}) == std::vector<std::uint64_t>{second}, "probe reused an existing commitment");
    {
        auto trial = defs;
        trial.ai_ablation.operator_trial.seat = 0;
        trial.ai_ablation.operator_trial.reclaim_radius_probes = true;
        ReachabilityCache cache(board, trial, visible, 4);
        std::set<std::uint64_t> used;
        theater_joint_detail::ReserveBackfill fill;
        using theater_joint_detail::pick_reachable_reserves;
        expect(pick_reachable_reserves(board, pool, cache, 0, 1, 1, used, &trial, 0).empty(),
               "varying an observed objective must keep the original target search");
        auto first = pick_reachable_reserves(board, pool, cache, 0, 1, 2, used, &trial, 0, &fill);
        expect(first.empty() && used.empty() && fill.extras.size() == 2, "early fill displaced later sectors");
        fill.claim(1, 2, first, used, pool.size());
        expect(used.empty(), "a different issued target cannot claim a spare");
        used.insert(near);
        first.push_back(near);
        fill.claim(1, 0, first, used, 1);
        expect(first.size() == 1, "backfill consumed an operational reserve");
        first.clear(); // near is the sister theater's only original responder.
        fill.claim(1, 0, first, used, pool.size());
        expect(first == std::vector<std::uint64_t>{second}, "backfill stole a sister theater's original assignment");
    }
    board.tiles[1].unit->behavior = 3;
    expect(pick(0, 1) == std::vector<std::uint64_t>{second}, "extra probes must not dispatch stationary guards");
    board.tiles[1].unit->behavior = 0;
    place_unit(state, 0, 18, 0, 100, 1);
    ReachabilityCache dry(board, defs, visible, 4);
    expect(!dry.beyond_march_radius(18, 0) && dry.beyond_march_radius(19, 0),
           "radius applies only to a visible mobile source beyond its bound");
    board.tiles[19].unit->transported = true;
    ReachabilityCache sea(board, defs, visible, 4);
    expect(!sea.beyond_march_radius(19, 0), "embarked units must retain the sea movement bound");
    board.tiles[19].unit->transported = false;
    board.tiles[18].movement_cost = 0;
    expect(pick(0, 1).empty(), "zero terrain cost does not certify distance rejection");

    // Twenty failed in-range routes spend the entire budget. An isolated
    // first choice is not evidence that pathfinding was free.
    state = make_multi_theater_state();
    pool.clear();
    for (int row = 0; row < 4; ++row) {
        board.tiles[row * 24 + 2].active = false;
        for (int x = 3; x <= 7; ++x) add(24 * row + x, 200);
    }
    add(1, 100);
    expect(pick(0, 1).empty(), "a blocked path must still cost a probe");
    // One refunded test cannot pay for another failed path and a success.
    pool[19].score_weight = 150;
    add(23, 300);
    expect(pick(0, 1).empty(), "one radius miss funded two in-range probes");

    state = make_multi_theater_state();
    pool.clear();
    for (int x = 1; x <= 9; ++x) add(x, 100);
    const auto original = pick(-1, 9);
    expect(original.size() == 9 && pick(0, 9) == original, "six is a stopping hint, not a hard reserve cap");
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

void test_naval_order_filter(const CombatDefinitions& defs) {
    if (!CandidateDecision::built) return;
    const CandidateDecision enabled(0, true);
    auto state = make_multi_theater_state();
    auto& board = state.position;
    for (int t = 33; t <= 39; ++t) board.tiles[t].terrain_id = 1;
    for (int port : {33, 39}) {
        place_city(state, 1, port, 1);
        board.tiles[port].construction->type = 3;
    }
    place_unit(state, 0, 36, 2, 200, 1);
    board.tiles[36].unit->movement = 1;
    std::vector<std::uint8_t> visible(board.tiles.size(), 1);
    auto options = [&](int target) {
        PlatformRandom rng(43);
        const auto before = rng.state();
        const auto routes = query_ai_strategic_candidates(
            board, defs, 0, 36, state.bounds, {-1, 0, 0, true, target}, rng, visible);
        expect(rng.state() == before, "naval order consumed randomness");
        return routes;
    };
    // Whichever equal route wins the original tie, defend the opposite side.
    const auto direct = options(-1);
    expect(direct.size() == 1 && (direct.front().first == 35 || direct.front().first == 37),
           "two nearby ports require a single legal first step");
    const int other = direct.front().first == 35 ? 37 : 35;
    const auto within_order = options(other);
    expect(within_order.size() == 1 && within_order.front().first == other &&
               within_order.front().score == direct.front().score, "guarded route suppressed a compatible tie");
    expect(options(direct.front().first) == direct, "compatible winner changed");
    expect(options(36).empty(), "both routes leave the order");
    board.tiles[31].terrain_id = 1;
    visible[31] = 0;
    place_unit(state, 1, 31, 2, 200, 1);
    expect(options(other) == within_order, "unseen ship altered fleet deployment");
    {
        const CandidateDecision disabled(0, false);
        expect(options(other) == direct, "changed the historical fleet selector");
    }
    CombatSnapshot line;
    line.grid = {25, 1, false};
    line.tiles.resize(25);
    line.city_industry = true;
    expect(march_leaves_directive(line, 0, 22, 23, 0, true) &&
               !march_leaves_directive(line, 0, 23, 24, 0, true),
           "changed the 22-tile order boundary");
    expect(!march_leaves_directive(board, 0, 36, 33, 39, true),
           "capturing a hostile port must remain possible");
    board.tiles[33].construction.reset();
    expect(march_leaves_directive(board, 0, 36, 33, 39, true) &&
               !march_leaves_directive(board, 0, 36, 33, 39, false),
           "open water must use the current handoff policy");
}

void test_v33_tertiary_initiative_and_coastal_expedition_binding(const CombatDefinitions& base_defs) {
    auto defs = base_defs;
    // Index 2: warship (ArmyCategory::navy)
    defs.armies.push_back({14, ArmyCategory::navy, 0, 42, 48, 2, 1, 2, 200, 10, 5});
    defs.terrain_type_by_id[1] = 1;
    defs.terrain_penalties[1] = {0, 0, 0};
    defs.terrain_movement[1] = 2;

    test_naval_order_filter(defs);
    // A nearby regiment with transport can approach a coastal objective on
    // foot. The same hex distance across a strait still needs a crossing.
    if (CandidateDecision::built) {
        const CandidateDecision enabled(0, true);
        auto coast = make_multi_theater_state();
        place_city(coast, 0, 33, 2);
        place_city(coast, 1, 38, 2);
        const auto infantry = place_unit(coast, 0, 35, 0, 160, 1);
        coast.position.tiles[35].unit->transported = true;
        coast.position.tiles[37].terrain_id = 1;
        const auto escort = place_unit(coast, 0, 37, 2, 200, 1);
        JointCandidate fixed;
        fixed.directives.push_back(TheaterDirective{1, FrontMission::advance, 38, 60, {}});
        const auto bind = [&](bool strait, bool continuing) {
            auto copy = coast;
            if (strait)
                for (int row = 0; row < 4; ++row) copy.position.tiles[24 * row + 13].terrain_id = 1;
            auto& lead = copy.position.countries.at(0).front;
            if (continuing) {
                lead.target = 38;
                lead.mission = FrontMission::advance;
                lead.expedition_ship = escort;
                lead.expedition_transport = infantry;
            }
            commit_theater_joint_candidate(copy.position, defs, copy.battle, 0, {}, &fixed);
            expect(lead.target == 38 && lead.approach == 3, "Coast fixture lost the committed advance");
            return lead;
        };
        const auto local = bind(false, false);
        expect(!local.expedition_ship && !local.expedition_transport, "Nearby land approach tied up the fleet");
        for (const auto& crossing : {bind(true, false), bind(false, true)})
            expect(crossing.expedition_ship == escort && crossing.expedition_transport == infantry,
                   "Lost an overseas or continuing expedition");
        const auto prior = bind(false, true);
        auto& nation = coast.position.countries.at(0);
        auto& other = nation.theater_directives[0];
        other.sector = 0;
        other.mission = FrontMission::defend;
        other.target = 33;
        other.assigned_reserves = {escort, infantry};
        other.reserve_departures[escort] = 36;
        auto assign = [&] {
            FrontOrder next;
            next.mission = FrontMission::advance;
            next.target = 38;
            assign_overseas_expedition(coast.position, defs, 0, prior, next);
            return next;
        };
        // Preserve an already issued defensive move even when the escort was preferred last round.
        const auto defended = assign();
        expect(!defended.expedition_ship && !defended.expedition_transport &&
                   other.reserve_departures.at(escort) == 36, "expedition used another sector's reserves");
        {
            const CandidateDecision disabled(0, false);
            const auto historical = assign();
            expect(historical.expedition_ship == escort && historical.expedition_transport == infantry,
                   "changed the disabled expedition control");
        }
        other.mission = FrontMission::advance;
        other.target = 38;
        const auto shared = assign();
        expect(shared.expedition_ship == escort && shared.expedition_transport == infantry,
               "one coastal objective may coordinate ship and embarked troops");
        other.target = 33;
        coast.position.tiles[13].terrain_id = 1;
        const auto spare_ship = place_unit(coast, 0, 13, 2, 200, 1);
        const auto spare_transport = place_unit(coast, 0, 34, 0, 160, 1);
        coast.position.tiles[34].unit->transported = true;
        const auto reassigned = assign();
        expect(reassigned.expedition_ship == spare_ship && reassigned.expedition_transport == spare_transport,
               "expedition failed to consider uncommitted alternatives");
    }

    // 1. Multi-theater (3 active AI sectors: 0, 1, 2) local offensive initiative on separated tertiary sector
    auto tri = make_multi_theater_state(true);
    // Separate sector 2 across a sea channel (cols 16..18) so primary/secondary cannot strip sector 2's land corps!
    for (int r = 0; r < 4; ++r) {
        for (int c = 16; c <= 18; ++c) {
            tri.position.tiles[r * 24 + c].terrain_id = 1;
        }
    }
    place_city(tri, 0, 26, 4, 0, 1);  // primary Sector 0 capital (objective = 1)
    place_city(tri, 0, 35, 3, -1, 1); // secondary Sector 1 city (objective = 1)
    place_city(tri, 0, 44, 2, -1, 0); // tertiary/colonial Sector 2 city (col 20, row 1)
    place_unit(tri, 0, 27, 1, 210, 0);
    place_unit(tri, 0, 36, 1, 200, 1);
    place_unit(tri, 0, 45, 0, 180, 2); // strong unthreatened colonial infantry force in sector 2 (col 21, row 1)
    place_city(tri, 1, 29, 3, -1, 1);
    place_city(tri, 1, 38, 3, -1, 1);
    place_city(tri, 1, 47, 2, -1, 0);  // local enemy target in sector 2 (col 23, row 1, dist 2 from 45)

    const auto tri_trace = apply_theater_joint_plan(tri.position, defs, tri.battle, 0);
    expect(!tri_trace.fell_back_to_local && tri_trace.chosen() != nullptr,
           "3-sector AI nation must select a feasible joint COA");
    const auto& dirs = tri.position.countries.at(0).theater_directives;
    expect(dirs.size() == 3, "All 3 AI sectors must receive directives");
    expect(dirs.at(0).mission == FrontMission::advance &&
               dirs.at(2).mission == FrontMission::advance && dirs.at(2).target == 47,
           "Unthreatened tertiary/colonial sector with organic superiority must advance on local objective instead of freezing in defend");

    // 2. Coastal fleet directive_front_order & overseas expedition binding + save validation
    auto sea = make_multi_theater_state(true);
    // Convert middle channel columns 6..18 on rows 0..3 into sea (terrain_id = 1)
    for (int r = 0; r < 4; ++r) {
        for (int c = 6; c <= 18; ++c) {
            sea.position.tiles[r * 24 + c].terrain_id = 1;
        }
    }
    place_city(sea, 0, 26, 4, 0, 0);          // homeland inland capital (col 2, row 1)
    place_city(sea, 1, 19 + 1 * 24, 3, -1, 2); // hostile coastal city at col 19, row 1 (adjacent to sea col 18!)
    const int coastal_target = 19 + 1 * 24;
    const auto ship_id = place_unit(sea, 0, 17 + 1 * 24, 2, 200, 2); // warship on sea col 17, row 1 (dist 2 to target)
    const auto trans_id = place_unit(sea, 0, 16 + 1 * 24, 0, 160, 2); // embarked infantry on sea col 16, row 1
    sea.position.tiles[16 + 1 * 24].unit->transported = true;

    (void)apply_theater_joint_plan(sea.position, defs, sea.battle, 0);
    const auto& front = sea.position.countries.at(0).front;
    expect(front.mission == FrontMission::advance && front.target == coastal_target,
           "Overseas coastal city must become primary advance target");
    expect(front.expedition_ship == ship_id && front.expedition_transport == trans_id,
           "apply_theater_joint_plan must bind expedition_ship and expedition_transport for overseas coastal objective");

    const auto ship_order = directive_front_order(sea.position, defs, 0, *sea.position.tiles[17 + 1 * 24].unit);
    expect(ship_order.has_value() && ship_order->target == coastal_target &&
               ship_order->expedition_ship == ship_id,
           "directive_front_order must route warship to coastal target with expedition binding intact");

    // Verify inland target returns nullopt for non-expedition warship
    sea.position.countries.at(0).front.expedition_ship = 0;
    sea.position.countries.at(0).theater_directives.at(2).target = 26; // inland tile (no adjacent sea)
    const auto inland_ship_order = directive_front_order(sea.position, defs, 0, *sea.position.tiles[17 + 1 * 24].unit);
    expect(!inland_ship_order.has_value(), "Non-expedition warship must decline purely inland theater directive");

    // Restore valid expedition state and verify full save/load validation
    sea.position.countries.at(0).theater_directives.at(2).target = coastal_target;
    sea.position.countries.at(0).front.expedition_ship = ship_id;
    const auto saved = encode_game_save(sea, 5, defs);
    const auto restored = decode_game_save(saved, sea.content_id, defs);
    expect(restored.state.position.countries.at(0).front.expedition_ship == ship_id &&
               restored.state.position.countries.at(0).front.expedition_transport == trans_id,
           "Joint-tree overseas expedition bindings must roundtrip cleanly through game_save & save_validation");
}

void test_v33_sequential_halving_root_budget(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 10 + 1 * 24, 4, 0, 1);
    place_city(s, 0, 20 + 1 * 24, 3, -1, 2);
    place_city(s, 1, 13 + 1 * 24, 3, -1, 1);
    place_city(s, 1, 22 + 1 * 24, 3, -1, 2);
    place_unit(s, 0, 9 + 1 * 24, 0, 170, 1);
    place_unit(s, 0, 11 + 1 * 24, 1, 160, 1);
    place_unit(s, 0, 19 + 1 * 24, 0, 170, 2);
    place_unit(s, 0, 18 + 1 * 24, 1, 155, 2);
    place_unit(s, 1, 12 + 1 * 24, 0, 150, 1);
    place_unit(s, 1, 21 + 1 * 24, 0, 160, 2);

    JointSearchConfig tight{};
    tight.max_node_budget = 10;
    const auto sh_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, tight);
    expect(sh_trace.nodes_evaluated <= tight.max_node_budget && !sh_trace.fell_back_to_local,
           "Sequential Halving must stay strictly within tight node budget (10) without falling back");
    int screened_cnt = 0;
    int deepened_cnt = 0;
    for (const auto& c : sh_trace.candidates) {
        if (!c.feasible) continue;
        if (c.base_score != 0) ++screened_cnt;
        if (c.counteraction_kind != "ply1_screened" && !c.counteraction_kind.empty()) ++deepened_cnt;
    }
    expect(screened_cnt >= 5 && deepened_cnt >= 1 && deepened_cnt <= screened_cnt,
           "Phase-1 screening must evaluate >=5 COAs while Phase-2 halving concentrates adversarial lookahead on top survivors");

    JointSearchConfig default_cfg{};
    JointSearchConfig oracle_cfg{};
    oracle_cfg.max_node_budget = 768;
    const auto def_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, default_cfg);
    const auto ora_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, oracle_cfg);
    expect(def_trace.chosen() != nullptr && ora_trace.chosen() != nullptr,
           "Both 96-node and 768-node searches must select a valid root COA");
    const auto ora_of_def = std::find_if(ora_trace.candidates.begin(), ora_trace.candidates.end(),
                                         [&](const JointCandidate& c) { return c.id == def_trace.chosen_candidate_id; });
    expect(ora_of_def != ora_trace.candidates.end() &&
               (ora_trace.chosen()->total_score - ora_of_def->total_score) <= 5,
           "Default 96-node search must achieve near-zero simple regret (<=5 pts) under 768-node oracle");
    expect(def_trace.chosen()->directives.size() == ora_trace.chosen()->directives.size(),
           "Default 96-node search must cover the same active theaters as 768-node oracle");
    for (std::size_t i = 0; i < def_trace.chosen()->directives.size(); ++i) {
        expect(def_trace.chosen()->directives[i].sector == ora_trace.chosen()->directives[i].sector &&
                   def_trace.chosen()->directives[i].mission == ora_trace.chosen()->directives[i].mission &&
                   def_trace.chosen()->directives[i].target == ora_trace.chosen()->directives[i].target,
               "Default 96-node search must match 768-node oracle missions & targets on every theater");
    }

    // Clear asymmetric fixture (threatened capital + single central reserve): exact root COA ID must match 768-node oracle.
    auto asym = make_multi_theater_state(true);
    place_city(asym, 0, 10 + 1 * 24, 5, 0, 1);
    place_city(asym, 0, 20 + 1 * 24, 2, -1, 0);
    place_city(asym, 1, 22 + 1 * 24, 2, -1, 0);
    place_unit(asym, 0, 2 + 1 * 24, 1, 220, 0);
    place_unit(asym, 0, 10 + 1 * 24, 0, 150, 1);
    place_unit(asym, 1, 11 + 1 * 24, 0, 290, 1);
    place_unit(asym, 0, 19 + 1 * 24, 0, 170, 2);
    place_unit(asym, 1, 21 + 1 * 24, 0, 120, 2);
    const auto asym_def = evaluate_theater_joint_tree(asym.position, defs, asym.battle, 0, default_cfg);
    const auto asym_ora = evaluate_theater_joint_tree(asym.position, defs, asym.battle, 0, oracle_cfg);
    expect(asym_def.chosen() != nullptr && asym_ora.chosen() != nullptr,
           "Asymmetric fixture must produce valid chosen COAs at 96 and 768 budgets");
    const auto asym_ora_of_def = std::find_if(
        asym_ora.candidates.begin(), asym_ora.candidates.end(),
        [&](const JointCandidate& c) { return c.id == asym_def.chosen_candidate_id; });
    expect(asym_ora_of_def != asym_ora.candidates.end() &&
               (asym_ora.chosen()->total_score - asym_ora_of_def->total_score) <= 5,
           "Default 96-node search must achieve <=5 pt oracle regret on asymmetric threatened-capital fixture");
    expect(asym_def.chosen()->directives.size() == asym_ora.chosen()->directives.size(),
           "Asymmetric 96-node search must match oracle directive count");
    for (std::size_t i = 0; i < asym_def.chosen()->directives.size(); ++i) {
        expect(asym_def.chosen()->directives[i].sector == asym_ora.chosen()->directives[i].sector &&
                   asym_def.chosen()->directives[i].mission == asym_ora.chosen()->directives[i].mission &&
                   asym_def.chosen()->directives[i].target == asym_ora.chosen()->directives[i].target,
               "Asymmetric 96-node search must match oracle missions & targets on every theater");
    }
    const auto ply1_greedy = std::max_element(
        asym_def.candidates.begin(), asym_def.candidates.end(),
        [](const JointCandidate& a, const JointCandidate& b) { return a.base_score < b.base_score; });
    expect(ply1_greedy != asym_def.candidates.end() && asym_def.chosen_candidate_id != ply1_greedy->id &&
               asym_ora.chosen_candidate_id != ply1_greedy->id,
           "Both 96-node and 768-node SO-ISMCTS must reject higher-base_score Ply-1 greedy trap");

    // Unambiguous single-optimum fixture (overwhelmed capital in Sector 1, peaceful rear Sector 2):
    // 96-node default search must match 768-node oracle on exact chosen_candidate_id AND full directives (budget + reserves).
    auto clear_opt = make_multi_theater_state(true);
    place_city(clear_opt, 0, 10 + 1 * 24, 5, 0, 1);
    place_city(clear_opt, 0, 20 + 1 * 24, 2, -1, 0);
    place_unit(clear_opt, 0, 2 + 1 * 24, 1, 220, 0);
    place_unit(clear_opt, 0, 10 + 1 * 24, 0, 120, 1);
    place_unit(clear_opt, 1, 11 + 1 * 24, 0, 380, 1);
    place_unit(clear_opt, 0, 20 + 1 * 24, 0, 150, 2);
    const auto co_def = evaluate_theater_joint_tree(clear_opt.position, defs, clear_opt.battle, 0, default_cfg);
    const auto co_ora = evaluate_theater_joint_tree(clear_opt.position, defs, clear_opt.battle, 0, oracle_cfg);
    expect(co_def.chosen() != nullptr && co_ora.chosen() != nullptr &&
               co_def.chosen_candidate_id == co_ora.chosen_candidate_id &&
               co_def.chosen()->directives == co_ora.chosen()->directives,
           "Default 96-node search must match 768-node oracle on exact chosen_candidate_id and full directives on unambiguous fixture");
}

void test_v33_r5_cross_layer_fog_stall_rotation_and_historical_dice(const CombatDefinitions& defs) {
    // 1. 4-Layer Single-Belief-State Fog Invariance (National Diplomacy + Joint Tree + Theater Front + Unit Strategy):
    auto s = make_multi_theater_state(true);
    s.battle.round = 6;
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    place_city(s, 0, 26, 4, 0, 1);  // Sector 0 friendly capital (col 2, row 1)
    place_unit(s, 0, 27, 0, 180, 0); // Friendly infantry at col 3, row 1 (recon radius 4 -> sees up to col 7)
    place_city(s, 1, 44, 3, -1, 0); // Unobserved enemy city at col 20, row 1 (dist 17 > 4!)
    place_unit(s, 1, 44, 0, 290, 2); // Hidden garrison on unobserved city!
    place_unit(s, 1, 46, 1, 300, 2); // Hidden open-field cavalry deep in fog (col 22, row 1)!

    expect(epistemic_unobserved_site_threat(s.position.tiles[44]) > 0,
           "Unobserved hostile settlement must carry non-zero epistemic garrison prior (V3.2 L250)");

    auto alt = s;
    alt.position.tiles[44].unit->strength = 1; // Mutate hidden garrison 290 -> 1 HP!
    alt.position.tiles[46].unit.reset();       // Erase hidden open-field cavalry!

    // Layer 1a: National Diplomacy
    auto d1 = s, d2 = alt;
    auto sr1 = d1.strategy_random, sr2 = d2.strategy_random;
    evaluate_theater_diplomacy(d1.position, defs, d1.battle, 0, &sr1, nullptr);
    evaluate_theater_diplomacy(d2.position, defs, d2.battle, 0, &sr2, nullptr);
    expect(d1.position.diplomacy == d2.position.diplomacy &&
               d1.position.diplomatic_events == d2.position.diplomatic_events,
           "National diplomacy must be invariant to unobserved enemy troop mutations");

    // Layer 1b: National Joint Tree
    const auto jt1 = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const auto jt2 = evaluate_theater_joint_tree(alt.position, defs, alt.battle, 0);
    expect(jt1.summaries == jt2.summaries && jt1.candidates == jt2.candidates &&
               jt1.chosen_candidate_id == jt2.chosen_candidate_id,
           "Joint tree must be invariant to unobserved enemy troop mutations while retaining city geography");

    // Layer 2: Theater Front
    auto f1 = s, f2 = alt;
    review_front(f1.position, defs, f1.battle, 0);
    review_front(f2.position, defs, f2.battle, 0);
    expect(f1.position.countries.at(0).front == f2.position.countries.at(0).front,
           "Theater review_front must be invariant to unobserved enemy troop mutations");

    // Layer 3: Tactical & Strategic Unit Planner
    auto pr1 = s.platform_random, pr2 = alt.platform_random;
    const auto strat1 = query_ai_strategic_candidates(f1.position, defs, 0, 27, f1.bounds, AiStrategyContext{0, 0, 0, true}, pr1);
    const auto strat2 = query_ai_strategic_candidates(f2.position, defs, 0, 27, f2.bounds, AiStrategyContext{0, 0, 0, true}, pr2);
    const AiUnitRequest req{27, {AiCategory::tactical_move, AiCategory::attack, AiCategory::wait}};
    const auto eng1 = plan_ai_engagement(f1.position, defs, 0, f1.bounds, req, &f1.position.countries.at(0).front);
    const auto eng2 = plan_ai_engagement(f2.position, defs, 0, f2.bounds, req, &f2.position.countries.at(0).front);
    expect(strat1 == strat2 && eng1 == eng2,
           "Unit strategic & tactical planners must be invariant to unobserved enemy troop mutations");

    // 2. Culminating-Point Stall Decay & Axis Rotation:
    // Sector 1 has two enemy cities: tile 36 (slightly higher raw level 3, stalled since round 1!) vs tile 38 (level 2).
    auto rot = make_multi_theater_state(true);
    rot.battle.round = 10;
    place_city(rot, 0, 34, 4, 0, 1);
    place_unit(rot, 0, 35, 1, 220, 1);
    place_city(rot, 1, 37, 3, -1, 0); // Choked target A (dist 2, level 3)
    place_city(rot, 1, 13 + 0 * 24, 2, -1, 0); // Flanking target B (col 13, row 0, dist 2, level 2)
    rot.position.countries.at(0).theater_directives[1] =
        TheaterDirective{1, FrontMission::advance, 37, 95, {40, 15, 0}, 1, 9, {}}; // Committed at R1 (9 rounds stalled!)
    const auto rot_trace = apply_theater_joint_plan(rot.position, defs, rot.battle, 0);
    expect(!rot_trace.fell_back_to_local && rot.position.countries.at(0).theater_directives.at(1).target == 13,
           "Stalled offensive (>=4 rounds without capture) must decay choked objective and rotate axis to flanking city");

    // 3. Bounded-Floor Historical Dice Survival + Capital-Siege Override:
    auto doc = make_multi_theater_state(true);
    place_city(doc, 0, 34, 3, -1, 0); // Sector 1 continental city
    place_city(doc, 0, 44, 3, -1, 0); // Sector 2 secondary theater city
    place_unit(doc, 0, 35, 1, 180, 1);
    place_unit(doc, 0, 43, 1, 175, 2);
    place_city(doc, 1, 37, 2, -1, 0); // Sector 1 target (slightly closer -> primary by 2 pts)
    place_city(doc, 1, 47, 2, -1, 0); // Sector 2 target

    auto bias1 = doc;
    bias1.position.countries.at(0).opening_doctrine = OpeningDoctrine::continental_push;
    bias1.position.countries.at(0).strategic_bias_sector = 1;
    auto bias2 = doc;
    bias2.position.countries.at(0).opening_doctrine = OpeningDoctrine::continental_push;
    bias2.position.countries.at(0).strategic_bias_sector = 2;

    (void)apply_theater_joint_plan(bias1.position, defs, bias1.battle, 0);
    (void)apply_theater_joint_plan(bias2.position, defs, bias2.battle, 0);
    expect(bias1.position.countries.at(0).front.sector == 1 && bias2.position.countries.at(0).front.sector == 2,
           "Bounded-floor strategic_bias_sector must survive dynamic scoring & joint-tree selection on balanced fronts");

    // Existential capital siege MUST override historical bias toward Sector 2:
    place_city(bias2, 0, 34, 4, 0, 1); // Upgrade Sector 1 to threatened national capital!
    place_unit(bias2, 1, 35, 0, 360, 1); // Overwhelming enemy siege adjacent to capital!
    place_unit(bias2, 0, 33, 1, 180, 1);
    (void)apply_theater_joint_plan(bias2.position, defs, bias2.battle, 0);
    expect(bias2.position.countries.at(0).theater_directives.at(1).mission == FrontMission::defend,
           "Existential capital siege must override historical dice bias and defend threatened capital");
}

void test_v33_r7_domain_separated_ply23_and_coa5_reserve_retention(const CombatDefinitions& base_defs) {
    // Extend defs with sea terrain (id 1) and a Ship of the Line (def index 2) so coastal sectors mix ships & armies.
    CombatDefinitions defs = base_defs;
    defs.armies.push_back({14, ArmyCategory::navy, 0, 32, 42, 0, 1, 2, 320, 10, 6});
    defs.terrain_type_by_id[1] = 1;
    defs.terrain_penalties[1] = {0, 0, 0};
    defs.terrain_movement[1] = 2;
    defs.army_sets["fra"][{14, 0}] = {2};
    defs.army_sets["others"][{14, 0}] = {2};

    auto s = make_multi_theater_state(true);
    // Make row 3 (tiles 72..95) an offshore sea lane separated from row 0 inland cities by rows 1-2 dry coast (dist = 3).
    for (int col = 0; col < 24; ++col) {
        s.position.tiles[col + 3 * 24].terrain_id = 1;
    }

    // Sector 1: friendly inland key city at (11, 0) = tile 11, lightly held (110 HP).
    // Enemy has a 320-HP Ship of the Line offshore at (11, 3) = tile 83 (dist 3 -> cannot reach inland tile 11!)
    // AND an inland 160-HP infantry corps at (13, 0) = tile 13 (dist 2 -> CAN reach tile 11!).
    place_city(s, 0, 11 + 0 * 24, 4, 0, 1);
    place_unit(s, 0, 11 + 0 * 24, 0, 110, 1);
    place_unit(s, 1, 11 + 3 * 24, 2, 320, 1); // Offshore battleship (highest HP in Sector 1!)
    place_unit(s, 1, 13 + 0 * 24, 0, 160, 1); // Reachable inland enemy corps!
    const std::uint64_t inland_enemy_id = s.position.tiles[13 + 0 * 24].unit->identity;

    // Sector 0: safe friendly rear theater with an offshore 310-HP friendly Ship of the Line at (4, 3) = tile 76
    // (highest score_weight 117 -> becomes `best_uncommitted_tile`!), a vanguard 190-HP cavalry at (8, 0) committed in Ply-1,
    // AND an uncommitted inland 180-HP cavalry reserve at (6, 0) = tile 6 (dist 5 to tile 11, reachable in 1 turn!).
    place_city(s, 0, 2 + 0 * 24, 3, -1, 0);
    place_unit(s, 0, 2 + 0 * 24, 0, 160, 0);
    place_unit(s, 0, 4 + 3 * 24, 2, 310, 0); // Offshore friendly ship (unreachable to inland city 11)
    place_unit(s, 0, 8 + 0 * 24, 1, 190, 0); // Vanguard cavalry committed in Ply-1
    place_unit(s, 0, 6 + 0 * 24, 1, 180, 0); // Uncommitted reachable inland cavalry reserve for Ply-3!
    const std::uint64_t inland_cav_id = s.position.tiles[6 + 0 * 24].unit->identity;

    // Under legacy single-actor search, offshore battleship blinds Ply-2 reactions!
    CombatDefinitions legacy_defs = defs;
    legacy_defs.ai_ablation.legacy_joint_eval = true;
    const auto leg_trace = evaluate_theater_joint_tree(s.position, legacy_defs, s.battle, 0);
    bool legacy_saw_inland_enemy = false;
    for (const auto& c : leg_trace.candidates) {
        if (c.anticipated_counter.actor_unit_id == inland_enemy_id) legacy_saw_inland_enemy = true;
    }
    expect(!legacy_saw_inland_enemy,
           "Legacy single-actor search should be blinded by higher-HP offshore battleship on coastal sector");

    // Under Iter-7 domain-separated search, Ply-2 resolves the inland enemy corps AND Ply-3 can counter_reinforce with inland cavalry!
    const auto cal_trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    bool cal_saw_inland_enemy = false;
    bool cal_saw_inland_counter = false;
    for (const auto& c : cal_trace.candidates) {
        if (c.anticipated_counter.actor_unit_id == inland_enemy_id && c.anticipated_counter.eta_rounds < 99) {
            cal_saw_inland_enemy = true;
        }
        if (c.counteraction_kind == "counter_reinforce" && c.counter_unit_id == inland_cav_id &&
            c.counter_eta_rounds < 99) {
            cal_saw_inland_counter = true;
        }
    }
    expect(cal_saw_inland_enemy,
           "Iter-7 domain-separated Ply-2 must resolve reachable inland enemy despite stronger offshore battleship");
    expect(cal_saw_inland_counter,
           "Iter-7 domain-separated Ply-3 counter_reinforce must select reachable inland cavalry despite stronger offshore ship");

    // Verify per-country asymmetric ablation switch (`only_country`) isolates seat 1 without disabling seat 0:
    CombatDefinitions asym_defs = defs;
    asym_defs.ai_ablation.only_country = 1;
    asym_defs.ai_ablation.disable_joint_tree = true;
    const auto seat0_trace = evaluate_theater_joint_tree(s.position, asym_defs, s.battle, 0);
    const auto seat1_trace = evaluate_theater_joint_tree(s.position, asym_defs, s.battle, 1);
    expect(!seat0_trace.fell_back_to_local && seat1_trace.fell_back_to_local &&
               seat1_trace.fallback_reason == "ablate_joint_tree",
           "Per-country asymmetric ablation (only_country=1) must ablate only country 1 while keeping country 0 intact");
}

void test_scsa_equal_strength_geographic_and_depth_distinguishability(const CombatDefinitions& base_defs) {
    CombatDefinitions defs = base_defs;
    // Def index 2: heavy field artillery (high siege power, combined arms).
    defs.armies.push_back({10, ArmyCategory::artillery, 0, 28, 34, 0, 1, 2, 160, 6, 4});
    defs.army_sets["fra"][{10, 0}] = {2};
    defs.army_sets["others"][{10, 0}] = {2};
    // Terrain id 2: rugged alpine mountain (movement cost 6 vs plains 2).
    defs.terrain_type_by_id[2] = 0;
    defs.terrain_penalties[2] = {20, 25, 10};
    defs.terrain_movement[2] = 6;

    auto s = make_multi_theater_state(true);
    s.position.dynamic_battlefield = true;
    // Sector 0: friendly rear capital at (2, 1) (no extra unit so `reserve_id` is the sole central mobile reserve).
    place_city(s, 0, 2 + 1 * 24, 3, 0, 0);

    // Sector 1 (center x=11): Equal strength (360 own vs 320 enemy), pure infantry pinned on two front strongholds
    // attacking an intact Lv4 fortress surrounded by alpine mountains, unbridged rivers, and intact hostile trenches,
    // backed against a mountain ridge at x=8 so it has ZERO rearward strategic depth.
    for (int row = 0; row < 4; ++row) {
        const int wall = 8 + row * 24;
        s.position.tiles[wall].terrain_id = 2;
        s.position.tiles[wall].movement_cost = 6;
    }
    place_city(s, 0, 9 + 1 * 24, 2, -1, 1);
    place_city(s, 0, 10 + 1 * 24, 2, -1, 1);
    s.position.tiles[9 + 0 * 24].terrain_id = 2;
    s.position.tiles[9 + 0 * 24].movement_cost = 6;
    s.position.tiles[9 + 2 * 24].terrain_id = 2;
    s.position.tiles[9 + 2 * 24].movement_cost = 6;
    place_unit(s, 0, 9 + 1 * 24, 0, 180, 1);
    place_unit(s, 0, 10 + 1 * 24, 0, 180, 1);
    const int s1_target = 11 + 1 * 24;
    place_city(s, 1, s1_target, 4, -1, 1);
    s.position.tiles[s1_target].construction->durability = 100;
    s.position.tiles[s1_target].river_edges = 0x3Fu; // Unbridged rivers on all edges
    s.position.tiles[s1_target].installation = 0;    // Intact hostile trench
    s.position.tiles[s1_target].installation_durability = 100;
    // Surround target with mountain tiles (except friendly approach hex so target stays reachable)
    for (int col = 10; col <= 12; ++col) {
        for (int row = 0; row <= 2; ++row) {
            const int t = col + row * 24;
            if (t == s1_target || t == 10 + 1 * 24) continue;
            s.position.tiles[t].terrain_id = 2;
            s.position.tiles[t].movement_cost = 6;
            s.position.tiles[t].river_edges = 0x3Fu;
        }
    }
    place_unit(s, 1, s1_target, 0, 160, 1);
    place_unit(s, 1, 12 + 1 * 24, 0, 160, 1);

    // Sector 2 (center x=20): IDENTICAL (own_strength=360, enemy_strength=320, supply_health=100),
    // combined arms (infantry + cavalry + artillery) on open plains attacking a ruined Lv2 city,
    // with real rearward depth (rear city at x=15 behind forward base at x=19, depth 4).
    place_city(s, 0, 15 + 1 * 24, 2, -1, 0); // Rearward fallback city (4 hexes behind forward city)
    s.position.geographic_sectors[15 + 1 * 24] = 2;
    place_city(s, 0, 19 + 1 * 24, 2, -1, 1);
    place_city(s, 0, 20 + 0 * 24, 1, -1, 1);
    place_city(s, 0, 20 + 2 * 24, 1, -1, 1);
    place_unit(s, 0, 19 + 1 * 24, 0, 120, 2); // Infantry
    place_unit(s, 0, 20 + 0 * 24, 1, 120, 2); // Cavalry
    place_unit(s, 0, 20 + 2 * 24, 2, 120, 2); // Artillery (high siege power!)
    const int s2_target = 21 + 1 * 24;
    place_city(s, 1, s2_target, 2, -1, 1);
    s.position.tiles[s2_target].construction->durability = 20; // Ruined fortifications
    place_unit(s, 1, s2_target, 0, 160, 2);
    place_unit(s, 1, 22 + 1 * 24, 0, 160, 2);

    // Single central cavalry reserve equidistant (dist 5) to both Sector 1 (11,1) and Sector 2 (21,1).
    const auto reserve_id = place_unit(s, 0, 16 + 2 * 24, 1, 240, 0);
    s.position.geographic_sectors[16 + 2 * 24] = 0;

    const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    expect(!trace.fell_back_to_local && trace.chosen() != nullptr, "Expected valid SCSA joint tree evaluation");

    const TheaterSummary* sum1 = nullptr;
    const TheaterSummary* sum2 = nullptr;
    for (const auto& sm : trace.summaries) {
        if (sm.sector == 1) sum1 = &sm;
        if (sm.sector == 2) sum2 = &sm;
    }
    expect(sum1 != nullptr && sum2 != nullptr, "Both Sector 1 and Sector 2 summaries must exist");
    expect(sum1->own_strength == sum2->own_strength && sum1->enemy_threat == sum2->enemy_threat &&
               sum1->supply_health == sum2->supply_health,
           "Test setup requires identical (own_strength, enemy_threat, supply_health) across Sector 1 and Sector 2");

    const auto& sf1 = sum1->subfronts[sum1->primary_subfront];
    const auto& sf2 = sum2->subfronts[sum2->primary_subfront];
    expect(sf1.geometry.corridor_chokepoint_score > sf2.geometry.corridor_chokepoint_score,
           "Mountain/river/trench Sector 1 must have strictly higher chokepoint score than open-plain Sector 2");
    expect(sf1.geometry.target_fort_level > sf2.geometry.target_fort_level,
           "Intact Lv4 fortress Sector 1 must have higher target fort level than ruined Lv2 Sector 2");
    expect(sf2.geometry.strategic_depth_hexes > sf1.geometry.strategic_depth_hexes,
           "Sector 2 with rearward base must have strictly greater strategic depth than Sector 1");
    expect(sf2.own_arms.combined_arms_balance() > sf1.own_arms.combined_arms_balance(),
           "Combined-arms Sector 2 must have strictly higher combined_arms_balance than pure-infantry Sector 1");
    expect(sf2.own_arms.siege_power > sf1.own_arms.siege_power,
           "Artillery-backed Sector 2 must have strictly higher siege_power than pure-infantry Sector 1");

    const auto feat1 = build_subfront_combat_features(sf1, FrontMission::advance, 0, 0, 1, false, 0, 1, 0, 0);
    const auto feat2 = build_subfront_combat_features(sf2, FrontMission::advance, 0, 0, 1, false, 0, 1, 0, 0);
    const auto pred1 = default_calibrated_combat_model().predict_all(feat1);
    const auto pred2 = default_calibrated_combat_model().predict_all(feat2);
    expect(pred2.p_siege_capture > pred1.p_siege_capture + 0.15f,
           "Calibrated Bayesian model must forecast strictly higher siege capture prob on open/artillery Sector 2");
    expect(pred2.enemy_attrition_mean > pred1.enemy_attrition_mean + 0.08f,
           "Calibrated Bayesian model must forecast strictly higher enemy attrition on combined-arms/artillery Sector 2");
    expect((pred2.enemy_attrition_mean - pred2.friendly_attrition_mean) >
               (pred1.enemy_attrition_mean - pred1.friendly_attrition_mean) + 0.08f,
           "Calibrated Bayesian model must forecast strictly superior net combat exchange on open/artillery Sector 2 vs choked Lv4 fort Sector 1");

    // Verify the chosen COA routes the sole central reserve strictly to breakthrough Sector 2 while holding Sector 1.
    FrontMission s1_mission = FrontMission::regroup;
    FrontMission s2_mission = FrontMission::regroup;
    bool reserve_to_s1 = false;
    bool reserve_to_s2 = false;
    for (const auto& d : trace.chosen()->directives) {
        const bool has_res =
            std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), reserve_id) != d.assigned_reserves.end();
        if (d.sector == 1) {
            s1_mission = d.mission;
            reserve_to_s1 = has_res;
        } else if (d.sector == 2) {
            s2_mission = d.mission;
            reserve_to_s2 = has_res;
        }
    }
    expect(s2_mission == FrontMission::advance && reserve_to_s2 && !reserve_to_s1,
           "SCSA+Bayesian joint search must route central reserve to breakthrough Sector 2 rather than choked Sector 1");
    (void)s1_mission;
}

void test_scsa_bounded_disjoint_subfront_splitting(const CombatDefinitions& base_defs) {
    CombatDefinitions defs = base_defs;
    defs.terrain_type_by_id[1] = 1; // Sea strait terrain
    defs.terrain_penalties[1] = {0, 0, 0};
    defs.terrain_movement[1] = 2;

    // 1. Wide single Voronoi sector (all tiles assigned to sector 0) with two disjoint battlefronts 16 hexes apart:
    //    West cluster (x=2): threatened friendly capital (160 own vs 260 enemy adjacent)
    //    East cluster (x=18): unthreatened friendly advance (280 own vs 100 enemy)
    runtime::GameState s;
    s.content_id = "scsa-split-test/v1";
    s.position.grid = {24, 4};
    s.position.tiles.resize(96);
    s.position.city_industry = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 1, 50, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = {11 + 1 * 24}; // Single giant sector!
    s.position.player_sector = -1;
    s.bounds = {0, 0, 24, 4};
    CombatCountrySnapshot friendly{1, true, 0.0f};
    friendly.name = "fra";
    friendly.army_country_name = "fra";
    friendly.resources = {400, 140, 600};
    CombatCountrySnapshot enemy{2, true, 0.0f};
    enemy.name = "aus";
    enemy.army_country_name = "others";
    enemy.resources = {300, 100, 500};
    s.position.countries.emplace(0, friendly);
    s.position.countries.emplace(1, enemy);
    s.position.geographic_sectors.assign(96, 0);
    for (int i = 0; i < 96; ++i) {
        s.position.tiles[i].active = true;
        s.position.tiles[i].terrain_id = 0;
        s.position.tiles[i].movement_cost = 2;
    }

    // West crisis: capital at (2, 1) = tile 26, own 160 vs enemy 260 adjacent at (3, 1) = tile 27.
    place_city(s, 0, 2 + 1 * 24, 5, 0, 1);
    place_unit(s, 0, 2 + 1 * 24, 0, 160, 0);
    place_unit(s, 1, 3 + 1 * 24, 0, 260, 0);

    // East advance: 16 hexes away at (18, 1) = tile 42, own 280 vs enemy 100 at (20, 1) = tile 44.
    place_city(s, 0, 18 + 1 * 24, 2, -1, 0);
    place_unit(s, 0, 18 + 1 * 24, 0, 140, 0);
    place_unit(s, 0, 19 + 1 * 24, 1, 140, 0);
    place_city(s, 1, 20 + 1 * 24, 2, -1, 0);
    place_unit(s, 1, 20 + 1 * 24, 0, 100, 0);

    const auto trace_split = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    expect(trace_split.summaries.size() == 1, "Single sector expected");
    const auto& sm = trace_split.summaries[0];
    expect(sm.subfront_count == 2, "Wide 16-hex dual-battlefront sector must split into subfront_count == 2");
    const auto& primary = sm.subfronts[sm.primary_subfront];
    const auto& secondary = sm.subfronts[1 - sm.primary_subfront];
    expect(primary.city_threatened && primary.own_strength == 160 && primary.enemy_strength == 260,
           "Primary sub-front must isolate the threatened West capital (160 vs 260) instead of averaging to 440 vs 360");
    expect(secondary.own_strength == 280 && secondary.enemy_strength == 100,
           "Secondary sub-front must isolate the East advance (280 vs 100)");
    expect(sm.suggested_mission == FrontMission::defend,
           "Primary sub-front crisis must dictate defend mission to rescue threatened West capital");

    // 2. Ablation flag `disable_scsa_subfronts` must cleanly force subfront_count == 1.
    CombatDefinitions ablate_defs = defs;
    ablate_defs.ai_ablation.disable_scsa_subfronts = true;
    const auto trace_ablate = evaluate_theater_joint_tree(s.position, ablate_defs, s.battle, 0);
    expect(trace_ablate.summaries.size() == 1 && trace_ablate.summaries[0].subfront_count == 1,
           "disable_scsa_subfronts ablation must force subfront_count == 1");

    // 3. Adding a 3rd separated cluster in the middle (x=10) must STILL respect the hard SCSA cap K_max = 2.
    auto s3 = s;
    place_city(s3, 0, 10 + 1 * 24, 2, -1, 0);
    place_unit(s3, 0, 10 + 1 * 24, 0, 150, 0);
    place_unit(s3, 1, 11 + 1 * 24, 0, 150, 0);
    const auto trace3 = evaluate_theater_joint_tree(s3.position, defs, s3.battle, 0);
    expect(trace3.summaries.size() == 1 && trace3.summaries[0].subfront_count <= 2 &&
               trace3.summaries[0].subfront_count >= 2,
           "Three disjoint clusters must remain strictly bounded at subfront_count == 2 (K_max = 2)");

    // 4. Separate land_comp (sea strait across column 6) forces split even when clusters are only 5 hexes apart (< Delta_max=8).
    auto strait = s;
    for (int i = 0; i < 96; ++i) {
        strait.position.tiles[i].unit.reset();
        strait.position.tiles[i].construction.reset();
        strait.position.tiles[i].country.reset();
    }
    strait.position.countries.at(0).territory_order.clear();
    strait.position.countries.at(1).territory_order.clear();
    for (int row = 0; row < 4; ++row) {
        strait.position.tiles[6 + row * 24].terrain_id = 1; // Full sea barrier splitting West (x<=5) & East (x>=7)
    }
    place_city(strait, 0, 4 + 1 * 24, 4, 0, 1);
    place_unit(strait, 0, 4 + 1 * 24, 0, 160, 0);
    place_unit(strait, 1, 5 + 1 * 24, 0, 220, 0);
    place_city(strait, 0, 8 + 1 * 24, 2, -1, 0);
    place_unit(strait, 0, 8 + 1 * 24, 0, 200, 0);
    place_unit(strait, 1, 9 + 1 * 24, 0, 120, 0);
    const auto trace_strait = evaluate_theater_joint_tree(strait.position, defs, strait.battle, 0);
    expect(trace_strait.summaries.size() == 1 && trace_strait.summaries[0].subfront_count == 2,
           "Separate land_comp across sea strait must force SCSA split even when hex distance < 8");
    expect(trace_strait.summaries[0].subfronts[0].land_component !=
               trace_strait.summaries[0].subfronts[1].land_component,
           "Land-component forced split must assign distinct land_component IDs to the two sub-fronts");
}

void test_honest_withdrawal_no_phantom_troops_and_real_rearward_depth(const CombatDefinitions& base_defs) {
    CombatDefinitions defs = base_defs;
    defs.terrain_type_by_id[2] = 0;
    defs.terrain_penalties[2] = {20, 25, 10};
    defs.terrain_movement[2] = 6;
    // Case A: Pinned against an impassable mountain ridge behind (10,1) with the ONLY other friendly city IN FRONT of
    // (equidistant to) the enemy — NOT rearward! Fixes R7 bug where depth_fallback_tile could sit in front of the attacker.
    auto pinned = make_multi_theater_state(true);
    place_city(pinned, 0, 2 + 1 * 24, 3, 0, 0);
    place_unit(pinned, 0, 2 + 1 * 24, 0, 140, 0);
    for (int row = 0; row < 4; ++row) {
        pinned.position.tiles[9 + row * 24].terrain_id = 2;
        pinned.position.tiles[9 + row * 24].movement_cost = 6;
    }
    pinned.position.tiles[10 + 0 * 24].terrain_id = 2;
    pinned.position.tiles[10 + 0 * 24].movement_cost = 6;
    pinned.position.tiles[10 + 2 * 24].terrain_id = 2;
    pinned.position.tiles[10 + 2 * 24].movement_cost = 6;

    // Sector 1: key city at (10, 1), enemy at (12, 1), another friendly city at (14, 1) (behind/across enemy, dist=2 <= 2!).
    place_city(pinned, 0, 10 + 1 * 24, 4, -1, 1);
    place_unit(pinned, 0, 10 + 1 * 24, 0, 150, 1);
    place_unit(pinned, 1, 12 + 1 * 24, 0, 340, 1);
    place_city(pinned, 0, 14 + 1 * 24, 2, -1, 0); // dist(14, 12) = 2 == dist(10, 12) = 2 -> NOT strictly rearward!
    pinned.position.geographic_sectors[14 + 1 * 24] = 1;

    const auto pinned_trace = evaluate_theater_joint_tree(pinned.position, defs, pinned.battle, 0);
    const TheaterSummary* pinned_s1 = nullptr;
    for (const auto& sm : pinned_trace.summaries) {
        if (sm.sector == 1) pinned_s1 = &sm;
    }
    expect(pinned_s1 != nullptr, "Pinned Sector 1 summary expected");
    const auto& pinned_sf = pinned_s1->subfronts[pinned_s1->primary_subfront];
    expect(pinned_sf.geometry.depth_fallback_tile == -1 && pinned_sf.geometry.strategic_depth_hexes == 0,
           "Non-rearward friendly city must NOT qualify as depth_fallback_tile (fixes R7 forward-fallback bug)");
    for (const auto& c : pinned_trace.candidates) {
        expect(c.counteraction_kind != "depth_fallback",
               "depth_fallback counteraction must be disallowed when strategic_depth_hexes < 2");
    }

    // Case B: Real rearward friendly city at (6, 1) behind Sector 1 key city (11, 1) facing enemy at (13, 1).
    auto deep = make_multi_theater_state(true);
    place_city(deep, 0, 2 + 1 * 24, 3, 0, 0);
    place_unit(deep, 0, 2 + 1 * 24, 0, 140, 0);
    place_city(deep, 0, 6 + 1 * 24, 3, -1, 0); // Real rearward fallback: dist(6, 13) = 7 > dist(11, 13) = 2!
    deep.position.geographic_sectors[6 + 1 * 24] = 1;
    place_city(deep, 0, 11 + 1 * 24, 3, -1, 1);
    place_unit(deep, 0, 11 + 1 * 24, 0, 150, 1);
    place_unit(deep, 1, 13 + 1 * 24, 0, 380, 1);

    const auto deep_trace = evaluate_theater_joint_tree(deep.position, defs, deep.battle, 0);
    const TheaterSummary* deep_s1 = nullptr;
    for (const auto& sm : deep_trace.summaries) {
        if (sm.sector == 1) deep_s1 = &sm;
    }
    expect(deep_s1 != nullptr, "Deep Sector 1 summary expected");
    const auto& deep_sf = deep_s1->subfronts[deep_s1->primary_subfront];
    expect(deep_sf.geometry.depth_fallback_tile == 6 + 1 * 24,
           "Real rearward city at (6, 1) must be selected as depth_fallback_tile");
    expect(deep_sf.geometry.strategic_depth_hexes >= 4 && deep_sf.geometry.fallback_corridor_width >= 2,
           "Real rearward fallback must report strategic_depth_hexes >= 4 and fallback_corridor_width >= 2");
    expect(deep.position.grid.distance(deep_sf.geometry.depth_fallback_tile, 13 + 1 * 24) >
               deep.position.grid.distance(deep_sf.key_city_tile, 13 + 1 * 24),
           "Verified depth_fallback_tile must be strictly farther from foe than key_city_tile");

    // Verify calibrated withdrawal retention strictly obeys physical conservation (0 < retention <= 1.0, zero phantom troops).
    const auto w_feat = build_subfront_combat_features(deep_sf, FrontMission::regroup, 0, 0, 0, false, 0, 1, 0, 0);
    const auto w_pred = default_calibrated_combat_model().predict_all(w_feat);
    expect(w_pred.withdrawal_survival_mean >= 0.0f && w_pred.withdrawal_survival_mean <= 1.0f,
           "Withdrawal survival prediction must never fabricate phantom strength (> 1.0)");
    const int pre_own = deep_sf.own_strength;
    const int post_own = static_cast<int>(static_cast<float>(pre_own) * w_pred.withdrawal_survival_mean);
    expect(post_own <= pre_own, "Honest withdrawal must strictly satisfy post_own_strength <= pre_own_strength");
}

void test_scsa_zero_fog_leakage(const CombatDefinitions& base_defs) {
    CombatDefinitions defs = base_defs;
    defs.armies.push_back({10, ArmyCategory::artillery, 0, 28, 34, 0, 1, 2, 160, 6, 4});
    defs.army_sets["fra"][{10, 0}] = {2};
    defs.army_sets["others"][{10, 0}] = {2};

    auto base = make_multi_theater_state(true);
    base.position.dynamic_battlefield = true;
    // Friendly forces strictly on the West (x <= 5); enemy visible at x=7; deep fog at x >= 18!
    place_city(base, 0, 2 + 1 * 24, 4, 0, 1);
    place_unit(base, 0, 4 + 1 * 24, 0, 180, 0);
    place_unit(base, 0, 5 + 1 * 24, 1, 180, 0);
    // Visible enemy contact near x=7 (within sight of x=5)
    place_unit(base, 1, 7 + 1 * 24, 0, 180, 1);
    place_city(base, 1, 20 + 1 * 24, 4, -1, 1); // Unseen enemy fortress in deep fog (dist >= 15 from any friendly tile!)
    base.position.tiles[20 + 1 * 24].construction->durability = 100;
    place_unit(base, 1, 20 + 1 * 24, 0, 180, 2);

    // Confirm tile 20+24 is genuinely outside direct visibility!
    const auto vis = compute_theater_visibility(base.position, defs, 0);
    expect(vis[20 + 1 * 24] == 0 && vis[19 + 1 * 24] == 0 && vis[21 + 1 * 24] == 0,
           "Fog test setup requires Eastern enemy tiles to be strictly outside friendly visibility");

    // Mutate fog-hidden state aggressively: swap unit strength/category, add unseen hostile trench, wreck unseen city durability,
    // and spawn extra unseen artillery/cavalry army in the fog!
    auto alt = base;
    alt.position.tiles[20 + 1 * 24].construction->durability = 15;
    alt.position.tiles[20 + 1 * 24].installation = 0; // Unseen hostile trench
    alt.position.tiles[20 + 1 * 24].installation_durability = 100;
    alt.position.tiles[19 + 1 * 24].installation = 0; // Another unseen hostile trench
    alt.position.tiles[19 + 1 * 24].country = 1;
    alt.position.tiles[20 + 1 * 24].unit->strength = 45;
    alt.position.tiles[20 + 1 * 24].unit->definition_index = 2; // Mutated to artillery
    place_unit(alt, 1, 21 + 1 * 24, 2, 320, 2); // Unseen hidden reinforcement
    place_unit(alt, 1, 19 + 2 * 24, 1, 290, 2); // Unseen hidden flanking cavalry

    const auto trace_base = evaluate_theater_joint_tree(base.position, defs, base.battle, 0);
    const auto trace_alt = evaluate_theater_joint_tree(alt.position, defs, alt.battle, 0);
    expect(trace_base.summaries == trace_alt.summaries,
           "SCSA summaries (TerrainGeometryProfile, CombinedArmsProfile, AbstractSubFront) must be 100% fog-invariant");
    expect(trace_base.candidates == trace_alt.candidates,
           "SCSA+Bayesian candidate evaluations must be 100% fog-invariant to unseen hostile units/installations/durability");
    expect(trace_base.chosen_candidate_id == trace_alt.chosen_candidate_id,
           "Chosen COA must be 100% invariant to fog-hidden enemy mutations");
}

void test_split_reserves_preserves_primary_target_with_nonempty_reserves(const CombatDefinitions& defs) {
    // Regression for C++ argument-evaluation-order bug (MSVC right-to-left vs Clang left-to-right):
    // In `multi_theater_split_reserves`, evaluating `res0.empty()` in the same argument list as
    // `std::move(res0)` caused MSVC to observe an already-moved-from empty vector and overwrite a
    // valid offensive primary target with `best_defend_city`.
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 2 + 1 * 24, 4, 0, 1);
    place_unit(s, 0, 3 + 1 * 24, 1, 180, 0);
    place_unit(s, 0, 4 + 1 * 24, 1, 180, 0);

    // Primary sector (sector 1): owns a defendable city at (9,1) AND has an offensive objective at (12,1).
    const int own_defend_city = 9 + 1 * 24;
    const int hostile_objective = 12 + 1 * 24;
    place_city(s, 0, own_defend_city, 3, -1, 0);
    place_unit(s, 0, 10 + 1 * 24, 0, 160, 1);
    place_unit(s, 0, 11 + 1 * 24, 1, 180, 1);
    place_city(s, 1, hostile_objective, 4, -1, 1);
    place_unit(s, 1, hostile_objective, 0, 80, 1);

    // Secondary sector (sector 2): active secondary front so multi_theater_split_reserves is generated.
    place_city(s, 0, 20 + 1 * 24, 3, -1, 0);
    place_unit(s, 0, 19 + 1 * 24, 0, 160, 2);
    place_unit(s, 1, 21 + 1 * 24, 0, 120, 2);

    const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const TheaterSummary* primary = nullptr;
    for (const auto& sm : trace.summaries) {
        if (sm.sector == 1) primary = &sm;
    }
    expect(primary != nullptr && primary->suggested_mission == FrontMission::advance &&
               primary->target_tile == hostile_objective,
           "Primary sector must propose advancing on hostile_objective while also owning own_defend_city");

    const auto it = std::find_if(trace.candidates.begin(), trace.candidates.end(), [](const JointCandidate& c) {
        return c.label == "multi_theater_split_reserves";
    });
    expect(it != trace.candidates.end() && it->feasible,
           "multi_theater_split_reserves candidate must be present and feasible");
    const auto d = std::find_if(it->directives.begin(), it->directives.end(), [](const TheaterDirective& td) {
        return td.sector == 1;
    });
    expect(d != it->directives.end() && !d->assigned_reserves.empty(),
           "multi_theater_split_reserves must commit non-empty reserves to primary sector");
    expect(d->mission == FrontMission::advance && d->target == hostile_objective,
           "Non-empty res0 must preserve primary suggested_mission/target_tile instead of falling back to best_defend_city");
}

void test_active_root_portfolio(const CombatDefinitions& defs) {
    if (!CandidateDecision::built) return;
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 3);
    place_city(s, 0, 44, 3);
    place_unit(s, 0, 35, 1, 180, 1);
    place_unit(s, 0, 43, 1, 175, 2);
    place_city(s, 1, 37, 2);
    place_city(s, 1, 47, 2);
    auto& nation = s.position.countries.at(0);
    nation.opening_doctrine = OpeningDoctrine::continental_push;
    nation.strategic_bias_sector = 1;
    const auto original = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const CandidateDecision scope(0, true);
    auto cfg = JointSearchConfig{};
    cfg.max_candidates = 7;
    const auto full = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
    cfg.max_candidates = 8;
    const auto tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
    const auto split = std::ranges::find_if(tr.candidates, [](const auto& c) {
        return c.feasible && c.directives.size() == 2 && c.directives[0].target == 37 &&
               c.directives[1].target == 47 && c.directives[0].assigned_reserves.size() == 1 &&
               c.directives[1].assigned_reserves.size() == 1;
    });
    expect(split != tr.candidates.end() && split->id < tr.ordinary_shortlist_count &&
               split->directives[0].assigned_reserves != split->directives[1].assigned_reserves,
           "An unused ordinary slot missed a reachable alternate objective with disjoint split roles");
    expect(full.ordinary_shortlist_count == 7 && tr.ordinary_shortlist_count == 8 &&
               original.ordinary_shortlist_count == 7 && tr.candidates.size() == full.candidates.size() + 1,
           "Secondary objective must respect the cap and retain widening capacity");
    for (const auto& c : full.candidates)
        expect(std::ranges::count_if(tr.candidates, [&](const auto& r) {
            return r.directives == c.directives && r.surge == c.surge && r.from_widening == c.from_widening;
        }) == 1, "An existing commitment was replaced or duplicated");
    auto repeated = *split;
    repeated.directives[1].assigned_reserves = repeated.directives[0].assigned_reserves;
    const auto rejected = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, {repeated}, 1);
    expect(!rejected.chosen() && rejected.nodes_evaluated == 0 &&
               rejected.candidates[0].infeasibility_reason == "duplicate_reserve_identity",
           "Secondary variation reused an assigned actor");
    auto cut = s;
    for (const int neighbor : cut.position.grid.neighbors(47))
        if (neighbor >= 0) cut.position.tiles[neighbor].active = false;
    const auto isolated = evaluate_theater_joint_candidates(cut.position, defs, cut.battle, 0, {*split}, 1);
    expect(!isolated.chosen() && isolated.nodes_evaluated == 0 &&
               isolated.candidates.front().infeasibility_reason == "unreachable_reserve",
           "An isolated second objective cannot receive the split commitment");
    const auto blocked = evaluate_theater_joint_tree(cut.position, defs, cut.battle, 0);
    expect(std::ranges::none_of(blocked.candidates, [](const auto& c) {
        return c.feasible && c.directives.size() >= 2 && c.directives[1].target == 47 &&
               !c.directives[1].assigned_reserves.empty();
    }), "No generated split may bypass the same reachability check");
}

void test_active_rejected_slot(const CombatDefinitions& defs) {
    if (!CandidateDecision::built) return;
    const CandidateDecision scope(0, true);
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 3);
    place_city(s, 0, 44, 3);
    place_unit(s, 0, 35, 1, 180, 1);
    place_unit(s, 0, 43, 1, 175, 2);
    place_city(s, 1, 37, 2);
    place_city(s, 1, 47, 2);
    TheaterDirective prior;
    prior.sector = 1;
    prior.mission = FrontMission::defend;
    prior.target = 34;
    auto& nation = s.position.countries.at(0);
    prior.budget_floor.money = nation.resources.money + 1;
    nation.theater_directives[1] = prior;
    JointSearchConfig cfg{};
    cfg.max_candidates = 6;
    const auto t = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, cfg);
    const auto stop = t.candidates.begin() + t.ordinary_shortlist_count;
    const auto bad = std::find_if(t.candidates.begin(), stop, [](const auto& c) { return !c.feasible; });
    expect(bad != stop && !bad->infeasibility_reason.empty() && bad->nodes_evaluated == 0,
           "Missing unfunded prior diagnostic");
    expect(std::count_if(t.candidates.begin(), stop, [](const auto& c) { return c.feasible; }) == 6,
           "An unfunded prior consumed a live ordinary slot");
}

void test_shared_final_budget(const CombatDefinitions& defs) {
    if (!CandidateDecision::built) return;
    const CandidateDecision scope(0, true);
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 34, 3);
    place_city(s, 0, 44, 3);
    place_unit(s, 0, 35, 1, 60, 1);
    place_unit(s, 0, 43, 1, 60, 2);
    place_city(s, 1, 37, 2);
    place_city(s, 1, 47, 2);
    s.strategy_random.seed(1);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    place_unit(s, 0, 36, 0, 60, 1);
    place_unit(s, 1, 37, 0, 15, 1);
    place_unit(s, 1, 45, 0, 160, 2);
    place_unit(s, 0, 39, 1, 60, 1);
    auto& nation = s.position.countries.at(0);
    nation.strategic_bias_sector = 1;
    nation.opening_doctrine = static_cast<OpeningDoctrine>(1);
    // With empty accounts the original third is no longer close. Still
    // require two complete common draws, without prescribing the winner.
    const auto empty = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    expect(empty.surge_admitted && empty.nodes_evaluated <= 96 && empty.adjudication_panel_horizon == 4 &&
               empty.adjudication_panel_draws >= 2 && empty.adjudication_finalists >= 2,
           "The unfunded fixture still needs a shared final panel");

    // An actual garrison and local funding put a third within the cutoff.
    // Deep work on the optional contender cannot take that slot away.
    place_unit(s, 0, 44, 0, 100, 2);
    nation.sector_budgets[1] = {160, 56, 0};
    nation.sector_budgets[2] = {160, 56, 0};
    const auto t = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    expect(t.surge_admitted && t.nodes_evaluated <= 96 && t.adjudication_panel_horizon == 4 &&
               t.adjudication_panel_draws >= 2 && t.adjudication_finalists >= 3,
           "Cached continuations fit two complete draws for the close third contender");
}

void test_staged_budget_allocator_invariants(const CombatDefinitions& defs) {
    // Multi-theater fixture with multiple feasible COAs and asymmetric threat.
    auto s = make_multi_theater_state(true);
    place_city(s, 0, 10 + 1 * 24, 5, 0, 1);
    place_city(s, 0, 20 + 1 * 24, 3, -1, 2);
    place_city(s, 1, 13 + 1 * 24, 3, -1, 1);
    place_city(s, 1, 22 + 1 * 24, 3, -1, 2);
    place_unit(s, 0, 2 + 1 * 24, 1, 200, 0);
    place_unit(s, 0, 9 + 1 * 24, 0, 160, 1);
    place_unit(s, 0, 11 + 1 * 24, 1, 145, 1);
    place_unit(s, 0, 19 + 1 * 24, 0, 165, 2);
    place_unit(s, 0, 18 + 1 * 24, 1, 150, 2);
    place_unit(s, 1, 12 + 1 * 24, 0, 210, 1);
    place_unit(s, 1, 21 + 1 * 24, 0, 155, 2);

    // 1. Default behavior remains ismcts_ucb when staged_budget_allocator is false.
    JointSearchConfig def_cfg{};
    const auto base_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, def_cfg);
    expect(base_tr.adjudication_mode == "ismcts_ucb" && base_tr.nodes_evaluated <= 96,
           "Default allocator must remain ismcts_ucb within 96 nodes");

    // A rejected prior commitment stays in the trace, without blocking the next legal alternative.
    {
        auto stale = s;
        TheaterDirective missing;
        missing.mission = FrontMission::defend;
        missing.target = 10 + 1 * 24;
        missing.sector = 1;
        missing.assigned_reserves = {999999};
        stale.position.countries.at(0).theater_directives[1] = missing;
        const auto available = evaluate_theater_joint_tree(stale.position, defs, stale.battle, 0);
        const auto rejected = std::find_if(available.candidates.begin(), available.candidates.end(),
            [](const auto& c) { return c.label == "maintain_prior_commitments" && !c.feasible; });
        expect(rejected != available.candidates.end(), "Need a rejected inherited commitment");
        auto narrow = def_cfg;
        narrow.max_candidates = rejected->id + 1;
        const auto original = evaluate_theater_joint_tree(stale.position, defs, stale.battle, 0, narrow);
        auto trial = defs;
        auto& op = trial.ai_ablation.operator_trial;
        expect(!op.recover_rejected_slots, "Rejected-slot experiment defaults off");
        op.recover_rejected_slots = true;
        op.seat = 1;
        const auto peer = evaluate_theater_joint_tree(stale.position, trial, stale.battle, 0, narrow);
        expect(peer.candidates == original.candidates, "Changing another seat must not alter the shortlist");
        op.seat = 0;
        for (const bool staged : {false, true}) {
            narrow.staged_budget_allocator = staged;
            const auto filled = evaluate_theater_joint_tree(stale.position, trial, stale.battle, 0, narrow);
            const auto stop = filled.candidates.begin() + filled.ordinary_shortlist_count;
            expect(filled.ordinary_shortlist_count == original.ordinary_shortlist_count + 1 &&
                       std::count_if(filled.candidates.begin(), stop, [](const auto& c) { return c.feasible; }) ==
                           narrow.max_candidates,
                   "A rejected ordinary root must free one slot for a legal proposal");
            const auto& diagnostic = filled.candidates.at(static_cast<std::size_t>(rejected->id));
            expect(!diagnostic.feasible && diagnostic.nodes_evaluated == 0 &&
                       diagnostic.infeasibility_reason == rejected->infeasibility_reason,
                   "Preserve rejection identity and reason without charging a search node");
            expect(filled.chosen() && filled.chosen()->feasible && filled.nodes_evaluated <= narrow.max_node_budget &&
                       std::count_if(stop, filled.candidates.end(), [](const auto& c) { return c.feasible; }) <= 4,
                   "Recovery must respect the separate widening and search budgets");
        }
    }

    // 2. Staged allocator enforces hard 96-node cap, stage-budget accounting, and equal finalist panel invariants.
    JointSearchConfig stg_cfg{};
    stg_cfg.staged_budget_allocator = true;
    const auto stg_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, stg_cfg);
    expect(stg_tr.chosen() != nullptr && stg_tr.nodes_evaluated <= 96,
           "Staged allocator must pick a valid candidate within hard 96-node cap");
    expect(stg_tr.screen_nodes_spent + stg_tr.contender_nodes_spent + stg_tr.final_nodes_spent == stg_tr.nodes_evaluated,
           "Staged allocator stage budgets must sum cleanly to nodes_evaluated");
    expect(stg_tr.adjudication_finalists >= 2 && stg_tr.adjudication_panel_draws >= 1,
           "Staged allocator must adjudicate >=2 finalists on a common panel");

    int max_stage = 0;
    for (const auto& c : stg_tr.candidates) {
        if (!c.feasible) continue;
        expect(c.allocator_stage_reached >= 1 && c.effective_visits >= 1 && c.risk_support >= 1,
               "Every feasible candidate must be screened under staged allocator");
        max_stage = std::max(max_stage, c.allocator_stage_reached);
    }
    int fin_cnt = 0;
    for (const auto& c : stg_tr.candidates) {
        if (!c.feasible || c.allocator_stage_reached != max_stage) continue;
        ++fin_cnt;
        expect(c.belief_draws == stg_tr.adjudication_panel_draws &&
                   c.search_horizon == stg_tr.adjudication_panel_horizon &&
                   c.panel_reply_cap == stg_tr.adjudication_panel_reply_cap &&
                   c.effective_visits == stg_tr.adjudication_panel_draws &&
                   c.risk_support == stg_tr.adjudication_panel_draws,
               "All finalists must share identical panel draws, horizon, reply cap, effective visits, and risk support");
    }
    expect(fin_cnt == stg_tr.adjudication_finalists &&
               stg_tr.chosen()->allocator_stage_reached == max_stage,
           "Winner must come strictly from the common-condition finalist panel");

    const auto verify_projection = [](const JointDecisionTrace& t) {
        expect(t.adjudicated.basis == ew4::search::Comparison::shared &&
                   t.adjudicated.slots.size() == static_cast<std::size_t>(t.adjudication_finalists),
               "missing common panel");
        const auto& path = t.screen_path;
        const auto query = t.conditioned(path.reference);
        expect(path.levels.front().witness == t.chosen_candidate_id &&
                   path.levels.front().value == t.chosen()->total_score, "inconsistent best completion");
        for (std::size_t n = 0; n < path.levels.size(); ++n) {
            const auto& x = path.levels[n];
            const auto& y = query.levels[n];
            expect(x.value == y.value && x.support == y.support && x.ties == y.ties,
                   "live and reconstructed conditional values disagree");
        }
        for (int slot : t.adjudicated.slots) {
            const auto& proposal = t.candidates.at(slot);
            const auto constrained = t.conditioned(slot);
            std::int64_t cost = 0;
            for (std::size_t n = 1; n < constrained.levels.size(); ++n) {
                expect(constrained.cost(n).value() >= 0, "constraint created value");
                cost += *constrained.cost(n);
            }
            expect(cost == static_cast<std::int64_t>(t.chosen()->total_score) - proposal.total_score,
                   "overlap across commitment levels");
        }
    };
    verify_projection(stg_tr);
    if (base_tr.adjudication_mode == "ismcts_ucb") {
        expect(base_tr.adjudicated.basis == ew4::search::Comparison::individual &&
                   !base_tr.conditioned(base_tr.chosen_candidate_id).levels.front().value,
               "adaptive evaluation cannot establish common support");
    }

    // 3. Candidate-order invariance: reversing the candidate pool must yield identical directives and score.
    std::vector<JointCandidate> rev_pool = stg_tr.candidates;
    std::reverse(rev_pool.begin(), rev_pool.end());
    const auto rev_tr = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, rev_pool,
                                                          static_cast<std::size_t>(stg_tr.ordinary_shortlist_count), stg_cfg);
    expect(rev_tr.chosen() != nullptr &&
               rev_tr.chosen()->directives == stg_tr.chosen()->directives &&
               rev_tr.chosen()->total_score == stg_tr.chosen()->total_score &&
               rev_tr.nodes_evaluated == stg_tr.nodes_evaluated &&
               rev_tr.adjudication_mode == stg_tr.adjudication_mode,
           "Staged allocator must be strictly invariant to candidate ordering");

    // Reuse one immutable seat for generated and external pools. Neither
    // candidate metadata nor visit counts may leak into another search.
    for (bool staged : {false, true}) {
        auto options = stg_cfg;
        options.staged_budget_allocator = staged;
        const auto before = s;
        const auto prefix = static_cast<std::size_t>(stg_tr.ordinary_shortlist_count);
        auto illegal = rev_pool;
        for (auto& c : illegal) {
            c.directives.front().assigned_reserves = {999990, 999990};
            c.doctrine_tag = "stale";
            c.total_score = 1000000;
        }
        const auto batch = evaluate_theater_joint_batch(s.position, defs, s.battle, 0, true,
            {{rev_pool, prefix}, {illegal, prefix}, {rev_pool, prefix}}, options);
        const auto fresh = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, rev_pool, prefix, options);
        expect(batch.preparations == 1 && batch.initial_world_builds == 1 && batch.supplied.size() == 3 &&
                   batch.generated == evaluate_theater_joint_tree(s.position, defs, s.battle, 0, options) &&
                   batch.supplied.front() == fresh && batch.supplied.back() == fresh && before == s,
               "Repeated pool changed preparation count, choice, state or RNG");
        const auto& invalid = batch.supplied.at(1);
        expect(!invalid.chosen() && invalid.nodes_evaluated == 0 &&
                   std::all_of(invalid.candidates.begin(), invalid.candidates.end(),
                       [](const auto& c) { return !c.feasible && c.doctrine_tag.empty() && c.root_visits == 0; }),
               "A supplied root bypassed validation or kept a previous decision");
        const auto good = *fresh.chosen();
        std::vector<JointCandidate> malformed(10, good);
        malformed[0].directives.clear();
        auto repeat = good.directives.front();
        repeat.assigned_reserves.clear();
        repeat.budget_floor = {};
        repeat.target = -1;
        repeat.mission = FrontMission::defend;
        malformed[1].directives.push_back(repeat);
        const auto repeated = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, {malformed[1]}, 1, options);
        expect(!repeated.chosen(), "Two directives for a single sector won the search");
        malformed[2].directives.front().sector = static_cast<int>(s.battle.command_centers.size());
        auto& bad_target = malformed[3].directives.front();
        bad_target.mission = FrontMission::defend;
        bad_target.target = s.position.grid.tile_count();
        malformed[4].directives.front().budget_floor.food = -1;
        malformed[5].directives.front().budget_floor.food = s.position.countries.at(0).resources.food + 1;
        malformed[6].directives.front().budget_floor.money = 2147483647;
        malformed[7].directives.front().reserve_departures = {{12345, 0}};
        malformed[8].directives.front().reviewed_round = s.battle.round + 1;
        malformed[9].surge = SurgeIntent{};
        const auto rejected = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, malformed,
                                                                 malformed.size(), options);
        for (const auto& c : rejected.candidates)
            expect(!c.feasible && !c.infeasibility_reason.empty() && c.nodes_evaluated == 0,
                   "Malformed external candidate participated in search");
        expect(!rejected.chosen() && !rejected.surge_admitted && rejected.nodes_evaluated == 0,
               "An invalid pool acquired a winner or an admission");
        for (const auto& c : malformed) {
            auto pending = s;
            commit_theater_joint_candidate(pending.position, defs, pending.battle, 0, fresh, &c);
            expect(pending == s, "Direct override bypassed current validation");
        }
        auto no_replies = options;
        no_replies.max_adversary_responses = 0;
        auto below_zero = no_replies;
        below_zero.max_adversary_responses = -1;
        expect(evaluate_theater_joint_tree(s.position, defs, s.battle, 0, below_zero) ==
                   evaluate_theater_joint_tree(s.position, defs, s.battle, 0, no_replies),
               "Negative reply cap wrapped around");
        auto foreign = fresh;
        foreign.country = 1;
        auto pending = s;
        commit_theater_joint_candidate(pending.position, defs, pending.battle, 0, foreign);
        auto old = fresh;
        --old.round;
        commit_theater_joint_candidate(pending.position, defs, pending.battle, 0, old);
        expect(pending == s, "Wrong seat or round contaminated a live view");
        auto changed = s;
        ++changed.battle.round;
        options.reserve_reach_turns = 1;
        const auto next = evaluate_theater_joint_batch(changed.position, defs, changed.battle, 1, true, {}, options);
        expect(next.preparations == 1 && next.generated ==
                   evaluate_theater_joint_tree(changed.position, defs, changed.battle, 1, options),
               "A new seat, turn or route horizon must have a fresh view");
        options.max_node_budget = 0;
        const auto empty = evaluate_theater_joint_batch(s.position, defs, s.battle, 0, false,
                                                        {{rev_pool, prefix}}, options);
        expect(!empty.preparations && empty.supplied.front().fallback_reason == "node_budget_exhausted",
               "Exhausted external search prepared a world");
    }

    // 4. Tight-budget comparable fallback (b=10): must never exceed 10 nodes or fall back to local.
    JointSearchConfig tight_cfg{};
    tight_cfg.max_node_budget = 10;
    tight_cfg.staged_budget_allocator = true;
    const auto tight_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, tight_cfg);
    expect(!tight_tr.fell_back_to_local && tight_tr.chosen() != nullptr &&
               tight_tr.nodes_evaluated <= 10 &&
               tight_tr.adjudication_mode == "staged_comparable_screen_fallback",
           "Tight budget must trigger explicit comparable screen fallback within 10 nodes");
    verify_projection(tight_tr);

    // 5. Rejected-extra-candidate control: appending a clearly inferior regroup-all candidate must not flip winner.
    std::vector<JointCandidate> extra_pool = stg_tr.candidates;
    JointCandidate dominated = extra_pool.front();
    dominated.label = "dominated_extra_control";
    for (auto& d : dominated.directives) {
        d.mission = FrontMission::regroup;
        d.assigned_reserves.clear();
    }
    extra_pool.push_back(dominated);
    const auto extra_tr = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, extra_pool,
                                                            static_cast<std::size_t>(stg_tr.ordinary_shortlist_count), stg_cfg);
    expect(extra_tr.chosen() != nullptr && extra_tr.nodes_evaluated <= 96 &&
               extra_tr.chosen()->directives == stg_tr.chosen()->directives,
           "Appending a rejected dominated candidate must not perturb staged winner");
}

void test_coord_handoff_contract(const CombatDefinitions& orig_defs) {
    CombatDefinitions base_defs = orig_defs;
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    base_defs.construction_supply[3] = {10, 15, 20};
    base_defs.installation_penalties[0] = {15, 15, 25};
    base_defs.installation_penalties[1] = {15, 15, 10};
    base_defs.installation_penalties[2] = {20, 20, 30};
    for (int fc = 37; fc <= 40; ++fc) base_defs.cards[fc] = {CardKind::fortress, 18 + (fc - 37), 0, 100, 50, 0};
    base_defs.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    base_defs.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    base_defs.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    base_defs.cards[44] = {CardKind::special, -1, 0, 100, 30, 0};
    base_defs.cards[45] = {CardKind::special, -1, 1, 100, 30, 0};
    base_defs.cards[46] = {CardKind::special, -1, 0, 50, 20, 0};
    CombatDefinitions coord_defs = base_defs;
    coord_defs.ai_ablation.operator_trial.seat = 0;
    coord_defs.ai_ablation.operator_trial.coord_handoff_contract = true;

    const char* stage = "case1";
    try {

    // 1. Coalition allied defend reserve binding + convergence (and fog invariance).
    {
        auto s = make_multi_theater_state(true);
        CombatCountrySnapshot ally{1, true, 0.0f}; // Same relationship_group=1 as country 0!
        ally.name = "rus";
        ally.army_country_name = "others";
        s.position.countries.emplace(2, ally);
        const int ally_city = 12 + 1 * 24;
        place_city(s, 2, ally_city, 3, -1, 0);
        place_unit(s, 2, ally_city, 0, 120, 1); // Allied city currently occupied
        const int reserve_tile = 7 + 1 * 24;    // 5 hexes away from allied city
        const auto res_id = place_unit(s, 0, reserve_tile, 0, 160, 0);
        place_city(s, 0, 2 + 1 * 24, 4, 0, 0);
        // Deep-fog enemy far away at x=22 (unseen from x=7 and x=12!)
        place_unit(s, 1, 22 + 1 * 24, 0, 160, 2);

        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::defend;
        dir.target = ally_city;
        dir.assigned_reserves = {res_id};
        s.position.countries.at(0).theater_directives[1] = dir;

        const auto& u = *s.position.tiles[reserve_tile].unit;
        const auto ord_off = directive_front_order(s.position, base_defs, 0, u);
        const auto ord_on = directive_front_order(s.position, coord_defs, 0, u);
        expect(ord_off.has_value() && ord_off->reserve_city == -1 && ord_off->reserve_unit == 0,
               "Default OFF must leave coalition defend reserve binding unchanged");
        expect(ord_on.has_value() && ord_on->reserve_city == ally_city && ord_on->reserve_unit == res_id,
               "coord_handoff ON must bind reserve_city/reserve_unit for allied coalition defend target");

        const auto vis = compute_theater_visibility(s.position, coord_defs, 0);
        expect(vis[22 + 1 * 24] == 0, "Deep-fog enemy tile must remain unseen in coalition reserve test");
        AiUnitRequest req{reserve_tile, {AiCategory::tactical_move, AiCategory::attack, AiCategory::wait}};
        const auto eng_off = plan_ai_engagement(s.position, base_defs, 0, s.bounds, req, &*ord_off, vis);
        const auto eng_on = plan_ai_engagement(s.position, coord_defs, 0, s.bounds, req, &*ord_on, vis);
        expect(!eng_off.has_value(), "Baseline engagement drops quiet allied coalition defend reserve");
        expect(eng_on.has_value() && eng_on->intermediate != reserve_tile &&
                   s.position.grid.distance(eng_on->intermediate, ally_city) <
                       s.position.grid.distance(reserve_tile, ally_city),
               "coord_handoff ON must converge coalition defend reserve toward allied city");

        // Fog-invariance check: mutate hidden enemy in deep fog!
        auto alt = s;
        alt.position.tiles[22 + 1 * 24].unit->strength = 40;
        place_unit(alt, 1, 23 + 2 * 24, 1, 180, 2);
        const auto alt_vis = compute_theater_visibility(alt.position, coord_defs, 0);
        const auto eng_alt = plan_ai_engagement(alt.position, coord_defs, 0, alt.bounds, req, &*ord_on, alt_vis);
        expect(eng_alt.has_value() && eng_alt->intermediate == eng_on->intermediate,
               "coord_handoff coalition convergence must be strictly invariant to hidden fog mutations");
    }

    // 2. strategic_unit non-desertion: do not walk away from defended city onto empty hostile open grass.
    stage = "case2";
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 2;
        s.position.dynamic_battlefield = false;
        const int own_city = 11 + 1 * 24;
        place_city(s, 0, own_city, 3, -1, 0);
        place_unit(s, 0, own_city, 0, 160, 1);
        s.position.tiles[own_city].unit->movement = 0;
        s.position.tiles[own_city].unit->attack_blocked = true;
        // Defender right next to defended city at (12,1); empty hostile plains strictly farther away at (14,1..16,1).
        const int def_tile = 12 + 1 * 24;
        place_unit(s, 0, def_tile, 0, 160, 1);
        for (int x = 14; x <= 17; ++x) {
            s.position.tiles[x + 1 * 24].country = 1;
            s.position.countries.at(1).territory_order.push_back(x + 1 * 24);
        }
        s.position.countries.at(0).resources = {0, 0, 500}; // No production actions
        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::defend;
        dir.target = own_city;
        s.position.countries.at(0).theater_directives[1] = dir;
        s.position.countries.at(0).front = {FrontMission::defend, own_city, 1};

        PlatformRandom rng_off{12345u};
        PlatformRandom rng_on{12345u};
        const auto plan_off = plan_ai_action(s.position, base_defs, s.battle, 0, s.bounds, rng_off, AiPolicy::enhanced);
        const auto plan_on = plan_ai_action(s.position, coord_defs, s.battle, 0, s.bounds, rng_on, AiPolicy::enhanced);
        expect(plan_off.has_value() && plan_off->source == def_tile &&
                   s.position.grid.distance(plan_off->intermediate, own_city) >
                       s.position.grid.distance(def_tile, own_city),
               "Baseline strategic_unit deserts defended city onto empty hostile grass");
        expect(plan_on && plan_on->kind == AiPlanKind::move_or_wait && plan_on->source == def_tile &&
                   s.position.grid.distance(plan_on->intermediate, own_city) == 1,
               "coord_handoff must keep the defender next to the city");
        if (CandidateDecision::built) {
            // The map contains unclaimed stops beside the defended city.
            // A legal stop should survive the rejection of a farther conquest.
            const int stop = plan_on->intermediate;
            auto played = s;
            expect(stop != def_tile && !s.position.tiles[stop].country &&
                       execute_movement(played.position, coord_defs, 0, def_tile, stop, played.battle,
                                        played.battle_random, played.platform_random).status == MovementStatus::applied &&
                       played.position.tiles[stop].country == 0 && played.position.tiles[stop].unit &&
                       played.position.tiles[stop].unit->identity == s.position.tiles[def_tile].unit->identity &&
                       played.position.tiles[own_city].unit == s.position.tiles[own_city].unit,
                   "Guard-compatible occupation was lost or disturbed the garrison");
        } else {
            expect(plan_on->intermediate == def_tile, "Closed build changed its original guarded wait");
        }

        // Remove the territorial gain without closing any route. Only the
        // distant hostile plains reward a march, so the guard must still wait.
        for (int tile = 0; tile < s.position.grid.tile_count(); ++tile)
            if (!s.position.tiles[tile].country) change_territory_owner(s.position, tile, 0);
        PlatformRandom hold_rng{12345u};
        const auto hold = plan_ai_action(s.position, coord_defs, s.battle, 0, s.bounds, hold_rng, AiPolicy::enhanced);
        expect(hold && hold->kind == AiPlanKind::move_or_wait && hold->source == def_tile &&
                   hold->intermediate == def_tile, "Only an incompatible advance remained, but the guard left");
    }

    // 3. Sector-wide besieged-city crisis relief parity for a second vacant non-capital city.
    stage = "case3";
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 3;
        s.position.dynamic_battlefield = false;
        s.position.countries.at(0).resources = {0, 0, 500};
        // Sector 1 has TWO own cities: City A at (9,1) is dir.target and safely held;
        // City B at (13,1) is a VACANT level-2 non-capital city with an adjacent hostile infantry at (14,1)!
        const int city_a = 9 + 1 * 24;
        const int city_b = 13 + 1 * 24;
        const int relief_src = 11 + 1 * 24;
        const int foe_tile = 14 + 1 * 24;
        place_city(s, 0, city_a, 3, -1, 0);
        place_unit(s, 0, city_a, 0, 160, 1);
        s.position.tiles[city_a].unit->movement = 0;
        s.position.tiles[city_a].unit->attack_blocked = true;
        place_city(s, 0, city_b, 2, -1, 0); // Non-capital, non-objective, VACANT!
        place_unit(s, 0, relief_src, 0, 160, 1); // Can reach city_b in 1 turn (dist=2, move=8)
        place_unit(s, 1, foe_tile, 0, 150, 1);   // Adjacent to city_b -> enemy_can_enter == true!

        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::defend;
        dir.target = city_a;
        s.position.countries.at(0).theater_directives[1] = dir;
        s.position.countries.at(0).front = {FrontMission::defend, city_a, 1};

        PlatformRandom rng_off{54321u};
        PlatformRandom rng_on{54321u};
        const auto plan_off = plan_ai_action(s.position, base_defs, s.battle, 0, s.bounds, rng_off, AiPolicy::enhanced);
        const auto plan_on = plan_ai_action(s.position, coord_defs, s.battle, 0, s.bounds, rng_on, AiPolicy::enhanced);
        expect(plan_on.has_value() && plan_on->kind == AiPlanKind::move_or_wait &&
                   plan_on->source == relief_src && plan_on->intermediate == city_b,
               "coord_handoff ON must relieve secondary vacant besieged non-capital city in sector");
        expect(!plan_off.has_value() || plan_off->intermediate != city_b,
               "Baseline without coord_handoff misses secondary vacant non-capital city relief");
    }
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("test_coord_handoff_contract[") + stage + "]: " + e.what());
    }
}

void test_coord_oep_relief_comparison(const CombatDefinitions& orig_defs) {
    CombatDefinitions base_defs = orig_defs;
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    base_defs.construction_supply[3] = {10, 15, 20};
    base_defs.installation_penalties[0] = {15, 15, 25};
    base_defs.installation_penalties[1] = {15, 15, 10};
    base_defs.installation_penalties[2] = {20, 20, 30};
    for (int fc = 37; fc <= 40; ++fc) base_defs.cards[fc] = {CardKind::fortress, 18 + (fc - 37), 0, 100, 50, 0};
    base_defs.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    base_defs.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    base_defs.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    base_defs.cards[44] = {CardKind::special, -1, 0, 100, 30, 0};
    base_defs.cards[45] = {CardKind::special, -1, 1, 100, 30, 0};
    base_defs.cards[46] = {CardKind::special, -1, 0, 50, 20, 0};
    CombatDefinitions mode1_defs = base_defs;
    mode1_defs.ai_ablation.operator_trial.seat = 0;
    mode1_defs.ai_ablation.operator_trial.coord_handoff_contract = true;
    mode1_defs.ai_ablation.operator_trial.coord_handoff_oep_relief = false;
    CombatDefinitions mode2_defs = mode1_defs;
    mode2_defs.ai_ablation.operator_trial.coord_handoff_oep_relief = true;

    // 1. Genuine emergency preserved pre-OEP under mode 2: vacant capital with adjacent enemy still triggers relief!
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500};
        const int cap_tile = 11 + 1 * 24;
        const int relief_src = 9 + 1 * 24;
        const int foe_tile = 12 + 1 * 24;
        place_city(s, 0, cap_tile, 4, 0, 0); // Capital (capital_id=0), VACANT!
        place_unit(s, 0, relief_src, 0, 160, 1);
        place_unit(s, 1, foe_tile, 0, 150, 1);
        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::defend;
        dir.target = cap_tile;
        s.position.countries.at(0).theater_directives[1] = dir;
        s.position.countries.at(0).front = {FrontMission::defend, cap_tile, 1};
        PlatformRandom rng{777u};
        const auto plan = plan_ai_action(s.position, mode2_defs, s.battle, 0, s.bounds, rng, AiPolicy::enhanced);
        expect(plan.has_value() && plan->kind == AiPlanKind::move_or_wait &&
                   plan->source == relief_src && plan->intermediate == cap_tile,
               "mode 2 must preserve pre-OEP genuine emergency relief on a vacant capital");
    }

    // 2. Non-emergency vacant city compared in OEP (FRA-like): attack+capture beats yanking striker into minor town!
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500};
        // Own vacant non-capital cityL2 at (10,1); weak 12-HP enemy inside hostile cityL3 at (11,1);
        // our stationary shooter at (12,1) (mv=0, can attack (11,1)!) and full-strength cavalry at (8,1) (can reach (10,1) or (11,1)!).
        const int vac_city = 10 + 1 * 24;
        const int foe_city = 11 + 1 * 24;
        const int shooter = 12 + 1 * 24;
        const int cav_src = 8 + 1 * 24;
        place_city(s, 0, vac_city, 2, -1, 0);
        place_city(s, 1, foe_city, 3, -1, 0);
        place_unit(s, 1, foe_city, 0, 12, 1);
        s.position.tiles[foe_city].unit->maximum_strength = 60;
        place_unit(s, 0, shooter, 0, 160, 1);
        s.position.tiles[shooter].unit->movement = 0; // Ready to shoot foe_city!
        place_unit(s, 0, cav_src, 1, 180, 1); // Can reach vac_city (dist 2) or foe_city (dist 3)
        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::advance;
        dir.target = foe_city;
        s.position.countries.at(0).theater_directives[1] = dir;
        s.position.countries.at(0).front = {FrontMission::advance, foe_city, 1};

        PlatformRandom r1{111u}, r2{111u};
        const auto p1 = plan_ai_action(s.position, mode1_defs, s.battle, 0, s.bounds, r1, AiPolicy::enhanced);
        const auto p2 = plan_ai_action(s.position, mode2_defs, s.battle, 0, s.bounds, r2, AiPolicy::enhanced);
        expect(p1.has_value() && p1->source == cav_src && p1->intermediate == vac_city,
               "mode 1 pre-OEP override yanks cavalry into vacant minor city");
        expect(p2.has_value() && !(p2->source == cav_src && p2->intermediate == vac_city),
               "mode 2 compares inside OEP and prefers killing/capturing over yanking cavalry into vacant minor city");
    }

    // 3. Non-emergency vacant city chosen by OEP when warranted (AUS-like): unkillable enemy adjacent -> OEP relieves!
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500};
        const int vac_city = 11 + 1 * 24;
        const int def_src = 9 + 1 * 24;
        const int foe_tile = 12 + 1 * 24;
        place_city(s, 0, vac_city, 2, -1, 0); // Non-capital, non-objective, VACANT!
        place_unit(s, 0, def_src, 0, 120, 1); // Can step into vac_city (dist 2), cannot kill foe
        place_unit(s, 1, foe_tile, 0, 260, 1); // Strong enemy adjacent to vac_city
        // Deep-fog enemy far away for fog-invariance check
        place_unit(s, 1, 22 + 1 * 24, 0, 150, 2);
        TheaterDirective dir{};
        dir.sector = 1;
        dir.mission = FrontMission::defend;
        dir.target = 2 + 1 * 24; // Different defended target so vac_city is secondary non-emergency!
        place_city(s, 0, 2 + 1 * 24, 3, -1, 0);
        s.position.countries.at(0).theater_directives[1] = dir;
        s.position.countries.at(0).front = {FrontMission::defend, 2 + 1 * 24, 1};

        PlatformRandom r2{222u};
        const auto p2 = plan_ai_action(s.position, mode2_defs, s.battle, 0, s.bounds, r2, AiPolicy::enhanced);
        expect(p2.has_value() && p2->kind == AiPlanKind::move_or_wait &&
                   p2->source == def_src && p2->intermediate == vac_city,
               "mode 2 OEP Ply-2 comparison must select relieving vacant city threatened by unkillable enemy");

        // Fog-invariance check
        auto alt = s;
        alt.position.tiles[22 + 1 * 24].unit->strength = 30;
        place_unit(alt, 1, 23 + 2 * 24, 1, 180, 2);
        PlatformRandom r2_alt{222u};
        const auto p2_alt = plan_ai_action(alt.position, mode2_defs, alt.battle, 0, alt.bounds, r2_alt, AiPolicy::enhanced);
        expect(p2_alt.has_value() && p2_alt->source == p2->source && p2_alt->intermediate == p2->intermediate,
               "mode 2 OEP-compared relief must be strictly invariant to hidden fog mutations");
    }

    // 4. Strict zero-extra-eval OEP budget invariant on n_units >= 4 cluster (Ply-1 and Ply-2 evals <= baseline).
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500};
        const int vac_city = 11 + 1 * 24;
        place_city(s, 0, vac_city, 2, -1, 0);
        place_unit(s, 0, 9 + 1 * 24, 0, 120, 1);
        place_unit(s, 0, 9 + 2 * 24, 0, 110, 1);
        place_unit(s, 0, 10 + 2 * 24, 1, 130, 1);
        place_unit(s, 0, 8 + 1 * 24, 0, 100, 1);
        place_unit(s, 1, 12 + 1 * 24, 0, 240, 1);
        place_unit(s, 1, 12 + 2 * 24, 0, 180, 1);
        FrontOrder ord{FrontMission::defend, vac_city, 1};
        const auto vis = compute_theater_visibility(s.position, base_defs, 0);
        AiUnitRequest lead{9 + 1 * 24, {AiCategory::tactical_move, AiCategory::attack, AiCategory::wait}};
        OepClusterDiagnostics d0{}, d2{};
        (void)plan_oep_tactical_action(s.position, base_defs, s.battle, 0, s.bounds, lead, &ord, vis, nullptr, &d0);
        (void)plan_oep_tactical_action(s.position, mode2_defs, s.battle, 0, s.bounds, lead, &ord, vis, nullptr, &d2);
        expect(d0.ran_oep && d2.ran_oep && d2.cluster_friendly_count >= 4,
               "Budget invariant test requires a >=4-unit OEP cluster");
        expect(d2.total_ply1_evals <= d0.total_ply1_evals && d2.total_ply2_evals <= d0.total_ply2_evals,
               "mode 2 must not exceed baseline OEP Ply-1 or Ply-2 evaluation counts");
    }
}

void test_psec_scsa_tactical_handoff(const CombatDefinitions& base_defs_in) {
    CombatDefinitions base_defs = base_defs_in;
    for (int c = 1; c <= 48; ++c) {
        if (!base_defs.cards.contains(c)) base_defs.cards[c] = {CardKind::fortress, 0, 0, 9999, 9999, 0};
    }
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    CombatDefinitions scsa_defs = base_defs;
    scsa_defs.ai_ablation.operator_trial.seat = 0;
    scsa_defs.ai_ablation.operator_trial.coord_handoff_psec_scsa_mode = 1;
    CombatDefinitions guarded_defs = base_defs;
    guarded_defs.ai_ablation.operator_trial.seat = 0;
    guarded_defs.ai_ablation.operator_trial.coord_handoff_psec_scsa_mode = 2;

    struct AdvisorOrderObserver final : public DecisionObserver {
        std::optional<FrontOrder> last_order{};
        bool shared_belief = false;
        void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState* belief,
                             std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {
            shared_belief = belief && belief == last_ai_plan_cached_belief();
        }
        void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
        void relief_moves(std::span<const int>) override {}
        void routine_bypass() override {}
        void oep_decision(const OepDecisionTelemetry&) override {}
        void oep_candidate(int, int, bool, bool) override {}
        void opportunity(const CombatSnapshot&, const CombatDefinitions&, int,
                         const PlanObservation& o, const std::optional<AiPlan>&) override {
            last_order = o.order;
        }
        void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
        void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
    };

    // 1. Two-subfront player_sector (diameter > 8, both active): default sends both units east; opt-in splits orders.
    {
        auto s = make_multi_theater_state(false);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.player_sector = 0;
        s.position.delegated_turn = false;
        s.position.countries.at(0).ai_controlled = false;
        s.position.countries.at(0).resources = {0, 0, 500};
        s.position.countries.at(0).army_technology[0] = 0;
        s.position.countries.at(0).army_technology[6] = 0;
        s.position.geographic_sectors.assign(s.position.tiles.size(), 0);

        const int west_foe = 0 + 1 * 24;
        const int west_city = 3 + 1 * 24;
        const int west_unit = 4 + 1 * 24;
        const int east_unit = 18 + 1 * 24;
        const int east_city = 20 + 1 * 24;
        const int east_foe1 = 21 + 1 * 24;
        const int east_foe2 = 22 + 1 * 24;

        place_city(s, 1, west_foe, 2, -1, 0);
        place_unit(s, 1, west_foe, 0, 120, 0);
        place_city(s, 0, west_city, 3, -1, 0);
        place_unit(s, 0, west_unit, 0, 160, 0); // Acts first in territory_order!

        place_city(s, 0, east_city, 3, -1, 1);
        place_unit(s, 0, east_city, 0, 140, 0);
        s.position.tiles[east_city].unit->movement = 0;
        s.position.tiles[east_city].unit->attack_blocked = true;
        place_unit(s, 0, east_unit, 0, 160, 0);
        place_unit(s, 1, east_foe1, 0, 220, 0);
        place_unit(s, 1, east_foe2, 0, 180, 0);
        // Dark fog unit midway south (dist >= 7 from all friendly units/cities, outside vision radius 4)
        place_unit(s, 1, 11 + 3 * 24, 0, 150, 0);

        const auto pord = plan_player_sector_front(s.position, base_defs, s.battle, 0);
        expect(pord.mission == FrontMission::defend && pord.target == east_city,
               "Primary local-advisor order must be defend@east_city");
        s.position.countries.at(0).front = pord;

        // First verify pre-OEP emergency relief is untouched when east_city is vacant!
        {
            auto s_emerg = s;
            s_emerg.position.tiles[east_city].unit.reset();
            PlatformRandom re0{42u}, re1{42u};
            const auto pe0 = plan_ai_action(s_emerg.position, base_defs, s_emerg.battle, 0, s_emerg.bounds, re0, AiPolicy::enhanced);
            const auto pe1 = plan_ai_action(s_emerg.position, scsa_defs, s_emerg.battle, 0, s_emerg.bounds, re1, AiPolicy::enhanced);
            expect(pe0 == pe1 && pe1.has_value() && pe1->source == east_unit && pe1->intermediate == east_city,
                   "Pre-OEP emergency relief policy must remain unchanged under opt-in SCSA tactical handoff");
        }

        AdvisorOrderObserver obs0{}, obs1{};
        decision_observer = &obs0;
        PlatformRandom r0{42u};
        const auto p0 = plan_ai_action(s.position, base_defs, s.battle, 0, s.bounds, r0, AiPolicy::enhanced);
        decision_observer = &obs1;
        PlatformRandom r1{42u};
        const auto p1 = plan_ai_action(s.position, scsa_defs, s.battle, 0, s.bounds, r1, AiPolicy::enhanced);
        decision_observer = nullptr;

        expect(p0.has_value() && obs0.last_order.has_value() && obs0.last_order->target == east_city,
               "Default single local-advisor must hand east_city order even to west subfront unit");
        expect(p1.has_value() && obs1.last_order.has_value() && obs1.last_order->target == west_foe,
               "Opt-in SCSA tactical handoff must hand west subfront unit its west SCSA target");

        // The large-board path keeps visibility across calls. Reassign only the western
        // contact to another theater, without changing sight, armies or the primary order.
        {
            auto large = s;
            large.position.grid.height = 172;
            large.position.tiles.resize(large.position.grid.tile_count());
            large.position.geographic_sectors.resize(large.position.tiles.size(), 0);
            const auto decide = [&](const auto& game) {
                AdvisorOrderObserver observer{};
                decision_observer = &observer;
                PlatformRandom rng{42u};
                const auto plan = plan_ai_action(game.position, scsa_defs, game.battle, 0, game.bounds,
                                                 rng, AiPolicy::enhanced);
                decision_observer = nullptr;
                expect(plan && observer.last_order, "Missing large-board advisor decision");
                return std::make_pair(*observer.last_order, *plan);
            };
            expect(decide(large).first.target == west_foe, "Large board must exercise the dual handoff");
            large.position.geographic_sectors[west_foe] = 1;
            const auto warm = decide(large);
            decide(s); // Evict the large board by changing the visibility dimensions.
            const auto cold = decide(large);
            expect(cold.first.target == east_city, "Western threat no longer belongs to this theater");
            expect(warm == cold, "A cached subfront survived a change in geographic sector assignment");

            // With no primary order and no prior contacts, the front planner
            // still needs the same current picture as tactical planning.
            large.position.countries.at(0).front = {};
            AdvisorOrderObserver local{};
            decision_observer = &local;
            PlatformRandom rng{42u};
            const auto before = rng.state();
            const auto plan = plan_ai_action(large.position, base_defs, large.battle, 0, large.bounds,
                                             rng, AiPolicy::enhanced);
            decision_observer = nullptr;
            expect(plan && local.last_order && local.last_order->target == east_city && before == rng.state(),
                   "Local advisor lost the primary order or consumed random state");
            expect(local.shared_belief, "Local advisor rebuilt a private belief before tactical selection");
        }

        // Verify east unit still keeps primary local-advisor order (defend@east_city) once west unit has moved.
        auto s_east = s;
        s_east.position.tiles[west_unit].unit->movement = 0;
        s_east.position.tiles[west_unit].unit->attack_blocked = true;
        AdvisorOrderObserver obs_e{};
        decision_observer = &obs_e;
        PlatformRandom re{42u};
        const auto pe = plan_ai_action(s_east.position, scsa_defs, s_east.battle, 0, s_east.bounds, re, AiPolicy::enhanced);
        decision_observer = nullptr;
        expect(pe.has_value() && obs_e.last_order.has_value() && obs_e.last_order->target == east_city &&
                   obs_e.last_order->mission == FrontMission::defend,
               "Opt-in SCSA tactical handoff must preserve primary psec_order on its own subfront");

        // Verify strict fog invariance against hidden enemy mutation.
        auto s_fog = s;
        s_fog.position.tiles[11 + 3 * 24].unit->strength = 40;
        place_unit(s_fog, 1, 12 + 3 * 24, 1, 180, 0);
        AdvisorOrderObserver obs_f{};
        decision_observer = &obs_f;
        PlatformRandom rf{42u};
        const auto pf = plan_ai_action(s_fog.position, scsa_defs, s_fog.battle, 0, s_fog.bounds, rf, AiPolicy::enhanced);
        decision_observer = nullptr;
        expect(pf == p1 && obs_f.last_order == obs1.last_order,
               "Opt-in SCSA tactical handoff must be strictly invariant to hidden fog mutations");

        // 1b. Guarded dual mode (mode 2): reserve already committed to threatened primary defense (`issued_round < round`,
        // unengaged `ai_nearby_threat == 0`) stays on `defend@east_city`, while engaged west unit (`west_unit`, dist=4)
        // STILL receives valid secondary `advance@west_foe` (no blanket disable) and remains strictly fog-invariant.
        {
            auto s_guard = s;
            const int rear_reserve = 7 + 1 * 24; // dist 7 from west_foe (unengaged), dist 4 from west_city (in west sf)
            place_unit(s_guard, 0, rear_reserve, 0, 140, 0);
            s_guard.position.countries.at(0).front.issued_round = 2; // Committed prior to round 3.

            // First check engaged west_unit (acts first): STILL gets secondary advance@west_foe under guarded mode,
            // and OEP must NOT hijack unengaged rear_reserve under that secondary offense order.
            AdvisorOrderObserver obs_gw{};
            decision_observer = &obs_gw;
            PlatformRandom rgw{42u};
            const auto pgw = plan_ai_action(s_guard.position, guarded_defs, s_guard.battle, 0, s_guard.bounds, rgw, AiPolicy::enhanced);
            decision_observer = nullptr;
            expect(pgw.has_value() && pgw->source != rear_reserve &&
                       obs_gw.last_order.has_value() && obs_gw.last_order->target == west_foe,
                   "Guarded dual mode must NOT blanket-disable engaged secondary-front actions or let OEP hijack protected reserves");

            // Now spend west_unit and east_unit so rear_reserve acts next: unguarded reassigns rear_reserve to west_foe,
            // guarded keeps rear_reserve on threatened primary defense (east_city)!
            auto s_res = s_guard;
            s_res.position.tiles[west_unit].unit->movement = 0;
            s_res.position.tiles[west_unit].unit->attack_blocked = true;
            s_res.position.tiles[east_unit].unit->movement = 0;
            s_res.position.tiles[east_unit].unit->attack_blocked = true;

            AdvisorOrderObserver obs_ru{}, obs_rg{}, obs_rf{};
            decision_observer = &obs_ru;
            PlatformRandom rru{42u};
            const auto pru = plan_ai_action(s_res.position, scsa_defs, s_res.battle, 0, s_res.bounds, rru, AiPolicy::enhanced);
            decision_observer = &obs_rg;
            PlatformRandom rrg{42u};
            const auto prg = plan_ai_action(s_res.position, guarded_defs, s_res.battle, 0, s_res.bounds, rrg, AiPolicy::enhanced);
            decision_observer = nullptr;
            expect(pru.has_value() && pru->source == rear_reserve &&
                       obs_ru.last_order.has_value() && obs_ru.last_order->target == west_foe,
                   "Unguarded dual mode reassigns unengaged west-side reserve to secondary offense");
            expect(prg.has_value() && prg->source == rear_reserve &&
                       obs_rg.last_order.has_value() && obs_rg.last_order->target == east_city &&
                       obs_rg.last_order->mission == FrontMission::defend,
                   "Guarded dual mode must keep unengaged reserve committed to threatened primary defense");

            // Verify explicit FrontOrder::reserve_unit stays protected even when issued_round == battle.round.
            auto s_exp = s_res;
            s_exp.position.countries.at(0).front.issued_round = s_exp.battle.round;
            s_exp.position.countries.at(0).front.reserve_unit = s_exp.position.tiles[rear_reserve].unit->identity;
            AdvisorOrderObserver obs_exp{};
            decision_observer = &obs_exp;
            PlatformRandom rexp{42u};
            const auto pexp = plan_ai_action(s_exp.position, guarded_defs, s_exp.battle, 0, s_exp.bounds, rexp, AiPolicy::enhanced);
            decision_observer = nullptr;
            expect(pexp.has_value() && obs_exp.last_order.has_value() && obs_exp.last_order->target == east_city,
                   "Guarded dual mode must protect explicit FrontOrder::reserve_unit even on same-turn defense");

            // Verify strict dark-fog invariance under guarded dual mode.
            auto s_rfog = s_res;
            s_rfog.position.tiles[11 + 3 * 24].unit->strength = 35;
            place_unit(s_rfog, 1, 13 + 3 * 24, 1, 175, 0);
            decision_observer = &obs_rf;
            PlatformRandom rrf{42u};
            const auto prf = plan_ai_action(s_rfog.position, guarded_defs, s_rfog.battle, 0, s_rfog.bounds, rrf, AiPolicy::enhanced);
            decision_observer = nullptr;
            expect(prf == prg && obs_rf.last_order == obs_rg.last_order,
                   "Guarded dual mode must be strictly invariant to hidden fog mutations");
        }
    }

    // 2. Single-front compact player_sector (subfront_count == 1): both opt-in modes stay bit-for-bit identical to default.
    {
        auto s = make_multi_theater_state(false);
        s.battle.round = 3;
        s.position.dynamic_battlefield = true;
        s.position.player_sector = 0;
        s.position.delegated_turn = false;
        s.position.countries.at(0).ai_controlled = false;
        s.position.countries.at(0).resources = {0, 0, 500};
        s.position.countries.at(0).army_technology[0] = 0;
        s.position.countries.at(0).army_technology[6] = 0;
        s.position.geographic_sectors.assign(s.position.tiles.size(), 0);

        place_city(s, 0, 10 + 1 * 24, 3, -1, 1);
        place_unit(s, 0, 9 + 1 * 24, 0, 160, 0);
        place_unit(s, 0, 11 + 1 * 24, 0, 140, 0);
        place_unit(s, 1, 12 + 1 * 24, 0, 180, 0);
        s.position.countries.at(0).front = plan_player_sector_front(s.position, base_defs, s.battle, 0);

        AdvisorOrderObserver o0{}, o1{}, o2{};
        decision_observer = &o0;
        PlatformRandom r0{99u};
        const auto p0 = plan_ai_action(s.position, base_defs, s.battle, 0, s.bounds, r0, AiPolicy::enhanced);
        decision_observer = &o1;
        PlatformRandom r1{99u};
        const auto p1 = plan_ai_action(s.position, scsa_defs, s.battle, 0, s.bounds, r1, AiPolicy::enhanced);
        decision_observer = &o2;
        PlatformRandom r2{99u};
        const auto p2 = plan_ai_action(s.position, guarded_defs, s.battle, 0, s.bounds, r2, AiPolicy::enhanced);
        decision_observer = nullptr;
        expect(p0 == p1 && o0.last_order == o1.last_order && p0 == p2 && o0.last_order == o2.last_order,
               "Compact one-front player_sector must stay bit-for-bit identical under both opt-in SCSA handoff modes");
    }
}

void test_psec_defend_hold_handoff(const CombatDefinitions& base_defs_in) {
    CombatDefinitions base_defs = base_defs_in;
    CombatDefinitions hold1_defs = base_defs_in;
    hold1_defs.ai_ablation.operator_trial.seat = 0;
    hold1_defs.ai_ablation.operator_trial.coord_handoff_psec_defend_hold_mode = 1;
    CombatDefinitions hold2_defs = base_defs_in;
    hold2_defs.ai_ablation.operator_trial.seat = 0;
    hold2_defs.ai_ablation.operator_trial.coord_handoff_psec_defend_hold_mode = 2;

    auto s = make_multi_theater_state(false);
    s.battle.round = 11;
    s.position.dynamic_battlefield = true;
    s.position.player_sector = 0;
    s.position.delegated_turn = false;
    s.position.countries.at(0).ai_controlled = false;
    s.position.countries.at(0).resources = {0, 0, 500};
    s.position.geographic_sectors.assign(s.position.tiles.size(), 0);

    // City A (prior.target, reviewed_round == 11) has 1 adjacent enemy and an unsettled mobile defender (mv > 0).
    // City B (newly threatened/captured mid-turn) has 2 adjacent enemies -> higher raw defense score than City A.
    const int city_a = 4 + 1 * 24;
    const int foe_a = 5 + 1 * 24;
    const int city_b = 10 + 1 * 24;
    const int foe_b1 = 11 + 1 * 24;
    const int foe_b2 = 10 + 2 * 24;
    const int dark_fog_foe = 21 + 2 * 24; // dist >= 10 from all friendly tiles (strictly dark fog)

    place_city(s, 0, city_a, 3, -1, 0);
    place_unit(s, 0, city_a, 0, 160, 0); // movement > 0, command_sector == 0 == player_sector
    place_unit(s, 1, foe_a, 0, 180, 0);

    place_city(s, 0, city_b, 3, -1, 0);
    place_unit(s, 0, city_b, 0, 220, 0);
    s.position.tiles[city_b].unit->movement = 0; // Already settled inside newly captured city_b
    place_unit(s, 1, foe_b1, 0, 200, 0);
    place_unit(s, 1, foe_b2, 0, 200, 0);
    place_unit(s, 1, dark_fog_foe, 0, 150, 0);

    s.position.countries.at(0).front = {FrontMission::defend, city_a, 0, 9, 11};

    // 1. Default OFF retargets mid-turn to city_b despite city_a having an unsettled defender.
    const auto ord_off = plan_player_sector_front(s.position, base_defs, s.battle, 0);
    expect(ord_off.mission == FrontMission::defend && ord_off.target == city_b,
           "Default OFF must retarget mid-turn to higher-score threatened city_b");

    // 2. Both mode 1 and mode 2 hold defend@city_a while city_a is threatened and has a mobile commandable defender.
    const auto ord_hold1 = plan_player_sector_front(s.position, hold1_defs, s.battle, 0);
    const auto ord_hold2 = plan_player_sector_front(s.position, hold2_defs, s.battle, 0);
    expect(ord_hold1.mission == FrontMission::defend && ord_hold1.target == city_a &&
               ord_hold1.issued_round == 9 && ord_hold1.reviewed_round == 11,
           "Opt-in mode 1 defend-hold must keep threatened prior defend city_a while defender is unsettled");
    expect(ord_hold2 == ord_hold1,
           "Opt-in mode 2 defend-hold must keep threatened prior defend city_a when occupied by a mobile commandable defender");

    // 3. Key mode-1 vs mode-2 distinction: when city_a is ALREADY EMPTY, mode 1 holds it, mode 2 releases to city_b!
    {
        auto s_vac = s;
        s_vac.position.tiles[city_a].unit.reset();
        const auto ord_vac1 = plan_player_sector_front(s_vac.position, hold1_defs, s_vac.battle, 0);
        const auto ord_vac2 = plan_player_sector_front(s_vac.position, hold2_defs, s_vac.battle, 0);
        expect(ord_vac1.mission == FrontMission::defend && ord_vac1.target == city_a,
               "Mode 1 defend-hold keeps vacant prior defend city_a");
        expect(ord_vac2.mission == FrontMission::defend && ord_vac2.target == city_b,
               "Mode 2 defend-hold must NOT reserve an already-empty city_a; must release to higher-threat city_b");
    }

    // 4. Mode 2 must NOT hold when city_a's unit belongs to a different command_sector (not commandable in this turn).
    {
        auto s_noncmd = s;
        s_noncmd.position.tiles[city_a].unit->command_sector = 1; // != player_sector(0)
        const auto ord_nc2 = plan_player_sector_front(s_noncmd.position, hold2_defs, s_noncmd.battle, 0);
        expect(ord_nc2.mission == FrontMission::defend && ord_nc2.target == city_b,
               "Mode 2 defend-hold must NOT hold when city_a's unit is not commandable in this turn");
    }

    // 5. Both modes release immediately once city_a's defender settles (movement == 0) or has broken morale (-3).
    {
        auto s_settled = s;
        s_settled.position.tiles[city_a].unit->movement = 0;
        const auto ord_s1 = plan_player_sector_front(s_settled.position, hold1_defs, s_settled.battle, 0);
        const auto ord_s2 = plan_player_sector_front(s_settled.position, hold2_defs, s_settled.battle, 0);
        expect(ord_s1.mission == FrontMission::defend && ord_s1.target == city_b && ord_s2 == ord_s1,
               "Both modes must release to city_b once city_a defender has movement == 0");

        auto s_broken = s;
        s_broken.position.tiles[city_a].unit->morale = -3;
        const auto ord_m2 = plan_player_sector_front(s_broken.position, hold2_defs, s_broken.battle, 0);
        expect(ord_m2.mission == FrontMission::defend && ord_m2.target == city_b,
               "Mode 2 must release to city_b when city_a defender has morale == -3 (immobile)");
    }

    // 6. Both modes release once city_a's defender is stationary garrison behavior (behavior == 3).
    {
        auto s_beh = s;
        s_beh.position.tiles[city_a].unit->behavior = 3;
        const auto ord_b1 = plan_player_sector_front(s_beh.position, hold1_defs, s_beh.battle, 0);
        const auto ord_b2 = plan_player_sector_front(s_beh.position, hold2_defs, s_beh.battle, 0);
        expect(ord_b1.mission == FrontMission::defend && ord_b1.target == city_b && ord_b2 == ord_b1,
               "Both modes must release to city_b when city_a defender cannot move (behavior == 3)");
    }

    // 7. Both modes release immediately once city_a's threat clears.
    {
        auto s_clear = s;
        s_clear.position.tiles[foe_a].unit.reset();
        const auto ord_c1 = plan_player_sector_front(s_clear.position, hold1_defs, s_clear.battle, 0);
        const auto ord_c2 = plan_player_sector_front(s_clear.position, hold2_defs, s_clear.battle, 0);
        expect(ord_c1.mission == FrontMission::defend && ord_c1.target == city_b && ord_c2 == ord_c1,
               "Both modes must release to city_b once city_a is no longer threatened");
    }

    // 8. Both modes release on a new round (reviewed_round != battle.round).
    {
        auto s_next = s;
        s_next.battle.round = 12;
        const auto ord_n1 = plan_player_sector_front(s_next.position, hold1_defs, s_next.battle, 0);
        const auto ord_n2 = plan_player_sector_front(s_next.position, hold2_defs, s_next.battle, 0);
        expect(ord_n1.mission == FrontMission::defend && ord_n1.target == city_b &&
                   ord_n1.reviewed_round == 12 && ord_n2 == ord_n1,
               "Both modes must only hold within the same turn (reviewed_round == battle.round)");
    }

    // 9. Strict dark-fog invariance under both opt-in modes.
    {
        auto s_fog = s;
        s_fog.position.tiles[dark_fog_foe].unit->strength = 45;
        place_unit(s_fog, 1, 22 + 2 * 24, 1, 190, 0);
        const auto ord_f1 = plan_player_sector_front(s_fog.position, hold1_defs, s_fog.battle, 0);
        const auto ord_f2 = plan_player_sector_front(s_fog.position, hold2_defs, s_fog.battle, 0);
        expect(ord_f1 == ord_hold1 && ord_f2 == ord_hold2,
               "Both defend-hold modes must be strictly invariant to hidden dark-fog enemy mutations");
    }
}

void test_panicked_reserve_assignments(const CombatDefinitions& defs) {
    using namespace theater_search;
    using namespace theater_joint_detail;
    auto s = make_multi_theater_state();
    auto& b = s.position;
    s.battle.round = 6;
    const int source = 34, target = 35;
    const auto id = place_unit(s, 0, source, 1, 180, 0);
    place_city(s, 0, target, 3);
    auto& nation = b.countries.at(0);
    auto& actor = *b.tiles.at(source).unit;
    nation.morale_pressure = 4;
    begin_unit_turn(actor, defs, nation, s.battle.round);
    const CandidateDecision active(0, true);
    expect(actor.morale == -3 && actor.movement > 0, "Food pressure must leave nominal movement but block action");
    const auto visible = compute_theater_visibility(b, defs, 0);
    auto probe = s;
    expect(execute_movement(probe.position, defs, 0, source, target, probe.battle, probe.battle_random,
                            probe.platform_random, false, &probe.headquarters, visible).status == MovementStatus::panic,
           "The authoritative move must fail specifically on morale");
    auto& prior = nation.theater_directives;
    prior[1] = TheaterDirective{1, FrontMission::defend, target, 90, {}, 2, 5, {id}};
    prior[1].reserve_departures[id] = source - 1;
    const auto pool = collect_reserve_pool(b, defs, 0, visible, prior);
    const auto roster = index_reserves(pool);
    ReachabilityCache routes(b, defs, visible, 4);
    expect(roster.contains(id) && routes.route(source, target).turns == 1,
           "A present unit and the geometric route must remain represented");
    const auto picked = [&](const auto& reserves, int tile) {
        std::set<std::uint64_t> used;
        ReachabilityCache query(b, defs, visible, 4);
        return pick_reachable_reserves(b, reserves, query, tile, 1, 1, used, &defs, 0);
    };
    const std::vector<std::uint64_t> original{id};
    const bool enabled = CandidateDecision::built;
    expect(picked(pool, target).empty() == enabled,
           "A panicked mobile formation must not displace a deployable off-site reserve");
    expect(picked(pool, source) == original, "Local presence at the objective survives panic");
    expect(routes.can_send_reserve(source, target) != enabled &&
               renewable_reserve(b, defs, roster, routes, id, target) != enabled,
           "Panic cannot be renewed or projected as an arrival at another tile");
    expect(has_tactical_reserve_assignment(b, defs, 0, source) != enabled &&
               directive_front_order(b, defs, 0, actor).has_value() != enabled,
           "A loaded order must not restore the invalid cross-sector binding");

    JointCandidate order;
    order.directives = {prior.at(1)};
    order.directives.front().reserve_departures.clear();
    const auto review = evaluate_theater_joint_candidates(b, defs, s.battle, 0, {order}, 1);
    expect((review.chosen() == nullptr) == enabled,
           "External proposal validation disagrees with off-site availability");
    if (enabled) {
        expect(review.candidates.size() == 1 && !review.candidates[0].feasible &&
                   review.candidates[0].nodes_evaluated == 0 &&
                   review.candidates[0].infeasibility_reason == "panicked_off_tile_reserve",
               "Reject a blocked dispatch before assigning any search budget");
        auto empty = b;
        empty.countries.at(0).theater_directives.clear();
        const auto untouched = empty;
        commit_theater_joint_candidate(empty, defs, s.battle, 0, {}, &order);
        expect(empty == untouched, "Revalidate an old external choice on the current morale state");
        auto fallback = b;
        JointSearchConfig exhausted;
        exhausted.max_node_budget = 0;
        const auto trace = apply_theater_joint_plan(fallback, defs, s.battle, 0, exhausted);
        const auto& defense = fallback.countries.at(0).theater_directives.at(1);
        expect(trace.fell_back_to_local && defense.target == target && defense.assigned_reserves.empty() &&
                   defense.reserve_departures.empty(), "Keep the defense, release the old unit and its departure");
        auto stationary = b;
        auto& watch = stationary.countries.at(0).theater_directives.at(1);
        watch.target = source;
        const auto post = directive_front_order(stationary, defs, 0, *stationary.tiles[source].unit);
        expect(has_tactical_reserve_assignment(stationary, defs, 0, source) && post && post->reserve_unit == id,
               "On-site defense must keep its identity");
        const CandidateDecision other_seat(1, true);
        expect(picked(pool, target) == original, "A different deciding country must not activate the guard");
    }
    const auto alternate = place_unit(s, 0, 32, 0, 100, 0);
    const auto choice = picked(collect_reserve_pool(b, defs, 0, visible, prior), target);
    expect(choice == std::vector<std::uint64_t>{enabled ? alternate : id},
           "The ordinary eligible reserve should be considered without changing its score");
    nation.morale_pressure = 0;
    begin_unit_turn(actor, defs, nation, s.battle.round + 1);
    expect(actor.morale == 0 && picked(pool, target) == original &&
               has_tactical_reserve_assignment(b, defs, 0, source),
           "Recovery at the next review restores ordinary eligibility");
    actor.movement = 0;
    expect(picked(pool, target) == original, "Spent movement alone does not invalidate a later transfer");
}

void test_blocked_reserve_at_guest_site(CombatDefinitions defs) {
    using namespace theater_search;
    auto state = make_multi_theater_state();
    auto& board = state.position;
    board.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f});
    board.diplomacy[{0, 1}].status = DiplomaticStatus::war;
    board.diplomacy[{0, 2}].status = DiplomaticStatus::military_access;
    board.diplomacy[{1, 2}].status = DiplomaticStatus::allied;
    const int source = 34, target = 35;
    for (auto& t : board.tiles) t.active = false;
    board.tiles[source].active = board.tiles[target].active = true;
    const auto id = place_unit(state, 0, source, 0, 60, 0);
    place_city(state, 1, target, 2);
    place_unit(state, 1, target, 0, 80, 1);
    auto& city = board.tiles[target];
    city.guest_country = 2;
    const CandidateDecision enabled(0, true);
    auto& prior = board.countries.at(0).theater_directives;
    prior[1] = TheaterDirective{1, FrontMission::advance, target, 70, {}, 1, 1, {id}};
    std::vector<std::uint8_t> visible(board.tiles.size(), 1);
    auto picked = [&] {
        const auto pool = theater_joint_detail::collect_reserve_pool(board, defs, 0, visible, prior);
        ReachabilityCache routes(board, defs, visible, 4);
        std::set<std::uint64_t> used;
        return theater_joint_detail::pick_reachable_reserves(board, pool, routes, target, 1, 1, used, &defs, 0);
    };
    expect(query_movement(board, defs, source, {0, true, -1, visible}).destinations.empty() &&
           attack_targets(board, defs, source, visible).empty(), "Fixture must have no departure or shot");
    ReachabilityCache routes(board, defs, visible, 4);
    expect(routes.route(source, target).tiles == std::vector<int>{source}, "Keep local staging geometry");
    expect(picked().empty() == CandidateDecision::built, "A boxed-in observer was credited as a reinforcement");
    const auto pool = theater_joint_detail::collect_reserve_pool(board, defs, 0, visible, prior);
    expect(pool.size() == 1 && renewable_reserve(board, defs, {{id, pool.front()}}, routes, id, target) ==
               !CandidateDecision::built, "Renewal disagrees with the new assignment");
    JointCandidate external;
    external.directives = {prior.at(1)};
    const auto rejected = evaluate_theater_joint_candidates(board, defs, state.battle, 0, {external}, 1);
    expect((rejected.chosen() == nullptr) == CandidateDecision::built,
           "An external proposal bypassed reserve eligibility");
    external.directives.front().assigned_reserves.clear();
    const auto released = evaluate_theater_joint_candidates(board, defs, state.battle, 0, {external}, 1);
    expect(released.chosen() && (!CandidateDecision::built || released.chosen()->switch_penalty == 0),
           "Releasing a blocked formation should leave the objective available without a switch charge");

    const std::vector<std::uint64_t> eligible{id};
    city.guest_country.reset();
    expect(picked() == eligible, "An enemy in range permits support from the current hex");
    city.guest_country = 2;
    city.country = 0;
    expect(picked() == eligible, "Adjacent home defense is valid even without departure");
    city.country = 1;
    visible[target] = 0;
    const auto masked = picked();
    city.unit.reset();
    city.guest_country.reset();
    expect(masked == eligible && picked() == masked, "A hidden guest changed reserve availability");
    visible[target] = 1;
    expect(picked() == eligible, "A vacant objective can be entered");
    place_unit(state, 1, target, 0, 80, 1);
    city.guest_country = 2;
    board.tiles[33].active = true;
    expect(picked() == eligible, "Do not suppress mobile staging beside a guest");
    place_unit(state, 1, 33, 0, 80, 0);
    expect(picked() == eligible, "A different enemy in range permits local fire support");

    // The only vacant endpoint costs ten. The unit has already spent its
    // current turn but can cross four friendly formations after refresh.
    board.tiles[33].guest_country = 2;
    for (int tile = 32; tile >= 30; --tile) {
        board.tiles[tile].active = true;
        place_unit(state, 2, tile, 0, 60, 0);
    }
    board.tiles[29].active = true;
    defs.commanders[0] = {};
    auto& unit = *board.tiles[source].unit;
    unit.movement = 0;
    unit.commander.emplace();
    unit.commander->items = {-1, -1};
    unit.commander->abilities[6] = 2;
    auto refreshed = unit;
    begin_unit_turn(refreshed, defs, board.countries.at(0), 2);
    expect(refreshed.movement == 10 &&
               query_movement(board, defs, source, {0, true, refreshed.movement, visible}).destinations ==
                   std::vector<int>{29} && picked() == eligible,
           "The fresh march ignored the commander's movement bonus");
    unit.turns_isolated = 2;
    expect(picked().empty() == CandidateDecision::built, "A supply penalty leaves the endpoint out of reach");
    unit.movement = 10;
    expect(picked() == eligible, "Do not discount movement still available now");
}

void test_reserve_eligibility_dispatch_consistency(const CombatDefinitions& base_defs_in) {
    CombatDefinitions base_defs = base_defs_in;
    // Def index 2: Ship of the Line (navy, range 1..2, move 10)
    base_defs.armies.push_back({14, ArmyCategory::navy, 0, 32, 42, 0, 1, 2, 320, 10, 6});
    // Def index 3: Coastal Fort (fort, range 1..2, move 0)
    base_defs.armies.push_back({18, ArmyCategory::fort, 0, 22, 28, 0, 1, 2, 200, 0, 4});
    // Def index 4: Field Artillery (artillery, range 1..2, move 6)
    base_defs.armies.push_back({10, ArmyCategory::artillery, 0, 26, 32, 0, 1, 2, 160, 6, 4});
    // Def index 5: Static non-fort infantry (infantry, move 0)
    base_defs.armies.push_back({1, ArmyCategory::infantry, 0, 18, 22, 0, 1, 1, 140, 0, 4});
    base_defs.terrain_type_by_id[1] = 1;
    base_defs.terrain_penalties[1] = {0, 0, 0};
    base_defs.terrain_movement[1] = 2;
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    base_defs.construction_supply[3] = {10, 15, 20};
    base_defs.installation_penalties[0] = {15, 15, 25};
    base_defs.installation_penalties[1] = {15, 15, 10};
    base_defs.installation_penalties[2] = {20, 20, 30};
    for (int fc = 37; fc <= 40; ++fc) base_defs.cards[fc] = {CardKind::fortress, 18 + (fc - 37), 0, 100, 50, 0};
    base_defs.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    base_defs.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    base_defs.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    base_defs.cards[44] = {CardKind::special, -1, 0, 100, 30, 0};
    base_defs.cards[45] = {CardKind::special, -1, 1, 100, 30, 0};
    base_defs.cards[46] = {CardKind::special, -1, 0, 50, 20, 0};
    base_defs.army_sets["fra"][{14, 0}] = {2};
    base_defs.army_sets["fra"][{10, 0}] = {4};
    base_defs.army_sets["others"][{14, 0}] = {2};
    base_defs.army_sets["others"][{10, 0}] = {4};

    CombatDefinitions elig_defs = base_defs;
    elig_defs.ai_ablation.operator_trial.seat = 0;
    elig_defs.ai_ablation.operator_trial.coord_handoff_reserve_eligibility = true;

    {
        auto s = make_multi_theater_state();
        auto& board = s.position;
        auto& dirs = board.countries.at(0).theater_directives;
        place_city(s, 0, 35, 3);
        const auto id = place_unit(s, 0, 34, 2, 180, 1);
        board.tiles[34].terrain_id = 1;
        const auto& ship = *board.tiles[34].unit;
        auto& dir = dirs[1];
        dir = TheaterDirective{1, FrontMission::defend, 35, 60, {}};
        const CandidateDecision scope(0, true);
        const auto local = directive_front_order(board, base_defs, 0, ship);
        expect(static_cast<bool>(local) == CandidateDecision::built, "Coastal support must respect build selection");
        if (local) expect(local->target == dir.target && !local->reserve_unit && local->reserve_city < 0,
                          "Sector support cannot claim land occupation");
        dir.assigned_reserves.push_back(id);
        expect(!directive_front_order(board, base_defs, 0, ship), "Do not dispatch a ship as a land reserve");
        if (CandidateDecision::built)
            expect(!has_tactical_reserve_assignment(board, base_defs, 0, 34), "Invalid land reserve leaked into OEP");
        dir.assigned_reserves.clear();
        dir.target = 26;
        expect(!directive_front_order(board, base_defs, 0, ship), "No coastal assignment for inland cities");
    }

    if (CandidateDecision::built) {
        auto s = make_multi_theater_state();
        auto& board = s.position;
        auto& nation = board.countries.at(0);
        place_city(s, 0, 35, 3);
        board.tiles[34].terrain_id = 1;
        const auto ship = place_unit(s, 0, 34, 2, 180, 1);
        const auto mobile = place_unit(s, 0, 36, 0, 160, 1);
        const auto pinned = place_unit(s, 0, 37, 0, 160, 1);
        board.tiles[37].unit->behavior = 3;
        const CandidateDecision scope(0, true);
        auto& order = nation.theater_directives[1];
        order = TheaterDirective{1, FrontMission::defend, 35, 55, {20, 10, 0}, 1, 1, {ship, mobile, pinned}};
        order.reserve_departures = {{ship, 34}, {mobile, 36}, {pinned, 37}};
        JointCandidate keep;
        keep.directives.push_back(order);
        keep.directives.front().assigned_reserves = {mobile};
        keep.directives.front().reserve_departures = {{mobile, 36}};
        auto drop = keep;
        drop.directives.front().assigned_reserves.clear();
        drop.directives.front().reserve_departures.clear();
        const auto kept = evaluate_theater_joint_candidates(board, base_defs, s.battle, 0, {keep}, 1);
        const auto dropped = evaluate_theater_joint_candidates(board, base_defs, s.battle, 0, {drop}, 1);
        expect(kept.chosen() && dropped.chosen() && kept.chosen()->switch_penalty == 0 &&
                   dropped.chosen()->switch_penalty > 0, "Only voluntary release should pay a switching cost");
        JointDecisionTrace local;
        local.country = 0;
        local.round = s.battle.round;
        local.fell_back_to_local = true;
        TheaterSummary absent, live;
        absent.urgency = 100;
        live.urgency = 5;
        live.sector = 1;
        live.suggested_mission = order.mission;
        live.target_tile = order.target;
        local.summaries = {absent, live};
        commit_theater_joint_candidate(board, base_defs, s.battle, 0, local, nullptr);
        const auto& renewed = nation.theater_directives.at(1);
        expect(renewed.assigned_reserves == keep.directives.front().assigned_reserves &&
                   renewed.reserve_departures == keep.directives.front().reserve_departures &&
                   renewed.committed_round == 1 && renewed.budget_floor == keep.directives.front().budget_floor &&
                   nation.front.target == live.target_tile, "Fallback discarded a valid task or renewed an impossible reserve");
        const auto support = directive_front_order(board, base_defs, 0, *board.tiles[34].unit);
        expect(support && !support->reserve_unit, "Released ship must remain available for ordinary support");
        // Commit must derive contacts and fallback from the current board even
        // if the caller still has a summary pointing to the old city.
        auto vacant = make_multi_theater_state();
        auto& empty_nation = vacant.position.countries.at(0);
        empty_nation.front = nation.front;
        commit_theater_joint_candidate(vacant.position, base_defs, vacant.battle, 0, local, nullptr);
        expect(empty_nation.front.target < 0, "No legal local target must remain an option");
    }

    // 1. Authoritative predicate truth table: firing range alone never grants occupation eligibility.
    {
        auto s = make_multi_theater_state(true);
        const int land_tile = 11 + 1 * 24;
        const int sea_tile = 11 + 3 * 24;
        const int inactive_tile = 12 + 3 * 24;
        s.position.tiles[sea_tile].terrain_id = 1;
        s.position.tiles[inactive_tile].active = false;

        CombatUnitSnapshot warship{};
        warship.definition_index = 2;
        warship.strength = 300;
        warship.movement = 10;
        CombatUnitSnapshot infantry{};
        infantry.definition_index = 0;
        infantry.strength = 160;
        infantry.movement = 8;
        CombatUnitSnapshot embarked = infantry;
        embarked.transported = true;
        CombatUnitSnapshot fort{};
        fort.definition_index = 3;
        fort.strength = 200;
        fort.movement = 0;
        CombatUnitSnapshot artillery{};
        artillery.definition_index = 4;
        artillery.strength = 160;
        artillery.movement = 6;
        CombatUnitSnapshot static_inf{};
        static_inf.definition_index = 5;
        static_inf.strength = 140;
        static_inf.movement = 0;

        expect(!unit_can_execute_directive(s.position, base_defs, warship, land_tile),
               "Warship must NOT be eligible to execute a dry land directive");
        expect(unit_can_execute_directive(s.position, base_defs, warship, sea_tile),
               "Warship must be eligible to execute a sea/water directive");
        expect(unit_can_execute_directive(s.position, base_defs, infantry, land_tile),
               "Land infantry must be eligible to execute a dry land directive");
        expect(!unit_can_execute_directive(s.position, base_defs, infantry, sea_tile),
               "Unembarked land infantry must NOT be eligible to execute a sea directive");
        expect(!unit_can_execute_directive(s.position, base_defs, artillery, sea_tile),
               "Unembarked land artillery within firing range must NOT be eligible to execute a sea directive");
        expect(unit_can_execute_directive(s.position, base_defs, embarked, sea_tile),
               "Embarked land unit must be eligible to execute a sea directive");
        expect(unit_can_execute_directive(s.position, base_defs, embarked, land_tile),
               "Embarked land unit must be eligible to execute a dry land directive");
        expect(!unit_can_execute_directive(s.position, base_defs, fort, land_tile) &&
                   !unit_can_execute_directive(s.position, base_defs, fort, sea_tile) &&
                   !unit_can_execute_directive(s.position, base_defs, static_inf, land_tile),
               "Fort or zero-movement unit must never be eligible to execute a movement/occupation directive");
        expect(!unit_can_execute_directive(s.position, base_defs, infantry, -1) &&
                   !unit_can_execute_directive(s.position, base_defs, infantry, s.position.grid.tile_count()) &&
                   !unit_can_execute_directive(s.position, base_defs, infantry, inactive_tile),
               "Invalid or inactive target tiles must fail unit_can_execute_directive");
    }

    // 2. Coastal firing-range trap (analog of FRA R12 s11 u8@sea -> occupied coastal dry land city):
    //    - Default OFF preserves legacy mismatch (warship picked into assigned_reserves while dispatch drops it).
    //    - Opt-in ON excludes warship across pick_reachable_reserves, validate_candidate_feasibility, and dispatch,
    //      while preserving legal coastal bombardment via OEP and NOT relabeling fire as mission progress.
    {
        auto s = make_multi_theater_state(true);
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500}; // no recruitment noise during coastal-fire check
        for (int col = 0; col < 24; ++col) {
            s.position.tiles[col + 3 * 24].terrain_id = 1; // offshore sea lane (row 3)
        }

        // Sector 0 (friendly land rear, isolated from coastal Sector 1 by an inactive barrier at col=7 so no land
        // unit can reach Sector 1's coastal city):
        for (int row = 0; row <= 2; ++row) {
            s.position.tiles[7 + row * 24].active = false;
        }
        place_city(s, 0, 2 + 1 * 24, 3, 0, 0);
        place_unit(s, 0, 2 + 1 * 24, 0, 160, 0);

        // Sector 1: hostile dry coastal city at (11, 1) = tile 35, occupied by hostile garrison;
        // friendly warship at (11, 3) = tile 83 (sea, dist == 2 == warship.max_range!).
        const int coastal_land_city = 11 + 1 * 24;
        const int ship_tile = 11 + 3 * 24;
        place_city(s, 1, coastal_land_city, 3, -1, 1);
        place_unit(s, 1, coastal_land_city, 0, 140, 1);
        const auto ship_id = place_unit(s, 0, ship_tile, 2, 320, 1);
        s.position.tiles[ship_tile].unit->movement = 10;

        // Sector 2: active inland friendly/enemy theater so multi-theater joint tree runs cleanly.
        place_city(s, 0, 19 + 1 * 24, 3, -1, 1);
        place_unit(s, 0, 19 + 1 * 24, 0, 180, 2);
        place_city(s, 1, 21 + 1 * 24, 3, -1, 1);
        place_unit(s, 1, 21 + 1 * 24, 0, 160, 2);
        // Dark-fog unit strictly outside vision (col=23, row=0 -> dist >= 10 from Sector 1, check dark fog on col=0,row=0)
        // Place dark-fog enemy at (0, 3) sea? No, dist(0,3 -> 2,1)=2. Use a separate sea corner far from friendly tiles:
        // Friendly tiles are at x=2 (sec 0), x=11 (sec 1), x=19 (sec 2). All tiles within 24x4 are within dist 6 of some unit;
        // dark-fog invariance is checked below on a clean isolated sub-fixture.

        // Seed a stale prior directive assigning ship_id to coastal_land_city (exact R11->R12 carryover case).
        TheaterDirective stale{};
        stale.sector = 1;
        stale.mission = FrontMission::advance;
        stale.target = coastal_land_city;
        stale.priority = 70;
        stale.committed_round = 1;
        stale.reviewed_round = 1;
        stale.assigned_reserves = {ship_id};
        s.position.countries.at(0).theater_directives[1] = stale;

        // 2a. Default OFF reproduces legacy behavior: warship stays allocated to dry coastal city while dispatch drops it.
        const auto trace_off = evaluate_theater_joint_tree(s.position, base_defs, s.battle, 0);
        expect(!trace_off.fell_back_to_local && trace_off.chosen() != nullptr, "Default OFF must find a feasible COA");
        bool off_has_ship_on_land = false;
        for (const auto& cand : trace_off.candidates) {
            if (!cand.feasible) continue;
            for (const auto& d : cand.directives) {
                if (d.target >= 0 && s.position.tiles[d.target].terrain_id != 1 &&
                    std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), ship_id) !=
                        d.assigned_reserves.end()) {
                    off_has_ship_on_land = true;
                }
            }
        }
        expect(off_has_ship_on_land,
               "Default OFF fixture must reproduce firing-range allocation of warship to occupied dry land city");
        expect(!directive_front_order(s.position, base_defs, 0, *s.position.tiles[ship_tile].unit).has_value(),
               "Default OFF dispatch drops warship assigned to dry land city");

        // 2b. Opt-in ON rejects stale COA 5 with reserve_cannot_execute_directive and never binds warship to any land directive.
        const auto trace_on = evaluate_theater_joint_tree(s.position, elig_defs, s.battle, 0);
        expect(!trace_on.fell_back_to_local && trace_on.chosen() != nullptr, "Opt-in ON must find a feasible COA");
        expect(trace_on.nodes_evaluated <= 96, "Opt-in ON must stay strictly within the 96-node budget");
        bool saw_coa5_rejected = false;
        for (const auto& cand : trace_on.candidates) {
            if (cand.label == "maintain_prior_commitments") {
                expect(!cand.feasible && cand.infeasibility_reason == "reserve_cannot_execute_directive",
                       "Opt-in ON must reject stale warship->land carryover via reserve_cannot_execute_directive");
                saw_coa5_rejected = true;
            }
            if (!cand.feasible) continue;
            for (const auto& d : cand.directives) {
                if (d.target >= 0 && s.position.tiles[d.target].terrain_id != 1) {
                    expect(std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), ship_id) ==
                               d.assigned_reserves.end(),
                           "Opt-in ON must never allocate a warship to a dry land directive in any feasible candidate");
                }
            }
        }
        expect(saw_coa5_rejected, "Expected maintain_prior_commitments candidate to be validated and rejected");

        // Apply opt-in ON plan and check dispatch + legal coastal bombardment preservation.
        auto s_exec = s;
        const auto applied = apply_theater_joint_plan(s_exec.position, elig_defs, s_exec.battle, 0);
        expect(!applied.fell_back_to_local, "apply_theater_joint_plan must succeed under opt-in ON");
        expect(!unit_reserved_in_directives(s_exec.position.countries.at(0), ship_id),
               "Warship must not remain reserved for coastal dry land city after apply_theater_joint_plan");
        expect(!directive_front_order(s_exec.position, elig_defs, 0, *s_exec.position.tiles[ship_tile].unit).has_value(),
               "Dispatch must consistently refuse warship execution of dry land directive");

        // Restrict acting units to just the warship (setland units movement=0 & attack_blocked=true) so plan_ai_action
        // evaluates the warship's legal coastal firing directly.
        s_exec.position.tiles[2 + 1 * 24].unit->movement = 0;
        s_exec.position.tiles[2 + 1 * 24].unit->attack_blocked = true;
        s_exec.position.tiles[19 + 1 * 24].unit->movement = 0;
        s_exec.position.tiles[19 + 1 * 24].unit->attack_blocked = true;
        PlatformRandom rng{42u};
        const auto fire_plan =
            plan_ai_action(s_exec.position, elig_defs, s_exec.battle, 0, s_exec.bounds, rng, AiPolicy::enhanced);
        expect(fire_plan.has_value() &&
                   (fire_plan->kind == AiPlanKind::attack || fire_plan->kind == AiPlanKind::move_attack) &&
                   fire_plan->source == ship_tile && fire_plan->destination == coastal_land_city,
               "Opt-in ON must preserve legal coastal naval bombardment of hostile land garrison");
        // An old save can name the same ineligible reserve in both records.
        auto scoped = elig_defs;
        scoped.ai_ablation.operator_trial.coord_eligibility_reserves_only = true;
        auto inherited = s;
        auto& owner = inherited.position.countries.at(0);
        auto& front = owner.front;
        auto& task = owner.theater_directives.at(1);
        const int defended = 11 + 2 * 24;
        place_city(inherited, 0, defended, 3, -1, 1);
        place_unit(inherited, 0, defended, 0, 160, 1);
        front.target = front.reserve_city = task.target = defended;
        front.sector = task.sector = 1;
        front.mission = task.mission = FrontMission::defend;
        front.issued_round = task.committed_round = 1;
        front.reviewed_round = task.reviewed_round = inherited.battle.round;
        front.reserve_unit = ship_id;
        for (int tile : {2 + 1 * 24, 19 + 1 * 24, defended}) {
            inherited.position.tiles[tile].unit->movement = 0;
            inherited.position.tiles[tile].unit->attack_blocked = true;
        }
        const auto observe = [&](const auto& defs) {
            struct Probe final : DecisionObserver {
                std::optional<FrontOrder> result;
                void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                                     std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
                void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
                void relief_moves(std::span<const int>) override {}
                void routine_bypass() override {}
                void oep_candidate(int, int, bool, bool) override {}
                void opportunity(const CombatSnapshot&, const CombatDefinitions&, int,
                                 const PlanObservation& o, const std::optional<AiPlan>&) override { result = o.order; }
                void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
                void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
            } probe;
            PlatformRandom rng{42u};
            auto* previous = decision_observer;
            decision_observer = &probe;
            const auto selected = plan_ai_action(inherited.position, defs, inherited.battle, 0, inherited.bounds,
                                                 rng, AiPolicy::enhanced);
            decision_observer = previous;
            return std::pair{selected, probe.result};
        };


        for (bool fallback : {false, true}) {
            scoped.ai_ablation.disable_oep_tactics = fallback;
            const auto prior = front;
            const auto legacy = observe(elig_defs);
            const auto filtered = observe(scoped);
            expect((CandidateDecision::built ? legacy == filtered : legacy.second == prior) &&
                       filtered.second && filtered.second->target == defended &&
                       !filtered.second->reserve_unit && filtered.second->reserve_city == -1 &&
                       front == prior && unit_reserved_in_directives(owner, ship_id),
                   "An ineligible primary reserve cannot regain tactical status via the national front");
            front.reserve_unit = 0;
            front.reserve_city = -1;
            expect(filtered.first && filtered.first->source == ship_tile && filtered == observe(scoped),
                   "A rejected binding must leave the same ordinary tactical choices as an unbound front");
            front = prior;
            front.reserve_city = 2 + 1 * 24;
            front.reserve_unit = inherited.position.tiles[front.reserve_city].unit->identity;
            expect(observe(scoped).second == front, "Independent rear cover must survive tactical fallback");
            front = prior;
        }

        // Verify firing does not relabel an unmoved reserve as in_transit/arrived.
        expect(std::string_view(theater_reserve_status(stale, ship_id, ship_tile)) == "committed",
               "theater_reserve_status must remain committed without movement (no relabeling fire as progress)");

        // 2c. Seat isolation: seat=0 opt-in must NOT alter country=1 behavior.
        CombatDefinitions seat1_only = base_defs;
        seat1_only.ai_ablation.operator_trial.seat = 1;
        seat1_only.ai_ablation.operator_trial.coord_handoff_reserve_eligibility = true;
        const auto trace_other_seat = evaluate_theater_joint_tree(s.position, seat1_only, s.battle, 0);
        expect(trace_other_seat.chosen() != nullptr && trace_off.chosen() != nullptr &&
                   trace_other_seat.chosen_candidate_id == trace_off.chosen_candidate_id &&
                   trace_other_seat.chosen()->directives == trace_off.chosen()->directives &&
                   trace_other_seat.nodes_evaluated == trace_off.nodes_evaluated &&
                   trace_other_seat.candidates.size() == trace_off.candidates.size(),
               "Opt-in reserve eligibility must be strictly isolated to configured seat");
    }

    // 3. Legal naval directive (terrain_id == 1) + unembarked coastal artillery exclusion + embarked land + expedition_ship:
    {
        auto s = make_multi_theater_state(true);
        s.position.dynamic_battlefield = true;
        for (int col = 0; col < 24; ++col) {
            s.position.tiles[col + 3 * 24].terrain_id = 1; // row 3 sea lane
        }
        // Hostile water port at (11, 3) = tile 83 (terrain_id == 1, construction port/city + enemy ship).
        const int sea_target = 11 + 3 * 24;
        place_city(s, 1, sea_target, 3, -1, 1);
        place_unit(s, 1, sea_target, 2, 180, 1);
        // Friendly warship at (9, 3) = tile 81 (sea, dist 2 -> eligible for sea_target).
        const int own_ship_tile = 9 + 3 * 24;
        const auto own_ship_id = place_unit(s, 0, own_ship_tile, 2, 320, 1);
        s.position.tiles[own_ship_tile].unit->movement = 10;
        // Friendly unembarked artillery at (11, 1) = tile 35 (dry land, dist 2 == max_range from sea_target -> INELIGIBLE!).
        const int coastal_arty_tile = 11 + 1 * 24;
        const auto arty_id = place_unit(s, 0, coastal_arty_tile, 4, 160, 1);
        s.position.tiles[coastal_arty_tile].unit->movement = 6;
        // Friendly rear city so Sector 0 exists.
        place_city(s, 0, 2 + 1 * 24, 3, 0, 0);
        place_unit(s, 0, 2 + 1 * 24, 0, 160, 0);

        const auto trace_sea = apply_theater_joint_plan(s.position, elig_defs, s.battle, 0);
        expect(!trace_sea.fell_back_to_local && trace_sea.chosen() != nullptr, "Legal naval directive must be feasible");
        const auto& dirs = s.position.countries.at(0).theater_directives;
        expect(dirs.contains(1) && dirs.at(1).target == sea_target,
               "Sector 1 must retain legal naval directive on sea_target");
        const auto& s1_res = dirs.at(1).assigned_reserves;
        expect(std::find(s1_res.begin(), s1_res.end(), own_ship_id) != s1_res.end(),
               "Legal naval directive must allocate friendly warship as reserve under opt-in ON");
        expect(std::find(s1_res.begin(), s1_res.end(), arty_id) == s1_res.end(),
               "Unembarked coastal artillery in firing range must NOT be allocated to occupy sea_target");
        const auto ship_ord = directive_front_order(s.position, elig_defs, 0, *s.position.tiles[own_ship_tile].unit);
        expect(ship_ord.has_value() && ship_ord->target == sea_target,
               "Warship must dispatch cleanly on legal naval directive");
        expect(!directive_front_order(s.position, elig_defs, 0, *s.position.tiles[coastal_arty_tile].unit).has_value(),
               "Unembarked land artillery must not dispatch occupation order onto sea_target");

        auto scoped = elig_defs;
        scoped.ai_ablation.operator_trial.coord_eligibility_reserves_only = true;
        const auto& artillery = *s.position.tiles[coastal_arty_tile].unit;
        const auto local = directive_front_order(s.position, scoped, 0, artillery);
        expect(local && local == directive_front_order(s.position, base_defs, 0, artillery) &&
                   local->target == sea_target && !has_tactical_reserve_assignment(s.position, scoped, 0, coastal_arty_tile),
               "A local anchor may receive context without becoming the occupying reserve");
        expect(directive_front_order(s.position, scoped, 0, *s.position.tiles[own_ship_tile].unit) == ship_ord &&
                   has_tactical_reserve_assignment(s.position, scoped, 0, own_ship_tile),
               "A valid assigned ship must retain its mission and tactical binding");
        auto stale = s.position;
        stale.countries.at(0).theater_directives.at(1).assigned_reserves.push_back(arty_id);
        expect(!directive_front_order(stale, scoped, 0, *stale.tiles[coastal_arty_tile].unit) &&
                   !has_tactical_reserve_assignment(stale, scoped, 0, coastal_arty_tile),
               "A stale explicit assignment cannot turn the anchor into an eligible sea reserve");
        const auto full = evaluate_theater_joint_tree(s.position, elig_defs, s.battle, 0);
        const auto narrow = evaluate_theater_joint_tree(s.position, scoped, s.battle, 0);
        expect(narrow.candidates == full.candidates && narrow.chosen_candidate_id == full.chosen_candidate_id &&
                   narrow.nodes_evaluated == full.nodes_evaluated, "Dispatch scope must not perturb the joint pool");

        // Embarked land unit (transported == true) targeting dry coastal city must dispatch cleanly.
        const int dry_beach = 15 + 2 * 24;
        const int embark_tile = 15 + 3 * 24;
        const auto embarked_id = place_unit(s, 0, embark_tile, 0, 160, 2);
        s.position.tiles[embark_tile].unit->transported = true;
        TheaterDirective amph{};
        amph.sector = 2;
        amph.mission = FrontMission::advance;
        amph.target = dry_beach;
        amph.assigned_reserves = {embarked_id};
        s.position.countries.at(0).theater_directives[2] = amph;
        const auto emb_ord = directive_front_order(s.position, elig_defs, 0, *s.position.tiles[embark_tile].unit);
        expect(emb_ord.has_value() && emb_ord->target == dry_beach,
               "Embarked land reserve must dispatch cleanly onto coastal dry land directive");

        // Unassigned expedition_ship escort must still route via nation.front.expedition_ship short-circuit.
        const int escort_tile = 17 + 3 * 24;
        const auto escort_id = place_unit(s, 0, escort_tile, 2, 300, 2);
        FrontOrder escort_front{};
        escort_front.mission = FrontMission::advance;
        escort_front.target = dry_beach;
        escort_front.sector = 2;
        escort_front.issued_round = 1;
        escort_front.reviewed_round = 1;
        escort_front.expedition_ship = escort_id;
        s.position.countries.at(0).front = escort_front;
        const auto escort_ord = directive_front_order(s.position, elig_defs, 0, *s.position.tiles[escort_tile].unit);
        expect(escort_ord.has_value() && escort_ord->target == dry_beach && escort_ord->expedition_ship == escort_id,
               "Unassigned expedition_ship escort must retain nation.front short-circuit under opt-in ON");

        // Unassigned expedition_transport staging on dry land for an overseas water port must also retain short-circuit.
        const int staging_tile = 18 + 2 * 24;
        const auto staging_id = place_unit(s, 0, staging_tile, 0, 160, 2);
        FrontOrder trans_front{};
        trans_front.mission = FrontMission::advance;
        trans_front.target = sea_target;
        trans_front.sector = 2;
        trans_front.issued_round = 1;
        trans_front.reviewed_round = 1;
        trans_front.expedition_transport = staging_id;
        s.position.countries.at(0).front = trans_front;
        const auto trans_ord = directive_front_order(s.position, elig_defs, 0, *s.position.tiles[staging_tile].unit);
        expect(trans_ord.has_value() && trans_ord->target == sea_target &&
                   trans_ord->expedition_transport == staging_id,
               "Unassigned expedition_transport must retain nation.front short-circuit under opt-in ON");
    }

    // 4. Strict dark-fog invariance under opt-in ON.
    {
        auto s = make_multi_theater_state(true);
        s.position.dynamic_battlefield = true;
        for (int col = 0; col < 24; ++col) {
            s.position.tiles[col + 3 * 24].terrain_id = 1;
        }
        place_city(s, 0, 2 + 1 * 24, 3, 0, 0);
        place_unit(s, 0, 2 + 1 * 24, 0, 160, 0);
        place_city(s, 1, 6 + 1 * 24, 3, -1, 1);
        place_unit(s, 1, 6 + 1 * 24, 0, 140, 1);
        place_unit(s, 0, 6 + 3 * 24, 2, 320, 1); // warship dist 2 from coastal city
        // Dark-fog enemy strictly > 10 hexes away from all friendly tiles (x=21..22).
        const int dark_tile = 22 + 1 * 24;
        place_unit(s, 1, dark_tile, 0, 180, 2);

        const auto t1 = evaluate_theater_joint_tree(s.position, elig_defs, s.battle, 0);
        auto s_fog = s;
        s_fog.position.tiles[dark_tile].unit->strength = 40;
        place_unit(s_fog, 1, 23 + 2 * 24, 1, 200, 2);
        const auto t2 = evaluate_theater_joint_tree(s_fog.position, elig_defs, s_fog.battle, 0);
        expect(t1.chosen() != nullptr && t2.chosen() != nullptr &&
                   t1.chosen_candidate_id == t2.chosen_candidate_id &&
                   t1.chosen()->directives == t2.chosen()->directives &&
                   t1.nodes_evaluated == t2.nodes_evaluated &&
                   t1.candidates.size() == t2.candidates.size(),
               "Opt-in reserve eligibility must remain strictly invariant to dark-fog hidden mutations");
    }
}

void test_ally_reachability_anchor_and_objective_contract(const CombatDefinitions& base_defs) {
    // 32x14 flat dry grid (single sector 0) with catalog infantry movement=4, terrain cost=2 => 2 hexes/turn.
    // Over JointSearchConfig::reserve_reach_turns=4, operational reach is 8 hexes.
    CombatDefinitions defs = base_defs;
    defs.armies[0].movement = 4; // 2 hexes/turn on cost-2 plains => 4-turn horizon = 8 hexes

    CombatDefinitions opt_defs = defs;
    opt_defs.ai_ablation.operator_trial.seat = 0;
    opt_defs.ai_ablation.operator_trial.coord_handoff_ally_reachability = true;

    auto make_ally_board = []() {
        runtime::GameState s;
        s.content_id = "ally-reach-test/v1";
        s.position.grid = {32, 14};
        s.position.tiles.resize(32 * 14);
        s.position.city_industry = true;
        s.position.ruleset = BattleRuleset::steady;
        s.battle = {2, 1, 50, 0, {}};
        s.turn.current_country = 0;
        s.battle.command_centers = {15 + 1 * 32};
        s.position.player_sector = -1;
        s.bounds = {0, 0, 32, 14};

        CombatCountrySnapshot self{1, true, 0.0f};
        self.name = "fra";
        self.army_country_name = "fra";
        self.resources = {400, 140, 600};
        CombatCountrySnapshot enemy{2, true, 0.0f};
        enemy.name = "aus";
        enemy.army_country_name = "others";
        enemy.resources = {300, 100, 500};
        CombatCountrySnapshot ally{1, true, 0.0f};
        ally.name = "rus";
        ally.army_country_name = "others";
        ally.resources = {300, 100, 500};
        s.position.countries.emplace(0, self);
        s.position.countries.emplace(1, enemy);
        s.position.countries.emplace(2, ally);

        s.position.geographic_sectors.assign(32 * 14, 0);
        for (auto& tile : s.position.tiles) {
            tile.active = true;
            tile.terrain_id = 0;
            tile.movement_cost = 2;
        }

        // Own anchor city at (2, 1) and own unit at (3, 1); max pairwise own distance = 1 <= 8 (single subfront).
        place_city(s, 0, 2 + 1 * 32, 3, 0, 0);
        place_unit(s, 0, 3 + 1 * 32, 0, 100, 0);
        s.position.tiles[3 + 1 * 32].unit->movement = 4;

        // Hostile objective city at (14, 1) (d=12 from anchor (2,1) -> beyond 8-hex horizon from anchor!).
        place_city(s, 1, 14 + 1 * 32, 3, -1, 1);
        place_unit(s, 1, 14 + 1 * 32, 0, 180, 0);
        place_unit(s, 1, 13 + 1 * 32, 0, 180, 0);

        // Ally A (anchor support): (5, 1), d=3 from anchor, d=9 from target, movement=0 (turn ended).
        place_unit(s, 2, 5 + 1 * 32, 0, 120, 0);
        s.position.tiles[5 + 1 * 32].unit->movement = 0;

        // Ally B (objective support): (16, 1), d=14 from anchor (>8), d=2 from target (14, 1) — MUST BE RETAINED!
        place_unit(s, 2, 16 + 1 * 32, 0, 150, 0);
        s.position.tiles[16 + 1 * 32].unit->movement = 0;

        // Ally C (distant unreachable): (30, 1), d=28 from anchor, d=16 from target — MUST BE EXCLUDED!
        place_unit(s, 2, 30 + 1 * 32, 0, 900, 0);
        s.position.tiles[30 + 1 * 32].unit->movement = 4;
        return s;
    };

    // 1. Default OFF keeps all same-landmass allies (120 + 150 + 900 = 1170).
    {
        auto s = make_ally_board();
        const auto off = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
        expect(!off.summaries.empty() && off.summaries[0].subfront_count == 1,
               "Expected single-subfront summary for ally-reach OFF baseline");
        expect(off.summaries[0].subfronts[0].anchor_tile == 2 + 1 * 32 &&
                   off.summaries[0].subfronts[0].target_tile == 14 + 1 * 32,
               "Expected anchor=(2,1) and target=(14,1)");
        expect(off.summaries[0].subfronts[0].allied_strength == 1170,
               "Default OFF must retain legacy unbounded same-landmass allied_strength (1170)");

        // Explicit 0:0 opt-out matches default OFF bit-for-bit.
        CombatDefinitions off_explicit = defs;
        off_explicit.ai_ablation.operator_trial.seat = 0;
        off_explicit.ai_ablation.operator_trial.coord_handoff_ally_reachability = false;
        const auto off2 = evaluate_theater_joint_tree(s.position, off_explicit, s.battle, 0);
        expect(off.summaries == off2.summaries && off.chosen_candidate_id == off2.chosen_candidate_id &&
                   off.nodes_evaluated == off2.nodes_evaluated && off.candidates == off2.candidates,
               "Explicit seat-v35-ally-reach=0:0 must match default OFF bit-for-bit");
    }

    // 2. Opt-in ON excludes distant Ally C (900) while retaining BOTH anchor-support Ally A (120, mv=0)
    //    AND objective-support Ally B (150, d=14 from anchor, d=2 from target) => 270.
    {
        auto s = make_ally_board();
        const auto on = evaluate_theater_joint_tree(s.position, opt_defs, s.battle, 0);
        expect(!on.summaries.empty() && on.summaries[0].subfront_count == 1,
               "Expected single-subfront summary for ally-reach ON");
        expect(on.summaries[0].subfronts[0].allied_strength == 270,
               "Opt-in ON must exclude distant ally (900) while retaining anchor ally (120, mv=0) and objective ally (150)");
    }

    // 3. Seat isolation: enabling opt-in ON for seat 0 must not change country 2's evaluation.
    {
        auto s = make_ally_board();
        const auto c2_off = evaluate_theater_joint_tree(s.position, defs, s.battle, 2);
        const auto c2_on = evaluate_theater_joint_tree(s.position, opt_defs, s.battle, 2);
        expect(c2_off.summaries == c2_on.summaries && c2_off.chosen_candidate_id == c2_on.chosen_candidate_id &&
                   c2_off.candidates == c2_on.candidates,
               "Seat-isolated ally-reach flag on seat 0 must not alter country 2");
    }

    // 4. Strict dark-fog invariance under opt-in ON (mutating dark enemy at row 13, d >= 12 from all friendly/allied units).
    {
        auto s = make_ally_board();
        const int dark_tile = 2 + 13 * 32;
        place_unit(s, 1, dark_tile, 0, 160, 0);
        const auto t1 = evaluate_theater_joint_tree(s.position, opt_defs, s.battle, 0);

        auto s_fog = s;
        s_fog.position.tiles[dark_tile].unit->strength = 40;
        place_unit(s_fog, 1, 20 + 13 * 32, 0, 220, 0);
        const auto t2 = evaluate_theater_joint_tree(s_fog.position, opt_defs, s_fog.battle, 0);
        expect(t1.summaries == t2.summaries && t1.chosen_candidate_id == t2.chosen_candidate_id &&
                   t1.chosen() != nullptr && t2.chosen() != nullptr &&
                   t1.chosen()->directives == t2.chosen()->directives &&
                   t1.nodes_evaluated == t2.nodes_evaluated,
               "Opt-in ally reachability must remain strictly invariant to dark-fog hidden mutations");
    }
}

void test_staged_stage1_signature_diversity_trial(const CombatDefinitions& defs) {
    auto make_board = [&]() {
        auto s = make_multi_theater_state(true);
        place_city(s, 0, 10 + 1 * 24, 5, 0, 1);
        place_city(s, 0, 20 + 1 * 24, 3, -1, 2);
        place_city(s, 1, 13 + 1 * 24, 3, -1, 1);
        place_city(s, 1, 22 + 1 * 24, 3, -1, 2);
        place_unit(s, 0, 2 + 1 * 24, 1, 200, 0);
        place_unit(s, 0, 3 + 1 * 24, 0, 150, 0);
        place_unit(s, 0, 9 + 1 * 24, 0, 160, 1);
        place_unit(s, 0, 11 + 1 * 24, 1, 145, 1);
        place_unit(s, 0, 19 + 1 * 24, 0, 165, 2);
        place_unit(s, 0, 18 + 1 * 24, 1, 150, 2);
        place_unit(s, 1, 12 + 1 * 24, 0, 210, 1);
        place_unit(s, 1, 21 + 1 * 24, 0, 155, 2);
        return s;
    };

    auto s = make_board();

    // 1. Default OFF parity and orthogonality (sig-div alone does not enable staged allocator).
    JointSearchConfig def_cfg{};
    JointSearchConfig sig_only_cfg{};
    sig_only_cfg.staged_signature_diversity = true;
    const auto base_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, def_cfg);
    const auto sig_only_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, sig_only_cfg);
    expect(base_tr.adjudication_mode == "ismcts_ucb" && sig_only_tr.adjudication_mode == "ismcts_ucb" &&
               base_tr.chosen_candidate_id == sig_only_tr.chosen_candidate_id &&
               base_tr.nodes_evaluated == sig_only_tr.nodes_evaluated &&
               base_tr.candidates == sig_only_tr.candidates,
           "staged_signature_diversity alone must not alter default ismcts_ucb behavior");

    // Seat isolation: enabling staged + sig-div for seat 0 via OperatorTrial must not affect country 1.
    CombatDefinitions seat0_defs = defs;
    seat0_defs.ai_ablation.operator_trial.seat = 0;
    seat0_defs.ai_ablation.operator_trial.staged_budget_alloc = true;
    seat0_defs.ai_ablation.operator_trial.staged_sig_diversity = true;
    const auto c1_off = evaluate_theater_joint_tree(s.position, defs, s.battle, 1, def_cfg);
    const auto c1_on = evaluate_theater_joint_tree(s.position, seat0_defs, s.battle, 1, def_cfg);
    expect(c1_off.adjudication_mode == c1_on.adjudication_mode &&
               c1_off.chosen_candidate_id == c1_on.chosen_candidate_id &&
               c1_off.nodes_evaluated == c1_on.nodes_evaluated &&
               c1_off.candidates == c1_on.candidates,
           "Seat-isolated staged-sig-div flag on seat 0 must not alter country 1");

    // 2. Pool with 5 same-signature reserve/priority variants + 3 distinct signatures (N=8 -> k1=4 or 5):
    //    Verify all 8 variants remain in pool, distinct signatures get Stage-2 slots before extra duplicates,
    //    hard 96-node cap + exact stage sum + equal-panel finalist invariants + candidate-order invariance.
    JointSearchConfig stg_off{};
    stg_off.staged_budget_allocator = true;
    JointSearchConfig stg_div = stg_off;
    stg_div.staged_signature_diversity = true;

    const auto seed_tr = evaluate_theater_joint_tree(s.position, defs, s.battle, 0, stg_off);
    expect(seed_tr.candidates.size() >= 4, "Expected at least 4 canonical candidates in multi-theater fixture");

    // Pick 4 candidates with distinct (sector, mission, target) signatures from seed_tr.
    auto sig_of = [](const JointCandidate& c) {
        std::vector<std::tuple<int, FrontMission, int>> sig;
        for (const auto& d : c.directives) sig.emplace_back(d.sector, d.mission, d.target);
        std::sort(sig.begin(), sig.end());
        return sig;
    };
    std::vector<JointCandidate> distinct;
    std::set<std::vector<std::tuple<int, FrontMission, int>>> seen;
    for (const auto& c : seed_tr.candidates) {
        if (!c.feasible) continue;
        if (seen.insert(sig_of(c)).second) distinct.push_back(c);
        if (distinct.size() == 4) break;
    }
    expect(distinct.size() >= 3, "Expected at least 3 distinct directive signatures in fixture");

    // Build controlled pool: 5 variants of distinct[0] (varying priorities/reserves) + remaining distinct signatures.
    std::vector<JointCandidate> pool;
    for (int v = 0; v < 5; ++v) {
        JointCandidate dup = distinct[0];
        dup.id = static_cast<int>(pool.size());
        dup.label = "sig0_variant_" + std::to_string(v);
        if (!dup.directives.empty()) {
            dup.directives[0].priority = 95 - v;
            if (v >= 2 && dup.directives[0].assigned_reserves.size() > 1) {
                dup.directives[0].assigned_reserves.resize(1);
            } else if (v == 4) {
                dup.directives[0].assigned_reserves.clear();
            }
        }
        pool.push_back(std::move(dup));
    }
    for (std::size_t k = 1; k < distinct.size(); ++k) {
        JointCandidate alt = distinct[k];
        alt.id = static_cast<int>(pool.size());
        alt.label = "distinct_sig_" + std::to_string(k);
        pool.push_back(std::move(alt));
    }

    const auto tr_div = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, pool, pool.size(), stg_div);
    expect(tr_div.chosen() != nullptr && tr_div.candidates.size() == pool.size(),
           "Signature-diversity trial must not delete any variant from the initial pool");
    expect(tr_div.nodes_evaluated <= 96 &&
               tr_div.screen_nodes_spent + tr_div.contender_nodes_spent + tr_div.final_nodes_spent ==
                   tr_div.nodes_evaluated,
           "Signature-diversity trial must respect hard 96-node cap and exact stage-budget sum");

    int max_stage = 0;
    std::set<std::vector<std::tuple<int, FrontMission, int>>> s2_sigs;
    for (const auto& c : tr_div.candidates) {
        if (!c.feasible) continue;
        expect(c.allocator_stage_reached >= 1 && c.effective_visits >= 1,
               "Every feasible candidate must still complete Stage-1 screening");
        if (c.allocator_stage_reached >= 2) s2_sigs.insert(sig_of(c));
        max_stage = std::max(max_stage, c.allocator_stage_reached);
    }
    expect(s2_sigs.size() == distinct.size(),
           "All distinct directive signatures (<= k1) must reach Stage 2 before duplicate reserve splits fill remaining slots");

    int fin_cnt = 0;
    for (const auto& c : tr_div.candidates) {
        if (!c.feasible || c.allocator_stage_reached != max_stage) continue;
        ++fin_cnt;
        expect(c.belief_draws == tr_div.adjudication_panel_draws &&
                   c.search_horizon == tr_div.adjudication_panel_horizon &&
                   c.panel_reply_cap == tr_div.adjudication_panel_reply_cap &&
                   c.effective_visits == tr_div.adjudication_panel_draws &&
                   c.risk_support == tr_div.adjudication_panel_draws,
               "All finalists under sig-div must share identical evaluation panel");
    }
    expect(fin_cnt == tr_div.adjudication_finalists && tr_div.chosen()->allocator_stage_reached == max_stage,
           "Winner under sig-div must come strictly from the equal finalist panel");

    // 3. Candidate-order invariance under staged_signature_diversity=true.
    std::vector<JointCandidate> rev_pool = pool;
    std::reverse(rev_pool.begin(), rev_pool.end());
    for (std::size_t i = 0; i < rev_pool.size(); ++i) rev_pool[i].id = static_cast<int>(i);
    const auto tr_rev = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, rev_pool, rev_pool.size(), stg_div);
    expect(tr_rev.chosen() != nullptr &&
               tr_rev.chosen()->directives == tr_div.chosen()->directives &&
               tr_rev.chosen()->total_score == tr_div.chosen()->total_score &&
               tr_rev.nodes_evaluated == tr_div.nodes_evaluated &&
               tr_rev.screen_nodes_spent == tr_div.screen_nodes_spent &&
               tr_rev.contender_nodes_spent == tr_div.contender_nodes_spent &&
               tr_rev.final_nodes_spent == tr_div.final_nodes_spent &&
               tr_rev.adjudication_mode == tr_div.adjudication_mode,
           "Signature-diversity trial must remain strictly invariant to candidate ordering");

    // Screening is a separate seat-scoped trial, inert under UCB. A zero budget must
    // never attempt to adjudicate an empty panel on the caller-supplied pool path.
    auto trial = defs;
    auto& op = trial.ai_ablation.operator_trial;
    op.seat = 0;
    op.staged_screen_mode = 2;
    const auto inert = evaluate_theater_joint_tree(s.position, trial, s.battle, 0, def_cfg);
    expect(inert.candidates == base_tr.candidates && inert.chosen_candidate_id == base_tr.chosen_candidate_id,
           "Screening trial must not enable staged search");
    op.seat = 1;
    const auto other = evaluate_theater_joint_tree(s.position, trial, s.battle, 0, stg_off);
    expect(other.candidates == seed_tr.candidates && other.chosen_candidate_id == seed_tr.chosen_candidate_id,
           "Screening must leave another seat's staged allocator intact");
    op.seat = 0;
    for (int budget : {-1, 0}) {
        auto empty_cfg = stg_off;
        empty_cfg.max_node_budget = budget;
        const auto empty = evaluate_theater_joint_candidates(s.position, trial, s.battle, 0, pool, pool.size(), empty_cfg);
        expect(!empty.chosen() && empty.fell_back_to_local && empty.nodes_evaluated == 0 &&
                   empty.fallback_reason == "node_budget_exhausted",
               "Nonpositive caller budget needs an explicit no-search result");
    }
    // Vary only a canonical tie breaker above the same priority threshold. The
    // last variant is screened but is outside the deep pool, even on a cutoff tie.
    std::vector<JointCandidate> tied;
    for (int i = 0; i < 9; ++i) {
        tied.push_back(distinct.front());
        tied.back().directives.front().priority = 70 + i;
    }
    auto extended = tied;
    extended.push_back(distinct.front());
    extended.back().directives.front().priority = 90;
    // At 96 nodes the automatic scheduler switches at eight legal ordinary
    // roots. Diagnostic rows keep their IDs but never compete for visits.
    {
        const CandidateDecision scope(0, true);
        auto seven = tied;
        seven.resize(7);
        auto invalid = seven;
        invalid.emplace_back();
        auto eight = seven;
        eight.push_back(tied[7]);
        const auto results = evaluate_theater_joint_batch(s.position, defs, s.battle, 0, false,
            {{seven, 7}, {invalid, 8}, {eight, 8}, {eight, 7}}, def_cfg);
        const auto& clean = results.supplied.at(0);
        const auto& rejected = results.supplied.at(1);
        const auto& full = results.supplied.at(2);
        const auto& widened = results.supplied.at(3);
        expect(clean.chosen() && clean.adjudication_mode == "ismcts_ucb" &&
               std::all_of(full.candidates.begin(), full.candidates.end(), [](const auto& c) { return c.feasible; }) &&
               full.adjudication_mode.starts_with("staged_") == CandidateDecision::built &&
               widened.adjudication_mode == clean.adjudication_mode,
               "Only eight legal ordinary roots should switch the automatic 96-node scheduler");
        const auto& diagnostic = rejected.candidates.at(7);
        expect(rejected.ordinary_shortlist_count == 8 && diagnostic.id == 7 && !diagnostic.feasible &&
               diagnostic.infeasibility_reason == "empty_directives" && diagnostic.nodes_evaluated == 0 &&
               rejected.adjudication_mode == clean.adjudication_mode &&
               rejected.nodes_evaluated == clean.nodes_evaluated &&
               rejected.chosen_candidate_id == clean.chosen_candidate_id &&
               std::equal(clean.candidates.begin(), clean.candidates.end(), rejected.candidates.begin()),
               "A rejected eighth row changed the search of seven legal roots");
        if (CandidateDecision::built) {
            // All eight priorities have the same effect on this decision.
            // Their commitment identities and final bindings must survive.
            int final_votes = 0;
            int deeper_payers = 0;
            for (std::size_t i = 0; i < eight.size(); ++i) {
                const auto& c = full.candidates.at(i);
                expect(c.directives == eight[i].directives && c.nodes_evaluated >= 1,
                       "A common forecast must leave each screened commitment intact");
                if (c.search_horizon != full.adjudication_panel_horizon) continue;
                ++final_votes;
                expect(full.chosen() && c.total_score == full.chosen()->total_score &&
                           c.belief_draws == full.adjudication_panel_draws,
                       "Every equivalent finalist needs the same complete evidence");
                deeper_payers += c.nodes_evaluated > 1;
            }
            expect(final_votes == full.adjudication_finalists && final_votes >= 2 && deeper_payers <= 1 &&
                       full.nodes_evaluated <= 96,
                   "Repeated evaluation of the same paid transition across distinct priorities");
            auto duplicate = seven;
            duplicate.push_back(seven[2]);
            duplicate.back().label = "unrelated_diagnostic";
            duplicate.back().id = 800;
            const auto replay = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, duplicate, 8);
            const auto& alias = replay.candidates.back();
            expect(!alias.feasible && alias.infeasibility_reason == "duplicate_proposal" &&
                       alias.nodes_evaluated == 0 && replay.adjudication_mode == clean.adjudication_mode &&
                       replay.nodes_evaluated == clean.nodes_evaluated &&
                       std::equal(clean.candidates.begin(), clean.candidates.end(), replay.candidates.begin()),
                   "Renaming a proposal must not buy it another visit");
            for (const auto prefix : {4U, 7U}) {
                auto changed = seven;
                std::reverse(changed.begin(), changed.begin() + prefix);
                std::reverse(changed.begin() + prefix, changed.end());
                const auto pair = evaluate_theater_joint_batch(s.position, defs, s.battle, 0, false,
                    {{seven, prefix}, {changed, prefix}});
                const auto& a = pair.supplied.at(0);
                const auto& b = pair.supplied.at(1);
                expect(a.chosen() && b.chosen() && a.chosen()->directives == b.chosen()->directives &&
                           a.nodes_evaluated == b.nodes_evaluated, "Narrow panel followed input IDs");
                for (const auto& x : a.candidates) {
                    const auto y = std::ranges::find(b.candidates, x.directives, &JointCandidate::directives);
                    expect(y != b.candidates.end() && x.total_score == y->total_score &&
                               x.root_visits == y->root_visits && x.nodes_evaluated == y->nodes_evaluated,
                           "Narrow root changed allocation across a permutation");
                }
            }
        }
    }
    for (int mode : {1, 2}) {
        op.staged_screen_mode = mode;
        for (int budget : {1, 3, 24, 48, 63, 64, 95, 96, 97, 128, 192}) {
            auto cfg = stg_off;
            cfg.max_node_budget = budget;
            auto run = [&](const auto& roots) {
                return evaluate_theater_joint_candidates(s.position, trial, s.battle, 0, roots, roots.size(), cfg);
            };
            const auto normal = run(pool);
            const auto reversed = run(rev_pool);
            expect(normal.chosen() && reversed.chosen() && normal.chosen()->directives == reversed.chosen()->directives &&
                       normal.chosen()->total_score == reversed.chosen()->total_score &&
                       normal.nodes_evaluated == reversed.nodes_evaluated && normal.nodes_evaluated <= budget &&
                       normal.screen_nodes_spent + normal.contender_nodes_spent + normal.final_nodes_spent == normal.nodes_evaluated,
                   "Stable screening must respect the cap and canonical order, including partial panels");
            int panel = 0;
            int billed = 0;
            for (const auto& c : normal.candidates) {
                billed += c.nodes_evaluated;
                if (c.search_horizon != normal.adjudication_panel_horizon) continue;
                ++panel;
                expect(c.belief_draws == normal.adjudication_panel_draws &&
                           c.effective_visits == normal.adjudication_panel_draws &&
                           c.panel_reply_cap == normal.adjudication_panel_reply_cap,
                       "Every finalist needs the same completed panel");
            }
            expect(panel == normal.adjudication_finalists && billed == normal.nodes_evaluated &&
                       normal.chosen()->search_horizon == normal.adjudication_panel_horizon,
                   "Bill partial work without using incomplete draws to adjudicate");
            if (budget < 64) continue;
            const auto before = run(tied);
            const auto after = run(extended);
            expect(after.candidates.back().allocator_stage_reached == 1 && after.candidates.back().nodes_evaluated == 1 &&
                       before.nodes_evaluated + 1 == after.nodes_evaluated &&
                       before.contender_nodes_spent == after.contender_nodes_spent &&
                       before.final_nodes_spent == after.final_nodes_spent &&
                       before.chosen_candidate_id == after.chosen_candidate_id &&
                       std::equal(before.candidates.begin(), before.candidates.end(), after.candidates.begin()),
                   "One rejected extra root within capacity must only cost its own screen node");
        }
    }

    // Two equivalent rally points, six same-mission variants. On equal
    // screens the optional seat may change, never one of the five fixed seats.
    auto rally = tied;
    rally.resize(7);
    for (std::size_t i = 0; i < rally.size(); ++i) {
        auto& d = rally[i].directives.front();
        d.mission = FrontMission::regroup;
        d.assigned_reserves.clear();
        d.reserve_departures.clear();
        d.target = i == 6 ? 27 : 26;
    }
    auto screen = [&](int mode) {
        op.staged_screen_mode = mode;
        return evaluate_theater_joint_candidates(s.position, trial, s.battle, 0, rally, rally.size(), stg_off);
    };
    const auto fixed = screen(1);
    const auto diverse = screen(2);
    for (std::size_t i = 0; i < rally.size(); ++i) {
        expect(fixed.candidates[i].feasible && diverse.candidates[i].feasible &&
                   fixed.candidates[i].base_score == fixed.candidates[0].base_score,
               "Controlled rally variants must tie on the screening draw");
        expect((fixed.candidates[i].allocator_stage_reached >= 2) == (i != 6) &&
                   (diverse.candidates[i].allocator_stage_reached >= 2) == (i != 5),
               "Only the optional slot can yield to a close underrepresented task");
    }

    // 4. Pass-2 reserve-split retention when distinct signatures < k1 (2 signatures, 6 candidates -> k1 >= 3).
    std::vector<JointCandidate> two_sig_pool;
    for (int v = 0; v < 4; ++v) {
        JointCandidate dup = distinct[0];
        dup.id = static_cast<int>(two_sig_pool.size());
        dup.label = "sig0_res_" + std::to_string(v);
        if (!dup.directives.empty()) dup.directives[0].priority = 95 - v;
        two_sig_pool.push_back(std::move(dup));
    }
    for (int v = 0; v < 2; ++v) {
        JointCandidate dup = distinct[1];
        dup.id = static_cast<int>(two_sig_pool.size());
        dup.label = "sig1_res_" + std::to_string(v);
        if (!dup.directives.empty()) dup.directives[0].priority = 90 - v;
        two_sig_pool.push_back(std::move(dup));
    }
    const auto tr_two = evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, two_sig_pool,
                                                          two_sig_pool.size(), stg_div);
    int s2_cnt = 0;
    for (const auto& c : tr_two.candidates) {
        if (c.feasible && c.allocator_stage_reached >= 2) ++s2_cnt;
    }
    expect(s2_cnt >= 3 && tr_two.nodes_evaluated <= 96,
           "Pass 2 must retain reserve-split variants in Stage 2 when distinct signatures < k1");
}

void test_projected_city_telemetry_contract(const CombatDefinitions& base_defs_in) {
    CombatDefinitions base_defs = base_defs_in;
    // Def index 2: Artillery (siege combined arms so p_siege_capture reliably clears 0.50 after Ply-2 reactions)
    base_defs.armies.push_back({10, ArmyCategory::artillery, 0, 26, 32, 0, 1, 2, 160, 6, 4});
    base_defs.army_sets["fra"][{10, 0}] = {2};
    base_defs.army_sets["others"][{10, 0}] = {2};
    base_defs.construction_avoid[4] = {0, 0, 0};
    base_defs.construction_maximum_level[4] = 3;
    base_defs.construction_recruits[4] = {{}, {}, {}};
    base_defs.construction_income[4] = {{10, 0, 0}, {15, 0, 0}, {20, 0, 0}};
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    base_defs.construction_supply[3] = {10, 15, 20};
    base_defs.construction_supply[4] = {0, 0, 0};
    base_defs.installation_penalties[0] = {15, 15, 25};
    base_defs.installation_penalties[1] = {15, 15, 10};
    base_defs.installation_penalties[2] = {20, 20, 30};
    for (int fc = 37; fc <= 40; ++fc) base_defs.cards[fc] = {CardKind::fortress, 18 + (fc - 37), 0, 100, 50, 0};
    base_defs.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    base_defs.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    base_defs.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    base_defs.cards[44] = {CardKind::special, -1, 0, 100, 30, 0};
    base_defs.cards[45] = {CardKind::special, -1, 1, 100, 30, 0};
    base_defs.cards[46] = {CardKind::special, -1, 0, 50, 20, 0};

    auto make_target_board = [&](int target_kind) {
        // target_kind: 0 = open-field non-city unit, 1 = type-4 farm (non-city), 2 = genuine hostile lvl-1 city.
        auto s = make_multi_theater_state(true);
        s.battle.victory_mode = 1; // enable hostile field-unit targets just like 1805 campaign
        s.position.dynamic_battlefield = true;
        s.position.player_sector = -1;
        s.position.countries.at(0).resources = {0, 0, 500}; // avoid recruitment noise during tactical advance check
        // Allied corps in Sector 1 so calibrated p_siege_capture stays well above 0.50 even after Ply-2 reactions.
        CombatCountrySnapshot ally{1, true, 0.0f};
        ally.name = "rus";
        ally.army_country_name = "others";
        ally.resources = {300, 100, 500};
        s.position.countries.emplace(2, ally);

        // Separate Sector 0 from Sector 1 with an inactive barrier at col=6 so Sector 0 defends its own
        // threatened capital (drawing the binding Ply-2 reaction) while only Sector 1 targets tgt=(12,1).
        for (int row = 0; row < 4; ++row) {
            s.position.tiles[6 + row * 24].active = false;
        }
        place_city(s, 0, 2 + 1 * 24, 4, 0, 0);
        place_unit(s, 0, 2 + 1 * 24, 0, 220, 0);
        place_unit(s, 0, 1 + 1 * 24, 0, 220, 0);
        place_unit(s, 1, 3 + 1 * 24, 0, 280, 0);

        // Sector 1: own city + overwhelming combined-arms assault force targeting tgt=(12,1) (target_captured == true).
        place_city(s, 0, 9 + 1 * 24, 2, -1, 0);
        place_unit(s, 0, 10 + 1 * 24, 1, 260, 1);
        place_unit(s, 0, 11 + 1 * 24, 0, 260, 1);
        place_unit(s, 0, 11 + 2 * 24, 2, 220, 1);
        place_unit(s, 2, 10 + 2 * 24, 0, 360, 1);

        const int tgt = 12 + 1 * 24;
        place_unit(s, 1, tgt, 0, 40, 1);
        if (target_kind == 1) {
            auto& cell = s.position.tiles.at(tgt);
            cell.country = 1;
            cell.construction = ConstructionSnapshot{4, 1, -1, false, 0};
            cell.construction->durability = 20; // dur_tier == 0.0 -> f13 == 0.0 (matches target_kind == 2)
        } else if (target_kind == 2) {
            place_city(s, 1, tgt, 1, -1, 0);
            s.position.tiles.at(tgt).construction->durability = 20; // dur_tier == 0.0 -> f13 == 0.0 (matches target_kind == 1)
        }
        return s;
    };

    CombatDefinitions legacy_defs = base_defs;
    legacy_defs.ai_ablation.legacy_joint_eval = true;
    JointSearchConfig cur_cfg{};
    JointSearchConfig stg_cfg{};
    stg_cfg.staged_budget_allocator = true;

    const int tgt_tile = 12 + 1 * 24;
    auto has_advance_on_target = [&](const JointCandidate& c) {
        return std::any_of(c.directives.begin(), c.directives.end(), [&](const TheaterDirective& d) {
            return d.sector == 1 && d.mission == FrontMission::advance && d.target == tgt_tile;
        });
    };

    // 1. Open-field non-city objective (!construction): MUST NEVER credit +1 projected city gain across
    //    ismcts_ucb, staged_budget_allocator, or legacy_eval, AND legal field advance must still execute.
    {
        auto s = make_target_board(0);
        expect(!s.position.tiles[tgt_tile].construction.has_value(), "Open-field target must have no construction");
        for (const auto& [name, d, cfg] : std::vector<std::tuple<const char*, const CombatDefinitions*, JointSearchConfig>>{
                 {"ismcts_ucb", &base_defs, cur_cfg},
                 {"staged_b96", &base_defs, stg_cfg},
                 {"legacy_eval", &legacy_defs, cur_cfg}}) {
            const auto tr = evaluate_theater_joint_tree(s.position, *d, s.battle, 0, cfg);
            expect(tr.chosen() != nullptr && tr.nodes_evaluated <= 96, name);
            expect(has_advance_on_target(*tr.chosen()), "Open-field non-city objective must remain selectable");
            expect(!tr.chosen()->anticipated_counter.kind.empty() && tr.chosen()->anticipated_counter.kind != "none",
                   "Fixture must trigger Ply-2/3 reaction so binding snapshot runs");
            for (const auto& c : tr.candidates) {
                if (!c.feasible) continue;
                expect(c.projected_cities_held_delta <= 0,
                       "Non-city open-field objective must never increase projected_cities_held_delta");
            }
            expect(tr.chosen()->projected_cities_held_delta == 0,
                   "Chosen open-field non-city plan must report projected_cities_held_delta == 0");
        }

        // Legal field advance still executes after applying the theater plan.
        const auto applied = apply_theater_joint_plan(s.position, base_defs, s.battle, 0);
        expect(applied.chosen() != nullptr && applied.chosen()->projected_cities_held_delta == 0,
               "Applied open-field plan must report projected_cities_held_delta == 0");
        PlatformRandom rng{1805u};
        const auto act = plan_ai_action(s.position, base_defs, s.battle, 0, s.bounds, rng, AiPolicy::enhanced);
        expect(act.has_value() &&
                   (act->kind == AiPlanKind::attack || act->kind == AiPlanKind::move_attack ||
                    (act->kind == AiPlanKind::move_or_wait && act->destination != act->source)),
               "Legal non-city field advance must still execute in tactical planner");
    }

    // 2. Hostile type-4 construction (non-city per authoritative game city classification): MUST NOT credit +1.
    {
        auto s = make_target_board(1);
        s.battle.victory_mode = 0; // restrict hostile_targets to constructions so type-4 is the sole target
        s.position.countries.at(0).morale_pressure = 1; // shortage admits type-4 into hostile_targets
        expect(s.position.tiles[tgt_tile].construction.has_value() &&
                   s.position.tiles[tgt_tile].construction->type == 4,
               "Type-4 fixture must have construction->type == 4");
        for (const auto& [name, d, cfg] : std::vector<std::tuple<const char*, const CombatDefinitions*, JointSearchConfig>>{
                 {"ismcts_ucb_type4", &base_defs, cur_cfg},
                 {"staged_b96_type4", &base_defs, stg_cfg},
                 {"legacy_eval_type4", &legacy_defs, cur_cfg}}) {
            const auto tr = evaluate_theater_joint_tree(s.position, *d, s.battle, 0, cfg);
            expect(tr.chosen() != nullptr && tr.nodes_evaluated <= 96, name);
            expect(has_advance_on_target(*tr.chosen()), "Type-4 target must be evaluated in fixture");
            expect(!tr.chosen()->anticipated_counter.kind.empty() && tr.chosen()->anticipated_counter.kind != "none",
                   "Type-4 fixture must trigger Ply-2/3 reaction");
            for (const auto& c : tr.candidates) {
                if (!c.feasible) continue;
                expect(c.projected_cities_held_delta <= 0,
                       "Non-city type-4 farm construction must never increase projected_cities_held_delta");
            }
            expect(tr.chosen()->projected_cities_held_delta == 0,
                   "Chosen type-4 farm plan must report projected_cities_held_delta == 0");
        }
    }

    // 3. Genuine hostile city (construction->type == 0 != 4): MUST still credit +1 projected city gain.
    {
        auto s = make_target_board(2);
        s.battle.victory_mode = 0; // isolate genuine hostile city as Sector 1 target while Sector 0 enemy at (3,1) drives Ply-2 reaction
        expect(s.position.tiles[tgt_tile].construction.has_value() &&
                   s.position.tiles[tgt_tile].construction->type == 0,
               "Real city fixture must have construction->type == 0");
        for (const auto& [name, d, cfg] : std::vector<std::tuple<const char*, const CombatDefinitions*, JointSearchConfig>>{
                 {"ismcts_ucb_city", &base_defs, cur_cfg},
                 {"staged_b96_city", &base_defs, stg_cfg},
                 {"legacy_eval_city", &legacy_defs, cur_cfg}}) {
            const auto tr = evaluate_theater_joint_tree(s.position, *d, s.battle, 0, cfg);
            expect(tr.chosen() != nullptr && tr.nodes_evaluated <= 96, name);
            expect(has_advance_on_target(*tr.chosen()), "Real city objective must be selected in fixture");
            expect(!tr.chosen()->anticipated_counter.kind.empty() && tr.chosen()->anticipated_counter.kind != "none",
                   "Real city fixture must trigger Ply-2/3 reaction");
            if (tr.chosen()->projected_cities_held_delta != 1) {
                throw std::runtime_error(
                    std::string("Genuine hostile city capture failed in ") + name +
                    " pC=" + std::to_string(tr.chosen()->projected_cities_held_delta) +
                    " rx=" + tr.chosen()->anticipated_counter.kind +
                    " label=" + tr.chosen()->label);
            }
        }
    }

    // 4. Dark-fog invariance on projected-city telemetry.
    {
        auto s = make_target_board(0);
        const int dark_tile = 23 + 3 * 24;
        place_unit(s, 1, dark_tile, 0, 180, 2);
        const auto t1 = evaluate_theater_joint_tree(s.position, base_defs, s.battle, 0, stg_cfg);

        auto s_fog = s;
        s_fog.position.tiles[dark_tile].unit->strength = 30;
        place_unit(s_fog, 1, 22 + 3 * 24, 1, 200, 2);
        const auto t2 = evaluate_theater_joint_tree(s_fog.position, base_defs, s_fog.battle, 0, stg_cfg);
        expect(t1.chosen() != nullptr && t2.chosen() != nullptr &&
                   t1.chosen_candidate_id == t2.chosen_candidate_id &&
                   t1.chosen()->total_score == t2.chosen()->total_score &&
                   t1.chosen()->projected_cities_held_delta == t2.chosen()->projected_cities_held_delta &&
                   t1.chosen()->directives == t2.chosen()->directives &&
                   t1.nodes_evaluated == t2.nodes_evaluated,
               "Projected-city telemetry must remain strictly invariant to dark-fog hidden unit mutations");
    }
}

void test_stationary_garrison_off_tile_reserve_guard(const CombatDefinitions& base_defs_in) {
    CombatDefinitions base_defs = base_defs_in;
    base_defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    base_defs.construction_supply[3] = {10, 15, 20};
    base_defs.installation_penalties[0] = {15, 15, 25};
    base_defs.installation_penalties[1] = {15, 15, 10};
    base_defs.installation_penalties[2] = {20, 20, 30};
    for (int fc = 37; fc <= 40; ++fc) base_defs.cards[fc] = {CardKind::fortress, 18 + (fc - 37), 0, 100, 50, 0};
    base_defs.cards[41] = {CardKind::installation, -1, 0, 25, 10, 0};
    base_defs.cards[42] = {CardKind::installation, -1, 1, 20, 10, 0};
    base_defs.cards[43] = {CardKind::installation, -1, 2, 35, 15, 0};
    base_defs.cards[44] = {CardKind::special, -1, 0, 100, 30, 0};
    base_defs.cards[45] = {CardKind::special, -1, 1, 100, 30, 0};
    base_defs.cards[46] = {CardKind::special, -1, 0, 50, 20, 0};
    expect(!base_defs.ai_ablation.operator_trial.coord_handoff_stationary_reserve_guard,
           "coord_handoff_stationary_reserve_guard must default OFF");

    CombatDefinitions guard_defs = base_defs;
    guard_defs.ai_ablation.operator_trial.seat = 0;
    guard_defs.ai_ablation.operator_trial.coord_handoff_stationary_reserve_guard = true;

    // 1. Direct shared eligibility predicate checks.
    {
        CombatUnitSnapshot u{};
        u.strength = 200;
        u.maximum_strength = 200;
        u.movement = 8;
        for (int beh : {0, 1, 2}) {
            u.behavior = beh;
            expect(unit_can_take_reserve_assignment(u, 10, 10, 0), "Mobile behavior must pass on-tile reserve check");
            expect(unit_can_take_reserve_assignment(u, 10, 14, 0), "Mobile behavior must pass off-tile reserve check");
        }
        u.behavior = 3;
        expect(unit_can_take_reserve_assignment(u, 10, 10, 0),
               "Stationary garrison (behavior=3) must stay eligible on its own tile (unit_tile == target_tile)");
        expect(!unit_can_take_reserve_assignment(u, 10, 14, 0),
               "Stationary garrison (behavior=3) must NOT be eligible for off-tile mobile reserve assignment");
        u.behavior = -1;
        expect(!unit_can_take_reserve_assignment(u, 10, 14, 0),
               "Behavior outside 0..2 must NOT be eligible for off-tile mobile reserve assignment");
        u.behavior = 0;
        expect(!unit_can_take_reserve_assignment(u, -1, 14, 0) && !unit_can_take_reserve_assignment(u, 10, -1, 0),
               "Invalid tiles must fail unit_can_take_reserve_assignment");
    }

    // Helper: 2-sector fixture mirroring GBR_3032_r12 s11 (stationary garrison u_stat at d=3 from empty city,
    // plus optional mobile replacement u_mob at d=1, and a second active theater in Sector 0).
    auto make_fixture = [&](bool include_mobile_replacement, bool stationary_on_target) {
        auto s = make_multi_theater_state(true);
        s.position.dynamic_battlefield = true;
        s.position.countries.at(0).resources = {0, 0, 500}; // avoid recruitment noise in tactical checks

        // Sector 0 (west): active friendly/enemy theater
        place_city(s, 0, 2 + 1 * 24, 3, 0, 0);
        place_unit(s, 0, 2 + 1 * 24, 0, 150, 0);
        place_city(s, 1, 5 + 1 * 24, 2, -1, 1);
        place_unit(s, 1, 5 + 1 * 24, 0, 140, 0);

        // Inactive barrier between Sector 0 and Sector 1 at col=8 so Sector 0 forces cannot reach Sector 1
        for (int row = 0; row < 4; ++row) {
            s.position.tiles[8 + row * 24].active = false;
        }

        // Sector 1 (central): threatened friendly city at (14,1)=38
        const int defend_city = 14 + 1 * 24;
        const int stat_tile = stationary_on_target ? defend_city : (11 + 1 * 24); // d=0 or d=3
        const int mob_tile = 13 + 1 * 24;                                         // d=1
        const int foe_tile = 15 + 1 * 24;                                         // adjacent enemy threatening defend_city
        place_city(s, 0, defend_city, 2, -1, 1);
        if (!stationary_on_target) {
            place_city(s, 0, stat_tile, 3, -1, 1);
        }
        const auto stat_id = place_unit(s, 0, stat_tile, 0, 275, 1);
        s.position.tiles[stat_tile].unit->behavior = 3;
        s.position.tiles[stat_tile].unit->pending_behavior = 2;
        s.position.tiles[stat_tile].unit->behavior_round = 15;

        std::uint64_t mob_id = 0;
        if (include_mobile_replacement) {
            mob_id = place_unit(s, 0, mob_tile, 0, 90, 1);
            s.position.tiles[mob_tile].unit->behavior = 0;
        }
        place_unit(s, 1, foe_tile, 0, 180, 1);

        // Stale prior directive committing stat_id to defend_city
        TheaterDirective prior{};
        prior.sector = 1;
        prior.mission = FrontMission::defend;
        prior.target = defend_city;
        prior.priority = 75;
        prior.committed_round = 5;
        prior.reviewed_round = 11;
        prior.assigned_reserves = {stat_id};
        s.position.countries.at(0).theater_directives[1] = prior;
        s.battle.round = 12;
        return std::tuple{s, defend_city, stat_tile, stat_id, mob_tile, mob_id, foe_tile};
    };

    // Exercise the actual OEP cluster and its telemetry on inherited directives.
    auto observe_reserve = [](const auto& state, CombatDefinitions defs, int tile, const FrontOrder& order) {
        struct Probe final : DecisionObserver {
            OepDecisionTelemetry last{};
            void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                                 std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
            void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
            void relief_moves(std::span<const int>) override {}
            void routine_bypass() override {}
            void oep_decision(const OepDecisionTelemetry& info) override { last = info; }
            void oep_candidate(int, int, bool, bool) override {}
            void opportunity(const CombatSnapshot&, const CombatDefinitions&, int,
                             const PlanObservation&, const std::optional<AiPlan>&) override {}
            void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
            void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
        } probe;
        defs.ai_ablation.disable_asymmetric_abstraction = true;
        const auto vis = compute_theater_visibility(state.position, defs, 0);
        const AiUnitRequest lead{tile, {AiCategory::attack, AiCategory::wait}};
        auto* previous = decision_observer;
        decision_observer = &probe;
        (void)plan_oep_tactical_action(state.position, defs, state.battle, 0, state.bounds, lead, &order, vis);
        decision_observer = previous;
        expect(probe.last.anchor_tile == tile && probe.last.mission_weight > 0,
               "Reserve test must enter OEP with the intended anchor and sector mission");
        return probe.last;
    };

    // 2. Off-tile stationary garrison: OFF reproduces legacy mismatch; ON blocks off-tile assignment cleanly
    //    across pick_reachable_reserves, validate_candidate_feasibility, and directive_front_order.
    {
        auto [s, defend_city, stat_tile, stat_id, mob_tile, mob_id, foe_tile] = make_fixture(true, false);
        (void)mob_tile;
        (void)foe_tile;

        // 2a. Default OFF reproduces legacy off-tile assignment & stale reserve dispatch.
        const auto tr_off = evaluate_theater_joint_tree(s.position, base_defs, s.battle, 0);
        expect(!tr_off.fell_back_to_local && tr_off.chosen() != nullptr, "Default OFF must find feasible COA");
        bool off_assigned_stat_off_tile = false;
        for (const auto& c : tr_off.candidates) {
            if (!c.feasible) continue;
            for (const auto& d : c.directives) {
                if (d.target != stat_tile &&
                    std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), stat_id) !=
                        d.assigned_reserves.end()) {
                    off_assigned_stat_off_tile = true;
                }
            }
        }
        expect(off_assigned_stat_off_tile, "Default OFF must reproduce legacy off-tile stationary garrison assignment");
        const auto dfo_off = directive_front_order(s.position, base_defs, 0, *s.position.tiles[stat_tile].unit);
        expect(dfo_off.has_value() && dfo_off->reserve_unit == stat_id,
               "Default OFF dispatch binds stale off-tile stationary reserve");

        // 2b. Opt-in ON rejects stale COA 5 and blocks off-tile stationary garrison in all feasible candidates.
        JointSearchConfig budget{};
        budget.max_node_budget = 96;
        const auto tr_on = evaluate_theater_joint_tree(s.position, guard_defs, s.battle, 0, budget);
        expect(!tr_on.fell_back_to_local && tr_on.chosen() != nullptr, "Opt-in ON must find feasible COA");
        expect(tr_on.nodes_evaluated <= budget.max_node_budget, "Respect the configured search budget");
        bool saw_coa5_rejected = false;
        bool saw_mobile_selected = false;
        for (const auto& c : tr_on.candidates) {
            if (c.label == "maintain_prior_commitments") {
                expect(!c.feasible && c.infeasibility_reason == "stationary_garrison_off_tile_reserve",
                       "Opt-in ON must reject stale off-tile stationary carryover via stationary_garrison_off_tile_reserve");
                saw_coa5_rejected = true;
            }
            if (!c.feasible) continue;
            for (const auto& d : c.directives) {
                if (d.target != stat_tile) {
                    expect(std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), stat_id) ==
                               d.assigned_reserves.end(),
                           "Opt-in ON must never assign off-tile stationary garrison in any feasible candidate");
                }
                if (d.sector == 1 && d.target == defend_city &&
                    std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), mob_id) !=
                        d.assigned_reserves.end()) {
                    saw_mobile_selected = true;
                }
            }
        }
        expect(saw_coa5_rejected, "Expected stale maintain_prior_commitments to be validated and rejected");
        expect(saw_mobile_selected, "Opt-in ON should allow eligible nearby mobile unit to be picked for defend_city");

        // 2c. Pre-review dispatch refuses stale off-tile stationary reserve binding.
        const auto dfo_on = directive_front_order(s.position, guard_defs, 0, *s.position.tiles[stat_tile].unit);
        expect(dfo_on && dfo_on->sector == 1 && dfo_on->target == defend_city && dfo_on->reserve_unit == 0,
               "Stale assignment must leave the ordinary home-sector order intact");
        auto peer = guard_defs;
        peer.ai_ablation.operator_trial.seat = 1;
        const auto legacy = observe_reserve(s, base_defs, stat_tile, *dfo_off);
        const auto untouched = observe_reserve(s, peer, stat_tile, *dfo_off);
        const auto guarded = observe_reserve(s, guard_defs, stat_tile, *dfo_on);
        expect(legacy.anchor_is_assigned_reserve && legacy.mission_weight > 1.0f &&
                   untouched.anchor_is_assigned_reserve && untouched.mission_weight == legacy.mission_weight,
               "OFF and an unrelated seat must retain the old reserve credit");
        auto ordinary = s;
        ordinary.position.countries.at(0).theater_directives.at(1).assigned_reserves.clear();
        auto ordinary_order = *dfo_on;
        ordinary_order.reserve_unit = 0;
        const auto reference = observe_reserve(ordinary, guard_defs, stat_tile, ordinary_order);
        expect(!guarded.anchor_is_assigned_reserve && guarded.mission_weight == reference.mission_weight,
               "Ordinary home-sector mission must not inherit the stale OEP reserve bonus");
        auto other = s;
        other.position.tiles[stat_tile].unit->command_sector = 0;
        const auto fallback = directive_front_order(other.position, guard_defs, 0, *other.position.tiles[stat_tile].unit);
        expect(!fallback, "No home directive may resurrect an off-tile cross-sector assignment");

        // 2d. No-replacement control: when no mobile unit is reachable, opt-in ON leaves Sector 1 reserves empty
        //     rather than forcing any unit or keeping the stationary garrison.
        auto [s_empty, dc2, st2, sid2, mt2, mid2, ft2] = make_fixture(false, false);
        (void)mt2;
        (void)mid2;
        (void)ft2;
        const auto tr_empty = evaluate_theater_joint_tree(s_empty.position, guard_defs, s_empty.battle, 0);
        expect(!tr_empty.fell_back_to_local && tr_empty.chosen() != nullptr,
               "No-replacement fixture must still select a feasible COA");
        bool checked_empty = false;
        for (const auto& c : tr_empty.candidates) {
            if (!c.feasible) continue;
            for (const auto& d : c.directives) {
                if (d.sector == 1 && d.target == dc2) {
                    checked_empty = true;
                    expect(d.assigned_reserves.empty() &&
                               std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), sid2) ==
                                   d.assigned_reserves.end(),
                           "Without a reachable mobile unit, off-tile stationary garrison must not be assigned");
                }
            }
        }
        expect(checked_empty, "No-replacement control requires a feasible home-sector mission");
        (void)st2;
    }

    // 3. Actual stationary defense invariant: on-tile garrison retains local defense value, on-tile assignment,
    //    legal local counter-attack, and legal hold (never vacating its tile).
    {
        auto [s, defend_city, stat_tile, stat_id, mob_tile, mob_id, foe_tile] = make_fixture(false, true);
        (void)mob_tile;
        (void)mob_id;
        expect(stat_tile == defend_city, "On-tile fixture must place stationary garrison directly on defend_city");
        const auto local = directive_front_order(s.position, guard_defs, 0, *s.position.tiles[stat_tile].unit);
        expect(local && local->reserve_unit == stat_id, "Local defense must retain the on-tile assignment");
        const auto observed = observe_reserve(s, guard_defs, stat_tile, *local);
        expect(observed.anchor_is_assigned_reserve && observed.mission_weight > 1.0f,
               "On-tile assigned garrison keeps its OEP reserve credit");
        const auto tr_on = evaluate_theater_joint_tree(s.position, guard_defs, s.battle, 0);
        expect(!tr_on.fell_back_to_local && tr_on.chosen() != nullptr, "On-tile stationary garrison fixture must succeed");

        bool found_s1_summary = false;
        for (const auto& sum : tr_on.summaries) {
            if (sum.sector == 1) {
                expect(sum.own_strength >= 275, "Stationary garrison must retain its local defense own_strength");
                found_s1_summary = true;
            }
        }
        expect(found_s1_summary, "Expected Sector 1 summary");

        bool coa5_feasible_on_tile = false;
        for (const auto& c : tr_on.candidates) {
            if (c.label == "maintain_prior_commitments") {
                expect(c.feasible, "On-tile stationary garrison carryover must remain feasible under opt-in ON");
                coa5_feasible_on_tile = true;
            }
        }
        expect(coa5_feasible_on_tile, "Expected on-tile maintain_prior_commitments to remain feasible");

        const auto dfo_on = directive_front_order(s.position, guard_defs, 0, *s.position.tiles[stat_tile].unit);
        expect(dfo_on.has_value() && dfo_on->target == defend_city && dfo_on->reserve_unit == stat_id,
               "On-tile stationary garrison must keep its on-tile defend reserve order");

        // Check the capability independently of the policy's decision.
        auto engaged = s;
        engaged.position.tiles[2 + 1 * 24].unit->movement = 0;
        engaged.position.tiles[2 + 1 * 24].unit->attack_blocked = true;
        auto control = engaged;
        const auto attack = execute_attack(control.position, guard_defs, {0, stat_tile, foe_tile, false},
                                           control.battle, control.headquarters, control.battle_random,
                                           control.platform_random);
        expect(attack.status == AttackStatus::applied, "The stationary defender may attack in place");

        for (bool adjacent : {true, false}) {
            auto state = engaged;
            if (!adjacent) state.position.tiles[foe_tile].unit.reset();
            const auto visible = compute_theater_visibility(state.position, guard_defs, 0);
            const auto targets = attack_targets(state.position, guard_defs, stat_tile, visible);
            expect((std::find(targets.begin(), targets.end(), foe_tile) != targets.end()) == adjacent,
                   "The attack set must reflect the current adjacent occupant");
            PlatformRandom random{42u};
            const auto plan = plan_ai_action(state.position, guard_defs, state.battle, 0, state.bounds,
                                             random, AiPolicy::enhanced);
            if (!plan || plan->source != stat_tile) continue;
            if (plan->kind == AiPlanKind::attack) {
                expect(std::find(targets.begin(), targets.end(), plan->intermediate) != targets.end(),
                       "Chosen local attack must have a legal target");
            }
            if (plan->kind == AiPlanKind::move_or_wait || plan->kind == AiPlanKind::move_attack ||
                plan->kind == AiPlanKind::move_card) {
                expect(plan->intermediate == stat_tile, "Stationary defense cannot vacate its post");
            }
        }
    }

    // 4. Scenario-timed release invariant (behavior=3, pending_behavior=2, behavior_round=15):
    //    blocked at R14 before unlock; automatically unlocked at R15 via begin_unit_turn.
    {
        auto [s, defend_city, stat_tile, stat_id, mob_tile, mob_id, foe_tile] = make_fixture(false, false);
        (void)mob_tile;
        (void)mob_id;
        (void)foe_tile;

        s.battle.round = 14;
        const auto r14_refresh =
            begin_unit_turn(*s.position.tiles[stat_tile].unit, guard_defs, s.position.countries.at(0), 14);
        expect(!r14_refresh.scheduled_behavior_applied && s.position.tiles[stat_tile].unit->behavior == 3,
               "Unit must remain behavior=3 prior to behavior_round=15");
        expect(!unit_can_take_reserve_assignment(*s.position.tiles[stat_tile].unit, stat_tile, defend_city, 0),
               "Timed garrison must remain ineligible off-tile at R14");
        const auto tr_r14 = evaluate_theater_joint_tree(s.position, guard_defs, s.battle, 0);
        for (const auto& c : tr_r14.candidates) {
            if (!c.feasible) continue;
            for (const auto& d : c.directives) {
                if (d.target != stat_tile) {
                    expect(std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), stat_id) ==
                               d.assigned_reserves.end(),
                           "Timed garrison must remain excluded from off-tile reserves at R14");
                }
            }
        }

        s.battle.round = 15;
        const auto r15_refresh =
            begin_unit_turn(*s.position.tiles[stat_tile].unit, guard_defs, s.position.countries.at(0), 15);
        expect(r15_refresh.scheduled_behavior_applied && s.position.tiles[stat_tile].unit->behavior == 2 &&
                   s.position.tiles[stat_tile].unit->behavior_round == 0,
               "Scenario-timed unlock must flip behavior 3 -> 2 at R15");
        expect(unit_can_take_reserve_assignment(*s.position.tiles[stat_tile].unit, stat_tile, defend_city, 0),
               "Unlocked unit must immediately pass unit_can_take_reserve_assignment off-tile at R15");
        const auto tr_r15 = evaluate_theater_joint_tree(s.position, guard_defs, s.battle, 0);
        bool r15_admitted_unlocked = false;
        for (const auto& c : tr_r15.candidates) {
            if (!c.feasible) continue;
            for (const auto& d : c.directives) {
                if (d.sector == 1 && d.target == defend_city &&
                    std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), stat_id) !=
                        d.assigned_reserves.end()) {
                    r15_admitted_unlocked = true;
                }
            }
        }
        expect(r15_admitted_unlocked,
               "After R15 scenario-timed unlock, unit must naturally become eligible for off-tile reserve assignment");
    }

    // 5. Dark-fog purity invariant under opt-in ON: mutating hidden units strictly outside vision must not alter trace.
    {
        auto [s, defend_city, stat_tile, stat_id, mob_tile, mob_id, foe_tile] = make_fixture(true, false);
        (void)defend_city;
        (void)stat_tile;
        (void)stat_id;
        (void)mob_tile;
        (void)mob_id;
        (void)foe_tile;
        const auto vis = compute_theater_visibility(s.position, guard_defs, 0);
        const int dark_tile = 23 + 3 * 24;
        expect(vis[dark_tile] == 0 && vis[22 + 3 * 24] == 0, "Dark-fog mutation tiles must lie strictly outside vision");

        auto s_base = s;
        place_unit(s_base, 1, dark_tile, 0, 120, 2);
        const auto t1 = evaluate_theater_joint_tree(s_base.position, guard_defs, s_base.battle, 0);

        auto s_mut = s;
        place_unit(s_mut, 1, dark_tile, 0, 500, 2);
        place_unit(s_mut, 1, 22 + 3 * 24, 1, 500, 2);
        const auto t2 = evaluate_theater_joint_tree(s_mut.position, guard_defs, s_mut.battle, 0);

        expect(t1.chosen() != nullptr && t2.chosen() != nullptr &&
                   t1.chosen_candidate_id == t2.chosen_candidate_id &&
                   t1.nodes_evaluated == t2.nodes_evaluated &&
                   t1.chosen()->total_score == t2.chosen()->total_score &&
                   t1.chosen()->directives == t2.chosen()->directives &&
                   t1.candidates.size() == t2.candidates.size(),
               "Stationary-garrison reserve guard must be strictly dark-fog pure");
        for (std::size_t i = 0; i < t1.candidates.size(); ++i) {
            expect(t1.candidates[i].feasible == t2.candidates[i].feasible &&
                       t1.candidates[i].infeasibility_reason == t2.candidates[i].infeasibility_reason,
                   "Candidate feasibility under stationary reserve guard must not leak dark-fog state");
        }
    }
}

void test_conditional_rotation(CombatDefinitions defs) {
    defs.construction_supply[0] = {10, 15, 20, 25, 30, 35};
    constexpr int site = 35, reserve = 34, other = 33, attacker = 36, shelter = 32;
    auto s = make_multi_theater_state();
    auto& board = s.position;
    board.dynamic_battlefield = true;
    auto& nation = board.countries.at(0);
    place_city(s, 0, site, 3);
    place_city(s, 0, shelter, 1);
    place_unit(s, 0, site, 0, 12, 1);
    board.tiles[site].unit->maximum_strength = 160;
    const auto id = place_unit(s, 0, reserve, 0, 160, 2);
    place_unit(s, 1, attacker, 0, 260, 1);
    std::vector<std::uint8_t> vis(board.tiles.size(),1);
    const auto plan = [&](std::uint64_t named = 0) {
        return relieve_besieged_city(board,defs,0,site,s.bounds,named,vis);
    };
    const auto ready = [&]() {
        return assign_city_guard(board,defs,0,site,true,0,vis).relief;
    };
    const CandidateDecision active(0, true);
    expect(ready() == reserve && threatened_objective(board,defs,0,site,true,vis) == 82,
           "Wounded holder with a healthy, free neighbor must be recognised");
    const auto before = board;
    expect(plan().has_value() == !CandidateDecision::built,
           "An anonymous handoff must not require a trigger erased by the first leg");
    expect(board == before, "Checking a possible replacement cannot mutate the board");
    auto& task = nation.theater_directives[2];
    task.sector = 2;
    task.target = site;
    task.mission = FrontMission::defend;
    task.assigned_reserves = {id};
    expect(plan(id) && ready() == reserve, "A matching assignment from another sector should be usable");
    task.target = shelter;
    expect(plan(id).has_value() == !CandidateDecision::built,
           "Supplying an identity is not permission to spend a different commitment");
    expect((ready() < 0) == CandidateDecision::built, "A future move cannot use the same unit twice");
    expect(assign_city_guard(board,defs,0,site).relief == reserve, "Keep the ordinary longer-term proposal");
    place_unit(s, 0, other, 0, 160, 1);
    expect(ready() == (CandidateDecision::built ? other : reserve),
           "An incompatible preferred neighbor must not displace another eligible choice");
    task.assigned_reserves.clear();
    expect(ready() == reserve, "Release makes the near unit available again");
    nation.front.expedition_transport = id;
    nation.front.target = attacker;
    expect(ready() == (CandidateDecision::built ? other : reserve), "The same transport cannot serve two plans");
    nation.front = {};
    board.tiles[site].construction->capital_id = 0;
    expect(plan() && plan()->source == site, "A continuing trigger permits an anonymous rotation");
    vis[attacker] = 0;
    expect(!plan() && !plan(id), "Do not borrow a hidden threat");
    vis[attacker] = 1;
    board.tiles[site].construction->capital_id = -1;
    task.target = site;
    task.assigned_reserves = {id};
    const auto rotation = plan(id);
    expect(rotation && rotation->intermediate == shelter, "Rotation needs an actual safer destination");
    const auto move = [&](int from, int to) {
        return execute_movement(board,defs,0,from,to,s.battle,s.battle_random,s.platform_random,true).status;
    };
    expect(move(reserve,site) == MovementStatus::occupied, "A path through an occupied site cannot end there");
    expect(move(site,shelter) == MovementStatus::applied && !plan(), "Re-evaluate the real vacancy");
    expect(plan(id) && plan(id)->source == reserve, "The named entry remains possible on the next query");
    board.tiles[reserve].unit->movement = 0;
    expect(!plan(id), "A spent replacement can no longer enter");
    board.tiles[reserve].unit->movement = 8;
    board.countries.at(0).theater_directives.at(2).target = shelter;
    expect(plan(id).has_value() == !CandidateDecision::built, "Changed orders revoke the old eligibility");
    board.countries.at(0).theater_directives.at(2).target = site;
    expect(move(reserve,site) == MovementStatus::applied &&
               board.tiles[site].unit->identity == id, "The second leg must settle through the normal command");
}

void test_stale_objective_ownership_guard(const CombatDefinitions& base_defs) {
    const CombatDefinitions defs_off = base_defs;
    CombatDefinitions defs_on = base_defs;
    defs_on.ai_ablation.operator_trial.seat = 0;
    defs_on.ai_ablation.operator_trial.coord_handoff_stale_objective_ownership_guard = true;

    // A sector gets its first directive while another retains a valid city hold.
    // No winner or target tile is prescribed.
    {
        int observed = 0;
        for (int count : {1, 3, 5}) for (int strength : {40, 160}) {
            auto s = make_multi_theater_state();
            auto& board = s.position;
            board.dynamic_battlefield = true;
            board.player_sector = -1;
            s.battle.entry_mode = ConquestEntryMode::global_conquest;
            s.battle.round = 6;
            place_city(s, 0, 26, 3);
            place_unit(s, 0, 26, 0, 160, 0);
            place_city(s, 0, 35, 3, 0, 1);
            place_city(s, 1, 37, 3);
            place_unit(s, 1, 36, 0, strength, 1);
            const int units[] = {34, 11, 59, 10, 58};
            for (int i = 0; i < count; ++i) place_unit(s, 0, units[i], 0, 160, 1);
            auto& nation = board.countries.at(0);
            nation.theater_directives.emplace(0, TheaterDirective{0, FrontMission::defend, 26, 55, {50, 15, 0}});
            const CandidateDecision scope(0, true);
            const auto& defs = CandidateDecision::built ? base_defs : defs_on;
            const auto vis = compute_theater_visibility(board, defs, 0);
            const auto trace = apply_theater_joint_plan(board, defs, s.battle, 0);
            expect(trace.nodes_evaluated <= JointSearchConfig{}.max_node_budget, "New sector exceeded node budget");
            for (const auto& c : trace.candidates) {
                if (c.label != "maintain_prior_commitments") continue;
                for (const auto& d : c.directives) {
                    if (d.sector != 1) continue;
                    ++observed;
                    expect(validate_directive_objective_ownership(board, 0, vis, d.mission, d.target) ==
                               StaleObjectiveOwnershipStatus::valid, "New sector received a mismatched city objective");
                    if (d.mission != FrontMission::defend) {
                        const auto summary = std::find_if(trace.summaries.begin(), trace.summaries.end(),
                            [&](const auto& item) { return item.sector == d.sector; });
                        expect(summary != trace.summaries.end() && summary->target_tile == d.target,
                               "New sector lost the proposed mission's target");
                    }
                }
            }
            for (const auto& [sector, d] : nation.theater_directives) {
                expect(sector == d.sector && validate_directive_objective_ownership(
                           board, 0, vis, d.mission, d.target) == StaleObjectiveOwnershipStatus::valid,
                       "Issued directive disagrees with known ownership");
                for (auto id : d.assigned_reserves) {
                    for (int tile : formation_tiles(board, 0)) {
                        const auto& unit = *board.tiles[tile].unit;
                        if (unit.identity != id) continue;
                        const auto received = directive_front_order(board, defs, 0, unit);
                        expect(received && received->target == d.target && received->mission == d.mission,
                               "Bound reserve and issued mission diverged");
                    }
                }
            }
        }
        expect(observed > 0, "New sector fixture did not exercise the continuity proposal");
    }

    {
        auto s = make_multi_theater_state(false);
        auto& board = s.position;
        board.delegated_turn = true;
        place_city(s, 0, 35, 3);
        place_unit(s, 0, 35, 0, 40, 1);
        place_unit(s, 0, 34, 0, 180, 0);
        expect(!commands_unit(board, 0, 34) && assign_city_guard(board, defs_on, 0, 35, true).relief < 0,
               "An undelegated neighbor cannot replace a wounded holder");
        place_unit(s, 0, 36, 0, 160, 1);
        const auto guard = assign_city_guard(board, defs_on, 0, 35, true);
        expect(guard.relief >= 0 && commands_unit(board, 0, guard.relief), "Eligible relief must remain available");
    }

    // 1. Direct shared-predicate contract: city classification, fog-filtered ownership, unknown, ally, neutral, non-city.
    {
        auto s = make_multi_theater_state(true);
        // Add ally country 2 (group 1) and neutral country 3 (group 4).
        CombatCountrySnapshot ally{1, true, 0.0f};
        ally.army_country_name = "others";
        s.position.countries.emplace(2, std::move(ally));
        CombatCountrySnapshot neutral{4, true, 0.0f};
        neutral.army_country_name = "others";
        s.position.countries.emplace(3, std::move(neutral));

        const int own_city = 2 + 1 * 24;
        const int ally_city = 4 + 1 * 24;
        const int hostile_city = 10 + 1 * 24;
        const int neutral_city = 12 + 1 * 24;
        const int farm_tile = 6 + 1 * 24;
        const int open_land = 7 + 1 * 24;
        const int dark_sea_ship = 22 + 3 * 24;
        const int dark_unowned_city = 22 + 1 * 24;

        place_city(s, 0, own_city, 3, 0, 1);
        place_city(s, 2, ally_city, 2, -1, 0);
        place_city(s, 1, hostile_city, 3, -1, 0);
        place_city(s, 3, neutral_city, 2, -1, 0);

        // Farm (`type == 4`) owned by enemy 1 -> non-city!
        s.position.tiles.at(farm_tile).construction = ConstructionSnapshot{4, 1, -1, false, 0};
        s.position.tiles.at(farm_tile).country = 1;
        // Open land owned by enemy 1 -> non-city!
        s.position.tiles.at(open_land).country = 1;
        // Unobserved open-sea tile with hidden enemy ship marker -> non-city & never reads hidden sea country!
        s.position.tiles.at(dark_sea_ship).terrain_id = 1;
        s.position.tiles.at(dark_sea_ship).country = 1;
        {
            CombatUnitSnapshot u{0, 150, 150, 0, 0, 0, std::nullopt};
            u.movement = 6;
            u.identity = 9001;
            u.command_sector = 2;
            s.position.tiles.at(dark_sea_ship).unit = u;
        }
        // Unobserved unowned city (`!country`) with hidden enemy unit + guest_country in dark fog -> unknown!
        s.position.tiles.at(dark_unowned_city).construction = ConstructionSnapshot{0, 2, -1, false, 0};
        s.position.tiles.at(dark_unowned_city).country.reset();
        s.position.tiles.at(dark_unowned_city).guest_country = 1;
        {
            CombatUnitSnapshot u{0, 160, 160, 0, 0, 0, std::nullopt};
            u.movement = 6;
            u.identity = 9002;
            u.command_sector = 2;
            s.position.tiles.at(dark_unowned_city).unit = u;
        }

        const auto vis = compute_theater_visibility(s.position, defs_on, 0);
        expect(vis.at(dark_sea_ship) == 0 && vis.at(dark_unowned_city) == 0,
               "Dark-fog sea and unowned city must be outside visibility");

        expect(classify_observed_city_ownership(s.position, 0, vis, -1) == ObservedCityOwnership::non_city &&
                   classify_observed_city_ownership(s.position, 0, vis, open_land) == ObservedCityOwnership::non_city &&
                   classify_observed_city_ownership(s.position, 0, vis, farm_tile) == ObservedCityOwnership::non_city &&
                   classify_observed_city_ownership(s.position, 0, vis, dark_sea_ship) == ObservedCityOwnership::non_city,
               "Out-of-range, open land, farm (type 4), and open sea must classify as non_city");
        expect(classify_observed_city_ownership(s.position, 0, vis, dark_unowned_city) == ObservedCityOwnership::unknown,
               "Unowned dark-fog city with hidden guest_country must remain strictly unknown");
        expect(classify_observed_city_ownership(s.position, 0, vis, own_city) == ObservedCityOwnership::friendly &&
                   classify_observed_city_ownership(s.position, 0, vis, ally_city) == ObservedCityOwnership::friendly,
               "Own and allied cities must classify as confirmed friendly");
        expect(classify_observed_city_ownership(s.position, 0, vis, hostile_city) == ObservedCityOwnership::foreign &&
                   classify_observed_city_ownership(s.position, 0, vis, neutral_city) == ObservedCityOwnership::foreign,
               "Hostile and non-allied neutral cities must classify as confirmed foreign");

        expect(validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, hostile_city) ==
                   StaleObjectiveOwnershipStatus::stale_foreign_defend_city &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, neutral_city) ==
                       StaleObjectiveOwnershipStatus::stale_foreign_defend_city,
               "Confirmed foreign city must invalidate stale defend-city");
        expect(validate_directive_objective_ownership(s.position, 0, vis, FrontMission::advance, own_city) ==
                   StaleObjectiveOwnershipStatus::completed_friendly_advance_city &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::advance, ally_city) ==
                       StaleObjectiveOwnershipStatus::completed_friendly_advance_city,
               "Confirmed friendly (own or allied) city must mark advance-city complete");
        expect(validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, own_city) ==
                   StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, ally_city) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::advance, hostile_city) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, farm_tile) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::advance, open_land) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::defend, dark_unowned_city) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::advance, dark_unowned_city) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::regroup, hostile_city) ==
                       StaleObjectiveOwnershipStatus::valid &&
                   validate_directive_objective_ownership(s.position, 0, vis, FrontMission::restore_supply, own_city) ==
                       StaleObjectiveOwnershipStatus::valid,
               "Legitimate hold, coalition defend, counterattack, non-city, unknown-fog, regroup, and restore_supply must stay valid");
    }

    {
        auto s = make_multi_theater_state(true);
        s.position.countries.emplace(2, CombatCountrySnapshot{1, true, 0.0f});
        const int site = 3 + 24;
        place_city(s, 2, site, 2, -1, 0);
        std::vector<std::uint8_t> seen(s.position.tiles.size(), 0);
        auto& target = s.position.tiles.at(site);
        const auto classify = [&] { return classify_observed_city_ownership(s.position, 0, seen, site); };
        expect(classify() == ObservedCityOwnership::friendly, "Unoccupied allied city did not use public ownership");
        target.unit = CombatUnitSnapshot{0, 100, 100, 0, 0, 0, std::nullopt};
        target.guest_country = 1;
        expect(classify() == ObservedCityOwnership::friendly, "Hidden garrison overrode public ownership");
        seen[site] = 1;
        expect(classify() == ObservedCityOwnership::foreign &&
                   validate_directive_objective_ownership(s.position, 0, seen, FrontMission::advance, site) ==
                       StaleObjectiveOwnershipStatus::valid,
               "Visible hostile occupant incorrectly excluded a counterattack");
        target.construction->type = 255;
        expect(classify() == ObservedCityOwnership::non_city, "Empty construction marker treated as city");
    }

    // 2. Stale foreign defend-city in COA 5, feasibility, and switch-hysteresis lift (Austria R14/R16 pattern).
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 16;
        // Sector 0: live own city hold (must stay preserved in COA 5!).
        const int sec0_own = 2 + 1 * 24;
        place_city(s, 0, sec0_own, 3, 0, 1);
        place_unit(s, 0, sec0_own, 0, 180, 0);
        // Sector 1: lost city 11+24 now owned by enemy 1 (visible), while own city 9+24 & field reserve remain in Sector 1.
        const int sec1_own = 9 + 1 * 24;
        const int sec1_lost = 11 + 1 * 24;
        place_city(s, 0, sec1_own, 2, -1, 0);
        place_city(s, 1, sec1_lost, 3, -1, 1);
        const auto res1 = place_unit(s, 0, 10 + 1 * 24, 1, 200, 1);
        place_unit(s, 1, sec1_lost, 0, 150, 1);

        auto& dirs = s.position.countries.at(0).theater_directives;
        dirs[0] = TheaterDirective{0, FrontMission::defend, sec0_own, 60, {20, 5, 0}, 15, 15, {}};
        dirs[1] = TheaterDirective{1, FrontMission::defend, sec1_lost, 95, {40, 10, 0}, 15, 15, {res1}};

        JointSearchConfig cfg;
        cfg.max_node_budget = 96;
        const auto tr_off = evaluate_theater_joint_tree(s.position, defs_off, s.battle, 0, cfg);
        const auto tr_on = evaluate_theater_joint_tree(s.position, defs_on, s.battle, 0, cfg);
        expect(tr_off.nodes_evaluated <= cfg.max_node_budget && tr_on.nodes_evaluated <= cfg.max_node_budget,
               "Ownership validation exceeded the configured search budget");

        const auto has_stale_defend = [&](const JointCandidate& c) {
            for (const auto& d : c.directives) {
                if (d.sector == 1 && d.mission == FrontMission::defend && d.target == sec1_lost) return true;
            }
            return false;
        };
        const auto find_coa5 = [](const JointDecisionTrace& tr) -> const JointCandidate* {
            for (const auto& c : tr.candidates) {
                if (c.label == "maintain_prior_commitments") return &c;
            }
            return nullptr;
        };
        const auto* c5_off = find_coa5(tr_off);
        const auto* c5_on = find_coa5(tr_on);
        expect(c5_off != nullptr && c5_off->feasible && has_stale_defend(*c5_off),
               "Default OFF must preserve legacy COA 5 behavior on stale defend-city");
        expect(c5_on != nullptr && c5_on->feasible && !has_stale_defend(*c5_on),
               "Guard ON must refresh stale foreign defend-city in COA 5");
        bool sec0_preserved = false;
        for (const auto& d : c5_on->directives) {
            if (d.sector == 0 && d.mission == FrontMission::defend && d.target == sec0_own) sec0_preserved = true;
        }
        expect(sec0_preserved, "Guard ON must preserve non-stale prior hold in unaffected Sector 0");
        for (const auto& c : tr_on.candidates) {
            expect(!c.feasible || !has_stale_defend(c),
                   "No feasible candidate under guard ON may retain stale foreign defend-city");
        }

        // If all joint plans fail, the former owner must not inherit a foreign hold.
        const auto rejected = evaluate_theater_joint_candidates(s.position, defs_on, s.battle, 0, {*c5_off}, 1);
        expect(!rejected.chosen() && rejected.fell_back_to_local, "Invalid pool never reached local fallback");
        auto fallback = s.position;
        commit_theater_joint_candidate(fallback, defs_on, s.battle, 0, rejected, nullptr);
        const auto& after = fallback.countries.at(0);
        expect(!after.theater_directives.contains(1) && after.theater_directives.contains(0) &&
                   !(after.front.mission == FrontMission::defend && after.front.target == sec1_lost),
               "Fallback kept a lost city hold or discarded an unaffected home defense");

        // Explicitly pass the legacy stale candidate to verify shared feasibility rejection reason AND hysteresis lift.
        std::vector<JointCandidate> explicit_pool{*c5_off, tr_on.candidates.front()};
        const auto eval_on = evaluate_theater_joint_candidates(s.position, defs_on, s.battle, 0, explicit_pool, 2);
        expect(!eval_on.candidates.at(0).feasible &&
                   eval_on.candidates.at(0).infeasibility_reason == "stale_foreign_defend_target",
               "Explicit stale foreign defend candidate must be rejected with stale_foreign_defend_target");
        // Verify switch penalty on Sector 1 is lifted (compare a candidate that keeps Sector 0 unchanged and refreshes Sector 1).
        JointCandidate only_s1_refresh = *c5_off;
        for (auto& d : only_s1_refresh.directives) {
            if (d.sector == 1) {
                d.mission = FrontMission::advance;
                d.target = sec1_lost;
            }
        }
        const auto hyst_off = evaluate_theater_joint_candidates(s.position, defs_off, s.battle, 0, {only_s1_refresh}, 1);
        const auto hyst_on = evaluate_theater_joint_candidates(s.position, defs_on, s.battle, 0, {only_s1_refresh}, 1);
        expect(hyst_off.candidates.at(0).switch_penalty > 0 && hyst_on.candidates.at(0).switch_penalty == 0,
               "Guard ON must lift switch hysteresis when abandoning stale foreign defend-city");
    }

    // 3. Completed friendly advance-city (elapsed == 1 < 2, British R19 pattern): goes through existing reselection
    //    without forcing defend OR forcing attack, and rejects explicit completed advance on both own & allied cities.
    {
        // (3a) Another hostile city exists in Sector 1 -> existing reselection suggests advance@new_foe (NOT forced defend).
        auto s_atk = make_multi_theater_state(true);
        s_atk.battle.round = 19;
        place_city(s_atk, 0, 2 + 1 * 24, 3, 0, 1);
        place_unit(s_atk, 0, 2 + 1 * 24, 0, 180, 0);
        const int captured_city = 10 + 1 * 24;
        const int next_foe_city = 13 + 1 * 24;
        place_city(s_atk, 0, captured_city, 3, -1, 0); // Now owned by country 0!
        const auto cav1 = place_unit(s_atk, 0, captured_city, 1, 220, 1);
        place_city(s_atk, 1, next_foe_city, 2, -1, 0); // Unthreatened next hostile city in Sector 1
        s_atk.position.countries.at(0).theater_directives[0] =
            TheaterDirective{0, FrontMission::defend, 2 + 1 * 24, 40, {}, 18, 18, {}};
        s_atk.position.countries.at(0).theater_directives[1] =
            TheaterDirective{1, FrontMission::advance, captured_city, 80, {}, 18, 18, {cav1}}; // elapsed == 1!

        const auto tr_off = evaluate_theater_joint_tree(s_atk.position, defs_off, s_atk.battle, 0);
        const auto tr_on = evaluate_theater_joint_tree(s_atk.position, defs_on, s_atk.battle, 0);
        const JointCandidate* c5_off = nullptr;
        const JointCandidate* c5_on = nullptr;
        for (const auto& c : tr_off.candidates) if (c.label == "maintain_prior_commitments") c5_off = &c;
        for (const auto& c : tr_on.candidates) if (c.label == "maintain_prior_commitments") c5_on = &c;
        expect(c5_off != nullptr && c5_off->feasible, "Expected feasible COA 5 under OFF");
        bool off_kept_stale_adv = false;
        for (const auto& d : c5_off->directives) {
            if (d.sector == 1 && d.mission == FrontMission::advance && d.target == captured_city) off_kept_stale_adv = true;
        }
        expect(off_kept_stale_adv, "OFF must preserve legacy 2-round delay on completed advance-city (elapsed==1)");
        expect(c5_on != nullptr && c5_on->feasible, "Expected feasible refreshed COA 5 under ON");
        bool on_refreshed_to_next_foe = false;
        for (const auto& d : c5_on->directives) {
            expect(!(d.sector == 1 && d.mission == FrontMission::advance && d.target == captured_city),
                   "ON must refresh completed friendly advance-city immediately at elapsed==1");
            if (d.sector == 1 && d.mission == FrontMission::advance && d.target == next_foe_city) {
                on_refreshed_to_next_foe = true;
            }
        }
        expect(on_refreshed_to_next_foe,
               "Completed advance-city refresh must follow existing reselection (advance to next foe, not forced defend)");

        const auto rej_on = evaluate_theater_joint_candidates(s_atk.position, defs_on, s_atk.battle, 0, {*c5_off}, 1);
        expect(!rej_on.candidates.at(0).feasible &&
                   rej_on.candidates.at(0).infeasibility_reason == "completed_friendly_advance_target",
               "Explicit completed friendly advance candidate must be rejected with completed_friendly_advance_target");

        // Also verify allied city completion triggers identical rejection (move cav1 adjacent so reserve exists).
        auto s_ally = s_atk;
        CombatCountrySnapshot ally{1, true, 0.0f};
        ally.army_country_name = "others";
        s_ally.position.countries.emplace(2, std::move(ally));
        const auto saved_cav = s_ally.position.tiles.at(captured_city).unit;
        s_ally.position.tiles.at(captured_city).unit.reset();
        s_ally.position.tiles.at(captured_city).country = 2;
        s_ally.position.countries.at(2).territory_order.push_back(captured_city);
        s_ally.position.tiles.at(captured_city - 1).country = 0;
        s_ally.position.tiles.at(captured_city - 1).unit = saved_cav;
        s_ally.position.countries.at(0).territory_order.push_back(captured_city - 1);
        const auto rej_ally = evaluate_theater_joint_candidates(s_ally.position, defs_on, s_ally.battle, 0, {*c5_off}, 1);
        expect(!rej_ally.candidates.at(0).feasible &&
                   rej_ally.candidates.at(0).infeasibility_reason == "completed_friendly_advance_target",
               "Advance-city onto an allied city must also be marked completed_friendly_advance_target");

        // (3b) Peaceful Sector 1 (no hostile targets left) -> existing reselection suggests defend@captured_city (NOT forced attack).
        auto s_peace = make_multi_theater_state(true);
        s_peace.battle.round = 19;
        place_city(s_peace, 0, 2 + 1 * 24, 3, 0, 1);
        place_unit(s_peace, 0, 2 + 1 * 24, 0, 180, 0);
        place_city(s_peace, 0, captured_city, 3, -1, 0);
        const auto cav_p = place_unit(s_peace, 0, captured_city, 1, 200, 1);
        s_peace.position.countries.at(0).theater_directives[0] =
            TheaterDirective{0, FrontMission::defend, 2 + 1 * 24, 40, {}, 18, 18, {}};
        s_peace.position.countries.at(0).theater_directives[1] =
            TheaterDirective{1, FrontMission::advance, captured_city, 80, {}, 18, 18, {cav_p}};
        const auto tr_peace = evaluate_theater_joint_tree(s_peace.position, defs_on, s_peace.battle, 0);
        const JointCandidate* c5_p = nullptr;
        for (const auto& c : tr_peace.candidates) if (c.label == "maintain_prior_commitments") c5_p = &c;
        expect(c5_p != nullptr && c5_p->feasible, "Peaceful completed advance-city must yield feasible COA 5");
        bool refreshed_defend = false;
        for (const auto& d : c5_p->directives) {
            if (d.sector == 1 && d.mission == FrontMission::defend && d.target == captured_city) refreshed_defend = true;
        }
        expect(refreshed_defend,
               "Peaceful completed advance-city must follow existing reselection to defend without forcing attack");
    }

    // 4. Preservation controls (counterattack, non-city farm/field, unknown unowned city) + Seat isolation + Dark-fog purity.
    {
        auto s = make_multi_theater_state(true);
        s.battle.round = 14;
        place_city(s, 0, 2 + 1 * 24, 3, 0, 1);
        place_unit(s, 0, 3 + 1 * 24, 0, 200, 0);
        const int hostile_city = 10 + 1 * 24;
        place_city(s, 1, hostile_city, 3, -1, 0); // Legitimate counterattack target in Sector 1
        place_unit(s, 0, 9 + 1 * 24, 1, 200, 1);
        const int farm_tile = 4 + 1 * 24;
        s.position.tiles.at(farm_tile).construction = ConstructionSnapshot{4, 1, -1, false, 0};
        s.position.tiles.at(farm_tile).country = 1; // Enemy farm (non-city!)

        // Prior directives: Sector 0 defend@enemy_farm (non-city -> preserved), Sector 1 advance@hostile_city (counterattack -> preserved).
        s.position.countries.at(0).theater_directives[0] =
            TheaterDirective{0, FrontMission::defend, farm_tile, 50, {}, 13, 13, {}};
        s.position.countries.at(0).theater_directives[1] =
            TheaterDirective{1, FrontMission::advance, hostile_city, 90, {}, 13, 13, {}};

        const auto tr_off = evaluate_theater_joint_tree(s.position, defs_off, s.battle, 0);
        const auto tr_on = evaluate_theater_joint_tree(s.position, defs_on, s.battle, 0);
        expect(tr_off.candidates == tr_on.candidates && tr_off.chosen_candidate_id == tr_on.chosen_candidate_id,
               "Guard ON must be bit-exact identical to OFF on preserved non-city defend and hostile-city counterattack");

        // Seat isolation: seat 1 with stale defend on country 0's city must be UNAFFECTED when trial.seat == 0.
        s.position.countries.at(1).theater_directives[0] =
            TheaterDirective{0, FrontMission::defend, 2 + 1 * 24, 80, {}, 13, 13, {}};
        const auto s1_off = evaluate_theater_joint_tree(s.position, defs_off, s.battle, 1);
        const auto s1_on = evaluate_theater_joint_tree(s.position, defs_on, s.battle, 1);
        expect(s1_off.candidates == s1_on.candidates && s1_off.chosen_candidate_id == s1_on.chosen_candidate_id,
               "Seat-scoped stale-ownership guard (seat=0) must not alter seat 1");

        // Dark-fog purity: mutate hidden dark-fog unit, guest_country, installation, unseen durability, and open-sea country.
        const int dark_city = 21 + 1 * 24;
        const int dark_sea = 22 + 3 * 24;
        s.position.tiles.at(dark_city).construction = ConstructionSnapshot{0, 2, -1, false, 0};
        s.position.tiles.at(dark_city).country.reset(); // Unowned dark-fog city!
        s.position.tiles.at(dark_sea).terrain_id = 1;
        s.position.tiles.at(dark_sea).country.reset();
        const auto vis = compute_theater_visibility(s.position, defs_on, 0);
        expect(vis.at(dark_city) == 0 && vis.at(dark_sea) == 0, "Dark-fog probe tiles must be unseen");

        s.position.countries.at(0).theater_directives[2] =
            TheaterDirective{2, FrontMission::defend, dark_city, 40, {}, 13, 13, {}};
        auto s_fog = s;
        s_fog.position.tiles.at(dark_city).construction->durability = 10;
        s_fog.position.tiles.at(dark_city).installation = 0;
        s_fog.position.tiles.at(dark_city).installation_durability = 90;
        s_fog.position.tiles.at(dark_city).guest_country = 1;
        {
            CombatUnitSnapshot u{0, 250, 250, 0, 0, 0, std::nullopt};
            u.movement = 6;
            u.identity = 9101;
            u.command_sector = 2;
            s_fog.position.tiles.at(dark_city).unit = u;
        }
        s_fog.position.tiles.at(dark_sea).country = 1;
        {
            CombatUnitSnapshot u{0, 200, 200, 0, 0, 0, std::nullopt};
            u.movement = 6;
            u.identity = 9102;
            u.command_sector = 2;
            s_fog.position.tiles.at(dark_sea).unit = u;
        }

        const auto fog_a = evaluate_theater_joint_tree(s.position, defs_on, s.battle, 0);
        const auto fog_b = evaluate_theater_joint_tree(s_fog.position, defs_on, s_fog.battle, 0);
        expect(fog_a.summaries == fog_b.summaries && fog_a.candidates == fog_b.candidates &&
                   fog_a.chosen_candidate_id == fog_b.chosen_candidate_id,
               "Guard ON must remain 100% invariant to dark-fog hidden units, guest_country, installations, durability, and open-sea country");
    }
}

void test_repair_funding_request(const CombatDefinitions& defs) {
    auto s = make_multi_theater_state();
    auto& board = s.position;
    board.dynamic_battlefield = true;
    const int city = 11 + 24;
    const int payer = site_sector(board, city);
    place_city(s, 0, city, 3);
    place_unit(s, 0, city, 0, 100, 0);
    auto& tile = board.tiles.at(city);
    tile.construction->durability = 2;
    tile.unit->turns_isolated = 1;
    auto& nation = board.countries.at(0);
    const auto cost = repair_construction_cost(*tile.construction);
    nation.sector_budgets[payer] = {cost.money, cost.industry - 1, 0};
    const auto quotes = theater_joint_detail::isolated_hub_costs(board, 0);
    expect(quotes.size() == 1 && quotes.contains(payer) && payer != tile.unit->command_sector,
           "Funding requested from the garrison sector instead of the site");
    JointCandidate proposal;
    proposal.directives.push_back(TheaterDirective{payer, FrontMission::defend, city, 55,
                                                   {cost.money, cost.industry - 1, 0}});
    proposal.directives.push_back(TheaterDirective{0, FrontMission::regroup, 0, 70, {10, 20, 0}});
    const auto old = proposal;
    const auto snapshot = nation.sector_budgets;
    theater_joint_detail::request_hub_funding(nation, quotes, proposal);
    const auto raised = proposal;
    theater_joint_detail::request_hub_funding(nation, quotes, proposal);
    expect(proposal == raised && proposal.directives[0].budget_floor.industry == cost.industry &&
               proposal.directives[1] == old.directives[1] && nation.sector_budgets == snapshot &&
               !can_repair_construction(board, 0, city),
           "Request repeated a claim, used another sector's floor, or paid before allocation");
    auto poor = nation;
    poor.resources.industry = cost.industry - 1 + 20;
    auto limited = old;
    theater_joint_detail::request_hub_funding(poor, quotes, limited);
    expect(limited == old, "Floor sum exceeded national holdings");
    poor = nation;
    poor.sector_budgets[0].industry = poor.resources.industry - (cost.industry - 1);
    theater_joint_detail::request_hub_funding(poor, quotes, limited);
    expect(limited == old, "Reserved industry was double counted");

    // A copied root can already include the first request. Avoid promising the
    // same unallocated industrial unit a second time when refining its sibling.
    auto two = old;
    auto scarce = nation;
    two.directives[1].budget_floor = old.directives[0].budget_floor;
    scarce.sector_budgets[0] = scarce.sector_budgets.at(payer);
    scarce.resources.industry = cost.industry * 2;
    scarce.sector_budgets[2].industry = 1;
    auto both = quotes;
    both[0] = cost;
    theater_joint_detail::request_hub_funding(scarce, both, two);
    const auto copy = two;
    theater_joint_detail::request_hub_funding(scarce, both, two);
    expect(two == copy && two.directives[0].budget_floor.industry + two.directives[1].budget_floor.industry ==
               2 * cost.industry - 1, "A variation pledged the same free industrial unit twice");

    auto on = defs;
    on.ai_ablation.operator_trial.seat = 0;
    on.ai_ablation.operator_trial.repair_funding = true;
    expect(!defs.ai_ablation.operator_trial.request_repair_funds(0) &&
               !on.ai_ablation.operator_trial.request_repair_funds(1), "Repair request escaped its seat");
    const auto tr = evaluate_theater_joint_tree(board, on, s.battle, 0);
    const auto off = evaluate_theater_joint_tree(board, defs, s.battle, 0);
    expect(tr.chosen() && off.candidates == tr.candidates && off.chosen_candidate_id == tr.chosen_candidate_id &&
               off.nodes_evaluated == tr.nodes_evaluated && nation.sector_budgets == snapshot,
           "Future repair affected the current search or local ledger");
    // Give both arms the same standing orders. Exercise the actual AI country boundary.
    auto control_state = s;
    for (const auto& d : old.directives)
        control_state.position.countries.at(0).theater_directives.emplace(d.sector, d);
    control_state.battle.round = 2;
    auto trial = control_state;
    auto& control = control_state.position;
    auto& funded = trial.position;
    const auto orders = funded.countries.at(0).theater_directives;
    const auto requests = plan_theater_repair_floors(funded, on, trial.battle, 0);
    expect(requests.size() == 1 && requests.at(payer).industry == cost.industry &&
               plan_theater_repair_floors(control, defs, trial.battle, 0).empty() &&
               funded.countries.at(0).theater_directives == orders && !can_repair_construction(funded, 0, city),
           "A one-time request was missing, leaked to control or paid before allocation");
    for (int type : {0, 3}) {
        auto prior = trial;
        auto& site = prior.position.tiles[city];
        site.construction->type = type;
        if (type == 3) site.terrain_id = 1;
        auto fresh = prior;
        site.construction->used = true;
        expect(plan_theater_repair_floors(prior.position, on, prior.battle, 0) == requests &&
                   site.construction->used && !can_repair_construction(prior.position, 0, city),
               "A previous owner's use affected a new request or was cleared before allocation");
        for (auto* state : {&prior, &fresh})
            (void)begin_battle_turn(state->position, on, state->battle, state->turn, state->battle_random);
        expect(prior == fresh && prior.position.countries.at(0).theater_directives == orders &&
                   can_repair_construction(prior.position, 0, city),
               "Next-period allocation depended on previous-period use");
        auto& payer_state = prior.position.countries.at(0);
        payer_state.sector_budgets[payer] = {cost.money * 2, cost.industry * 2, 0};
        expect(execute_repair_construction(prior.position, 0, city), "New repair refused after allocation");
        const auto paid_once = prior.position;
        expect(!execute_repair_construction(prior.position, 0, city) && paid_once == prior.position,
               "Ignoring stale usage in quotes allowed double execution");
    }
    {
        auto both_sites = trial;
        auto& pos = both_sites.position;
        auto& gov = pos.countries.at(0);
        const int nearby = city + 1;
        place_city(both_sites, 0, nearby, 2);
        place_unit(both_sites, 0, nearby, 0, 100, 1);
        auto& cheaper = pos.tiles[nearby];
        cheaper.construction->durability = 5;
        cheaper.unit->turns_isolated = 2;
        cheaper.construction->used = true;
        gov.sector_budgets[payer] = {};
        const auto next = repair_construction_cost(*cheaper.construction);
        const auto competing = theater_joint_detail::isolated_hub_costs(pos, 0);
        expect(site_sector(pos, nearby) == payer && competing.size() == 1 && competing.at(payer) == next,
               "Competing sites did not share one complete funding request");
        gov.resources.money = next.money - 1;
        gov.theater_directives.at(payer).budget_floor = {};
        expect(plan_theater_repair_floors(pos, on, trial.battle, 0).empty(),
               "Funding promised money missing from the treasury");
        gov.resources.money = 400;
        gov.sector_budgets[payer] = {next.money - 1, next.industry, 0};
        const auto cash = plan_theater_repair_floors(pos, on, trial.battle, 0);
        expect(cash.size() == 1 && cash.at(payer).money == next.money && !cash.at(payer).industry,
               "Cash-only gap created a second industry claim");
    }
    auto opening = trial.battle;
    opening.round = 1;
    expect(plan_theater_repair_floors(funded, on, opening, 0).empty(), "Request leaked into opening allocation");
    (void)begin_battle_turn(control, defs, control_state.battle, control_state.turn, control_state.battle_random);
    (void)begin_battle_turn(funded, on, trial.battle, trial.turn, trial.battle_random);
    expect(funded.countries.at(0).theater_directives == orders &&
               control.countries.at(0).theater_directives == orders &&
               trial.battle_random.state() == control_state.battle_random.state() &&
               funded.countries.at(0).resources == control.countries.at(0).resources,
           "Temporary request leaked into commitments, national balance or random stream");
    expect(!can_repair_construction(control, 0, city) && can_repair_construction(funded, 0, city) &&
               sector_funds(control, 0, payer).industry == cost.industry - 1 &&
               sector_funds(funded, 0, payer).industry == cost.industry,
           "A one-unit funding shortfall did not survive through real allocation");
    expect(theater_joint_detail::isolated_hub_costs(funded, 0).empty(), "Already funded repair asked twice");
    const auto before = funded.countries.at(0).resources;
    expect(execute_repair_construction(funded, 0, city), "Funded legal repair was rejected");
    const auto& paid = funded.countries.at(0);
    expect(paid.resources.money == before.money - cost.money &&
               paid.resources.industry == before.industry - cost.industry &&
               paid.sector_budgets.at(payer).industry == 0 && funded.tiles[city].construction->durability == 37,
           "Repair failed to pay the actual quote or restore the hub");
    auto support_defs = defs;
    support_defs.construction_supply[0] = {5, 10, 15};
    settle_theater_support(funded, support_defs, 0);
    expect(funded.tiles[city].unit->turns_isolated == 0 && funded.tiles[city].unit->supply_cost == 0,
           "Repaired site did not supply its isolated formation");
    expect(plan_theater_repair_floors(funded, on, trial.battle, 0).empty(), "Repair renewed after recovery");
    tile.unit->turns_isolated = 0;
    expect(theater_joint_detail::isolated_hub_costs(board, 0).empty(), "Healthy formation requested emergency funding");
    tile.unit->turns_isolated = 1;
    tile.construction->durability = 30;
    expect(theater_joint_detail::isolated_hub_costs(board, 0).empty(), "Operating hub requested emergency funding");
    tile.construction->durability = 2;
    nation.ai_controlled = false;
    expect(theater_joint_detail::isolated_hub_costs(board, 0).empty(), "Player finances were altered");
    nation.ai_controlled = true;

}

} // namespace

int main() {
    try {
        const auto defs = make_defs();
        test_conditional_rotation(defs);
        test_reconnection(defs);
        test_joint_clearance_conditions(defs);
        test_multiple_condition_batches(defs);
        test_tied_national_lead(defs);
        test_public_connectivity_reuse();
        test_transport_capable_land_formations(defs);
        test_reserve_probe_budget(defs);
        test_multi_reserve_cross_theater_allocation(defs);
        test_single_reserve_contention_scenario(defs);
        test_player_sovereignty_and_reactive_replan(defs);
        test_node_budget_exhaustion_fallback(defs);
        test_save_roundtrip_and_invariants(defs);
        test_forward_rollout_flank_risk_and_counteraction(defs);
        test_reconnaissance_fog_of_war_and_uncertainty(defs);
        test_v33_tertiary_initiative_and_coastal_expedition_binding(defs);
        test_v33_sequential_halving_root_budget(defs);
        test_v33_r5_cross_layer_fog_stall_rotation_and_historical_dice(defs);
        test_v33_r7_domain_separated_ply23_and_coa5_reserve_retention(defs);
        test_scsa_equal_strength_geographic_and_depth_distinguishability(defs);
        test_scsa_bounded_disjoint_subfront_splitting(defs);
        test_honest_withdrawal_no_phantom_troops_and_real_rearward_depth(defs);
        test_scsa_zero_fog_leakage(defs);
        test_split_reserves_preserves_primary_target_with_nonempty_reserves(defs);
        test_active_root_portfolio(defs);
        test_active_rejected_slot(defs);
        test_shared_final_budget(defs);
        test_staged_budget_allocator_invariants(defs);
        test_coord_handoff_contract(defs);
        test_coord_oep_relief_comparison(defs);
        test_psec_scsa_tactical_handoff(defs);
        test_psec_defend_hold_handoff(defs);
        test_panicked_reserve_assignments(defs);
        test_blocked_reserve_at_guest_site(defs);
        test_reserve_eligibility_dispatch_consistency(defs);
        test_ally_reachability_anchor_and_objective_contract(defs);
        test_staged_stage1_signature_diversity_trial(defs);
        test_projected_city_telemetry_contract(defs);
        test_stationary_garrison_off_tile_reserve_guard(defs);
        test_stale_objective_ownership_guard(defs);
        test_repair_funding_request(defs);
        std::cout << "Theater joint coordination tree tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
