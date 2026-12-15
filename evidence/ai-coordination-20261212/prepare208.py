"""Prepare a scratch-only observer. Keep production code and authorization untouched."""
from pathlib import Path
import sys
repo, output = map(Path, sys.argv[1:])
evidence = repo / 'evidence/ai-coordination-20261212'
def patch(text, old, new, n=1):
    if text.count(old) != n:
        raise ValueError(old)
    return text.replace(old, new)
def put(name, text):
    with (output/name).open("x", encoding="utf8", newline="\n") as f:
        f.write(text)
impl = (repo / "src/rules/theater_ismcts.cpp").read_text(encoding="utf8")
# Single factors and cumulative combinations. Never change a candidate, draw, cap or score.
impl = patch(impl, '&& local.begin(s);', '&& !(no_share & 1) && local.begin(s);')
impl = patch(impl, '&& parts.select(s, r, c, cost);',
             '&& !(no_share & 1) && parts.select(s, r, c, cost);')
impl = patch(impl, '&m.failures,', '(no_share & 2) ? nullptr : &m.failures,', 2)
impl = patch(impl, 'const bool reuse = !misses.empty()', 'const bool reuse = !(no_share & 4) && !misses.empty()')
impl = patch(impl, '&& same_forward_orders(initial,', '&& !(no_share & 8) && same_forward_orders(initial,')
impl = patch(impl, 'return fixed_draws &&', 'return !(no_share & 16) && fixed_draws &&')
put("mode.cpp", "static unsigned no_share = 0;\n" + impl)
obs = (evidence / "capture200.cpp").read_text(encoding="utf8")
obs = patch(obs, '#include "rules/theater_ismcts.cpp"', '#include "mode.cpp"')
obs = patch(obs, 'const bool natural = std::stoi(argv[2]) == 1;', 'no_share = std::stoul(argv[2]);')
start = obs.index("        JointDecisionTrace original;")
finish = obs.index("    }\n    return std::cin.eof()", start)
body = r'''
        auto t = evaluate_theater_joint_tree(g.position, d, g.battle, seat);
        check(t.info_set_hash == info && int(t.candidates.size()) == n);
        std::cout << "I\t" << j << '\t' << hash << '\t' << no_share << '\t'
                  << g.position.countries.at(seat).name << '\t' << g.battle.round << '\n';
        if (j == 1) for (auto& [id, nation] : g.position.countries)
            std::cout << "N\t" << id << '\t' << nation.name << '\n';
        for (const auto& c : t.candidates) {
            std::cout << "R\t" << c.id << '\t' << c.label << '\t' << c.feasible << '\t' << bool(c.surge) << '\t'
                      << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.search_horizon << '\t'
                      << c.allocator_stage_reached << '\t' << c.opponent_reply_coverage << '\t'
                      << c.base_score << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score << '\t'
                      << c.switch_penalty << '\t' << c.total_score << '\t' << (t.chosen_candidate_id == c.id)
                      << '\t' << audit145::commitment(c) << '\n';
        }
        emit(t, t, std::to_string(j), 0, no_share);
        check(observation::pending.empty());
'''
put("roots208.cpp", "#define EW4_EXTENSION_TRACE 1\n" + obs[:start] + body + obs[finish:])

# Build a real command observer from the same source as the original authority check.
turn = (evidence / "country147.cpp").read_text(encoding="utf8")
turn = patch(turn, 'int main(int argc,char** argv)', '#include "mode.cpp"\nint main(int argc,char** argv)')
turn = patch(turn, '>>ready>>planned>>settled>>', '>>ready>>no_share>>')
turn = patch(turn, 'ensure(sha(encoded())==planned,"plan hash mismatch");',
             'planned=sha(encoded()); no_share=0;')
turn = patch(turn, 'ensure(sha(encoded())==settled,"first settlement mismatch");', 'settled=sha(encoded());')
turn = patch(turn, '        snapshot(b,*defs,t.country,true);', '''        for (const auto& c : t.candidates) {
            row("Q", c.id, c.feasible, c.base_score, c.nodes_evaluated, c.root_visits, c.search_horizon,
                c.total_score, c.id == w.id);
        }
        snapshot(b,*defs,t.country,true);''')
put("turn208.cpp", turn)

# Compare to the two already recorded endpoints. Do not play the baseline again.
follow = (evidence / "window152.cpp").read_text(encoding="utf8")
follow = patch(follow, "std::string path, hash;", "std::string path, hash, first_file, last_file;")
follow = patch(follow, "site >> hash >> std::ws", "site >> first_file >> last_file >> hash >> std::ws")
follow = patch(follow, '        initial.measure(g, owner, "I");', '''        initial.name = final.name = key;
        initial.reference = persistence::decode_game_save(tools::read_file(fs::path(first_file)),cid,defs).state;
        final.reference = persistence::decode_game_save(tools::read_file(fs::path(last_file)),cid,defs).state;
        initial.measure(g, owner, "I");''')
put("suffix208.cpp", follow)
