"""Build a read-only driver for the objective and tie order. Stop before screening or drawing."""
from pathlib import Path
import sys
here,repo,out=map(Path,sys.argv[1:4])
sys.path.insert(0,str(here))
from make145 import edit
def read(file):
    return file.read_text(encoding="utf8")
head=read(here/"transfer75.cpp").split("int main(int argc")[0]
log=read(here/'dump145.hpp')
signature=log[log.index("static std::string commitment("):log.index("static void dump(")]
body=read(repo/"src/rules/theater_ismcts.cpp")
hook=r'''    if(!observer189.empty()){
        for(const auto& c : trace.candidates) {
            if(!c.feasible)continue;
            int earlier=0;
            const auto key=model.key(c);
            for(const auto& p:trace.candidates)
                earlier+=p.feasible && model.key(p)<key;
            auto f=risk_adjustment(initial,c);
            std::cout<<observer189<<'\t'<<trace.info_set_hash<<'\t'<<c.id<<'\t'<<earlier<<'\t'<<std::setprecision(17)
                <<f.tail_weight<<'\t'<<std::min(f.information_cap,f.information)<<'\t'<<::commitment(c)<<'\n';
        }
        return;
    }
'''
at="    ew4::search::run(model, limits, canonical_count, trace);"
body=edit(body,at,hook+at)
entry=r'''
int main(int argc,char**argv)try{
    if(argc!=2)return 2;
    const fs::path a=argv[1];
    std::istringstream file(read_file_text(a/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(a/"content-id.txt");
    std::string hash,ready,path;
    while(std::cin>>observer189>>hash>>ready>>std::ws && std::getline(std::cin,path)){
        auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("image");
        const auto original=persistence::decode_game_save(bytes,cid,d);
        auto g=original.state;
        while(g.turn.prompt!=TurnPrompt::none)
            acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
        auto encoded=[&]{return sha(persistence::encode_game_save(g,original.generation,d,original.viewport));};
        if(encoded()!=ready)throw std::logic_error("ready");
        const int side=g.turn.current_country;
        CandidateDecision active(side,true);
        auto view=evaluate_theater_joint_tree(g.position,d,g.battle,side);
        if(view.chosen() || view.nodes_evaluated || encoded()!=ready)
            throw std::logic_error("changed input or continued into search");
    }
    return std::cin.eof()&&std::cout?0:1;
}catch(const std::exception& e){std::cerr<<observer189<<": "<<e.what()<<'\n';return 1;}
'''
with (out/"objectives.cpp").open("x",encoding='utf8',newline='\n')as f:
    f.write(head+'\n#include "rules/theater_commitment.hpp"\n'+signature+'\nstd::string observer189;\n'+body+entry)
