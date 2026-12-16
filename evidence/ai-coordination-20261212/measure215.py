"""Generate a separate full-step verification target from this checkout.
Usage: python measure215.py ROOT NEW_OUTDIR COMMIT_SHA
"""
from pathlib import Path
import sys,subprocess
repo,out=map(Path,sys.argv[1:3])
if __name__!="__main__":raise ImportError("run as standalone script")
rev=sys.argv[3]
if len(rev)!=40 or any(x not in '0123456789abcdef' for x in rev):raise ValueError("full source commit required")
if not out.exists():
    out.mkdir(parents=True)
    names=subprocess.check_output(["git","-C",str(repo),"ls-tree","-r","--name-only","-z",rev,"--","src","CMakeLists.txt","cmake","tools"]).decode().split("\0")
    if subprocess.check_output(["git","-C",str(repo),"rev-parse","--verify",rev+"^{commit}"]).decode().strip()!=rev:raise RuntimeError()
    for file in names:
        if not file:continue
        p=repo/file
        t=out/file
        t.parent.mkdir(exist_ok=True,parents=True)
        if t.exists() or p.is_symlink():raise RuntimeError(file)
        t.write_bytes(subprocess.check_output(["git","-C",str(repo),"show",rev+":"+file]))
else:raise FileExistsError(out)
def edit(name,*changes):
    path=out/"src"/name
    text=path.read_text("utf8")
    for old,new,*count in changes:
        if text.count(old)!=(count[0]if count else 1):raise ValueError((old,text.count(old),name))
        text=text.replace(old,new)
    path.write_text(text,"utf8",newline='\n')
edit("algorithms/ordered_terms.hpp",
    ("    class Sum {",'''    bool agrees_with(const OrderedTerms& other) const {
        const auto same = [](double a, double b) {
            return std::isfinite(a) && a == b && std::signbit(a) == std::signbit(b);
        };
        if (!complete_ || !other.complete_ || sections_.size() != other.sections_.size() ||
            terms_.size() != other.terms_.size() || !same(initial_,other.initial_) || !same(final_,other.final_))
            return false;
        for (std::size_t i=0; i<sections_.size(); ++i) {
            const auto& a=sections_[i]; const auto& b=other.sections_[i];
            if (a.id!=b.id || a.offset!=b.offset || !same(a.prefix,b.prefix)) return false;
        }
        for (std::size_t i=0; i<terms_.size(); ++i) {
            const auto& a=terms_[i]; const auto& b=other.terms_[i];
            if (!same(a.weight,b.weight) || !same(a.operand,b.operand)) return false;
        }
        return true;
    }
    class Sum {'''))
edit("rules/theater_forward_model.hpp",
    ("struct AbstractTheaterWorld {","struct AbstractTheaterWorld {\n    bool operator==(const AbstractTheaterWorld&) const = default;"),
    ("struct ReachableActor {","struct ReachableActor {\n    bool operator==(const ReachableActor&) const = default;"))
edit("rules/theater_forward_internal.hpp",
    ("    bool select(const AbstractTheaterWorld& source,",'''    bool matches(const algorithms::OrderedTerms& reference) const {
        return !paid_.empty() && paid_.back().terms.agrees_with(reference);
    }
    bool select(const AbstractTheaterWorld& source,'''))
call="if (!search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated)) break;"
edit("rules/theater_forward_model.cpp",
    ("#include <set>","#include <set>\n#include <iostream>"),
    (call, "if (!pay_checked()) break;",4),
    ("parts ? parts->record() : nullptr", "pending ? &direct : parts ? parts->record() : nullptr",3),
    ("if (parts) parts->complete(sims.back(), shared);","if (parts) confirm();",3),
    ("    const auto composed = [&](int sector,",r'''    std::optional<SimulatedReaction> pending;
    bool checking = false;
    algorithms::OrderedTerms direct;
    const auto pay_checked = [&] {
        if (checking) throw std::logic_error("a certified response failed the direct rule");
        if (pending) {
            checking = true;
            return true; // verification only, independent of the participant's ledger
        }
        return search::charge_node(nodes_evaluated, config.max_node_budget, budget_truncated);
    };
    const auto confirm = [&] {
        auto& rx = sims.back();
        if (!checking) {
            parts->complete(rx, shared);
            return;
        }
        if (!pending || rx.actor != pending->actor || rx.response != pending->response ||
            rx.post_reaction_eval != pending->post_reaction_eval || rx.world != pending->world ||
            !parts->matches(direct))
            throw std::logic_error("full local transition does not match paid assembly");
        std::cout << "AUDIT\t" << nodes_evaluated << '\t' << rx.response.target_sector << '\t'
                  << rx.response.kind << '\t' << rx.actor.is_virtual << '\t'
                  << post_action_eval << '\t' << rx.post_reaction_eval << '\n';
        rx = std::move(*pending);
        pending.reset();
        checking = false;
    };
    const auto composed = [&](int sector,'''),
    ("        sims.push_back(std::move(*r));",'''        if (shared) {
            if (pending) throw std::logic_error("unverified");
            pending = std::move(r);
            return false;
        }
        sims.push_back(std::move(*r));'''),
    ("    std::erase_if(sims,",'''    if (pending || checking) throw std::logic_error("missing direct witness");
    std::erase_if(sims,'''))
obs=subprocess.check_output(["git","-C",str(repo),"show",rev+":evidence/ai-coordination-20261212/capture200.cpp"]).decode("utf8")
start=obs.index("        if (natural) {")
body=r'''        stats214::side=0;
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
'''
add='namespace stats214 { int side=0, epoch=0, ticket=-1, draw=0; }\n'
(out/'observe.cpp').write_text("#define EW4_EXTENSION_TRACE 1\n"+add+obs[:start]+body+obs[start:],encoding="utf8",newline="\n")
p=out/'observe.cpp'
s=p.read_text("utf8")
old='    observation::pending.back().events.push_back(t);'
assert s.count(old)==1
s=s.replace(old,old+r'''
    std::cout<<"USED\t"<<int(t.phase)<<'\t'<<t.candidate<<'\t'<<t.draw<<'\t'<<t.before<<'\t'<<t.after<<'\n';''')
p.write_text(s,encoding='utf8',newline='\n')
