// Read the two pre-wait copies. No action on a diagnostic branch is sent back to the planner.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_oep_internal.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/battle_messages.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace ew4;
using namespace ew4::rules;
int probe_step = 0;
namespace {
void require(bool ok,const char* why) {
    if(!ok) throw std::runtime_error(why);
}
std::string txt(const fs::path& p) {
    const auto x=tools::read_file(p);
    return {reinterpret_cast<const char*>(x.data()),x.size()};
}

void observe_arrivals(const runtime::GameState& state,const CombatDefinitions& defs,
                      int host,int source,int dest,int hit,const std::vector<int>& hostile) {
    const auto& b=state.position;
    int available=0,sight=0,entries=0;
    for (int tile:hostile) {
        const auto& start=b.tiles.at(tile);
        if (!start.unit || !tile_hostile_to(b,host,start)) continue;
        const int owner=start.force_country().value();
        if (!commands_unit(b,owner,tile)) continue;
        CandidateDecision perspective(owner,b.countries.at(owner).ai_controlled);
        auto test=state;
        auto& board=test.position;
        auto& actor=board.tiles.at(tile).unit.value();
        // One refresh only, no side turn, no imputation of future economy or movement by others.
        begin_unit_turn(actor,defs,board.countries.at(owner),test.battle.round + int(owner < host));
        ++available;
        const auto vis=compute_theater_visibility(board,defs,owner);
        if (!is_tile_directly_visible(board,vis,source)) continue;
        ++sight;
        const auto who=actor.identity;
        const auto result=execute_movement(board,defs,owner,tile,source,test.battle,test.battle_random,
                                           test.platform_random,false,&test.headquarters,vis);
        if (result.status==MovementStatus::applied) {
            const auto& there=board.tiles.at(source);
            require(there.unit && there.unit->identity==who,"arrival identity");
            std::cout<<"ARRIVE\t"<<probe_step<<'\t'<<dest<<'\t'<<hit<<'\t'<<owner<<'\t'<<tile<<'\t'<<who
                     <<'\t'<<int(there.country==owner)<<'\t'<<result.path.size()<<'\n';
            entries+=int(there.country==owner);
        }
    }
    std::cout<<"RISK\t"<<probe_step<<'\t'<<dest<<'\t'<<hit<<'\t'<<available<<'\t'<<sight<<'\t'<<entries<<'\n';
}

void probe(const CombatDefinitions& defs,const std::string& id,const fs::path& file,
           const fs::path& next,int source) {
    const auto bytes=tools::read_file(file);
    const auto snap=persistence::decode_game_save(bytes,id,defs);
    const auto& initial=snap.state;
    const auto& board=initial.position;
    constexpr int host=25;
    require(snap.format_version==29 && initial.turn.current_country==host && initial.battle.round==2 &&
            !initial.ai.submitted && !initial.ai.followup && !initial.battle.player_won,"wrong root");
    const auto& cell=board.tiles.at(source);
    require(commands_unit(board,host,source) && cell.unit && cell.unit->identity==(probe_step==428?141u:143u),
            "wrong unit");
    auto observed=initial;
    const auto tick=runtime::advance_computer_play(observed,defs,AiPolicy::enhanced);
    require(tick.status==AiTickStatus::waited && tick.plan && tick.plan->source==source,"not the same wait");
    const auto end=persistence::decode_game_save(tools::read_file(next),id,defs);
    require(observed==end.state,"instrumented state changed");
    CandidateDecision scope(host,true);
    const auto vis=compute_theater_visibility(board,defs,host);
    std::vector<int> hostile;
    for(int tile=0;tile<int(board.tiles.size());++tile) {
        if (!is_tile_directly_visible(board,vis,tile)) continue;
        const auto& v=board.tiles.at(tile);
        if (v.active && v.unit && tile_hostile_to(board,host,v)) hostile.push_back(tile);
    }
    std::cout<<"ROOT\t"<<probe_step<<'\t'<<source<<'\t'<<cell.unit->identity<<'\t'<<cell.country.value_or(-1)
             <<'\t'<<(cell.construction?cell.construction->type:-1)<<'\t'<<(cell.construction?cell.construction->level:-1)
             <<'\t'<<(cell.construction?cell.construction->capital_id:-1)<<'\t'<<int(cell.objective)
             <<'\t'<<city_entry_threatened(board,defs,source,vis)<<'\t'<<reserve_ai_garrison(board,defs,source,true,vis)
             <<'\t'<<hostile.size()<<'\t'<<(observed==end.state)<<'\n';
    observe_arrivals(initial,defs,host,source,source,-1,hostile);
    const auto moves=query_movement(board,defs,source,{host,true,-1,vis,MovementVisibilityMode::restrict_to_visible});
    for(int dst:moves.destinations) {
        if(dst==source || board.tiles.at(dst).unit) continue;
        auto moved=initial;
        const auto result=execute_movement(moved.position,defs,host,source,dst,moved.battle,moved.battle_random,
                                           moved.platform_random,false,&moved.headquarters,vis);
        require(result.status==MovementStatus::applied && moved.position.tiles.at(dst).unit &&
                moved.position.tiles.at(dst).unit->identity==cell.unit->identity &&
                !moved.position.tiles.at(source).unit,"movement mismatch");
        observe_arrivals(moved,defs,host,source,dst,-1,hostile);
        if(probe_step==429 && dst==16331) {
            const int target=15900;
            const auto after_vis=compute_theater_visibility(moved.position,defs,host);
            require(is_tile_directly_visible(moved.position,after_vis,target),"attack visibility");
            auto& target_tile=moved.position.tiles.at(target);
            const int hp=target_tile.unit.value().strength;
            const auto attack=execute_attack(moved.position,defs,{host,dst,target},moved.battle,
                                             moved.headquarters,moved.battle_random,moved.platform_random);
            require(attack.status==AttackStatus::applied,"attack failed");
            const auto& own=moved.position.tiles.at(dst);
            const auto& foe=moved.position.tiles.at(target);
            std::cout<<"HIT\t"<<probe_step<<'\t'<<dst<<'\t'<<target<<'\t'<<cell.unit->strength<<'\t'
                     <<(own.unit?own.unit->strength:0)<<'\t'<<hp<<'\t'<<(foe.unit?foe.unit->strength:0)<<'\n';
            observe_arrivals(moved,defs,host,source,dst,target,hostile);
        }
    }
    require(persistence::encode_game_save(initial,snap.generation,defs,snap.viewport)==bytes,"input drift");
}
}
int main(int argc,char** argv) try {
    require(argc==5,"assets pre428 pre429 post429");
    const fs::path root=argv[1];
    std::istringstream in(txt(root/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(in).definitions;
    const auto id=txt(root/"content-id.txt");
    probe_step=428;
    probe(defs,id,argv[2],argv[3],16332);
    probe_step=429;
    probe(defs,id,argv[3],argv[4],16547);
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
