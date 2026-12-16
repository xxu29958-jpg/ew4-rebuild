#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/territory.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include "rules/trade.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
using namespace ew4::rules;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

CombatDefinitions definitions() {
    CombatDefinitions d;
    d.armies = {{0, ArmyCategory::infantry, 0, 12, 12, 0, 1, 1, 100, 3},
                {10, ArmyCategory::artillery, 0, 12, 12, 2, 1, 2, 100, 3},
                {6, ArmyCategory::cavalry, 0, 12, 12, 1, 1, 1, 100, 3},
                {13, ArmyCategory::artillery, 0, 12, 12, 2, 1, 3, 100, 2}};
    d.terrain_type_by_id[0] = 0;
    d.terrain_movement[0] = 1;
    d.terrain_penalties[0] = {0,0,0};
    d.construction_avoid[0] = {0};
    d.construction_supply[0] = {15};
    return d;
}

CombatSnapshot line(int border) {
    CombatSnapshot p{{9,1}, std::vector<CombatTileSnapshot>(9), {}};
    p.countries.emplace(0, CombatCountrySnapshot{1,true,0});
    p.countries.emplace(1, CombatCountrySnapshot{2,false,0});
    for (auto& [id, country] : p.countries) { (void)id; country.survival_mode = 1; }
    for (int i = 0; i < 9; ++i) {
        const int owner = i < border ? 0 : 1;
        p.tiles[i].active = true;
        p.tiles[i].movement_cost = 1;
        p.tiles[i].country = owner;
        p.countries.at(owner).territory_order.push_back(i);
    }
    return p;
}

void place(CombatSnapshot& p, int tile, std::size_t type, int hp, int move = 0) {
    p.tiles[tile].unit = CombatUnitSnapshot{type,hp,100,0,0,0,{}};
    p.tiles[tile].unit->movement = move;
    p.tiles[tile].unit->identity = allocate_unit_identity(p);
}

AiPlan decide(const CombatSnapshot& p, const CombatDefinitions& d, const FrontOrder* order = nullptr) {
    const auto request = first_ai_unit(p, 0);
    require(request.has_value(), "No eligible unit in the engagement fixture");
    const auto before = p;
    auto plan = plan_ai_engagement(p, d, 0, {0,0,9,1}, *request, order);
    require(p == before, "AI forecast mutated the live position");
    require(plan.has_value(), "Expected a tactical decision");
    return *plan;
}

void passage_is_not_a_capture(const CombatDefinitions& d) {
    auto p = line(2);
    p.city_industry = true;
    p.diplomacy[{0, 1}].status = DiplomaticStatus::military_access;
    place(p, 1, 0, 100, 3);
    const auto uid = p.tiles[1].unit->identity;
    const std::vector<std::uint8_t> visible(9, 1);
    const auto offerings = [&](const CombatSnapshot& board, int tile) {
        return query_ai_candidates(board, d, 0, tile, {0, 0, 9, 1}, AiCategory::tactical_move, true, visible);
    };
    const auto legacy = offerings(p, 1);
    require(!legacy.empty() && legacy.front().score > 0, "Missing original non-allied land comparison");
    const CandidateDecision enhanced(0, true);
    const auto offered = offerings(p, 1);
    require(CandidateDecision::built ? offered.empty() : offered == legacy,
            "Transit alone received a territorial gain");
    auto posting = p;
    BattleRulesContext battle{2, 1, 20, 1, {}};
    BattleRandom war(7);
    PlatformRandom platform(13);
    require(execute_movement(posting, d, 0, 1, 2, battle, war, platform).status == MovementStatus::applied &&
            posting.tiles[2].country == 1 && posting.tiles[2].guest_country == 0 &&
            posting.tiles[2].unit->identity == uid, "Posting changed host or guest");
    begin_unit_turn(*posting.tiles[2].unit, d, posting.countries.at(0), 2);
    if (CandidateDecision::built)
        require(offerings(posting, 2).empty(), "A guest repeatedly claimed the host's land");

    auto hostile = p;
    hostile.diplomacy.at({0, 1}).status = DiplomaticStatus::war;
    const auto advance = offerings(hostile, 1);
    require(!advance.empty() && advance.front().score > 0 &&
            can_claim_territory(hostile, 0, hostile.tiles[advance.front().first]),
            "Real occupation lost its territorial gain");

    // A third country can be attacked from a host hex. Only the attack has value.
    p.countries.emplace(2, CombatCountrySnapshot{3, true, 0});
    p.diplomacy[{0, 2}].status = DiplomaticStatus::war;
    change_territory_owner(p, 5, 2);
    place(p, 5, 0, 80);
    const auto contact = offerings(p, 1);
    const auto it = std::find_if(contact.begin(), contact.end(), [](const AiCandidate& candidate) {
        return candidate.first == 4 && candidate.second == 5;
    });
    require(it != contact.end() && it->score > 0, "Lost a legal attack through a host");
    if (CandidateDecision::built)
        require(it->score == ai_attack_value(p, d, 1, 5), "Transit inflated the move-attack score");
}

