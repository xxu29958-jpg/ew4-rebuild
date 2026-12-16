"""Make the observation builds for the paid-permutation study.
Usage: python record217.py <source-root> <new-folder> sample|route|common|independent
Build observe.cpp with the instrumented route.cpp if present, in place of
the corresponding implementation, using the same archive as capture200.
sample and route expect a pair of draw indices, common and independent
a sequence of digits giving the new order, before each old input line."""

from pathlib import Path
import sys

repo, out = map(Path, sys.argv[1:3])
if not __debug__:
    raise RuntimeError("assertions required")
mode = sys.argv[3]
assert mode in ("sample", "route", "common", "independent")
out.mkdir()
obs = (repo / "evidence/ai-coordination-20261212/capture200.cpp").read_text("utf8")
start = obs.index("        if (natural) {")
body = r"""        stats214::side=0;
        std::cout << "BEG\t" << j << '\n';
        if (std::stoi(argv[2]) == 2) {
            const auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);
            for (const auto& c : t.candidates) {
                std::cout << "R\t" << c.id << '\t' << c.label << '\t' << c.feasible << '\t' << bool(c.surge) << '\t'
                      << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.search_horizon << '\t'
                      << c.allocator_stage_reached << '\t' << c.opponent_reply_coverage << '\t'
                      << c.base_score << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score << '\t'
                      << c.switch_penalty << '\t' << c.total_score << '\t' << (t.chosen_candidate_id == c.id)
                      << '\t' << audit145::commitment(c) << '\n';
            }
            emit(t,t,std::to_string(j),0,0);
            check(observation::pending.empty());
            continue;
        }
"""
add = "namespace stats214 { int side=0, epoch=0, ticket=-1, draw=0; }\n"
(out / "observe.cpp").write_text(
    "#define EW4_EXTENSION_TRACE 1\n" + add + obs[:start] + body + obs[start:], encoding="utf8", newline="\n"
)


def one(source, a, b):
    assert source.count(a) == 1, a
    return source.replace(a, b)


p = out / "observe.cpp"
obs = p.read_text("utf8")
obs = one(
    obs,
    '#include "rules/theater_ismcts.cpp"',
    r'''namespace challenge {
int first{},second{};
int mapped(int index) {
    if (index==first) return second;
    if (index==second) return first;
    return index;
}
}
#include "prices.cpp"''',
)
obs = one(
    obs,
    "std::cin >> j >> hash >> info >> n",
    "std::cin >> challenge::first >> challenge::second >> j >> hash >> info >> n",
)
obs = one(
    obs,
    "    int sum = 0;",
    r"""    if (challenge::first <= 0 || challenge::second <= challenge::first) throw std::logic_error("swap");
    for (std::size_t i=0; i<t.candidates.size(); ++i) {
        const auto& a=t.candidates[i];
        if (!a.feasible) continue;
        int rank=0;
        for (const auto& b:t.candidates) if (b.feasible && (b.base_score>a.base_score ||
            (b.base_score==a.base_score &&
             theater_joint_detail::commitment_signature(b) < theater_joint_detail::commitment_signature(a)))) ++rank;
        const auto& r=a.anticipated_counter;
        std::cout<<"C\t"<<i<<'\t'<<a.id<<'\t'<<rank<<'\t'<<a.base_score<<'\t'<<a.total_score<<'\t'
                 <<a.binding_determinization<<'\t'<<r.kind<<'\t'<<r.target_sector<<'\t'<<r.actor_unit_id<<'\t'
                 <<r.estimated_pressure<<'\t'<<digest(a.execution_bindings)<<'\n';
    }
    int sum = 0;""",
)
src = (repo / "src/rules/theater_ismcts.cpp").read_text("utf8")
src = one(
    src,
    "belief, state, index, index == 0 ? &fixed_draws",
    "belief, state, challenge::mapped(index), index == 0 ? &fixed_draws",
)
src = one(
    src,
    "return search::summarize_risk(values, risk_adjustment(initial, c));",
    r"""const auto adj=risk_adjustment(initial,c);
        std::cout<<"V\t"<<c.id<<'\t'<<std::bit_cast<std::uint64_t>(adj.tail_weight)<<'\t'
                 <<adj.transition_cost<<'\t'<<adj.information<<'\t'<<adj.information_cap<<'\n';
        return search::summarize_risk(values, adj);""",
)

