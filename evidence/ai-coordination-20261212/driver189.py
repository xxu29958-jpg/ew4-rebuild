"""Bind an isolated conditional question to its original root and observed sample order."""
from pathlib import Path
import sys
here,repo,out=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from make145 import edit
source=(out/"objectives.cpp").read_text(encoding="utf8")
kernel=(repo/"src/search/bounded_search.hpp").read_text(encoding="utf8")
start=kernel.index("template<class Model, class Report>\nvoid run(")
end=kernel.index("} // namespace ew4::search",start)
# Exercise the same visit, reply ordering, minimax components, UCB choice under this
# parent and risk arithmetic. Never select a portfolio using these extra facts.
k=edit(kernel[start:end],"void run(","void read_path189(")
k=edit(k,"if (model.legal(candidates[i])) legal.push_back","if (i==slice189::root && model.legal(candidates[i])) legal.push_back")
k=edit(k,"legal.size() == 1 || single_ply || !search","single_ply || !search")
k=edit(k,"iterations < 512","iterations < static_cast<int>(slice189::draws.size())")
k=edit(k,"int draw = iterations;","int draw = slice189::draws.at(iterations);\n            slice189::counter_cut=false;\n            bool last_cut=false;")
k=edit(k,"eval_cursor, nullptr);","eval_cursor, &last_cut);")
k=edit(k,"            ++iterations;",r'''            const int id=slice189::job;
            std::cout<<"V\t"<<id<<'\t'<<draw<<'\t'<<attempt.before<<'\t'<<attempt.after
                <<'\t'<<attempt.value<<'\t'<<int(attempt.complete)<<'\t'<<depth<<'\t'<<cut
                <<'\t'<<reply_end-attempt.before-1<<'\t'<<counter_end-reply_end<<'\t'<<eval_cursor-counter_end
                <<'\t'<<reactions.size()<<'\t'<<counters<<'\t'<<follows;
            for(int t=1;t<4;++t) std::cout<<'\t'<<(t<depth?arena[path[t]].key:0);
            std::cout<<'\t'<<slice189::counter_cut<<'\t'<<last_cut<<'\t'<<base<<'\n';
            ++iterations;''')
prefix=r'''
namespace slice189 {
int root,job;
std::vector<int> draws;
bool counter_cut;
struct Input { int id; int slot; std::uint64_t info; std::string signature; std::vector<int> order; };
std::map<std::string,std::vector<Input>> by_image;
void read(const char* name){
    std::ifstream file(name);
    Input item;
    std::string key;
    int size;
    while(file>>key>>item.id>>item.info>>item.slot>>item.signature>>size){
        if(size<=0||size>96)throw std::logic_error("length");
        item.order.resize(size);
        for(int& t:item.order)if(!(file>>t))throw std::logic_error("truncated");
        by_image[key].push_back(item);
    }
    if(!file.eof())throw std::logic_error("failed task");
}
}
'''
source=edit(source,'#include "search/bounded_search.hpp"','#include "search/bounded_search.hpp"\n#include <fstream>\n'+prefix+'\nnamespace ew4::search {\n'+k+'}\n')
source=edit(source,'capped(limit), cursor, &options);','capped(limit), cursor, &options,&slice189::counter_cut);')
x=source.index("    if(!observer189.empty()){")
z=source.index("    ew4::search::run(model, limits, canonical_count, trace);",x)
capture=r'''    if(!observer189.empty()){
        if(!limits.use_tree || limits.single_ply || limits.min_canonical_root_visits ||
            limits.max_node_budget!=96 || !limits.reject_unresolved)throw std::logic_error("config");
        limits.staged=false;
        limits.probe_index=-1;
        limits.screen_mode=0;
        for(const auto& task:slice189::by_image.at(observer189)){
            auto copy=trace;
            auto& c=copy.candidates.at(task.slot);
            if(!c.feasible||task.info!=trace.info_set_hash||task.signature!=::commitment(c))
                throw std::logic_error("identity");
            slice189::root=task.slot;
            slice189::job=task.id;
            slice189::draws=task.order;
            TheaterModel path(board,defs,round,country,visible,belief,sectors,reserves,by_id,routes,config,initial);
            ew4::search::read_path189(path,limits,canonical_count,copy);
            if(copy.nodes_evaluated>96||copy.nodes_evaluated!=c.nodes_evaluated||
               copy.screen_nodes_spent!=1)throw std::logic_error("path cost");
            std::cout<<"S\t"<<task.id<<'\t'<<c.base_score<<'\t'<<c.switch_penalty<<'\t'<<copy.nodes_evaluated<<'\n';
        }
        return;
    }
'''
source=source[:x]+capture+source[z:]
source=edit(source,'if(argc!=2)return 2;','if(argc!=3)return 2;\n    slice189::read(argv[2]);')
with (out/'driver.cpp').open("x",encoding="utf8",newline="\n")as f:f.write(source)