void reserve_detour_needs_a_stopping_point(const CombatDefinitions& d) {
    // Only 2 -> 5 -> 8 -> 7 -> 3 -> 0 is open. The first step increases
    // distance from two to three. Both 0 and 3 can be crossed, not occupied.
    auto p = line(9);
    p.grid = {3, 3};
    p.city_industry = true;
    for (int blocked : {1, 4, 6}) p.tiles[blocked].active = false;
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    place(p, 0, 0, 100);
    place(p, 2, 0, 100, 1);
    place(p, 3, 0, 100);
    FrontOrder order{FrontMission::defend, 0};
    order.reserve_city = 0;
    order.reserve_unit = p.tiles[2].unit->identity;
    std::vector<std::uint8_t> visible(9, 1);
    const auto plan = [&](const CombatSnapshot& board, int source) {
        const auto before = board;
        auto choice = plan_ai_engagement(board, d, 0, {0, 0, 3, 3},
            {source, {AiCategory::tactical_move, AiCategory::wait}}, &order, visible);
        require(board == before, "Reserve forecast changed the board");
        return choice;
    };
    const auto legacy = plan(p, 2);
    require(legacy && legacy->intermediate == 5, "Missing original reserve detour");
    const CandidateDecision enhanced(0, true);
    const auto blocked = plan(p, 2);
    require(CandidateDecision::built ? (!blocked || blocked->intermediate == 2) : blocked == legacy,
            "A pass-through corridor without a closer stop earned a relief bonus");

    auto open = p;
    open.tiles[3].unit.reset();
    const auto detour = plan(open, 2);
    require(detour && detour->intermediate == 5, "A genuine relief detour was suppressed");

    // Marching across two friendly units is possible in a three-turn
    // corridor but impossible after refreshing just two movement points.
    auto short_legs = d;
    short_legs.armies[0].movement = 2;
    auto queue = open;
    place(queue, 7, 0, 100);
    place(queue, 8, 0, 100);
    const auto attempt = [&] {
        return plan_ai_engagement(queue, short_legs, 0, {0, 0, 3, 3},
            {2, {AiCategory::tactical_move, AiCategory::wait}}, &order, visible);
    };
    const auto disconnected = attempt();
    require(CandidateDecision::built ? (!disconnected || disconnected->intermediate == 2) : disconnected == legacy,
            "A future stop beyond an impassable single-turn gap earned a relief bonus");
    queue.tiles[8].unit.reset();
    const auto staged = attempt();
    require(staged && staged->intermediate == 5, "Lost a detour with a usable intermediate stop");
    BattleRulesContext battle{2, 1, 20, 1, {}};
    BattleRandom war(7);
    PlatformRandom platform(13);
    require(execute_movement(open, d, 0, 2, 5, battle, war, platform).status == MovementStatus::applied,
            "Reserve could not take the first step");
    begin_unit_turn(*open.tiles[5].unit, d, open.countries.at(0), 2);
    const auto next = plan(open, 5);
    require(next && next->intermediate == 3 &&
            execute_movement(open, d, 0, 5, 3, battle, war, platform).status == MovementStatus::applied &&
            open.tiles[3].unit->identity == order.reserve_unit && open.tiles[0].unit == p.tiles[0].unit,
            "Reserve failed to cover a held city after a valid detour");

    // A hidden unit in a transit country cannot decide an observed first step.
    change_territory_owner(p, 3, 1);
    p.diplomacy[{0, 1}].status = DiplomaticStatus::military_access;
    visible[3] = 0;
    const auto masked = plan(p, 2);
    p.tiles[3].unit.reset();
    require(masked == plan(p, 2) && masked && masked->intermediate == 5,
            "Relief forecast inspected a hidden occupant");
}

