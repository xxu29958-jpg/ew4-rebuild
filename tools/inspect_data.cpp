#include "reference/battle_data.hpp"
#include "file_bytes.hpp"

#include <iomanip>
#include <iostream>
#include <string_view>

void print_battle(const ew4::reference::BattleData& battle) {
    const auto& h = battle.header;
    std::cout << "Map id: " << h.map_id() << "\nRegion: " << h.origin_x() << ',' << h.origin_y()
              << " size " << h.width() << 'x' << h.height() << '\n';
    for (const auto& country : battle.countries) {
        std::cout << "Country " << std::quoted(country.country_name()) << " army-country "
                  << std::quoted(country.army_country_name()) << " resources " << country.money()
                  << '/' << country.industry() << '/' << country.food()
                  << " control-word " << country.control_word()
                  << " saved-extension " << country.saved_extension.has_value() << '\n';
    }
    std::cout << "Ownership cells: " << battle.ownership.size()
              << "\nTile overlays: " << battle.tile_overlays.size()
              << "\nArmies: " << battle.armies.size()
              << "\nTile states: " << battle.tile_states.size()
              << "\nItem stores (116 bytes): " << battle.item_store_records.size()
              << "\nOther records (108/44): " << battle.unresolved_108.size() << '/' << battle.unresolved_44.size() << '\n';
    for (const auto& army : battle.armies) {
        std::cout << "Army tile=" << army.tile_id() << " type=" << int(army.type_index())
                  << " grade=" << int(army.grade()) << " stored-strength=" << army.stored_strength()
                  << '/' << army.stored_max_strength() << " commander=" << army.commander_id() << '\n';
    }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: ew4-data <btl|save|map> <reference file>\n";
        return 2;
    }
    try {
        const std::string_view kind(argv[1]);
        const auto bytes = ew4::tools::read_file(argv[2]);
        std::cout << "Read-only structural evidence; unresolved fields retained; no runtime state restoration\n";
        if (kind == "btl") {
            print_battle(ew4::reference::read_battle_data(bytes, ew4::reference::PayloadKind::scenario));
        } else if (kind == "save") {
            const auto saved = ew4::reference::read_saved_battle(bytes);
            std::cout << "Save mode: " << saved.header.game_mode << "\nRound: " << saved.header.game_round << '\n';
            print_battle(saved.battle);
        } else if (kind == "map") {
            const auto map = ew4::reference::read_world_map(bytes);
            std::cout << "World: " << map.width << 'x' << map.height << "\nCells: " << map.cells.size() << '\n';
        } else {
            throw std::runtime_error("Unknown input kind; use btl, save, or map");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Rejected: " << error.what() << '\n';
        return 1;
    }
}
