// Build with the candidate library and tests on the include path.
// stdin: group (bit 0 wrap, bit 1 free steps) and uint64 seed.
#define main suite235
#include "oep_tactics_test.cpp"
#undef main
#include <random>

namespace {
void experiment(int group, std::uint64_t seed) {
    using namespace oep_detail;
    std::mt19937_64 random(seed);
    const auto draw = [&](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
    const int zero = (group >> 1) & 1;
    auto defs = make_defs();
    defs.terrain_movement[0] = 1 + draw(3) - zero;
    const CandidateDecision active(0, true);
    auto original = make_board(13, 5, true);
    auto& b = original.pos;
    b.grid.wrap_east_west = (group & 1) != 0;
    constexpr int source = 27, goal = 34;
    std::array<int,3> stops{goal,30,43};
    if (group & 1) stops = {36, 28, 41};
    for (int id=0; id<b.grid.tile_count(); ++id) {
        auto& t=b.tiles[id];
        t.active=draw(10)>0;
        t.terrain_id=draw(5)>0 ? 0 : 3;
        t.movement_cost=1+draw(4)-zero;
        t.river_edges=static_cast<std::uint8_t>(draw(3) ? 0 : 1<<draw(6));
        t.bridge_edges[0]=draw(3) ? std::uint8_t{} : t.river_edges;
        change_territory_owner(b,id,draw(8)<3 ? 1 : 0);
    }
    for (int id : {0, source, stops[0], stops[1], stops[2]}) {
        auto& t=b.tiles[id];
        t.active=true;
        change_territory_owner(b,id,id==0 ? 1 : 0);
    }
    // Sustain each party regardless of moves. No defeat/secondary capture.
    b.tiles[0].unit=make_unit(b,defs,0,100);
    b.tiles[0].unit->morale=-3;
    b.tiles[source].construction=ConstructionSnapshot{0,1};
    ClusterContext c{};
    c.board=&b;
    c.defs=&defs;
    c.grid=b.grid;
    c.country=0;
    c.theater_rollout=true;
    c.inf_move_cost=defs.terrain_movement.at(0);
    auto& st=c.initial_state;
    st.tile_count=b.grid.tile_count();
    for (int i=0;i<st.tile_count;++i) {
        c.tile_map.insert(i,static_cast<std::int8_t>(i));
        c.observed[i]=true;
        auto& t=st.tiles[i];
        t.world_tile=i;
        t.owner_side=b.tiles[i].country==0 ? 1 : 2;
        t.nbr.fill(-1);
    }
    for (int id:stops) {
        const auto f=static_cast<std::int8_t>(st.friendly_count++);
        auto& t=b.tiles[id];
        t.unit=make_unit(b,defs,f && draw(2) ? 2 : 0,100);
        if (f) t.unit->movement=1+draw(7);
        else t.unit->turns_isolated=2;
        st.friendlies[f]=make_sim_unit(b,defs,id,static_cast<std::int8_t>(id),*t.unit,0,true,false,true);
        st.tiles[id].occupant_side=1;
        st.tiles[id].occupant_slot=f;
    }
    auto live=original;
    auto state=st;
    SupplyMemo memo{};
    int moved=0, expanded=0, edges=0;
    const int leader=1+draw(2);
    const auto visibility=std::vector<std::uint8_t>(b.tiles.size(),1);
    for (int n=0;n<3;++n) {
        if (n) {
            const auto actor=static_cast<std::int8_t>(n==1 ? leader : 3-leader);
            const auto origin=stops[actor];
            const auto targets=query_movement(live.pos,defs,origin,{0,true,-1,visibility}).destinations;
            if (!targets.empty()) {
                const int dest=targets[draw(static_cast<int>(targets.size()))];
                const auto move=execute_movement(live.pos,defs,0,origin,dest,live.battle,live.battle_rng,
                                                 live.platform_rng,true,&live.hq,visibility);
                check(move.status==MovementStatus::applied,"route refused");
                check(sim_execute_move(c,state,1,actor,static_cast<std::int8_t>(dest)),"landing refused");
                ++moved;
                edges+=static_cast<int>(move.path.size())-1;
                for (const auto& t:move.territory_changes) expanded+=t.tile!=dest;
            }
        }
        auto oracle=live.pos;
        settle_theater_support(oracle,defs,0);
        const auto& real=oracle.tiles[stops[0]].unit.value();
        LocalClusterState cached{}, fresh{};
        prepare_opponent_state(c,state,cached,&memo);
        prepare_opponent_state(c,state,fresh,nullptr);
        check(fresh==cached,"stale memo");
        const int forecast=cached.friendlies[0].max_movement;
        const bool denied=forecast==state.friendlies[0].isolated_reset;
        check(!denied || (real.supply_cost<0 && forecast==refreshed_movement(real,defs)),"false denial");
        check(denied || forecast==state.friendlies[0].max_movement,"invalid projection");
        // A hidden ship flag may never change the observer's restored movement.
        // Mutate only a disconnected, unobserved open sea marker.
        auto altered=b;
        auto alternate=c;
        alternate.observed[0]=false;
        alternate.board=&altered;
        altered.tiles[0].terrain_id=1;
        altered.tiles[0].active=false;
        prepare_opponent_state(alternate,state,fresh,nullptr);
        altered.tiles[0].country=0;
        prepare_opponent_state(alternate,state,cached,nullptr);
        check(fresh==cached,"hidden marker");
        std::cout<<group<<'\t'<<n<<'\t'<<moved<<'\t'<<edges<<'\t'<<expanded<<'\t'
                 <<denied<<'\t'<<real.supply_cost<<'\n';
    }
}
}
int main() try {
    static_assert(CandidateDecision::built);
    int group;
    std::uint64_t seed;
    while(std::cin>>group>>seed)experiment(group,seed);
    return std::cin.eof()?0:1;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 2;
}
