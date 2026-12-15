#include "theater_belief_fixture.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_joint_tree.hpp"
#include <iostream>
#include <map>
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::test_theater;
std::map<int, std::vector<int>> costs, threats, bases, final, suspects;
int sw_a = -1, sw_b = -1, phase = -1;

auto make_case(int a, int b, int d, int round) {
    constexpr int w = 16, x = 5 * w + 8, goal = x + w * 4 + 6;
    auto s = make_grid_state(w, 12, {x}, true);
    s.battle.round = round;
    place_city(s, 0, x - 1, 0, 3, 0, 1);
    place_city(s, 1, goal, 0, 3, 1, 1);
    place_unit(s, 0, x, 0, std::min(160, a), 0);
    if (a > 160)
        place_unit(s, 0, x - w * 2, 0, a - 160, 0);
    place_unit(s, 1, x + w - 1, 0, b, 0);
    auto ghost = place_unit(s, 1, goal, 0, 115, 0);
    auto &nation = s.position.countries.at(0);
    if (d > 0)
        nation.observed_contacts[ghost] = TheaterContact{1, goal - w, 150, round - d, 0, 8};
    nation.theater_directives[0] = TheaterDirective{0, FrontMission::advance, goal, 80, {}, round - 1, round - 1, {}};
    return s;
}

auto run(const runtime::GameState &s, const CombatDefinitions &defs, int x, int y, int mode) {
    sw_a = x;
    sw_b = y;
    costs.clear();
    threats.clear();
    suspects.clear();
    bases.clear();
    final.clear();
    JointSearchConfig options;
    options.max_node_budget = 96;
    if (mode == 0)
        return evaluate_theater_joint_tree(s.position, defs, s.battle, 0, options);
    options.staged_budget_allocator = mode == 1;
    JointCandidate attack, defend;
    const int turn = s.battle.round;
    attack.directives = {TheaterDirective{0, FrontMission::advance, 158, 80, {}, turn, turn, {}}};
    defend.directives = {TheaterDirective{0, FrontMission::defend, 87, 80, {}, turn, turn, {}}};
    std::vector<JointCandidate> menu{defend};
    if (mode != 2)
        menu.push_back(attack);
    return evaluate_theater_joint_candidates(s.position, defs, s.battle, 0, menu, menu.size(), options);
}

template <class T> void write(const T &xs) {
    for (auto item : xs)
        std::cout << item << ',';
    std::cout << '\t';
}
void describe(const JointDecisionTrace &t, int a, int b, int d, int r, int mode) {
    for (auto &c : t.candidates) {
        std::cout << a << '\t' << b << '\t' << d << '\t' << r << '\t' << mode << '\t' << sw_a << '\t' << sw_b << '\t'
                  << t.info_set_hash << '\t' << phase << '\t' << t.nodes_evaluated << '\t' << t.chosen_candidate_id
                  << '\t' << t.adjudication_mode << '\t' << c.id << '\t' << c.feasible << '\t'
                  << c.infeasibility_reason << '\t' << c.allocator_stage_reached << '\t' << c.risk_support << '\t'
                  << c.nodes_evaluated << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score << '\t'
                  << c.switch_penalty << '\t' << c.total_score << '\t';
        for (auto &order : c.directives)
            std::cout << int(order.mission) << '/' << order.target << ',';
        std::cout << '\t';
        write(threats[c.id]);
        write(suspects[c.id]);
        write(costs[c.id]);
        write(bases[c.id]);
        write(final[c.id]);
        std::cout << '\n';
    }
}

int main() {
    CandidateDecision enable(0, true);
    auto defs = make_defs();
    for (int a, b, d, r, mode, x, y; std::cin >> a >> b >> d >> r >> mode >> x >> y;) {
        auto s = make_case(a, b, d, r);
        auto t = run(s, defs, x, y, mode);
        expect(t.nodes_evaluated <= 96, "budget");
        describe(t, a, b, d, r, mode);
    }
    return 0;
}
