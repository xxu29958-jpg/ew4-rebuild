#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_belief.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace fs=std::filesystem;
using namespace ew4;
using namespace rules;

namespace {
std::string text(const fs::path& path) {
    const auto b=tools::read_file(path);
    return {reinterpret_cast<const char*>(b.data()),b.size()};
}
}

int main(int argc,char**argv) try {
    if(argc<3) throw std::invalid_argument("assets and checkpoints");
    const fs::path assets=argv[1];
    const auto id=text(assets/"content-id.txt");
    std::istringstream in(text(assets/"combat-catalog.txt"));
    const auto defs=content::read_combat_catalog(in).definitions;
    for(int i=2;i<argc;++i){
        const auto file=fs::path(argv[i]);
        const auto raw=tools::read_file(file);
        const auto snap=persistence::decode_game_save(raw,id,defs);
        const auto& g=snap.state;
        const auto& b=g.position;
        const auto tag=file.stem().string();
        std::cout<<"checkpoint\t"<<tag<<'\t'<<snap.format_version<<'\t'<<snap.generation<<'\t'<<g.battle.round
                 <<'\t'<<g.turn.current_country<<'\t'<<b.player_sector<<'\t'<<b.delegated_turn
                 <<'\t'<<int(g.turn.prompt)<<'\t'<<g.ai.submitted.has_value()<<'\t'<<g.battle.round_limit<<'\n';
        for (const int actor:{0,2,14}) {
            const auto& n=b.countries.at(actor);
            auto remainder=n.resources;
            const auto vis=compute_theater_visibility(b,defs,actor);
            for(const auto& [area,balance]:n.sector_budgets) {
                remainder.money-=balance.money;
                remainder.industry-=balance.industry;
                std::cout<<"sector\t"<<tag<<'\t'<<actor<<'\t'<<area<<'\t'<<balance.money<<'\t'<<balance.industry<<'\n';
            }
            std::cout<<"nation\t"<<tag<<'\t'<<actor<<'\t'<<n.name<<'\t'<<n.resources.money<<'\t'<<n.resources.industry
                     <<'\t'<<n.resources.food<<'\t'<<n.support_sector<<'\t'<<n.support_grant.money<<'\t'<<n.support_grant.industry
                     <<'\t'<<remainder.money<<'\t'<<remainder.industry<<'\t'<<n.observed_contacts.size()<<'\n';
            for(const auto& [area,o]:n.theater_directives) {
                for(auto uid:o.assigned_reserves)
                    std::cout<<"order\t"<<tag<<'\t'<<actor<<'\t'<<area<<'\t'<<int(o.mission)<<'\t'<<o.target
                             <<'\t'<<o.committed_round<<'\t'<<o.reviewed_round<<'\t'<<uid<<'\t'
                             <<(o.reserve_departures.contains(uid)?o.reserve_departures.at(uid):-1)<<'\t'<<o.lead_commander_id<<'\n';
            }
            for(auto pos:formation_tiles(b,actor)) {
                const auto& u=*b.tiles.at(pos).unit;
                std::cout<<"unit\t"<<tag<<'\t'<<actor<<'\t'<<u.identity<<'\t'<<pos<<'\t'<<u.command_sector<<'\t'<<u.strength
                         <<'\t'<<u.turns_isolated<<'\t'<<u.movement<<'\t'<<u.supply_cost<<'\t'<<u.industrial_replacements<<'\t'<<u.maximum_strength<<'\n';
            }
            for(int site:{6149,6165,6578,6795,6796,6797,6798,6799,6801,7013,7014,7015,7017,7230,7231,7233,7446,7683,8314}) {
                std::cout<<"sight\t"<<tag<<'\t'<<actor<<'\t'<<site<<'\t'<<(is_tile_directly_visible(b,vis,site));
                if(is_tile_directly_visible(b,vis,site)){
                    const auto& t=b.tiles.at(site);
                    std::cout<<'\t'<<t.country.value_or(-1)<<'\t'<<t.force_country().value_or(-1)<<'\t'
                             <<(t.unit?t.unit->identity:0)<<'\t'<<(t.unit?t.unit->strength:0)<<'\t'
                             <<(t.construction?t.construction->type:-1)<<'\t'<<site_sector(b,site);
                }
                std::cout<<'\n';
            }
        }
        if(persistence::encode_game_save(g,snap.generation,defs,snap.viewport)!=raw)
            throw std::runtime_error("failed lossless validation");
    }
}catch(const std::exception& err){std::cerr<<err.what()<<'\n';return 1;}
