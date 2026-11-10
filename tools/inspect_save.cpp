#include "reference/save_header.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: ew4-inspect <original.sav>\nRead-only header inspection; payload rules remain unverified.\n";
        return 2;
    }
    try {
        std::ifstream input(argv[1], std::ios::binary);
        if (!input) {
            throw std::runtime_error("Cannot open reference save");
        }
        std::array<std::byte, ew4::reference::save_header_size> bytes{};
        input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        const auto count = static_cast<std::size_t>(input.gcount());
        const auto header = ew4::reference::read_save_header(std::span(bytes).first(count));
        const auto end = std::find(header.player_country.begin(), header.player_country.end(), '\0');
        const std::string country(header.player_country.begin(), end);
        const auto& date = header.local_year_month_day_hour_minute;
        // Human-readable output avoids treating untrusted country bytes as JSON syntax.
        std::cout << "Evidence scope: original header only; no gameplay or migration qualification\n"
                  << "Format: " << header.format_version << "\nMode word: " << header.game_mode
                  << "\nCountry: " << std::quoted(country) << "\nRound: " << header.game_round
                  << "\nCollectMedal: " << header.collect_medal
                  << "\nSaved local time: " << date[0] << '-' << date[1] << '-' << date[2]
                  << ' ' << date[3] << ':' << date[4]
                  << "\nCamera: " << header.camera_x << ',' << header.camera_y << ',' << header.camera_scale
                  << "\nCurrent country index: " << header.current_country_index
                  << "\nWarzone word: " << header.warzone_word
                  << "\nSelected battle word: " << header.selected_battle_word << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Reference save rejected: " << error.what() << '\n';
        return 1;
    }
}
