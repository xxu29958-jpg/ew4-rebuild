// One conditional first leg for each ETA=1 archived witness, never a new game or policy rollout.
// Input on stdin: game seat opponent attack(1)/city(0) source target, grouped by game.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/attack_action.hpp"
#include "rules/movement_action.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_reachability.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}
struct Task {
    std::string game;
    int seat{}, other{}, attack{}, src{}, dst{};
};

void check(const persistence::SavedGame& save, const CombatDefinitions& defs, const Task& task) {
    const auto& [game, seat, other, attack, src, dst] = task;
    const auto& old = save.state.position;
    const auto visible = compute_theater_visibility(old, defs, seat);
    require(countries_hostile(old, seat, other) && visible.at(src) && old.tiles.at(src).unit &&
            old.tiles.at(src).force_country()==seat, "invalid pair");
    const auto& goal = old.tiles.at(dst);
    const int guard = !visible.at(dst) ? -2 : !goal.unit ? -1 : goal.force_country().value();
    const bool hostile = guard >= 0 && countries_hostile(old, seat, guard);
    if (attack) require(guard == other && hostile, "not a visible opponent");
    else require(goal.country == other && goal.construction && goal.construction->type==0, "not a public city");
    theater_search::ReachabilityCache routes(old, defs, visible, JointSearchConfig{}.reserve_reach_turns);
    const auto& route = attack ? routes.route_attack(src, dst) : routes.route(src, dst);
    require(route.turns==1 && !route.tiles.empty(), "witness drift");
    const int end = route.tiles.back();
    const bool lit = std::all_of(route.tiles.begin(), route.tiles.end(), [&](int t){ return visible.at(t)!=0; });

    auto prepared = save.state;
    prepared.battle.player_won.reset();
    prepared.battle.round_limit = 1000;
    auto& board = prepared.position;
    auto& actor = *board.tiles.at(src).unit;
    const auto& army = defs.armies.at(actor.definition_index);
    begin_unit_turn(actor, defs, board.countries.at(seat), prepared.battle.round);
    const auto search = query_movement(board, defs, src,
        {seat, true, -1, visible, MovementVisibilityMode::restrict_to_visible});
    const auto can_stop = [&](int t){
        return t==src || (actor.movement>0 && actor.morale!=-3 && visible.at(t) &&
            std::find(search.destinations.begin(), search.destinations.end(), t)!=search.destinations.end());
    };
    const auto cmd = commands_unit(board, seat, src);
    std::vector<int> stops;
    const auto consider = [&](int t) {
        if (!cmd || !can_stop(t)) return;
        if (attack && !attack_range_allows(board,defs,src,t,dst)) return;
        if (std::find(stops.begin(),stops.end(),t)==stops.end()) stops.push_back(t);
    };
    // Try the forecast first. For contact, test alternatives until the first legal hit.
    // City claims require an empty visible city and actual ownership change.
    consider(end);
    if (attack) {
        consider(src);
        for (int t:search.destinations) consider(t);
    } else if (guard==-1) consider(dst);
    int tried=0, landed=-1, move=-1, listed=-1, hit=-1, steps=0, claimed=0, ended=0;
    for (int stop:stops) {
        ++tried;
        auto attempt = prepared; // restore all streams and flags for each alternative
        auto& b = attempt.position;
        if (stop!=src) {
            const auto result=execute_movement(b,defs,seat,src,stop,attempt.battle,attempt.battle_random,
                attempt.platform_random,false,&attempt.headquarters,visible);
            move=int(result.status);
            if (result.status!=MovementStatus::applied) continue;
            ended=int(result.battle_ended);
        } else move=-2;
        require(b.tiles.at(stop).unit && b.tiles.at(stop).unit->identity==actor.identity &&
                b.tiles.at(stop).force_country()==seat,"formation lost");
        landed=stop;
        if (!attack) {
            claimed = stop==dst && b.tiles.at(dst).country==seat;
            if (claimed || guard!=-1) break;
            continue;
        }
        if (ended) continue;
        const auto after=compute_theater_visibility(b,defs,seat);
        const auto allowed=attack_targets(b,defs,stop,after);
        listed=std::find(allowed.begin(),allowed.end(),dst)!=allowed.end();
        if (!listed || !after.at(dst) || !b.tiles.at(dst).unit ||
            b.tiles.at(dst).force_country()!=other || b.tiles.at(dst).unit->identity!=goal.unit->identity) continue;
        const auto result=execute_attack(b,defs,{seat,stop,dst,false,false},attempt.battle,
                                        attempt.headquarters,attempt.battle_random,attempt.platform_random);
        hit=int(result.status);
        if (result.status==AttackStatus::applied) {
            steps=int(result.damage_steps.size());
            require(steps>0, "missing action record");
            break;
        }
    }
    std::cout<<game<<'\t'<<seat<<'\t'<<other<<'\t'<<attack<<'\t'<<src<<'\t'<<dst<<'\t'<<actor.identity
             <<'\t'<<int(army.category)<<'\t'<<actor.transported<<'\t'<<(board.tiles.at(src).terrain_id==1)
             <<'\t'<<actor.strength<<'\t'<<actor.turns_isolated<<'\t'<<int(actor.morale)<<'\t'<<army.movement
             <<'\t'<<actor.movement<<'\t'<<army.minimum_range<<'\t'<<army.maximum_range
             <<'\t'<<board.grid.distance(src,dst)<<'\t'<<guard<<'\t'<<hostile<<'\t'<<goal.country.value_or(-1)
             <<'\t'<<cmd<<'\t'<<end<<'\t'<<lit<<'\t'<<can_stop(end)<<'\t'<<search.destinations.size()
             <<'\t'<<stops.size()<<'\t'<<tried<<'\t'<<landed<<'\t'<<move<<'\t'<<listed<<'\t'<<hit<<'\t'<<steps
             <<'\t'<<claimed<<'\t'<<ended<<'\t'<<board.grid.width<<'\t'<<board.grid.wrap_east_west
             <<'\t'<<actor.command_sector<<'\t'<<site_sector(board,src)<<'\t'<<site_sector(board,dst)<<'\n';
}
} // namespace

int main(int argc,char** argv) try {
    require(argc>=3, "assets final_save...");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    std::cout<<"game\tseat\tother\tattack\tsrc\tdst\tidentity\tcategory\ttransported\tsea\thp\tisolated\tmorale"
               "\traw\trefreshed\tmin\tmax\tdistance\tguard\thostile\thost\tcommands\tend\tlit\tcan_stop"
               "\tlegal_stops\toptions\ttried\tlanded\tmove\tlisted\thit\tsteps\tclaimed\tended\twidth\twrap"
               "\tcommand_sector\torigin_sector\ttarget_sector\n";
    Task task;
    const auto next=[&](){return bool(std::cin>>task.game>>task.seat>>task.other>>task.attack>>task.src>>task.dst);};
    bool more=next();
    for(int i=2;i<argc;++i) {
        const fs::path file=argv[i];
        const auto name=file.parent_path().filename().string();
        require(more && task.game==name, "input order");
        const auto data=tools::read_file(file);
        const auto save=persistence::decode_game_save(data,content,defs);
        const auto& b=save.state.battle;
        require(save.format_version==29 && b.round==1000 && b.round_limit==999 && b.player_won==false,"archive mismatch");
        do {check(save,defs,task);more=next();} while(more && task.game==name);
        require(persistence::encode_game_save(save.state,save.generation,defs,save.viewport)==data,"input drifted");
    }
    require(!more && std::cin.eof() && std::cout.flush(),"incomplete");
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
