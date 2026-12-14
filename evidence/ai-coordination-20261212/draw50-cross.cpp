// R32. Cross only observed or only unseen unit positions before the UK review.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_execution.hpp"
#include "rules/territory.hpp"
#include "runtime/battle_messages.hpp"
#include <set>
#include "rules/ai_tactics.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;
std::string text_file(const fs::path& p) {
    const auto bytes=tools::read_file(p);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
template<typename... Args> void row(const char* kind,Args... data) {
    std::cout<<kind;
    ((std::cout<<'\t'<<data),...);
    std::cout<<'\n';
}
int main(int argc,char** argv) try {
    if (argc!=4) throw std::invalid_argument("assets before after");
    const fs::path assets=argv[1];
    std::istringstream catalog(text_file(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto read=[&](const char* file) {
        return persistence::decode_game_save(tools::read_file(file),text_file(assets/"content-id.txt"),defs).state;
    };
    auto before=read(argv[2]),after=read(argv[3]);
    const auto require=[](bool ok,const char* message) {
        if(!ok) throw std::logic_error(message);
    };
    const auto same_random=[](const auto& a,const auto& b) {
        return a.battle_random.state()==b.battle_random.state() &&
               a.platform_random.state()==b.platform_random.state() &&
               a.strategy_random.state()==b.strategy_random.state();
    };
    for(auto* g:{&before,&after}) {
        require(g->battle.round==32 && g->turn.current_country==0 && g->position.delegated_turn,
                "Expected R32 delegated handover");
        const int ran=runtime::advance_computer_batch(*g,defs,AiPolicy::enhanced,8);
        require(ran==8 && g->turn.current_country==1 && !g->ai.submitted && !g->ai.followup &&
                g->turn.prompt==TurnPrompt::none && !g->battle.player_won,"UK review missing");
    }
    const auto& a=before.position;
    const auto& b=after.position;
    require(a.countries.at(1)==b.countries.at(1) && before.turn==after.turn && before.battle==after.battle &&
            same_random(before,after) && a.diplomacy==b.diplomacy && a.grid==b.grid,"Control mismatch");
    const auto va=compute_theater_visibility(a,defs,1);
    const auto vb=compute_theater_visibility(b,defs,1);
    const auto roster=[&](const CombatSnapshot& board) {
        std::map<std::uint64_t,std::pair<int,int>> result;
        for(const auto& cell:board.tiles) if(cell.unit) {
            require(result.try_emplace(cell.unit->identity,cell.force_country().value(),cell.unit->strength).second,
                    "Duplicate identity");
        }
        return result;
    };
    const auto source_roster=roster(a);
    require(source_roster==roster(b),"A roster or strength changed");
    std::map<int,int> masks;
    for(int t=0;t<a.grid.tile_count();++t) {
        const auto& x=a.tiles.at(t);
        const auto& y=b.tiles.at(t);
        if(x==y) continue;
        const bool seen_a=is_tile_directly_visible(a,va,t),seen_b=is_tile_directly_visible(b,vb,t);
        require(seen_a==seen_b,"Changed tile visibility tier");
        const auto old=x.unit?x.unit->identity:0;
        const auto now=y.unit?y.unit->identity:0;
        auto other=x;
        other.unit=y.unit;
        other.guest_country=y.guest_country;
        int group=0;
        if(old!=now && other==y) {
            if(!seen_a) group=8;
            else {
                const auto mover=old?old:now;
                require(!old || !now,"Unpaired visible change");
                if(mover==59) group=1;
                else if(mover==880) group=2;
                else if(mover==1002) group=4;
                else throw std::logic_error("Unrecognized observable change");
            }
            masks[t]=group;
        }
        row("tile",t,group,int(va[t]),int(vb[t]),old,now,x.country.value_or(-1),y.country.value_or(-1),int(other==y));
    }
    const auto inspect=[&](const runtime::GameState& parent,const runtime::GameState& donor,int side,int mask) {
        auto g=parent;
        auto& board=g.position;
        for(const auto& [t,group]:masks) {
            if(!(mask&group))continue;
            const auto& from=donor.position.tiles.at(t);
            auto& to=board.tiles.at(t);
            require(to.country==from.country,"Owner changed");
            to.unit=from.unit;
            set_guest_country(board,t,from.guest_country);
        }
        validate_territory_order(board);
        require(roster(board)==source_roster && same_random(g,parent),"Changed roster or stream");
        const auto vis=compute_theater_visibility(board,defs,1);
        if(mask==8) require(vis==(side?vb:va),"Hidden control leaks to view");
        JointDecisionTrace trace;
        const auto first=runtime::advance_computer_play(g,defs,AiPolicy::enhanced,&trace);
        require(trace.country==1 && trace.round==32 && trace.chosen() && trace.nodes_evaluated<=96 &&
                first.plan && same_random(g,parent),"National decision invalid");
        const auto& d=board.countries.at(1).theater_directives.at(6);
        row("choice",side,mask,trace.info_set_hash,trace.nodes_evaluated,trace.candidates.size(),
            trace.chosen_candidate_id,trace.chosen()->label,trace.chosen()->total_score,d.target,int(d.mission),
            int(first.plan->kind),first.plan->source,first.plan->intermediate,vis==va,vis==vb);
        for(const auto& c:trace.candidates) {
            int task=-1;
            for(const auto& dir:c.directives) if(dir.sector==6)task=dir.target;
            row("candidate",side,mask,c.id,c.label,c.feasible,c.root_visits,c.nodes_evaluated,c.total_score,task);
        }
        return trace;
    };
    std::map<std::pair<int,int>,JointDecisionTrace> traces;
    for(int side:{0,1}) {
        const auto& parent=side?after:before;
        const auto& donor=side?before:after;
        for(int mask:{0,8,1,2,4,3,5,6,7,15}) {
            auto t=inspect(parent,donor,side,mask);
            if(mask==8 || mask==15) {
                const auto& base=traces.at({side,mask-8});
                row("hidden",side,mask,base==t,base.info_set_hash==t.info_set_hash,base.summaries==t.summaries,
                    base.candidates==t.candidates,base.chosen_candidate_id==t.chosen_candidate_id);
            }
            traces.emplace(std::pair{side,mask},std::move(t));
        }
    }
    for(int mask=0;mask<8;++mask) {
        const auto& lhs=traces.at({0,mask});
        const auto& rhs=traces.at({1,7^mask});
        row("cross",mask,lhs==rhs,lhs.info_set_hash==rhs.info_set_hash,lhs.summaries==rhs.summaries,
            lhs.candidates==rhs.candidates,lhs.chosen_candidate_id==rhs.chosen_candidate_id);
    }
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