void a_rejected_march_preserves_other_plans(CombatDefinitions d) {
    // Both enemies supply a march. The preferred route goes west while the
    // order points east. A second front already offers a legal eastern step.
    auto p = line(8);
    p.city_industry = true;
    p.countries.emplace(2, CombatCountrySnapshot{3, true, 0});
    change_territory_owner(p, 0, 2);
    p.tiles[0].construction = ConstructionSnapshot{0, 3};
    p.tiles[0].objective = 1;
    p.tiles[8].construction = ConstructionSnapshot{0, 1};
    place(p, 4, 0, 100, 2);
    p.tiles[4].unit->behavior = 0;
    const auto mover = p.tiles[4].unit->identity;
    const std::vector<std::uint8_t> visible(9, 1);
    const auto choose = [&](const CombatSnapshot& board, int target, int transport = 0) {
        PlatformRandom random(47);
        const auto before = board;
        auto action = plan_ai_unit(board, d, 0, {0, 0, 9, 1}, {transport, 500, 500, true, target}, random, visible);
        require(action && board == before, "March forecast changed the board or lost the actor");
        return std::pair{*action, random.state()};
    };
    const auto original = choose(p, 8);
    require(original.first.intermediate == 2 && march_leaves_directive(p, 0, 4, 2, 8, false),
            "Missing the original blocked march");
    const CandidateDecision enhanced(0, true);
    const auto selected = choose(p, 8);
    require(selected.second == original.second && choose(p, -1) == original && choose(p, 0) == original,
            "A directive rerolled scores or changed an unconstrained winner");
    require(CandidateDecision::built ? selected.first.intermediate == 6 : selected == original,
            "A rejected first choice crowded out the other front's march");
    auto moved = p;
    BattleRulesContext battle{2, 1, 20, 1, {}};
    BattleRandom war(7);
    PlatformRandom platform(13);
    const int to = selected.first.intermediate;
    require(execute_movement(moved, d, 0, 4, to, battle, war, platform).status == MovementStatus::applied &&
            moved.tiles[to].unit->identity == mover, "Selected march was not executable");

    auto hold = p;
    hold.tiles[4].objective = 1;
    require(choose(hold, 8).first.intermediate == 4, "A scored wait lost its place");
    auto alone = p;
    change_territory_owner(alone, 8, 0);
    alone.tiles[8].construction.reset();
    alone.tiles[4].unit->behavior = 1;
    require(choose(alone, 8).first.intermediate == (CandidateDecision::built ? 4 : 2),
            "An empty portfolio invented a march");

    auto coast = p;
    coast.tiles[1].terrain_id = 1;
    d.cards[46] = {CardKind::special, -1, 0, 500, 500, 0};
    coast.tiles[4].unit->command_sector = 1;
    auto& nation = coast.countries.at(0);
    nation.resources = {1000, 1000, 1};
    nation.sector_budgets[1] = {500, 500, 0};
    nation.sector_budgets[2] = {500, 500, 0};
    const auto crossing = choose(coast, 8, 1);
    require(crossing.first.kind == AiPlanKind::move_card && crossing.first.card == 46 &&
            crossing.first.intermediate == 2, "National transport lost its routing exception");
    // National capacity is positive for both formations, but sector 2
    // cannot fund the transport of sector 1's unit.
    auto shortfall = coast;
    auto& payer = shortfall.countries.at(0);
    payer.sector_budgets[1].money = 499;
    const auto ordinary = choose(shortfall, 8, 1);
    require(ordinary == (CandidateDecision::built ? selected : crossing),
            "Unfunded transport displaced the other front's legal march");
    const auto unordered = choose(shortfall, -1, 1);
    require(unordered == (CandidateDecision::built ? original : crossing),
            "Unaffordable transport suppressed an ordinary approach to the coast");
    payer.sector_budgets[1] = {500, 499, 0};
    require(choose(shortfall, 8, 1) == ordinary, "Transport borrowed industry from another sector");
    payer.sector_budgets[1] = {500, 500, 0};
    payer.card_cooldowns[46] = 1;
    require(choose(shortfall, 8, 1) == ordinary, "Transport ignored its current cooldown");
    {
        const CandidateDecision other_seat(1, true);
        require(choose(shortfall, 8, 1) == crossing, "Another seat changed the historical march");
    }
    // The caller's undiscounted price must not veto a funded general.
    payer.card_cooldowns[46] = 0;
    payer.sector_budgets[1].money = 250;
    d.commanders[100] = {{26, -1, -1, -1}};
    shortfall.tiles[4].unit->commander = CommanderSnapshot{100, {}, 1, {-1, -1}};
    require(choose(shortfall, 8, 1).first.kind == AiPlanKind::move_card,
            "Transport lost a payable commander discount");
    payer.sector_budgets[1].money = 249;
    require(!CandidateDecision::built || choose(shortfall, 8, 1).first.intermediate == 6,
            "A one-coin shortfall still granted a transport exception");

    coast.player_sector = 0;
    coast.delegated_turn = true;
    coast.countries.at(0).ai_controlled = false;
    const auto delegated = choose(coast, 8, 1);
    require(CandidateDecision::built ? delegated.first.intermediate == 6 : delegated == crossing,
            "Delegated transport evaded its sector order or blocked a valid alternative");
    auto capture = p;
    change_territory_owner(capture, 2, 2);
    require(choose(capture, 8).first.intermediate == 2, "The capture exception was lost");
    change_territory_owner(capture, 2, 0);
    change_territory_owner(capture, 1, 2);
    place(capture, 1, 0, 80);
    const auto attack = choose(capture, 8);
    require(attack.first.kind == AiPlanKind::move_attack && attack.first.intermediate == 2 &&
            attack.first.destination == 1, "An attack was treated as a plain march");
}

