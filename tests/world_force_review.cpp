#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/territory.hpp"
#include "rules/card_action.hpp"
#include "rules/unit_turn.hpp"
#include "duel_record.hpp"
#include "runtime/new_game.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>

// The device opens each save through the production menu. Arrange the same
// formations on an empty coast to compare silhouettes at the same map scale.
constexpr std::array roles{0,1,2,3,4,5,6,7,8,9,10,11,12,13,18,19,20,21,14,15,16,17,22};

int find_coast(const ew4::rules::CombatSnapshot& board) {
    const int width=board.grid.width;
    int best=-1, best_score=std::numeric_limits<int>::max();
    for (int row=15;row<board.grid.height-15;++row) {
        for (int col=8;col<width-9;++col) {
            int score=0;
            for (int i=0;i<static_cast<int>(roles.size());++i) {
                const auto& tile=board.tiles[(row+i/6)*width+col+i%6];
                if (!tile.active || tile.unit || tile.construction || tile.installation ||
                    ((tile.terrain_id==1)!=(i>=18)) || (i>=18 && tile.sea_blocked_edges==63)) {
                    score=10000; break;
                }
                score+=(tile.vegetation!=0)+(i<18 && tile.terrain_id!=0);
            }
            if (score<best_score && score<10000) {
                best_score=score;
                best=row*width+col;
            }
        }
    }
    if (best<0) throw std::runtime_error("No empty six-column coast for the force review");
    return best;
}

static void render_states(ew4::runtime::GameState& game,const ew4::rules::CombatDefinitions& defs,
                          const std::filesystem::path& output,bool buildings) {
    using namespace ew4::rules;
    auto& board=game.position;
    int site=-1;
    for (int i:board.countries.at(0).territory_order) {
        const auto& t=board.tiles[i];
        if (t.construction && t.construction->type==0 && t.construction->capital_id<0 && !t.unit &&
            construction_supply(t,defs)>0 && can_play_card(board,defs,0,buildings ? 44 : 0,i)) {site=i;break;}
    }
    if (site<0) throw std::runtime_error("No eligible French town in this opening");
    const int width=board.grid.width;
    ew4::persistence::BattleViewport camera{float((site%width)*64-((site/width)%2==0 ? 32 : 0)),float((site/width-1)*54),1.15f};
    std::ofstream facts(output/"states.tsv");
    facts<<"frame\ttile\tlevel\thp\tmax\n";
    const auto write=[&](const std::string& name) {
        const auto& tile=board.tiles.at(site);
        facts<<name<<'\t'<<site<<'\t'<<tile.construction->level<<'\t'<<(tile.unit ? tile.unit->strength : 0)
             <<'\t'<<(tile.unit ? tile.unit->maximum_strength : 0)<<'\n';
        ew4::tools::write_checkpoint(output/(name+".ew4save"),game,defs,camera);
    };
    if (buildings) {
        write("town");
        if (!execute_card_purchase(board,defs,0,44,site).purchased) throw std::runtime_error("Town upgrade refused");
        write("upgraded-town");
        return;
    }
    if (!execute_card_purchase(board,defs,0,0,site).purchased) throw std::runtime_error("Militia recruitment refused");
    write("full");
    auto& tile=board.tiles.at(site);
    tile.unit->strength=std::max(1,tile.unit->maximum_strength/5);
    tile.unit->attack_blocked=false;
    write("depleted"); // A controlled injury input. Replenishment below is real city supply.
    for (int n=0;tile.unit->strength<tile.unit->maximum_strength;++n) {
        if (n>=100) throw std::runtime_error("City failed to restore its garrison");
        begin_unit_turn(*tile.unit,defs,board.countries.at(0),game.battle.round+n+1);
        finish_tile_turn(board,defs,site,game.battle_random);
    }
    write("replenished");
}

