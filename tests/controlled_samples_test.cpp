#include "reference/battle_data.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <iostream>
#include <map>

namespace {
using namespace ew4::reference;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// The original writer uses strcpy for these two fields. Bytes after the first
// NUL are not part of the name. Ignore ONLY these proven padding ranges when
// comparing country semantics; retain the original raw bytes in parsed records.
std::array<std::byte,180> country_without_name_padding(const CountryRecord& country) {
    auto result = country.base;
    for (const std::size_t start : {24,40}) {
        const auto begin = result.begin() + start;
        const auto end = begin + 16;
        const auto nul = std::find(begin, end, std::byte{0});
        if (nul != end) std::fill(nul, end, std::byte{0});
    }
    return result;
}

void unchanged_countries(const BattleData& before, const BattleData& after) {
    require(before.countries.size() == after.countries.size(), "Country count changed");
    for (std::size_t i = 0; i < before.countries.size(); ++i) {
        require(country_without_name_padding(before.countries[i]) == country_without_name_padding(after.countries[i])
                && before.countries[i].saved_extension == after.countries[i].saved_extension,
                "Country data changed outside proven name padding");
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: controlled-samples-test <assets> <original-01> <original-02>\n";
        return 2;
    }
    try {
        const std::filesystem::path assets(argv[1]), first_dir(argv[2]), experiment_dir(argv[3]);
        const auto source = read_saved_battle(ew4::tools::read_file(first_dir / "game2-round2.sav"));
        const auto control = read_saved_battle(ew4::tools::read_file(experiment_dir / "game4-load-only.sav"));
        const auto moved = read_saved_battle(ew4::tools::read_file(experiment_dir / "game5-controlled-move.sav"));
        const auto exploratory = read_saved_battle(ew4::tools::read_file(experiment_dir / "game3-one-move.sav"));
        const auto world = read_world_map(ew4::tools::read_file(assets / "europe.bin"));
        validate_battle_references(control.battle, world);
        validate_battle_references(moved.battle, world);
        validate_battle_references(exploratory.battle, world);
        require(source.header.game_round == 2 && control.header.game_round == 2 && moved.header.game_round == 2,
                "Controlled actions unexpectedly advanced a round");
        require(source.battle.header.words == control.battle.header.words
                && control.battle.header.words == moved.battle.header.words, "Battle header changed");
        unchanged_countries(source.battle, control.battle);
        unchanged_countries(control.battle, moved.battle);

        // Independently observed outputs from load-only + immediate save. Do not
        // derive these expectations using a reconstructed health formula.
        const std::map<int,std::pair<int,int>> health_changes{
            {2401,{183,182}}, {9401,{137,136}}, {1001,{312,310}}, {7201,{225,223}}
        };
        require(source.battle.armies.size() == control.battle.armies.size(), "Load changed army count");
        std::size_t changed_armies = 0;
        for (std::size_t i = 0; i < source.battle.armies.size(); ++i) {
            const auto& before = source.battle.armies[i];
            const auto& after = control.battle.armies[i];
            auto expected = before.raw;
            const auto found = health_changes.find(before.commander_id());
            if (found != health_changes.end()) {
                require(before.stored_strength() == found->second.first
                        && after.stored_strength() == found->second.second, "Original load-rounding observation changed");
                expected[4] = std::byte(found->second.second & 255);
                expected[5] = std::byte(found->second.second >> 8);
                ++changed_armies;
            }
            require(expected == after.raw, "Load changed an army field outside the observed four strength values");
        }
        require(changed_armies == 4, "Missing one of the four observed changed armies");
        require(source.battle.ownership == control.battle.ownership, "Load-only changed ownership");

        auto expected_ownership = control.battle.ownership;
        require(expected_ownership.at(87) == -1, "Movement target was not initially unowned");
        expected_ownership[87] = 0;
        require(expected_ownership == moved.battle.ownership, "Unexpected ownership change from one move");
        require(control.battle.armies.size() == moved.battle.armies.size(), "Move changed army count");
        std::size_t moved_armies = 0;
        for (std::size_t i = 0; i < control.battle.armies.size(); ++i) {
            const auto& before = control.battle.armies[i];
            const auto& after = moved.battle.armies[i];
            auto expected = before.raw;
            if (before.commander_id() == 2401) {
                require(before.tile_id() == 2703 && after.tile_id() == 2702
                        && before.raw[13] == std::byte{4} && after.raw[13] == std::byte{0}, "Observed move fields changed");
                expected[0] = std::byte{0x8e};
                expected[13] = std::byte{0};
                ++moved_armies;
            }
            require(expected == after.raw, "Move altered an unrelated army field, including strength");
        }
        require(moved_armies == 1, "Controlled move did not match exactly one commander");
        require(exploratory.battle.armies.size() == moved.battle.armies.size(), "Repeated move army count differs");
        for (std::size_t i = 0; i < moved.battle.armies.size(); ++i) {
            require(exploratory.battle.armies[i].raw == moved.battle.armies[i].raw,
                    "Repeated move from original slot 2 produced a different army record");
        }
        require(control.battle.item_store_records == moved.battle.item_store_records
                && control.battle.unresolved_108 == moved.battle.unresolved_108
                && control.battle.unresolved_44 == moved.battle.unresolved_44, "Move changed opaque sections");
        std::cout << "PASS: load-only reproduces four strength losses; isolated move changes tile 2703->2702, byte13 4->0, ownership -1->France; no movement health loss\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
