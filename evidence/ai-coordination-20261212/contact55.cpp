// Cross-section of the 23 R1000 archives. No player or AI action is requested.
// Write tables to a fresh folder. Compute offline distances only AFTER the view-based report.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_connectivity.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_reachability.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
constexpr int unset = std::numeric_limits<int>::max();
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
int known(int value) { return value == unset ? -1 : value; }
std::string read_text(const fs::path& file) {
    const auto bytes = tools::read_file(file);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

struct Tables {
    std::ofstream states, official, offline, tasks;
    explicit Tables(const fs::path& folder)
        : states(folder / "contact55-states.tsv"), official(folder / "contact55-views.tsv"),
          offline(folder / "contact55-offline.tsv"), tasks(folder / "contact55-orders.tsv") {
        states << "game\tseat\talive\tai\tunits\tfield\tships\tembarked\tfort\tcities\twar\tfront\tmission"
                  "\tissued\treviewed\tstalled\tcontacts\tdirectives\treserves\tsent\n";
        official << "game\tseat\tother\tpublic_cities\tcities_in_sight\tseen_units\tseen_nearest"
                    "\tattack_radius\tattack_eta\tattacker\tfoe\tcity_nearest\tland_link\tcity_radius"
                    "\tcity_eta\tcity_from\tcity_target\tin_range\tclose_visible\n";
        tasks << "game\tseat\tsector\tkind\ttarget\towner\tvisible\tcommitted\treviewed\treserve"
                 "\tdeparted\tsource\tsteps\teta\tfront\tcategory\ttransported\n";
        offline << "game\tseat\tother\tdistance\torigin\topponent\tarmed_target\tfield_distance\tfrontier\n";
    }
};

void visit(const CombatSnapshot& b, const CombatDefinitions& defs, const std::string& game, int seat,
           const std::map<int,bool>& alive, const TheaterConnectivity& topology, Tables& out) {
    const auto& nation=b.countries.at(seat);
    const auto visible=compute_theater_visibility(b,defs,seat);
    const auto own=formation_tiles(b,seat);
    std::vector<int> mobile;
    std::map<std::uint64_t,int> origin;
    int fixed=0, ships=0, afloat=0, towns=0;
    for(int src:own) {
        const auto& c=b.tiles.at(src);
        require(c.unit && c.force_country()==seat,"formation ownership");
        const auto& u=*c.unit;
        const auto cat=defs.armies.at(u.definition_index).category;
        require(origin.emplace(u.identity,src).second, "identity collision");
        if(cat==ArmyCategory::fort) { ++fixed; continue; }
        if(cat==ArmyCategory::navy) ++ships;
        if(u.transported) ++afloat;
        mobile.push_back(src);
    }
    for (int id:nation.territory_order) {
        const auto& c=b.tiles.at(id);
        if(c.country==seat && c.construction && c.construction->type==0) ++towns;
    }
    const int horizon=JointSearchConfig{}.reserve_reach_turns;
    require(horizon==4, "horizon changed");
    theater_search::ReachabilityCache queries(b,defs,visible,horizon);
    const auto& f=nation.front;
    int assigned=0,departed=0;
    for (const auto& [zone,d]:nation.theater_directives) {
        if(d.target<0 || d.target>=b.grid.tile_count()) continue;
        const auto& t=b.tiles.at(d.target);
        const auto emit=[&](std::uint64_t uid) {
            const auto it=origin.find(uid);
            const int src=it==origin.end()?-1:it->second;
            const auto s=d.reserve_departures.find(uid);
            const int when=s==d.reserve_departures.end()?-1:s->second;
            const int eta=src<0 ? -1 : queries.reserve_arrival_turns(src,d.target);
            const auto* u=src<0 ? nullptr : &b.tiles.at(src).unit.value();
            out.tasks<<game<<'\t'<<seat<<'\t'<<zone<<'\t'<<int(d.mission)<<'\t'<<d.target
                     <<'\t'<<t.country.value_or(-1)<<'\t'<<is_tile_directly_visible(b,visible,d.target)
                     <<'\t'<<d.committed_round<<'\t'<<d.reviewed_round<<'\t'<<uid
                     <<'\t'<<when<<'\t'<<src<<'\t'<<(src<0?-1:b.grid.distance(src,d.target))
                     <<'\t'<<eta<<'\t'<<(d.target==f.target && zone==f.sector)
                     <<'\t'<<(u?int(defs.armies.at(u->definition_index).category):-1)
                     <<'\t'<<(u?int(u->transported):-1)<<'\n';
            if(uid) { ++assigned; departed+=when>=0; }
        };
        if (d.assigned_reserves.empty()) emit(0);
        else for(auto uid:d.assigned_reserves) emit(uid);
    }

    int wars=0;
    if(alive.at(seat)) for(const auto& [other,live]:alive) {
        if(!live || !countries_hostile(b,seat,other)) continue;
        ++wars;
        int near_town=unset, near_unit=unset, unit_eta=99, city_eta=99;
        int unit_src=-1, unit_dst=-1, city_src=-1, city_dst=-1;
        int found=0, in_range=0, observed=0, city_count=0, seen_city=0;
        bool linked=false, city_radius=false, unit_radius=false;
        for(int tile:territory_and_posts(b,other)) {
            const auto& c=b.tiles.at(tile);
            const bool seen=is_tile_directly_visible(b,visible,tile);
            const bool city=c.country==other && c.construction && c.construction->type==0;
            const bool enemy=seen && c.unit && c.force_country()==other;
            if(!enemy && !city) continue;
            found+=enemy;
            city_count+=city;
            seen_city+=city && seen;
            for(int src:mobile) {
                const auto& u=b.tiles.at(src).unit.value();
                const auto& a=defs.armies.at(u.definition_index);
                const auto dist=b.grid.distance(src,tile);
                if(enemy) {
                    near_unit=std::min(near_unit,dist);
                    in_range+=(dist>=a.minimum_range && dist<=a.maximum_range);
                    observed+=dist<=2;
                    if(unit_eta>1 && !queries.beyond_march_radius(src,tile)) {
                        unit_radius=true;
                        const int eta=queries.route_attack(src,tile).turns;
                        if(eta<unit_eta) {unit_src=src;unit_dst=tile;unit_eta=eta;}
                    }
                }
                if(!city || a.category==ArmyCategory::navy) continue;
                near_town=std::min(near_town,dist);
                linked|=!u.transported && topology.land.at(src)>=0 && topology.land.at(src)==topology.land.at(tile);
                if(city_eta>1 && !queries.beyond_march_radius(src,tile)) {
                    city_radius=true;
                    const int eta=queries.route(src,tile).turns;
                    if(eta<city_eta) {city_src=src;city_dst=tile;city_eta=eta;}
                }
            }
        }
        out.official<<game<<'\t'<<seat<<'\t'<<other<<'\t'<<city_count<<'\t'<<seen_city
                    <<'\t'<<found<<'\t'<<known(near_unit)<<'\t'<<unit_radius<<'\t'<<unit_eta
                    <<'\t'<<unit_src<<'\t'<<unit_dst<<'\t'<<known(near_town)<<'\t'<<linked
                    <<'\t'<<city_radius<<'\t'<<city_eta<<'\t'<<city_src<<'\t'<<city_dst
                    <<'\t'<<in_range<<'\t'<<observed<<'\n';
    }
    out.states<<game<<'\t'<<seat<<'\t'<<alive.at(seat)<<'\t'<<nation.ai_controlled<<'\t'<<own.size()
              <<'\t'<<mobile.size()-ships<<'\t'<<ships<<'\t'<<afloat<<'\t'<<fixed<<'\t'<<towns<<'\t'<<wars
              <<'\t'<<f.target<<'\t'<<int(f.mission)<<'\t'<<f.issued_round<<'\t'<<f.reviewed_round
              <<'\t'<<f.stalled<<'\t'<<nation.observed_contacts.size()<<'\t'<<nation.theater_directives.size()
              <<'\t'<<assigned<<'\t'<<departed<<'\n';
}

void distance_only(const CombatSnapshot& b,const CombatDefinitions& defs,const std::string& game,
                   const std::map<int,bool>& alive,Tables& out) {
    // Retrospective comparison only. No shared planning context, queries or decisions.
    std::map<int,std::vector<int>> troops;
    for(const auto& [seat,live]:alive) if(live) troops[seat]=formation_tiles(b,seat);
    for(const auto& [seat,ours]:troops) for(const auto& [other,theirs]:troops) {
        if(!countries_hostile(b,seat,other))continue;
        int dist=unset,src=-1,dst=-1,field=unset,close=0;
        for(int a:ours) {
            const auto& x=defs.armies.at(b.tiles.at(a).unit->definition_index);
            if(x.category==ArmyCategory::fort) continue;
            for(int c:theirs) {
                const int n=b.grid.distance(a,c);
                if(n<dist) {dist=n;src=a;dst=c;}
                if(n<=2)++close;
                if(x.category!=ArmyCategory::navy)field=std::min(field,n);
            }
        }
        out.offline<<game<<'\t'<<seat<<'\t'<<other<<'\t'<<known(dist)<<'\t'<<src<<'\t'<<dst
                   <<'\t'<<theirs.size()<<'\t'<<known(field)<<'\t'<<close<<'\n';
    }
}
void inspect(const fs::path& file,const CombatDefinitions& defs,const std::string& content,Tables& out) {
    const auto data=tools::read_file(file);
    const auto save=persistence::decode_game_save(data,content,defs);
    const auto& state=save.state;
    const auto& b=state.position;
    require(save.format_version==29 && state.battle.round_limit==999 && state.battle.round==1000 &&
            state.battle.player_won==false && b.countries.size()==32 && b.city_industry,"archive type");
    const auto name=file.parent_path().filename().string();
    std::map<int,bool> alive;
    for(const auto& [seat,nation]:b.countries) {
        (void)nation;
        alive.emplace(seat,!country_is_defeated(b,seat));
    }
    const auto map=theater_connectivity(b);
    for(const auto& [seat,nation]:b.countries) {
        (void)nation;
        visit(b,defs,name,seat,alive,*map,out);
    }
    distance_only(b,defs,name,alive,out);
    require(persistence::encode_game_save(state,save.generation,defs,save.viewport)==data,"archive drifted");
    std::cerr<<name<<" OK\n";
}
} // namespace
int main(int argc,char** argv) try {
    require(argc>=4, "assets new_output_dir final_save...");
    const fs::path assets=argv[1];
    std::istringstream catalog(read_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(catalog).definitions;
    const auto content=read_text(assets/"content-id.txt");
    require(fs::create_directory(argv[2]),"use a fresh destination");
    Tables out(argv[2]);
    for(int i=3;i<argc;++i) inspect(argv[i],defs,content,out);
    require(out.states.flush() && out.official.flush() && out.offline.flush() && out.tasks.flush(),"write failed");
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