void order_compatible_landing(CombatDefinitions d) {
    // Toward 0, both 3 and 1 advance a hex. Only 1 keeps the current
    // distance to the ordered position 2. Tile 3 is discovered first.
    auto p = line(9);
    p.grid = {3, 3};
    p.city_industry = true;
    change_territory_owner(p, 0, 1);
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    place(p, 4, 0, 100, 1);
    p.tiles[4].unit->behavior = 0;
    std::vector<std::uint8_t> visible(9, 1);
    const auto march = [&](int target, int transport = 0) {
        PlatformRandom random(47);
        const auto before = p;
        const auto offers = query_ai_strategic_candidates(p, d, 0, 4, {0, 0, 3, 3},
            {transport, 500, 500, true, target}, random, visible);
        require(offers.size() == 1 && p == before, "Expected one scored offer from one hostile power");
        return std::pair{offers.front(), random.state()};
    };
    const auto original = march(2);
    require(original.first.first == 3 && march_leaves_directive(p, 0, 4, 3, 2, false) &&
            !march_leaves_directive(p, 0, 4, 1, 2, false), "Missing the competing routes to 0");
    const CandidateDecision enhanced(0, true);
    const auto ordered = march(2);
    require(ordered.first.first == (CandidateDecision::built ? 1 : 3),
            "The first incompatible endpoint displaced an equally close, compatible one");
    require(ordered.first.score == original.first.score && ordered.second == original.second &&
            march(-1) == original && march(0) == original, "Routing changed the score, draw or free choice");
    visible[1] = 0;
    auto fog = p;
    fog.countries.emplace(2, CombatCountrySnapshot{3, true, 0});
    fog.diplomacy[{0, 2}].status = DiplomaticStatus::military_access;
    change_territory_owner(fog, 1, 2);
    const auto hold = [&](const CombatSnapshot& board) {
        PlatformRandom random(47);
        return plan_ai_unit(board, d, 0, {0, 0, 3, 3}, {0, 500, 500, true, 2}, random, visible);
    };
    const auto concealed = hold(fog);
    place(fog, 1, 0, 80);
    require(hold(fog) == concealed && concealed && concealed->intermediate == (CandidateDecision::built ? 4 : 3),
            "An unseen stop, or its occupant, changed the available march");
    visible[1] = 1;
    const auto occupied = hold(fog);
    require(occupied && occupied->intermediate == (CandidateDecision::built ? 4 : 3), "Occupied landing was used");

    // An alternative by the coast may attach a transport purchase. Reuse the
    // same eligibility decision and attach the card only to the actual stop.
    p.tiles[2].terrain_id = 1;
    d.cards[46] = {CardKind::special, -1, 0, 500, 500, 0};
    p.tiles[4].unit->command_sector = 1;
    p.countries.at(0).resources = {500, 500, 1};
    p.countries.at(0).sector_budgets[1] = {500, 500, 0};
    const auto coast = march(2, 1);
    require(coast.first.first == ordered.first.first &&
            coast.first.second == (CandidateDecision::built ? 1 : -1),
            "Coastal transport was attached to the wrong landing");
    // An affordable but optional card rolls once even if the endpoint changes.
    bool bought = false, declined = false;
    for (unsigned seed : {1u, 3u, 5u, 7u}) {
        const auto offer = [&](bool enabled) {
            const CandidateDecision decision(0, enabled);
            PlatformRandom random(seed);
            const auto route = query_ai_strategic_candidates(p, d, 0, 4, {0, 0, 3, 3},
                {0, 500, 500, true, 2}, random, visible);
            require(route.size() == 1, "Optional transport changed the offer count");
            return std::pair{route.front(), random.state()};
        };
        const auto baseline = offer(false);
        const auto result = offer(true);
        PlatformRandom control(seed);
        const bool funded = control.draw(100) > 50;
        bought |= funded;
        declined |= !funded;
        require(result.second == baseline.second && result.first.score == baseline.first.score &&
                result.first.second == (CandidateDecision::built && funded ? 1 : -1),
                "A second transport draw changed the card, score or planning stream");
    }
    require(bought && declined, "Missing an optional transport branch");
    p.tiles[6].terrain_id = 1;
    const auto expedition = march(2, 1);
    require(expedition.first.first == 3 && expedition.first.second == 3,
            "A national transport route was incorrectly constrained");
    p.countries.at(0).sector_budgets[1].money = 499;
    require(march(2, 1) == (CandidateDecision::built ? ordered : expedition),
            "Invalid coastal exception obscured the compatible stop");
    p.countries.at(0).sector_budgets[1].money = 500;
    p.countries.at(0).ai_controlled = false;
    p.player_sector = 0;
    p.delegated_turn = true;
    const auto sector = march(2, 1);
    require(sector.first.first == ordered.first.first && sector.first.second == sector.first.first,
            "A delegated transport route escaped the direction check");
}

void march_progress_with_an_order(const CombatDefinitions& d) {
    auto p = line(9);
    p.city_industry = true;
    p.grid = {5, 5};
    const auto plain = p.tiles[0];
    p.tiles.assign(25, plain);
    p.countries.at(0).territory_order.clear();
    for (int i = 0; i < 25; ++i) p.countries.at(0).territory_order.push_back(i);
    change_territory_owner(p, 0, 1);
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    place(p, 12, 0, 100, 2);
    p.tiles[12].unit->behavior = 1;
    const std::vector<std::uint8_t> visible(25, 1);
    const auto pick = [&](int target, bool enabled) {
        const CandidateDecision decision(0, enabled);
        PlatformRandom random(47);
        const auto plan = plan_ai_unit(p, d, 0, {0, 0, 5, 5}, {0, 500, 500, true, target}, random, visible);
        require(plan.has_value(), "Missing ordered march");
        return plan->intermediate;
    };
    const int original = pick(7, false);
    const int stop = pick(7, true);
    require(p.grid.distance(original, 0) == 1 && p.grid.distance(original, 7) > 1 &&
            (CandidateDecision::built ? p.grid.distance(stop, 0) == 2 && p.grid.distance(stop, 7) == 1
                                      : stop == original), "A shorter legal advance lost to a blocked long one");

    // Both ways around 6 require a second step to make progress toward 1.
    // Compare 11 and 7 against the order, not the hypothetical ends 5 and 2.
    p.tiles[1].construction = p.tiles[0].construction;
    p.tiles[0].construction.reset();
    change_territory_owner(p, 0, 0);
    change_territory_owner(p, 1, 1);
    p.tiles[6].active = false;
    p.tiles[12].unit->movement = 1;
    require(pick(13, false) == 11 && pick(13, true) == (CandidateDecision::built ? 7 : 11),
            "An incompatible staging step hid an executable second route");
    p.tiles[2].fire = 1;
    require(pick(13, true) == (CandidateDecision::built ? 12 : 11),
            "The only compatible detour no longer has a safe onward landing");
}