if mode != "sample":
    route = (repo / "src/rules/theater_forward_model.cpp").read_text("utf8")
    route = one(
        route,
        "        if (avoided) ++*avoided;\n",
        "        if (avoided) ++*avoided;\n        std::cout<<\"SKIP\\t\"<<nodes_evaluated<<'\\n';\n",
    )
    route = one(
        route,
        "        failures->paid.record_empty(group, describe);\n",
        "        failures->paid.record_empty(group, describe);\n        std::cout<<\"PUT\\t\"<<nodes_evaluated<<'\\t'<<facts.str()<<'\\n';\n",
    )
    route = one(
        route,
        "        if (!record_miss) return failures->paid.excludes(group, describe);\n",
        "        if (!record_miss) {\n            const bool hit=failures->paid.excludes(group, describe);\n            if(hit) std::cout<<\"HIT\\t\"<<nodes_evaluated<<'\\t'<<facts.str()<<'\\n';\n            return hit;\n        }\n",
    )
    route = one(
        route,
        "            pick_reachable_enemy(board, trace, sector, target, calibrated, config.reserve_reach_turns, nullptr, &scan);\n",
        "            pick_reachable_enemy(board, trace, sector, target, calibrated, config.reserve_reach_turns, nullptr, &scan);\n            auto viewed=out;\n            std::sort(viewed.begin(),viewed.end());\n            viewed.erase(std::unique(viewed.begin(),viewed.end()),viewed.end());\n            facts<<group[0]<<','<<group[1]<<','<<group[2]<<'|'<<viewed.size();\n            for(const auto& x:viewed) facts<<'|'<<x.from<<','<<x.to<<','<<x.projected<<','<<x.owner<<','\n                <<int(x.category)<<','<<x.movement<<','<<x.transported<<','<<x.attack_only<<','\n                <<x.min_range<<','<<x.max_range;\n",
    )
    route = one(
        route,
        "        const std::array group{sector.sector, target, config.reserve_reach_turns};\n",
        "        const std::array group{sector.sector, target, config.reserve_reach_turns};\n        std::ostringstream facts;\n",
    )
    route = one(route, "#include <set>\n", "#include <set>\n#include <iostream>\n#include <sstream>\n")
    obs = one(
        obs,
        '    if (challenge::first <= 0 || challenge::second <= challenge::first) throw std::logic_error("swap");\n',
        '    if (challenge::first <= 0 || challenge::second < challenge::first) throw std::logic_error("swap");\n',
    )
    obs = one(
        obs,
        "    observation::pending.back().events.push_back(t);\n",
        "    observation::pending.back().events.push_back(t);\n    std::cout<<\"END\\t\"<<int(t.phase)<<'\\t'<<t.candidate<<'\\t'<<t.draw<<'\\t'<<t.before<<'\\t'<<t.after<<'\\n';\n",
    )
    (out / "route.cpp").write_text(route, encoding="utf8", newline="\n")
if mode in ("common", "independent"):
    obs = one(
        obs,
        "        std::cout << \"BEG\\t\" << j << '\\n';\n",
        "        std::cout << \"BEG\\t\" << challenge::permutation << '\\n';\n",
    )
    obs = one(
        obs,
        "    while (std::cin >> challenge::first >> challenge::second >> j >> hash >> info >> n >> std::ws && std::getline(std::cin, path)) {\n",
        '    while (std::cin >> challenge::permutation >> j >> hash >> info >> n >> std::ws && std::getline(std::cin, path)) {\n        auto numbered=challenge::permutation;\n        std::sort(numbered.begin(),numbered.end());\n        check(numbered.size()<=9 && numbered==std::string("123456789").substr(0,numbered.size()));\n',
    )
    obs = one(
        obs,
        '    if (challenge::first <= 0 || challenge::second < challenge::first) throw std::logic_error("swap");\n',
        "\n",
    )
    obs = one(
        obs,
        "    if (index==first) return second;\n    if (index==second) return first;\n",
        "    if (index > 0 && static_cast<std::size_t>(index) <= permutation.size())\n        return permutation[index-1]-'0';\n",
    )
    obs = one(obs, "int first{},second{};\n", "int first{},second{};\nstd::string permutation;\n")
if mode == "independent":
    src = one(
        src,
        "        return Round{width, width > 1 && CandidateDecision::active(country) && algorithms::OrderedTerms::ordered,\n",
        "        return Round{width, false,\n",
    )
p.write_text(obs, encoding="utf8", newline="\n")
(out / "prices.cpp").write_text(src, encoding="utf8", newline="\n")
