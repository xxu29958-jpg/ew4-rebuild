"""Count paid misses without changing the oracle, eligibility or search policy."""
from pathlib import Path
import sys
repo, out = map(Path,sys.argv[1:])
code=repo/"src"
e=repo/"evidence/ai-coordination-20261212"
def patch(s,x,y,n=1):
    if s.count(x)!=n: raise ValueError((x,s.count(x),n))
    return s.replace(x,y)
def write(p,s):
    with (out/p).open("x",encoding="utf8",newline="\n") as f:f.write(s)

# Compile the only two translation units that consult the table with one instrumented definition.
(out/"src/search").mkdir(parents=True)
ad=(code/"search/adversary.hpp").read_text("utf8")
ad=patch(ad,'if (record) paid_.push_back({group, current_});',r'''if (record) {
            std::size_t covered{}, best{}, anywhere{}, projection{};
            for (const auto& x : current_) {
                bool found = false, other = false;
                for (const auto& row : paid_) {
                    if (std::binary_search(row.requests.begin(), row.requests.end(), x)) {
                        found |= row.group == group;
                        other = true;
                    }
                }
                covered += found;
                anywhere += other;
                projection += x.projected;
            }
            bool earlier = false;
            for (const auto& row : paid_) if (row.group == group) {
                std::size_t n{};
                earlier = true;
                for (const auto& x : current_)
                    n += std::binary_search(row.requests.begin(), row.requests.end(), x);
                best = std::max(best, n);
            }
            std::cout << "MISS\t" << group[0] << '\t' << group[1] << '\t' << group[2] << '\t'
                      << current_.size() << '\t' << covered << '\t' << best << '\t' << anywhere << '\t'
                      << projection << '\t' << earlier << '\t' << paid_.size() << '\n';
            paid_.push_back({group, current_});
        }''')
write("src/search/adversary.hpp",'#include <iostream>\n'+ad)
mod=(code/"rules/theater_forward_model.cpp").read_text("utf8")
fee='if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;'
assert mod.count(fee)==4
a,*b=mod.split(fee)
for letter,tail in zip("ABCD",b,strict=True):
    a+=fee+f'''\n            std::cout<<"PAY\\t{letter}\\t"<<nodes_evaluated<<'\\t'<<share<<'\\n';'''+tail
mod=patch(a,'if (avoided) ++*avoided;',r'''if (avoided) ++*avoided;
        std::cout << "EXACT\n";''')
mod=patch(mod,'if (!candidate.id) mark_empty',r'''if (candidate.id) std::cout<<"HIT\tC\t1\n";
                    if (!candidate.id) mark_empty''')
mod=patch(mod,'if (!donor.id) mark_empty',r'''if (donor.id) std::cout<<"HIT\tC\t0\n";
                if (!donor.id) mark_empty''')
mod=patch(mod,'if (!actor.id) mark_empty',r'''if (actor.id) std::cout<<"HIT\tS\t0\n";
            if (!actor.id) mark_empty''',2)
mod=patch(mod,'if (!known_empty && !actor.id) mark_empty',r'''if (actor.id) std::cout<<"HIT\tD\t0\n";
            if (!known_empty && !actor.id) mark_empty''')
write("model213.cpp",mod)
obs=(e/"capture200.cpp").read_text("utf8")
obs=patch(obs,'const auto bytes = tools::read_file(fs::path(path));',r'''std::cout << "BEG\t" << j << '\n';
        const auto bytes = tools::read_file(fs::path(path));''')
obs=patch(obs,'observation::pending.emplace_back();',r'''observation::pending.emplace_back();
        std::cout << "ROOT\n";''')
obs=patch(obs,'if (natural) {',r'''if (std::stoi(argv[2]) == 2) {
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
        if (natural) {''')
write("observe213.cpp","#define EW4_EXTENSION_TRACE 1\n"+obs)
