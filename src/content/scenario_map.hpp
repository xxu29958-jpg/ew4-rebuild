#pragma once
#include "reference/battle_data.hpp"
#include <string_view>

namespace ew4::content {
inline constexpr char world_conquest_file[] = "world1805-v3.btl";

inline constexpr char theater_conquest_file[] = "world1805-theater.btl";

inline bool world_scenario(std::string_view scenario) {
    return scenario == world_conquest_file || scenario == theater_conquest_file;
}

inline const char* world_asset_directory(std::string_view scenario) {
    if (scenario == theater_conquest_file) return "theater";
    if (scenario == world_conquest_file) return "global";
    throw std::invalid_argument("Expected an 1805 scenario");
}

template<typename Read>
reference::BattleData load_scenario_setup(const std::string& scenario, int player, Read read) {
    auto base = reference::read_battle_data(read(scenario), reference::PayloadKind::scenario);
    if (!world_scenario(scenario)) return base;
    if (player < 0 || static_cast<std::size_t>(player) >= base.countries.size())
        throw std::invalid_argument("Select an 1805 conquest country");
    if (player == 0) return base;
    const auto file = std::string(world_asset_directory(scenario)) + "/1805-" + std::to_string(player) + ".btl";
    auto opening = reference::read_battle_data(read(file), reference::PayloadKind::scenario);
    if (opening.countries.size() != base.countries.size() || opening.header.map_id() != base.header.map_id())
        throw reference::DataFormatError("World conquest opening roster or map mismatch");
    return opening;
}

inline void set_world_domination(reference::BattleData& scenario) {
    if (scenario.header.map_id() != 1805 && scenario.header.map_id() != 3205) throw std::invalid_argument("World conquest scenario required");
    // The classic conquest contract uses the nonzero victory mode for elimination.
    scenario.header.words[11] = 1;
    scenario.header.words[12] = 999;
    for (auto& overlay : scenario.tile_overlays) overlay.raw[10] = std::byte{0};
}

inline const char* scenario_map_file(std::string_view scenario, const reference::BattleHeader& header) {
    if (world_scenario(scenario)) {
        const bool theater = scenario == theater_conquest_file;
        if (header.map_id() != (theater ? 3205 : 1805))
            throw reference::DataFormatError("1805 conquest map ID mismatch");
        return theater ? "theater/world1805.bin" : "global/world1805.bin";
    }
    return reference::classic_world_map_filename(header.map_id());
}
} // namespace ew4::content

