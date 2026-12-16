// Read-only projection audit. The input is KEY PATH SHA256 FLAG per line.
// Flag 1 checks a decision, 2 checks an ended record without simulating it.
#define main capture52_not_run
#include "parents52-capture.cpp"
#undef main
#include "rules/ai_oep_internal.hpp"
#include "rules/unit_turn.hpp"

int main(int argc,char**argv) try {
    if(argc!=3) return 2;
    const fs::path assets=argv[1], folder=argv[2];
    std::istringstream file(read_file_text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(file).definitions;
    const auto cid=read_file_text(assets/"content-id.txt");
    std::cout<<"key\tround\tseat\tversion\tvisible\tcount\tiso\tgear\tcombo\tplus\tminus\tmax\n";
    std::string key,path,hash;
    int enabled;
    while(std::cin>>key>>path>>hash>>enabled) {
        const auto raw=tools::read_file(folder/path);
        if(sha(raw)!=hash) throw std::logic_error("input changed");
        const auto orig=persistence::decode_game_save(raw,cid,defs);
        const auto& g=orig.state;
        const auto& b=g.position;
        const int side=g.turn.current_country;
        const bool audit=enabled==2;
        if(!audit && (g.ai.submitted || g.battle.player_won || g.turn.prompt!=TurnPrompt::none ||
                      orig.format_version!=29 || !computer_turn(b,side))) continue;
        CandidateDecision scope(side, true);
        const auto mask=compute_theater_visibility(b,defs,side);
        int n=0,count=0,iso=0,gear=0,both=0,plus=0,minus=0,peak=0;
        for(int x=0;x<static_cast<int>(b.tiles.size());++x) {
            if(!is_tile_directly_visible(b,mask,x)) continue;
            const auto& tile=b.tiles[x];
            if(!tile.unit) continue;
            const bool own=commands_unit(b,side,x);
            if(!own && !tile_hostile_to(b,side,tile)) continue;
            ++n;
            const auto& u=*tile.unit;
            const int ref=oep_detail::unit_max_movement_value(defs,u);
            const int fresh=refreshed_movement(u,defs);
            auto naked=u;
            naked.equipment=OrdnanceId::none;
            auto supplied=u;
            supplied.turns_isolated=0;
            const bool affects_gear=fresh!=refreshed_movement(naked,defs);
            const bool affects_supply=fresh!=refreshed_movement(supplied,defs);
            gear+=affects_gear;
            iso+=affects_supply;
            both+=affects_gear && affects_supply;
            if(ref==fresh && !affects_gear && !affects_supply) continue;
            count+=(fresh!=ref);
            peak=std::max(peak,std::abs(fresh-ref));
            plus+=fresh>ref;
            minus+=fresh<ref;
            std::cerr<<key<<'\t'<<int(own)<<'\t'<<x<<'\t'<<u.identity<<'\t'<<int(u.equipment)<<'\t'
                     <<u.turns_isolated<<'\t'<<ref<<'\t'<<fresh<<'\t'<<u.movement<<'\n';
        }
        std::cout<<key<<'\t'<<g.battle.round<<'\t'<<side<<'\t'<<orig.format_version<<'\t'<<n<<'\t'<<count
                 <<'\t'<<iso<<'\t'<<gear<<'\t'<<both<<'\t'<<plus<<'\t'<<minus<<'\t'<<peak<<'\n';
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