void tactical_stops_compete_under_the_same_order(const CombatDefinitions& d) {
    auto p = line(9);
    p.city_industry = true;
    p.grid = {27, 1};
    const auto plain = p.tiles[0];
    p.tiles.resize(27, plain);
    for (int i = 9; i < 27; ++i) p.countries.at(0).territory_order.push_back(i);
    place(p, 3, 0, 100, 2);
    p.tiles[3].unit->behavior = 0;
    p.tiles[2].construction = ConstructionSnapshot{0, 3};
    p.tiles[5].construction = ConstructionSnapshot{0, 1};
    const std::vector<std::uint8_t> visible(27, 1);
    const auto choose = [&](int target) {
        PlatformRandom random(3);
        const auto before = random.state();
        const auto plan = plan_ai_unit(p, d, 0, {0, 0, 27, 1}, {0, 500, 500, true, target}, random, visible);
        require(plan && plan->kind == AiPlanKind::move_or_wait && before == random.state(),
                "A tactical landing consumed a strategic draw");
        return plan->intermediate;
    };
    require(choose(25) == 2, "Missing the original higher-value western stop");
    const CandidateDecision enhanced(0, true);
    require(choose(25) == (CandidateDecision::built ? 5 : 2),
            "A rejected tactical stop hid a lower-scoring compatible destination");
    require(choose(26) == 2 && choose(-1) == 2, "An order beyond the guard radius constrained a free choice");
    p.tiles[5].fire = 1;
    require(choose(25) == (CandidateDecision::built ? 3 : 2), "An unsafe alternative displaced waiting");
    p.tiles[5].fire = 0;
    p.tiles[4].construction = p.tiles[5].construction;
    require(choose(25) == (CandidateDecision::built ? 4 : 2), "Equal admissible stops changed discovery order");
}

void hidden_fire_does_not_cancel_a_march(const CombatDefinitions& d) {
    // A three-point march via 4, 8, 13 and 17, then 22, 21 and 15.
    // Only the last forecast landing is closer to 0 than the original camp.
    auto p = line(0);
    p.grid = {5, 5};
    p.tiles.assign(25, CombatTileSnapshot{});
    p.countries.at(1).territory_order.clear();
    p.city_industry = true;
    for (int tile : {4, 8, 13, 17, 22, 21, 15, 10, 5, 0}) {
        auto& t = p.tiles[tile];
        t.active = true;
        t.movement_cost = 1;
        t.country = (tile == 4 || tile == 8 || tile == 13 || tile == 17) ? 0 : 1;
        p.countries.at(*t.country).territory_order.push_back(tile);
    }
    p.tiles[0].construction = ConstructionSnapshot{0, 1};
    place(p, 4, 0, 100, 3);
    p.tiles[4].unit->behavior = 0;
    auto visible = compute_theater_visibility(p, d, 0);
    require(visible[17] && !visible[15], "Unexpected sight in the onward march fixture");
    const CandidateDecision enhanced(0, true);
    const auto offers = [&] {
        PlatformRandom random(47);
        return query_ai_strategic_candidates(p, d, 0, 4, {0, 0, 5, 5}, {0, 500, 500, true}, random, visible);
    };
    const auto decide_march = [&] {
        PlatformRandom random(47);
        auto plan = plan_ai_unit(p, d, 0, {0, 0, 5, 5}, {0, 500, 500, true}, random, visible);
        return std::pair{plan, random.state()};
    };
    const auto clear = offers();
    const auto baseline = decide_march();
    require(baseline.first && baseline.first->intermediate == 17, "Missing the strategic first step");
    require(clear.size() == 1 && clear.front().first == 17, "Missing a genuine onward route");
    p.tiles[15].fire = 2;
    require(compute_theater_visibility(p, d, 0) == visible, "Fire unexpectedly changed sight");
    const auto masked = offers();
    require(masked == clear, "A fire beyond sight cancelled a strategic first step");
    require(decide_march() == baseline, "Hidden fire changed the plan or planning random stream");
    auto played = p;
    BattleRulesContext battle{2, 1, 20, 1, {}};
    BattleRandom war(7);
    PlatformRandom platform(13);
    require(execute_movement(played, d, 0, 4, baseline.first->intermediate, battle, war, platform).status ==
                MovementStatus::applied && played.tiles[17].unit && played.tiles[15].fire == 2,
            "The visible first step failed or changed a distant fire");
    visible[15] = 1;
    require(offers().empty(), "Visible fire did not block staging");
}

void port_forecast_uses_only_visible_fire(CombatDefinitions d) {
    auto p = line(1);
    p.city_industry = true;
    d.armies[0].category = ArmyCategory::navy;
    d.terrain_type_by_id[1] = 1;
    for (auto& t : p.tiles) t.terrain_id = 1;
    for (int t = 1; t < 8; ++t) change_territory_owner(p, t, std::nullopt);
    place(p, 0, 0, 100, 3);
    p.tiles[8].construction = ConstructionSnapshot{3, 1};
    auto visible = compute_theater_visibility(p, d, 0);
    require(visible[3] && !visible[8], "Unexpected sight in the port fixture");
    const CandidateDecision enhanced(0, true);
    const auto sail = [&] {
        PlatformRandom random(91);
        return query_ai_strategic_candidates(p, d, 0, 0, {0, 0, 9, 1}, {0, 0, 0, true}, random, visible);
    };
    const auto clear = sail();
    require(clear.size() == 1 && clear.front().first == 3, "Missing voyage toward a public port");
    // Synthetic tile flag. Ordinary combat at sea sets unit fire.
    p.tiles[8].fire = 1;
    require(sail() == clear, "The public port disclosed a hidden tile effect");
    visible[8] = 1;
    require(sail().empty(), "The port forecast ignored a visible tile effect");
}

