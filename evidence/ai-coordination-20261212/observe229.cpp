// Prepare observed sector summaries directly from existing starts.
// This driver has no planning loop, RNG draws, commands or state migration.
#define main unused_capture
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_belief.hpp"
#include "rules/field_supply.hpp"
#include <string>

namespace probe229 {
std::string name;
}
int main(int argc,char**argv) try {
    static_assert(CandidateDecision::built);
    if (argc!=3) return 2;
    const fs::path assets=argv[1], folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string path, hash;
    int enabled;
    using namespace theater_joint_detail;
    std::cout<<"key\tround\tseat\tsectors\tisolated\tlink\n";
    while(std::cin>>probe229::name>>path>>hash>>enabled) {
        const auto raw=tools::read_file(folder/path);
        if (!enabled || sha(raw)!=hash) throw std::logic_error("changed input");
        const auto data=persistence::decode_game_save(raw,cid,defs);
        const auto& g=data.state;
        const auto& board=g.position;
        const int country=g.turn.current_country;
        if(g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
           data.format_version!=29 || !computer_turn(board,country) || !board.city_industry)
            throw std::logic_error("non-actionable input");
        CandidateDecision active(country,true);
        const auto vis=compute_theater_visibility(board,defs,country);
        const auto belief=build_theater_belief_state(board,defs,g.battle,country,vis);
        const auto pool=collect_reserve_pool(board,defs,country,vis,board.countries.at(country).theater_directives);
        theater_search::ReachabilityCache cache(board,defs,vis,JointSearchConfig{}.reserve_reach_turns);
        const auto links=theater_connectivity(board);
        auto sectors=build_sector_summaries(board,defs,g.battle,country,pool,vis,belief,cache,*links);
        int count=0;
        std::ostringstream targets;
        for(const auto& s:sectors) {
            count+=s.isolated_units;
            if(s.has_interrupted_link)targets<<s.summary.sector<<','<<s.interrupted_link_tile<<';';
        }
        std::cout<<probe229::name<<'\t'<<g.battle.round<<'\t'<<country<<'\t'<<sectors.size()
                 <<'\t'<<count<<'\t'<<targets.str()<<'\n';
    }
    return 0;
} catch(const std::exception& e){
    std::cerr<<e.what()<<'\n';
    return 1;
}
