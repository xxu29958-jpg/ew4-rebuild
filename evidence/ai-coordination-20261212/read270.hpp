#pragma once
#include "read269.hpp"
#include "rules/theater_sight_sources.hpp"
#include "algorithms/graph.hpp"

#include <chrono>
#include <stdexcept>

// Exact predecessor of the sight collector. Use it only in the audit target.
namespace ledger270 {
using namespace ew4::rules;
using belief_detail::SightInput;
using Clock = std::chrono::steady_clock;
using View = std::vector<std::uint8_t>;
template<class Country, class Source>
void legacy(const CombatSnapshot& board, const CombatDefinitions& defs, int observer, Country nation, Source source) {
    for (const auto& p : board.countries) {
        const auto id = p.first;
        if (id != observer && !countries_allied(board, observer, id)) continue;
        nation(id);
        auto tiles = p.second.territory_order;
        for (int tile : board.guest_tiles)
            if (board.tiles[tile].guest_country == id) tiles.push_back(tile);
        for (int tile : tiles) {
            const auto& cell = board.tiles[tile];
            int radius = cell.country == id && cell.construction && cell.construction->type != 4
                             ? (id == observer ? 4 : 3)
                             : 0;
            if (cell.unit && cell.force_country() == id) {
                const auto category = defs.armies.at(cell.unit->definition_index).category;
                const bool scout = category == ArmyCategory::cavalry || category == ArmyCategory::navy;
                radius = std::max(radius, scout ? (id == observer ? 6 : 5) : 4);
            }
            source(tile, radius);
        }
    }
}
struct Old {
    std::uint64_t key{};
    int who{-1};
    View view;
    bool read(const CombatSnapshot& board, const CombatDefinitions& defs, int country) {
        auto h=UINT64_C(0x243f6a8885a308d3);
        auto add=[&](std::uint64_t v){h^=v+UINT64_C(0x9e3779b97f4a7c15)+(h<<6)+(h>>2);};
        add(country+1);add(board.grid.width);add(board.grid.height);add(board.grid.wrap_east_west);add(board.tiles.size());
        legacy(board,defs,country,[&](int i){add(std::uint64_t(i)+1000);},
               [&](int i,int r){add((std::uint64_t(i)<<4)|std::uint64_t(r));});
        if(who==country&&key==h&&view.size()==board.tiles.size())return true;
        key=h;
        who=country;
        view=ew4::algorithms::propagate_max<7>(static_cast<int>(board.tiles.size()),[&](auto seed){
            legacy(board,defs,country,[](int){},[&](int i,int r){seed(i,r+1);});
        },[&](int tile,auto visit){for(int v:board.grid.neighbors(tile))visit(v);});
        return false;
    }
};
struct Current {
    SightInput prior,next;
    View view;
    std::uint64_t key{};
    template<class Fingerprint>
    bool read(const CombatSnapshot& board,const CombatDefinitions& defs,int country,Fingerprint fingerprint) {
        next.read(board,defs,country);
        if(next==prior)return true;
        view=next.expand();
        key=fingerprint(next);
        std::swap(prior,next);
        return false;
    }
};
struct Pair { Old a; Current b; };
template<class Fingerprint>
void test(const CombatSnapshot& board,const CombatDefinitions& defs,int country,int round,bool hit,
          const SightInput& kept,const SightInput& spare,std::uint64_t key,const View& view,Fingerprint fingerprint) {
    const int tick=ledger269::pulse;
    const View expected=compute_theater_visibility(board,defs,country);
    if(expected!=view)throw std::runtime_error("wrong power or support");
    auto count=kept.sources.size();
    std::size_t index=0,countries=0,aliases=0;
    legacy(board,defs,country,[&](int id){
        ++countries;
        const auto token=std::uint64_t(id)+1000;
        const auto power=token%16;
        if(token/16<view.size()&&(power==0||power==3||power==4||power==5||power==6))++aliases;
    },[&](int tile,int radius){
        if(kept.sources.at(index++)!=SightInput::Source{tile,radius})throw std::runtime_error("source changed");
    });
    if(index!=count)throw std::runtime_error("source count changed");
    const auto capacity=kept.sources.capacity()+spare.sources.capacity();
    std::fprintf(stderr,"S %d %d %d %d 1 %zu %zu %zu %zu %zu %zu\n",tick,country,round,int(hit),countries,
                 aliases,count,capacity,sizeof(SightInput),sizeof(SightInput::Source));

    // Six complete paired scans. No copy of a planning state is advanced.
    static std::array<Pair,6> trials;
    for(int i=0;i<6;++i){
        auto& p=trials[i];
        for(int j=0;j<2;++j){
            auto fresh=j!=((tick+i)%2);
            auto start=Clock::now();
            bool reuse=fresh?p.b.read(board,defs,country,fingerprint):p.a.read(board,defs,country);
            auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            if(fresh&&(p.b.key!=key||reuse!=hit||p.b.view!=expected))throw std::runtime_error("mismatched timing arm");
            std::fprintf(stderr,"T %d %d %d %d %d %lld\n",tick,i,int(fresh),int(reuse),
                         int((fresh?p.b.view:p.a.view)==expected),static_cast<long long>(elapsed));
        }
    }
}
} // namespace ledger270