void economic_garrison(CombatDefinitions d) {
    auto p=line(9);
    place(p,3,0,100,2);
    auto& unit=*p.tiles[3].unit;
    d.commanders[19]={{24,-1,-1,-1}};
    unit.commander=CommanderSnapshot{19,{},1,{-1,-1}};
    d.construction_income[0]={{0,0,15}};
    p.tiles[4].construction=ConstructionSnapshot{0,1};
    const auto plan=decide(p,d);
    require(plan.source==3 && plan.intermediate==4 && plan.kind==AiPlanKind::move_or_wait,
            "Economic commander overlooked staffed income");
    auto marching=p;
    marching.tiles[7].construction=marching.tiles[4].construction;
    marching.tiles[4].construction.reset();
    const auto first_leg=decide(marching,d);
    require(first_leg.kind==AiPlanKind::move_or_wait && first_leg.intermediate==5,
            "Missed first leg of two-turn march to productive garrison");
    p.tiles[4].unit=unit;
    p.tiles[3].unit.reset();
    require(decide(p,d).intermediate==4,"Vacated productive garrison");
}
void artillery_and_garrison(const CombatDefinitions& d) {
    auto p = line(4);
    place(p,3,1,100,2);
    place(p,4,0,100);
    auto plan = decide(p,d);
    require(plan.kind == AiPlanKind::move_attack && plan.intermediate == 2 && plan.destination == 4,
            "Artillery did not step out of the infantry counterattack range");
    BattleRulesContext battle{1,2,20,1,{}};
    BattleRandom war(7);
    PlatformRandom platform(11);
    HeadquartersState headquarters;
    auto settled = p;
    require(execute_movement(settled,d,0,3,2,battle,war,platform,false,&headquarters).status == MovementStatus::applied,
            "Artillery firing position was unreachable");
    const auto shot = execute_attack(settled,d,{0,2,4,false},battle,headquarters,war,platform);
    require(shot.status == AttackStatus::applied && shot.main_damage.damage_to_attacker == 0 &&
            shot.main_damage.damage_to_defender > 0, "Safe firing plan did not produce a safe shot");
    p.tiles[3].objective = 1;
    plan = decide(p,d);
    require(plan.kind == AiPlanKind::attack && plan.intermediate == 4, "Garrison abandoned the threatened objective");
    p.tiles[3].objective = 0;
    p.tiles[3].unit->behavior = 3;
    p.tiles[3].unit->pending_behavior = 1;
    p.tiles[3].unit->behavior_round = 8;
    plan = decide(p,d);
    require(plan.kind == AiPlanKind::attack && plan.source == 3, "Guard marched before the scripted round");
}

void last_grain_market(CombatDefinitions d) {
    d.armies[1].consumption=10;
    d.construction_income[0]={{0,0,0}};
    FrontOrder order;
    order.target=4;
    enum class Supply { dependent, other_market, stocked };
    for (auto supply : {Supply::dependent,Supply::other_market,Supply::stocked}) {
        auto p=line(4);
        place(p,3,1,100,2);
        place(p,4,0,100,2);
        p.tiles[3].construction=ConstructionSnapshot{0,1};
        p.tiles[3].construction->facility=1;
        if (supply==Supply::other_market) p.tiles[0].construction=p.tiles[3].construction;
        p.countries.at(0).resources={60,0,supply==Supply::stocked ? 50 : 5};
        BattleRulesContext battle{1,2,20,1,{}};
        BattleRandom war(7);
        PlatformRandom platform(11);
        HeadquartersState headquarters;
        const auto plan=decide(p,d,&order);
        int gun=3;
        if (plan.kind==AiPlanKind::move_attack) {
            gun=plan.intermediate;
            require(execute_movement(p,d,0,3,gun,battle,war,platform,false,&headquarters).status==MovementStatus::applied,
                    "The gun's firing position was unreachable");
        }
        const int target=plan.kind==AiPlanKind::move_attack ? plan.destination : plan.intermediate;
        require((plan.kind==AiPlanKind::attack || plan.kind==AiPlanKind::move_attack) &&
                execute_attack(p,d,{0,gun,target,false},battle,headquarters,war,platform).status==AttackStatus::applied,
                "The market garrison failed to engage the approaching infantry");
        const auto raid=execute_movement(p,d,1,4,3,battle,war,platform,false,&headquarters);
        require((raid.status==MovementStatus::applied)==(supply!=Supply::dependent),
                "The army failed to weigh loss of its grain market against its other supplies");
        if (supply==Supply::stocked) {
            require(!execute_trade(p,0,3,2,2) && p.countries.at(0).resources.food==50,
                    "A well-supplied force must retain its stock after giving up the market");
            continue;
        }
        const int shop=supply==Supply::other_market ? 0 : 3;
        require(execute_trade(p,0,shop,2,2) && p.countries.at(0).resources.food==55 &&
                p.countries.at(0).resources.money==30,"The army could not buy its next ration shipment");
    }
}

