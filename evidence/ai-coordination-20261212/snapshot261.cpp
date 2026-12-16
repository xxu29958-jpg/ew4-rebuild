// No game progression beyond prompt dismissal. These are independent summaries,
// not additional search branches. The affected inputs can be replayed separately.
#define main unused_capture52
#include "parents52-capture.cpp"
#undef main
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_reachability.hpp"
#include "seen259.hpp"
using namespace ew4::rules::theater_search;
using namespace ew4::rules::theater_joint_detail;
int main(int argc,char**argv) try {
    if(argc!=3 || !SetThreadAffinityMask(GetCurrentThread(),1))return 2;
    const fs::path assets=argv[1];
    observation259::rows.open(argv[2]);
    if(!observation259::rows)throw std::logic_error("missing trace");
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto d=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::string key,hash,path;
    std::cout<<"key\thash\tseat\tround\tprompts\tapp\tlink\tskipped\n";
    while(std::cin>>key>>hash>>std::ws && std::getline(std::cin,path)) {
        const auto bytes=tools::read_file(fs::path(path));
        if(sha(bytes)!=hash)throw std::logic_error("input "+key);
        auto g=persistence::decode_game_save(bytes,cid,d).state;
        int replies=0;
        while(g.turn.prompt!=TurnPrompt::none && !g.battle.player_won) {
            if(++replies>32)throw std::logic_error("prompts "+key);
            acknowledge_turn_prompt(g.position,d,g.battle,g.turn,g.battle_random);
        }
        const int seat=g.turn.current_country;
        int approaches=0;
        int links=0;
        const bool skip=bool(g.ai.submitted) || g.battle.player_won.has_value() ||
             g.battle.command_centers.empty() || !g.position.countries.contains(seat) ||
             !computer_turn(g.position,seat);
        if (!skip) {
            CandidateDecision intent(seat,true);
            const auto& b=g.position;
            const auto visible=compute_theater_visibility(b,d,seat);
            const auto belief=build_theater_belief_state(b,d,g.battle,seat,visible);
            const auto pool=collect_reserve_pool(b,d,seat,visible,b.countries.at(seat).theater_directives);
            ReachabilityCache routes(b,d,visible,JointSearchConfig{}.reserve_reach_turns);
            const auto net=theater_connectivity(b);
            observation259::key=key;
            observation259::open=true;
            const auto sites=build_sector_summaries(b,d,g.battle,seat,pool,visible,belief,routes,*net);
            for(const auto& s:sites) {
                if(s.summary.player_owned)continue;
                approaches+=s.approaching_strength>0;
                links+=s.has_interrupted_link;
            }
            observation259::open=false;
        }
        std::cout<<key<<'\t'<<hash<<'\t'<<seat<<'\t'<<g.battle.round<<'\t'<<replies<<'\t'
                 <<approaches<<'\t'<<links<<'\t'<<skip<<'\n';
    }
    if(!observation259::rows)throw std::logic_error("trace I/O");
    return 0;
} catch (const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
