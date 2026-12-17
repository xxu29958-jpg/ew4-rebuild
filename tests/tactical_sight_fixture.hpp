#pragma once

#include "rules/ai_plan.hpp"
#include "rules/decision_observer.hpp"
#include "rules/theater_belief.hpp"

#include <stdexcept>

namespace sight_regression {
using namespace ew4::rules;

struct Capture final : DecisionObserver {
    std::vector<std::uint8_t> visible;
    std::uint64_t signature{};
    bool acquired{};
    DecisionObserver* previous{decision_observer};

    Capture() { decision_observer = this; }
    ~Capture() override { decision_observer = previous; }
    void opportunity(const CombatSnapshot&, const CombatDefinitions&, int, const PlanObservation& v,
                     const std::optional<AiPlan>&) override {
        visible.assign(v.visible.begin(), v.visible.end());
        signature = v.vis_key;
        acquired = v.info_set_hash.has_value();
    }
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
                         std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void national_review(const JointDecisionTrace&, const CombatSnapshot&) override {}
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_candidate(int, int, bool, bool) override {}
    void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
    void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
};

struct Result {
    std::uint64_t signature;
    int extra{}, missing{}, changed_power{};
    bool belief{}, wrong_belief{}, leaked_contact{};
};

// Two separately valid snapshots can arrive on the same thread in either
// order. An allied country token used to coincide with a tile and radius.
// The foreign country is live even when the observer cannot see its units.
inline Result sample(int width, int height, int partner, int home, bool allied, bool wrap = false) {
    const int target = (1000 + partner) / 16;
    CombatDefinitions defs{};
    defs.armies = {{0, ArmyCategory::infantry, 0, 10, 20, 0, 1, 1, 1000, 4, 0}};
    defs.terrain_type_by_id[0] = 0;
    defs.terrain_movement[0] = 2;
    defs.terrain_penalties[0] = {0, 0, 0};
    for (int card = 37; card <= 46; ++card)
        defs.cards[card] = {CardKind::special, -1, 0, 9999, 9999, 0};
    BattleRulesContext battle{1, 2, 20, 1, {}};
    CombatSnapshot board{{width, height, wrap}, std::vector<CombatTileSnapshot>(width * height), {}};
    board.city_industry = true;
    for (auto& tile : board.tiles) {
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
    }
    const int rival = partner + 1;
    board.countries[0].relationship_group = 1;
    board.countries[partner].relationship_group = allied ? 1 : 2;
    board.countries[rival].relationship_group = 2;
    const auto set = [&](int pos, int owner, bool occupied) {
        auto& cell = board.tiles[pos];
        cell.country = owner;
        board.countries.at(owner).territory_order.push_back(pos);
        if (occupied) {
            auto& unit = cell.unit.emplace();
            unit.strength = unit.maximum_strength = 100;
            unit.identity = board.next_unit_identity++;
        }
    };
    set(home, 0, true);
    set(target, allied ? rival : 0, partner % 16 == 12);
    set(149, allied ? partner : 0, true);
    if (!allied) set(126, partner, true);
    set(245, rival, true);
    board.diplomacy[{0, partner}].status = allied ? DiplomaticStatus::allied : DiplomaticStatus::neutral;
    validate_territory_order(board);
    PlatformRandom random(91);
    const auto start = random.state();
    const auto expected = compute_theater_visibility(board, defs, 0);
    Capture capture;
    (void)plan_ai_action(board, defs, battle, 0, {0, 0, width, height}, random, AiPolicy::enhanced);
    if (capture.visible.size() != expected.size() || random.state() != start)
        throw std::runtime_error("planning lost its view or advanced the settlement random stream");

    Result result{capture.signature};
    for (std::size_t k = 0; k < expected.size(); ++k) {
        if (capture.visible[k] && !expected[k]) ++result.extra;
        if (!capture.visible[k] && expected[k]) ++result.missing;
        if (capture.visible[k] != expected[k]) ++result.changed_power;
    }
    if (capture.acquired && board.tiles.size() > 4096) {
        const auto* live = last_ai_plan_cached_belief();
        if (!live) throw std::runtime_error("missing tactical estimate");
        result.belief = true;
        result.wrong_belief = live->info_set_hash != build_theater_belief_state(board, defs, battle, 0, expected).info_set_hash;
        const auto& unit = board.tiles[target].unit;
        result.leaked_contact = allied && unit && !expected[target] && live->updated_contacts.contains(unit->identity);
    }
    return result;
}

inline void verify() {
    for (bool large : {false, true}) {
        for (int partner : {8, 12, 24, 28}) {
            for (bool first : {false, true}) {
                for (bool allied : {first, !first, first}) {
                    const auto v = sample(large ? 65 : 25, large ? 66 : 14, partner, first ? 274 : 273, allied);
                    if (v.belief != large || v.changed_power || v.wrong_belief || v.leaked_contact)
                        throw std::runtime_error("wrong view or belief after source change");
                }
            }
        }
    }
}
} // namespace sight_regression