void cavalry_and_rockets(const CombatDefinitions& d) {
    auto p = line(4);
    place(p,4,0,15);
    place(p,2,0,100);
    change_territory_owner(p,2,1);
    place(p,3,2,100);
    const auto plan = decide(p,d);
    require(plan.kind == AiPlanKind::attack && plan.intermediate == 4, "Cavalry ignored a finish it could exploit");
    BattleRulesContext battle{1,2,20,1,{}};
    BattleRandom war(7);
    PlatformRandom platform(11);
    HeadquartersState hq;
    const auto shot = execute_attack(p,d,{0,3,4,false},battle,hq,war,platform);
    require(shot.status == AttackStatus::applied && !p.tiles[4].unit && !p.tiles[3].unit->attack_blocked,
            "Cavalry forecast did not result in a retained attack");
    require(decide(p,d).intermediate == 2, "Cavalry did not use the second engagement");

    p = line(5);
    change_territory_owner(p,1,1);
    place(p,3,3,100);
    place(p,0,0,100);
    p.tiles[0].unit->attack_blocked = true;
    place(p,1,0,100);
    place(p,5,0,100);
    place(p,6,0,100);
    const auto rocket = decide(p,d);
    require(rocket.kind == AiPlanKind::attack && rocket.intermediate == 5,
            "Rocket battery missed the enemy pair or chose a friendly splash");
    const auto salvo = execute_attack(p,d,{0,3,5,false},battle,hq,war,platform);
    require(salvo.side_tile == 6 && salvo.side_damage > 0 && p.tiles[0].unit->strength == 100,
            "Rocket impact differed from the planned line of fire");
}

void station_alternatives(CombatDefinitions d) {
    d.construction_maximum_level[0] = 1;
    d.construction_income[0] = {{0,0,0}};
    const auto board = [] {
        auto p = line(5);
        p.city_industry = p.dynamic_battlefield = true;
        p.geographic_sectors.assign(9,0);
        p.diplomacy[{0,1}].status = DiplomaticStatus::war;
        place(p,4,0,15,3);
        place(p,5,0,100,3);
        return p;
    };
    const CandidateDecision active(0,true);
    // All shelters stay legal. Only one can pay a station benefit.
    const auto fallback = [&](int host, bool interrupted) {
        auto p = board();
        p.countries.emplace(2,CombatCountrySnapshot{3,false,0});
        p.diplomacy[{0,2}].status = DiplomaticStatus::allied;
        change_territory_owner(p,2,host < 0 ? std::nullopt : std::optional<int>{host});
        p.tiles[2].construction = ConstructionSnapshot{0,1};
        p.tiles[2].industry_disrupted = interrupted;
        const auto move = decide(p,d);
        require(move.kind == AiPlanKind::move_or_wait, "Expected a retreat comparison");
        // Check actual access on an independent legal branch, regardless of what won.
        BattleRandom war(7);
        PlatformRandom platform(11);
        BattleRulesContext battle{1,2,20,1,{}};
        require(execute_movement(p,d,0,4,2,battle,war,platform,false).status == MovementStatus::applied,
                "Potential shelter not legally reachable");
        require(p.tiles[2].industry_disrupted == (interrupted || host < 0),
                "Visit and transfer have different service status");
        finish_tile_turn(p,d,2,war,0);
        require(p.tiles[2].unit->strength == ((interrupted || host < 0) ? 15 : 30),
                "Shelter did not settle the expected rest");
        return move.intermediate;
    };
    const int working = fallback(0,false);
    const int no_payment = fallback(0,true);
    require(working == 2 && no_payment != working && fallback(2,false) == working,
            "Owner and admitted guest should both be able to rest");
    require(fallback(-1,false) == (CandidateDecision::built ? no_payment : working),
            "A vacant facility cannot pay at the instant of transfer");

    const auto turn = [&](bool pressure, bool spent, bool requested, bool disrupted) {
        auto p = board();
        place(p,3,0,100,3);
        p.tiles[4].unit->attack_blocked = spent;
        p.tiles[4].unit->recovery_requested = requested;
        p.countries.at(0).morale_pressure = pressure ? 2 : 0;
        p.tiles[4].construction = ConstructionSnapshot{0,1};
        p.tiles[2].construction = ConstructionSnapshot{0,1};
        p.tiles[2].industry_disrupted = disrupted;
        const std::vector<std::uint8_t> visibility(9,1);
        const auto relieved = relieve_besieged_city(p,d,0,4,{0,0,9,1},p.tiles[3].unit->identity,visibility);
        require(relieved && relieved->source == 4, "Loss of station payment cannot prevent rotation");
        return relieved->intermediate;
    };
    const int available = turn(false,false,false,false);
    const int unavailable = turn(false,false,false,true);
    require(available == 2 && unavailable != available, "Expected distinct shelter options");
    require(turn(false,true,true,false) == available, "Requested rest still qualifies");
    const int restricted = CandidateDecision::built ? unavailable : available;
    require(turn(true,false,false,false) == restricted && turn(false,true,false,false) == restricted &&
            turn(true,true,true,false) == restricted, "Ineligible shelter recovery changed the relief choice");
}

