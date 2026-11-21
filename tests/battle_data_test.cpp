#include "reference/battle_data.hpp"

#include <algorithm>
#include <iostream>
#include <string_view>

namespace {
using namespace ew4::reference;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void word(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.at(offset + i) = std::byte((value >> (i * 8)) & 255);
}

template<class Action>
void reject(Action action, std::string_view reason) {
    try {
        action();
    } catch (const DataFormatError& error) {
        require(std::string_view(error.what()).find(reason) != std::string_view::npos,
                "Rejected input for an unexpected reason");
        return;
    }
    throw std::runtime_error("Malformed input accepted");
}

// Hand-built boundary fixture, not an asserted gameplay state. One of each section
// makes swaps observable; actual behavioral expectations live in the corpus test.
std::vector<std::byte> fixture(bool saved) {
    std::vector<std::byte> bytes(72);
    const std::array<std::uint32_t, 18> header{2,1,0,0,1,1,1,1,1,1,1,0xdeadbeef,22,8,1,24,1,0xfedcba98};
    for (std::size_t i = 0; i < header.size(); ++i) word(bytes, i * 4, header[i]);
    std::vector<std::byte> country(180, std::byte{0xcd});
    word(country, 0, 306);
    word(country, 4, 117);
    word(country, 8, 239);
    word(country, 12, 0);
    country[24] = std::byte{'f'};
    country[25] = std::byte{'r'};
    country[26] = std::byte{'a'};
    country[27] = std::byte{0};
    country[40] = std::byte{'f'};
    country[41] = std::byte{'r'};
    country[42] = std::byte{'a'};
    country[43] = std::byte{0};
    bytes.insert(bytes.end(), country.begin(), country.end());
    if (saved) bytes.insert(bytes.end(), 248, std::byte{0x5a});
    bytes.push_back(std::byte{0xff});
    std::vector<std::byte> overlay(16, std::byte{0xa1});
    overlay[0] = overlay[1] = std::byte{0};
    bytes.insert(bytes.end(), overlay.begin(), overlay.end());
    std::vector<std::byte> army(32, std::byte{0xb2});
    army[0] = army[1] = std::byte{0};
    army[2] = std::byte{15};
    army[3] = std::byte{0};
    army[4] = std::byte{183};
    army[5] = std::byte{0};
    army[6] = std::byte{216};
    army[7] = std::byte{0};
    army[16] = std::byte{0x61};
    army[17] = std::byte{0x09};
    bytes.insert(bytes.end(), army.begin(), army.end());
    bytes.insert(bytes.end(), 4, std::byte{0});
    bytes.insert(bytes.end(), 4, std::byte{0xc3});
    bytes.insert(bytes.end(), 116, std::byte{0xd4});
    bytes.insert(bytes.end(), 108, std::byte{0xe5});
    bytes.insert(bytes.end(), 44, std::byte{0xf6});
    return bytes;
}

void payload_tests() {
    for (const bool saved : {false, true}) {
        const auto kind = saved ? PayloadKind::saved_game : PayloadKind::scenario;
        const auto bytes = fixture(saved);
        const auto battle = read_battle_data(bytes, kind);
        require(battle.countries.size() == 1 && battle.armies.size() == 1, "Section counts incorrect");
        const auto& country = battle.countries[0];
        require(country.money() == 306 && country.industry() == 117 && country.food() == 239, "Resource decode incorrect");
        require(country.country_name() == "fra" && country.army_country_name() == "fra", "Country labels incorrect");
        require(country.saved_extension.has_value() == saved && country.base.back() == std::byte{0xcd}, "Country raw bytes lost");
        if (saved) require(country.saved_extension->back() == std::byte{0x5a}, "Save extension lost");
        require(battle.ownership == std::vector<std::int8_t>{-1}, "Signed owner sentinel lost");
        require(battle.armies[0].stored_strength() == 183 && battle.armies[0].stored_max_strength() == 216
                && battle.armies[0].commander_id() == 2401, "Army fields incorrect");
        require(battle.tile_overlays[0].raw.back() == std::byte{0xa1}
                && battle.armies[0].raw.back() == std::byte{0xb2}
                && battle.tile_states[0].raw.back() == std::byte{0xc3}, "Known sections reordered or truncated");
        require(std::all_of(battle.item_store_records[0].begin(), battle.item_store_records[0].end(), [](auto b){ return b == std::byte{0xd4}; })
                && std::all_of(battle.unresolved_108[0].begin(), battle.unresolved_108[0].end(), [](auto b){ return b == std::byte{0xe5}; })
                && std::all_of(battle.unresolved_44[0].begin(), battle.unresolved_44[0].end(), [](auto b){ return b == std::byte{0xf6}; }),
                "Unresolved records must retain every byte and their section order");
        require(static_cast<std::uint32_t>(battle.header.words[11]) == 0xdeadbeef
                && static_cast<std::uint32_t>(battle.header.words[17]) == 0xfedcba98, "Unresolved header words lost");
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            reject([&]{ read_battle_data(std::span(bytes).first(n), kind); }, n < 72 ? "Truncated" : "length mismatch");
        }
        auto corrupt = bytes;
        corrupt.push_back(std::byte{0});
        reject([&]{ read_battle_data(corrupt, kind); }, "length mismatch");
        reject([&]{ read_battle_data(bytes, saved ? PayloadKind::scenario : PayloadKind::saved_game); }, "length mismatch");
        for (const int index : {4,5,6,7,8,9,10,14,16}) {
            corrupt = bytes;
            word(corrupt, index * 4, 0xffffffff);
            reject([&]{ read_battle_data(corrupt, kind); }, "Negative");
            corrupt = bytes;
            word(corrupt, index * 4, 0x7fffffff);
            reject([&]{ read_battle_data(corrupt, kind); }, "length mismatch");
        }
        corrupt = bytes;
        word(corrupt, 0, 1);
        reject([&]{ read_battle_data(corrupt, kind); }, "Unsupported");
        corrupt = bytes;
        word(corrupt, 16, 0);
        reject([&]{ read_battle_data(corrupt, kind); }, "Empty");
    }
    auto bytes = fixture(false);
    reject([&]{ read_battle_data(bytes, static_cast<PayloadKind>(9)); }, "Unknown");
    auto battle = read_battle_data(bytes, PayloadKind::scenario);
    WorldMap world{1,1,{std::array<std::byte,12>{}}};
    validate_battle_references(battle, world);
    battle.ownership[0] = -2; // Original reader ignores any negative index; retain it.
    validate_battle_references(battle, world);
    battle.ownership[0] = 1;
    reject([&]{ validate_battle_references(battle, world); }, "country index");
    battle.ownership[0] = 0;
    battle.armies.push_back(battle.armies[0]);
    reject([&]{ validate_battle_references(battle, world); }, "duplicate tile");
    battle.armies.pop_back();
    battle.armies[0].raw[0] = std::byte{1};
    reject([&]{ validate_battle_references(battle, world); }, "outside world");
    battle.armies[0].raw[0] = std::byte{0};
    battle.header.words[2] = 1;
    reject([&]{ validate_battle_references(battle, world); }, "region outside");
    std::fill(battle.countries[0].base.begin() + 24, battle.countries[0].base.begin() + 40, std::byte{'x'});
    require(battle.countries[0].country_name() == std::string(16, 'x'), "Unterminated label escaped its fixed field");

