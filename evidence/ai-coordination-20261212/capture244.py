"""Build a passive diagnostic against the 241 metered panel. Use existing support only."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from make145 import edit

k, out=map(Path,sys.argv[1:])
out.mkdir()
(out/"search").mkdir()
def write(path,t):
    with (out/path).open("x",encoding="utf8",newline="\n") as f:
        f.write(t)

raw=k/"meter/src/search"
write("search/bounded_search.hpp",(raw/"bounded_search.hpp").read_text(encoding="utf8"))
write("search/paired_replies.hpp",(raw/"paired_replies.hpp").read_text(encoding="utf8"))
panel=(raw/"panel_search.hpp").read_text(encoding="utf8")
for cap in ("budget","charge_limit"):
    match=f"model.best(*wrx, {cap}, cursor, &trunc)"
    panel=edit(panel,match,f"model.measured(*wrx, {cap}, cursor, &trunc, ce.after, ce.base, tk.projection, draw_idx)")
match='                const auto &ce = track[tk.projection].cache.at(draw_idx);'
panel=edit(panel,match,match+'''
                model.report(3, i, tk.projection, draw_idx, c, ce.base, ce.ply3_val, ce.has_rx, trial_vals[idx]);''')
match='const auto& ce = track[tk.projection].cache.at(d);'
panel=edit(panel,match,match+'''
                        model.report(4, i, tk.projection, d, candidates[i], ce.base, ce.ply3_val, ce.has_rx, tk.s3_vals[d]);''')
write("search/panel_search.hpp",panel)

s=(k/"bench/search145.cpp").read_text(encoding="utf8")
s=edit(s,'#include "hook145.hpp"', '#include <iostream>\n#include <iomanip>\n#include "hook145.hpp"')
marker="    auto best(const Response& r, int limit, int& cursor, bool* truncated) {"
s=edit(s,marker,r'''    auto measured(const Response& r, int limit, int& cursor, bool* cut,
                  const State& pre, int base, int projection, int draw) {
        const auto start=cursor;
        std::vector<Counter> options;
        auto result=simulate_best_friendly_counteraction(board,defs,country,routes,r,board.countries.at(country),
                                                        capped(limit),cursor,&options,cut);
        if (cut && *cut) return result;
        // This is a hypothetical aggregate report. Do not put a sampled
        // actor, hidden strength, priority, draw, or value in the signal.
        std::cerr<<"C\t"<<projection<<'\t'<<draw<<'\t'<<base<<'\t'<<cursor-start<<'\t'
                 <<r.response.kind<<'\t'<<r.response.target_sector<<'\t'<<r.post_reaction_eval<<'\t'
                 <<result.post_counter_eval<<'\t'<<result.kind<<'\t';
        for (const auto& part:r.world.sectors) {
            const auto* before=pre.find(part.sector);
            if (!before) throw std::logic_error("unknown sector");
            if (before->own_strength!=part.own_strength || before->supply_health!=part.supply_health)
                std::cerr<<part.sector<<','<<part.own_strength-before->own_strength<<','
                         <<part.supply_health-before->supply_health<<';';
        }
        for (const auto& t:options) {
            std::cerr<<'\t'<<t.kind<<','<<t.bound_unit_id<<','<<t.from_tile<<','<<t.to_tile
                     <<','<<t.eta_rounds<<','<<t.post_counter_eval<<','<<t.kept_world;
        }
        std::cerr<<'\n';
        return result;
    }
    void report(int layer, int root, int producer, int draw, const JointCandidate& c,
                int base, int third, bool reacted, int value) const {
        const auto risk=risk_adjustment(initial,c);
        std::cerr<<"B\t"<<layer<<'\t'<<root<<'\t'<<producer<<'\t'<<draw<<'\t'<<base<<'\t'<<third
                 <<'\t'<<reacted<<'\t'<<value<<'\t'<<std::setprecision(17)<<risk.tail_weight
                 <<'\t'<<risk.transition_cost<<'\t'<<risk.information<<'\t'<<risk.information_cap<<'\n';
    }
'''+marker)
write("search145.cpp",s)

probe=(k/"bench/probe145.cpp").read_text(encoding="utf8")
probe=edit(probe,'        audit145::sink.start(budget,variant);',r'''        std::cerr<<"I\t"<<key<<'\n';
        audit145::sink.start(budget,variant);''')
write("probe145.cpp",probe)