void supply_and_capture(const CombatDefinitions& d) {
    auto p = line(4);
    place(p,3,0,15,1);
    place(p,4,0,100);
    p.tiles[2].construction = ConstructionSnapshot{0,1};
    auto plan = decide(p,d);
    require(plan.kind == AiPlanKind::move_or_wait && plan.intermediate == 2,
            "Wounded unit did not leave the adjacent enemy for a supplied friendly town");
    BattleRandom war(7);
    PlatformRandom platform(11);
    BattleRulesContext battle{1,2,20,1,{}};
    require(execute_movement(p,d,0,3,2,battle,war,platform,false).status == MovementStatus::applied,
            "Retreat failed in the movement executor");
    plan = decide(p,d);
    require(plan.kind == AiPlanKind::move_or_wait && plan.intermediate == 2, "Wounded unit did not rest");
    auto shortage = p;
    shortage.countries.at(0).morale_pressure = 2;
    require(!plan_ai_engagement(shortage,d,0,{0,0,9,1},first_ai_unit(shortage,0).value()),
            "An unsupplied country was promised recovery");
    finish_tile_turn(p,d,2,war);
    require(p.tiles[2].unit->strength == 30, "Refuge did not provide its real 15 HP of supply");
    p = line(3);
    place(p,2,0,100,2);
    place(p,8,0,100);
    p.tiles[4].objective = 1;
    plan = decide(p,d);
    require(plan.kind == AiPlanKind::move_or_wait && plan.intermediate == 4, "Open enemy objective was ignored");
}

void coordinated_fire(const CombatDefinitions& d) {
    auto p = line(5);
    change_territory_owner(p,2,1);
    change_territory_owner(p,7,0);
    place(p,4,1,100);
    place(p,2,0,90);
    place(p,6,0,90);
    place(p,7,0,100);
    p.tiles[7].unit->attack_blocked = true;
    require(decide(p,d).intermediate == 2, "An exhausted ally was counted for a follow-up");
    p.tiles[7].unit->attack_blocked = false;
    require(decide(p,d).intermediate == 6, "Battery did not soften the enemy its infantry could finish");
    BattleRulesContext battle{1,2,20,1,{}};
    BattleRandom war(7);
    PlatformRandom platform(11);
    HeadquartersState hq;
    require(execute_attack(p,d,{0,4,6,false},battle,hq,war,platform).status == AttackStatus::applied &&
            p.tiles[6].unit, "The first unit's shot should leave a surviving target");
    const auto finish = decide(p,d);
    require(finish.source == 7 && finish.intermediate == 6, "Infantry did not complete the combined attack");
    require(execute_attack(p,d,{0,7,6,false},battle,hq,war,platform).status == AttackStatus::applied &&
            !p.tiles[6].unit, "Combined fire failed to remove the target using two real attacks");

    p = line(4);
    change_territory_owner(p,6,0);
    place(p,3,2,100);
    place(p,4,0,90);
    place(p,6,1,100);
    const auto volley = decide(p,d);
    require(volley.source == 6 && volley.intermediate == 4, "Cavalry went first despite ready supporting artillery");
    require(execute_attack(p,d,{0,6,4,false},battle,hq,war,platform).status == AttackStatus::applied,
            "Supporting battery could not execute the opening shot");
    require(decide(p,d).source == 3, "Cavalry did not resume after the supporting shot");
    require(execute_attack(p,d,{0,3,4,false},battle,hq,war,platform).status == AttackStatus::applied &&
            !p.tiles[4].unit && !p.tiles[3].unit->attack_blocked, "Out-of-order volley lost the cavalry follow-up");

    p = line(4);
    change_territory_owner(p, 6, 0);
    place(p, 3, 2, 100);
    place(p, 4, 0, 90);
    place(p, 6, 1, 100);
    p.countries.at(0).ai_controlled = false;
    p.player_sector = 0;
    p.delegated_turn = false;
    p.tiles[3].unit->command_sector = 0;
    p.tiles[6].unit->command_sector = 1;
    const auto scoped_volley = decide(p, d);
    require(scoped_volley.source == 3 && scoped_volley.intermediate == 4,
            "Coordinated opening shot crossed out of active player_sector");
    require(execute_attack(p, d, {0, scoped_volley.source, scoped_volley.intermediate, false},
                           battle, hq, war, platform).status == AttackStatus::applied,
            "Scoped opening shot was rejected by execute_attack");
}
} // namespace

int main() {
    try {
        const auto d = definitions();
        passage_is_not_a_capture(d);
        reserve_detour_needs_a_stopping_point(d);
        port_forecast_uses_only_visible_fire(d);
        a_rejected_march_preserves_other_plans(d);
        order_compatible_landing(d);
        march_progress_with_an_order(d);
        tactical_stops_compete_under_the_same_order(d);
        hidden_fire_does_not_cancel_a_march(d);
        economic_garrison(d);
        artillery_and_garrison(d);
        last_grain_market(d);
        cavalry_and_rockets(d);
        station_alternatives(d);
        supply_and_capture(d);
        coordinated_fire(d);
        std::cout << "Firing range, objective garrison, scripted guard, cavalry follow-up, coordinated fire, rocket splash, "
                     "withdrawal, real supply, shortage and objective capture passed\n";
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
    return 0;
}