    std::vector<std::byte> combined(104);
    word(combined, 0, 0x45415359);
    word(combined, 4, 1);
    word(combined, 68, 2);
    const auto payload = fixture(true);
    combined.insert(combined.end(), payload.begin(), payload.end());
    const auto saved = read_saved_battle(combined);
    require(saved.header.game_round == 2 && saved.battle.countries[0].money() == 306, "Save header/payload boundary wrong");
}

void world_tests() {
    require(std::string_view(classic_world_map_filename(1)) == "europe.bin", "Europe map binding changed");
    require(std::string_view(classic_world_map_filename(2)) == "america.bin", "America map binding changed");
    reject([]{ classic_world_map_filename(0); }, "world map ID: 0");
    reject([]{ classic_world_map_filename(3); }, "world map ID: 3");
    std::vector<std::byte> bytes(40, std::byte{0x6d});
    word(bytes, 0, 0x45415359);
    word(bytes, 4, 1);
    word(bytes, 8, 2);
    word(bytes, 12, 1);
    const auto map = read_world_map(bytes);
    require(map.width == 2 && map.height == 1 && map.cells.size() == 2, "World dimensions wrong");
    require(map.cells[1].back() == std::byte{0x6d}, "World cell bytes lost");
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        reject([&]{ read_world_map(std::span(bytes).first(n)); }, n < 16 ? "Truncated" : "length mismatch");
    }
    auto corrupt = bytes;
    corrupt.push_back(std::byte{0});
    reject([&]{ read_world_map(corrupt); }, "length mismatch");
    corrupt = bytes;
    word(corrupt, 0, 0);
    reject([&]{ read_world_map(corrupt); }, "signature");
    corrupt = bytes;
    word(corrupt, 4, 2);
    reject([&]{ read_world_map(corrupt); }, "Unsupported");
    corrupt = bytes;
    word(corrupt, 8, 0xffffffff);
    reject([&]{ read_world_map(corrupt); }, "Negative");
    corrupt = bytes;
    word(corrupt, 8, 0);
    reject([&]{ read_world_map(corrupt); }, "Empty");
    corrupt = bytes;
    word(corrupt, 8, 0x7fffffff);
    word(corrupt, 12, 0x7fffffff);
    reject([&]{ read_world_map(corrupt); }, "overflow");
}
} // namespace

int main() {
    try {
        payload_tests();
        world_tests();
        std::cout << "PASS: complete records, raw preservation, every truncated prefix, invalid versions/counts, overflow, cross-file references\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