int main(int argc,char** argv) {
    try {
        if (argc<3) throw std::runtime_error("Pass ASSETS OUTPUT [countries... | --losses | --city]");
        const std::filesystem::path assets=argv[1], output=argv[2];
        std::filesystem::create_directories(output);
        std::ifstream definitions(assets/"combat-catalog.txt"), identity(assets/"content-id.txt"), centers(assets/"global/command-centers.txt");
        std::ostringstream content,orders;
        content<<identity.rdbuf(); orders<<centers.rdbuf();
        const auto catalog=ew4::content::read_combat_catalog(definitions);
        const auto read=[&](const auto& file){return ew4::tools::read_file(assets/file);};
        const auto scenario=ew4::content::world_conquest_file;
        const auto first=ew4::content::load_scenario_setup(scenario,0,read);
        const bool components=argc==4 && (std::string_view(argv[3])=="--losses" || std::string_view(argv[3])=="--city");
        if (!components) for (int i=3;i<argc;++i) {
            if (std::none_of(first.countries.begin(),first.countries.end(),[&](const auto& country){return country.country_name()==argv[i];}))
                throw std::runtime_error("Unknown world country: "+std::string(argv[i]));
        }
        const auto world=ew4::reference::read_world_map(read(ew4::content::scenario_map_file(scenario,first.header)));
        int anchor=-1;
        std::ofstream cells(output/"cells.csv");
        cells<<"country,seat,type,tile\n";
        for (int seat=0;seat<static_cast<int>(first.countries.size());++seat) {
            if (argc>3 && !components && std::find(argv+3,argv+argc,first.countries[seat].country_name())==argv+argc) continue;
            const auto opening=ew4::content::load_scenario_setup(scenario,seat,read);
            auto game=ew4::runtime::new_game(opening,world,catalog,content.str(),2,seat,1805);
            ew4::runtime::prepare_world_command(game,orders.str());
            while (game.turn.prompt!=ew4::rules::TurnPrompt::none)
                ew4::rules::acknowledge_turn_prompt(game.position,catalog.definitions,game.battle,game.turn,game.battle_random);
            if (components) {
                render_states(game,catalog.definitions,output,std::string_view(argv[3])=="--city");
                return 0;
            }
            auto& board=game.position;
            const auto& country=board.countries.at(seat);
            const std::string tag=country.name;
            if (country.ai_controlled || game.turn.current_country!=seat) throw std::runtime_error("Incorrect player seat");
            if (anchor<0) anchor=find_coast(board);
            const int width=board.grid.width;
            for (int i=0;i<static_cast<int>(roles.size());++i) {
                const int tile=anchor+(i/6)*width+i%6, type=roles[i];
                if (board.tiles.at(tile).unit) throw std::runtime_error("Would replace an opening unit");
                const auto* profile=ew4::rules::find_army(catalog.definitions,country.army_country_name,type==22 ? 1 : type,0);
                if (!profile) throw std::runtime_error("No equipment definition for "+country.name+" type "+std::to_string(type));
                const auto& army=catalog.definitions.armies.at(profile->definition_index);
                ew4::rules::CombatUnitSnapshot unit{profile->definition_index,army.base_strength,army.base_strength,0,0,0,{}};
                unit.identity=ew4::rules::allocate_unit_identity(board);
                unit.movement=army.movement;
                unit.transported=type==22;
                ew4::rules::change_territory_owner(board,tile,seat);
                board.tiles[tile].unit=unit;
                cells<<country.name<<','<<seat<<','<<type<<','<<tile<<'\n';
            }
            const ew4::persistence::BattleViewport camera{(anchor%width+2.25f)*64,(anchor/width+.45f)*54,1.05f};
            const auto save=ew4::persistence::encode_game_save(game,1,catalog.definitions,camera);
            std::ofstream bank(output/(tag+".ew4save"),std::ios::binary);
            bank.exceptions(std::ios::badbit | std::ios::failbit);
            bank.write(reinterpret_cast<const char*>(save.data()),save.size());
        }
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
