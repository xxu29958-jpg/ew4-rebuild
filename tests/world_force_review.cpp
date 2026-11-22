#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/territory.hpp"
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

int main(int argc,char** argv) {
    try {
        if (argc!=3) throw std::runtime_error("Pass an APK assets directory and an output directory");
        const std::filesystem::path assets=argv[1], output=argv[2];
        std::filesystem::create_directories(output);
        std::ifstream definitions(assets/"combat-catalog.txt"), identity(assets/"content-id.txt"), centers(assets/"global/command-centers.txt");
        std::ostringstream content,orders;
        content<<identity.rdbuf(); orders<<centers.rdbuf();
        const auto catalog=ew4::content::read_combat_catalog(definitions);
        const auto read=[&](const auto& file){return ew4::tools::read_file(assets/file);};
        const auto scenario=ew4::content::world_conquest_file;
        const auto first=ew4::content::load_scenario_setup(scenario,0,read);
        const auto world=ew4::reference::read_world_map(read(ew4::content::scenario_map_file(scenario,first.header)));
        int anchor=-1;
        std::ofstream cells(output/"cells.csv");
        cells<<"country,seat,type,tile\n";
        for (int seat=0;seat<static_cast<int>(first.countries.size());++seat) {
            const auto opening=ew4::content::load_scenario_setup(scenario,seat,read);
            auto game=ew4::runtime::new_game(opening,world,catalog,content.str(),2,seat,1805);
            ew4::runtime::prepare_world_command(game,orders.str());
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
            while (game.turn.prompt!=ew4::rules::TurnPrompt::none)
                ew4::rules::acknowledge_turn_prompt(board,catalog.definitions,game.battle,game.turn,game.battle_random);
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
