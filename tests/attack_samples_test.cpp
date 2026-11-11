#include "reference/battle_data.hpp"
#include "file_bytes.hpp"

#include <iostream>
#include <map>

namespace {
using namespace ew4::reference;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::map<int, ArmyRecord> by_tile(const BattleData& data) {
    std::map<int, ArmyRecord> result;
    for (const auto& army : data.armies) {
        require(result.emplace(army.tile_id(), army).second, "Test case has stacked armies; tile is not unique");
    }
    return result;
}

void check_attack(const SavedBattle& before, const SavedBattle& after,
                  int initial_strength, int final_strength, int accumulated_damage) {
    require(before.header.game_round == 2 && after.header.game_round == 2,
            "Attack unexpectedly advanced a round");
    auto expected_header = before.battle.header.words;
    require(expected_header[8] == 36, "Expected 36 initial armies");
    expected_header[8] = 35;
    require(after.battle.header.words == expected_header, "Unexpected battle header change");
    // All three saved outputs clear the destroyed ship's sea tile to unowned.
    auto expected_ownership = before.battle.ownership;
    require(expected_ownership.at(66) == 1, "Target tile was not initially British-owned");
    expected_ownership[66] = -1;
    require(expected_ownership == after.battle.ownership, "Unexpected ownership change outside destroyed ship tile");
    require(before.battle.countries.size() == after.battle.countries.size(), "Attack changed country count");
    for (std::size_t i = 0; i < before.battle.countries.size(); ++i) {
        const auto& old_country = before.battle.countries[i];
        const auto& new_country = after.battle.countries[i];
        require(old_country.money() == new_country.money()
                && old_country.industry() == new_country.industry()
                && old_country.food() == new_country.food(), "Attack changed country resources");
    }
    const auto initial = by_tile(before.battle);
    const auto final = by_tile(after.battle);
    const auto& target = initial.at(2623);
    require(target.type_index() == 14 && target.stored_strength() == 47
            && target.stored_max_strength() == 125, "Wrong initial privateer");
    require(initial.size() == 36 && final.size() == 35 && !final.contains(2623),
            "Expected only the privateer to be removed");
    for (const auto& [tile, army] : final) {
        auto expected = initial.at(tile).raw;
        if (tile == 2702) {
            require(army.commander_id() == 2401 && initial.at(tile).stored_strength() == initial_strength,
                    "Wrong attacker or initial strength");
            require(army.stored_strength() == final_strength && army.stored_max_strength() == 216,
                    "Attack result disagrees with observed strength");
            expected[4] = std::byte(final_strength);
            expected[8] = std::byte(accumulated_damage);
            expected[14] = std::byte{1};
            expected[15] = std::byte{3};
            expected[21] = std::byte{1};
            expected[23] = std::byte{1};
        } else if (tile == 2625) {
            require(army.type_index() == 21 && expected[25] == std::byte{1}, "Wrong coastal-fort control record");
            expected[25] = std::byte{0}; // Observed, semantics still unresolved.
        }
        require(army.raw == expected, "Unexpected surviving army field change");
    }
    require(before.battle.item_store_records == after.battle.item_store_records
            && before.battle.unresolved_108 == after.battle.unresolved_108
            && before.battle.unresolved_44 == after.battle.unresolved_44,
            "Attack changed opaque tail sections");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: attack-samples-test <original-03> <instrumented-01>\n";
        return 2;
    }
    try {
        const std::filesystem::path clean_dir(argv[1]);
        const std::filesystem::path trace_dir(argv[2]);
        const auto read = [](const std::filesystem::path& path) {
            return read_saved_battle(ew4::tools::read_file(path));
        };
        check_attack(read(clean_dir / "before-attack.sav"), read(clean_dir / "after-attack.sav"), 182, 161, 148);
        const auto traced_before = read(trace_dir / "before-attack.sav");
        check_attack(traced_before, read(trace_dir / "after-attack.sav"), 181, 160, 148);
        // The detailed run reloads the same slot 5. Its initial attacker strength
        // is read live by the observer; this is not a new immediately saved pair.
        check_attack(traced_before, read(trace_dir / "after-detailed-attack.sav"), 181, 157, 134);
        std::cout << "Three attack outputs agree with observed deaths, strength, raw army deltas and unchanged resources\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
