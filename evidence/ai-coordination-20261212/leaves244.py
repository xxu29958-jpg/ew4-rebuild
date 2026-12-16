"""Price the unobserved final response in a separate cursor. All extra work stays offline."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from make145 import edit
folder = Path(sys.argv[1])
s=(folder/"search145.cpp").read_text(encoding="utf8")
s=edit(s,"    auto measured(",'''    std::map<std::pair<int,int>,std::vector<Counter>> pending244;
    auto measured(''')
s=edit(s,'''        return result;
    }
    void report''','''        if (options.size()>1 && !pending244.emplace(std::pair{projection,draw},std::move(options)).second)
            throw std::logic_error("duplicate menu");
        return result;
    }
    void report''')
s=edit(s,"bool reacted, int value) const {","bool reacted, int value) {")
s=edit(s,"    }\n    auto best(const Response& r,",r'''        if (layer!=4 || !reacted) return;
        const auto it=pending244.find({producer,draw});
        if (it==pending244.end()) return;
        const auto& options=it->second;
        const auto first=std::max_element(options.begin(),options.end(),[](const Counter& l, const Counter& r) {
            return l.post_counter_eval<r.post_counter_eval;
        });
        if (std::min(base,first->post_counter_eval)!=third) throw std::logic_error("different receipt");
        const auto saved=meters241::graph;
        meters241::graph={};
        ReachabilityCache extra(board,defs,visible,config.reserve_reach_turns);
        for (auto i=options.begin();i!=options.end();++i) {
            const auto missed=i!=first;
            int spend=0,answer=value,low=0,count=-1;
            bool partial=false;
            if (missed) {
                const auto v=i->post_counter_eval;
                const auto next=enumerate_and_simulate_opponent_reactions(board,defs,country,extra,i->world,
                    v,board.countries.at(country),capped(96),spend,&partial);
                if (partial || spend>96) throw std::logic_error("counterfactual budget");
                count=static_cast<int>(next.size());
                low=next.empty()?v:std::min_element(next.begin(),next.end(),[](const Response& l,const Response& r){
                    return l.post_reaction_eval<r.post_reaction_eval;
                })->post_reaction_eval;
                answer=search::followup_score(std::min(base,v),v,low);
            }
            std::cerr<<"X\t"<<producer<<'\t'<<draw<<'\t'<<(i-options.begin())<<'\t'<<missed<<'\t'<<answer
                     <<'\t'<<spend<<'\t'<<low<<'\t'<<count<<'\n';
        }
        std::cerr<<"G";
        for (auto n:meters241::graph) std::cerr<<'\t'<<n;
        std::cerr<<'\n';
        meters241::graph=saved;
        pending244.erase(it);
    }
    auto best(const Response& r,''')
with (folder/"leaves.cpp").open("x",encoding="utf8",newline="\n") as f:
    f.write(s)
