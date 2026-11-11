#include "content/combat_position.hpp"
#include "rules/unit_progression.hpp"
#include "file_bytes.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;

void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

CombatDefinitions definitions(ArmyCategory category) {
    CombatDefinitions result;
    result.armies.push_back({0, category, 0, 1, 6, 0, 1, 1});
    return result;
}

CombatUnitSnapshot unit(int strength, int maximum, int level, int experience, bool commander = false) {
    CombatUnitSnapshot result{0, strength, maximum, 1, level, 2, {}};
    result.damage_experience = experience;
    result.movement = 7;
    result.attack_blocked = true;
    if (commander) result.commander = CommanderSnapshot{900, {}, 1, {-1, -1}};
    return result;
}

void check(const CombatUnitSnapshot& value, int strength, int maximum, int level, int experience,
           const std::string& label) {
    require(value.strength == strength && value.maximum_strength == maximum
            && value.veteran_level == level && value.damage_experience == experience, label);
}

void natural_cases() {
    auto fort = unit(90, 90, 0, 0);
    require(!apply_strength_damage(fort, 54), "Original fort survived counterattack");
    check(fort, 36, 90, 0, 0, "Counterattack must precede veteran healing");
    const auto upgrade = award_damage_experience(fort, definitions(ArmyCategory::fort), 103);
    require(upgrade && upgrade->experience_spent == 100 && upgrade->strength_restored == 10,
            "Original fort upgrade receipt differs");
    check(fort, 46, 90, 1, 3, "Natural fort HP/level/remainder differs");
    auto huarte = unit(216, 216, 1, 69, true);
    require(!apply_strength_damage(huarte, 103), "Huarte survived first attack");
    require(!award_damage_experience(huarte, definitions(ArmyCategory::navy), 54), "Huarte upgraded early");
    check(huarte, 113, 216, 1, 123, "First Huarte result differs");
    auto treville = unit(162, 216, 1, 151, true);
    require(!apply_strength_damage(treville, 52), "Treville survived");
    require(!award_damage_experience(treville, definitions(ArmyCategory::navy), 51), "Treville upgraded early");
    check(treville, 110, 216, 1, 202, "Treville result differs");
    require(!apply_strength_damage(huarte, 51), "Huarte survived second attack");
    require(!award_damage_experience(huarte, definitions(ArmyCategory::navy), 52), "Huarte second upgrade differs");
    check(huarte, 62, 216, 1, 175, "Second Huarte result differs");
    auto infantry = unit(56, 70, 0, 16);
    require(!apply_strength_damage(infantry, 13), "Light infantry survived");
    require(!award_damage_experience(infantry, definitions(ArmyCategory::infantry), 18), "Light infantry upgraded early");
    check(infantry, 43, 70, 0, 34, "Overkill damage was capped to target's 14 remaining HP");
    auto militia = unit(14, 60, 0, 20);
    require(apply_strength_damage(militia, 18), "Militia death was not reported");
    check(militia, 0, 60, 0, 20, "Dead militia strength/experience differs");
}

void boundaries() {
    const std::array<int, 5> base_thresholds{100, 150, 220, 300, 400};
    const std::array<int, 5> healing{10, 20, 30, 40, 50};
    for (int category = 0; category < 5; ++category) {
        for (int commander = 0; commander < 2; ++commander) {
            for (int level = 0; level < 5; ++level) {
                auto threshold = base_thresholds.at(static_cast<std::size_t>(level));
                if (commander) threshold = threshold * 3 / 2;
                if (category == 3) threshold *= 2;
                auto value = unit(10, 100, level, threshold - 2, commander != 0);
                const auto data = definitions(static_cast<ArmyCategory>(category));
                require(!award_damage_experience(value, data, 1), "Upgraded below threshold");
                check(value, 10, 100, level, threshold - 1, "Below-threshold accumulation differs");
                const auto upgrade = award_damage_experience(value, data, 1);
                require(upgrade && upgrade->previous_level == level && upgrade->new_level == level + 1,
                        "Equality threshold failed");
                check(value, 10 + healing.at(static_cast<std::size_t>(level)), 100, level + 1, 0, "Threshold/healing differs");
                require(value.morale == 1 && value.movement == 7 && value.attack_blocked && value.fort_cooldown == 2
                        && value.commander.has_value() == (commander != 0), "Progression changed unrelated state");
            }
        }
    }
    auto value = unit(98, 100, 0, 0);
    const auto infantry = definitions(ArmyCategory::infantry);
    const auto first = award_damage_experience(value, infantry, 1000);
    require(first && first->strength_restored == 2, "Healing must clamp to maximum strength");
    check(value, 100, 100, 1, 900, "One damage award incorrectly upgraded multiple levels");
    require(award_damage_experience(value, infantry, 0).has_value(), "Zero damage must still check retained experience");
    check(value, 100, 100, 2, 750, "Next invocation failed to use retained experience");
    for (const int level : {-1, 5, 6}) {
        value = unit(90, 100, level, 1000);
        require(!award_damage_experience(value, infantry, 50), "Unsigned level guard differs");
        check(value, 90, 100, level, 1050, "Guarded level discarded new experience");
    }
    value = unit(90, 100, 0, std::numeric_limits<int>::max());
    require(!award_damage_experience(value, infantry, 1), "Signed accumulator wrap upgraded");
    check(value, 90, 100, 0, std::numeric_limits<int>::min(), "Original 32-bit accumulator wrap differs");
    value = unit(1, 100, 0, 9);
    require(!apply_strength_damage(value, 0), "Zero damage killed a living unit");
    require(apply_strength_damage(value, std::numeric_limits<int>::max()), "Large damage did not kill");
    check(value, 0, 100, 0, 9, "Damage did not saturate at zero");
    const auto rejected = [&](const CombatUnitSnapshot& before, const auto& operation) {
        auto copy = before;
        bool failed = false;
        try { operation(copy); } catch (const std::exception&) { failed = true; }
        require(failed, "Invalid progression input was accepted");
        check(copy, before.strength, before.maximum_strength, before.veteran_level, before.damage_experience,
              "Failure partly changed authoritative unit state");
    };
    // Original scalar calls retain/upgrade loaded zero-strength units. Attack
    // settlement separately removes casualties before its experience step.
    auto retained = unit(0, 100, 0, 0);
    require(apply_strength_damage(retained, 0), "Original zero-strength damage must report death");
    const auto recovered = award_damage_experience(retained, infantry, 100);
    require(recovered && retained.strength == 10 && retained.veteran_level == 1 &&
            retained.damage_experience == 0, "Original retained zero-strength upgrade differs");
    retained = unit(-1, 100, 0, 0);
    rejected(retained, [&](auto& copy) { award_damage_experience(copy, infantry, 100); });
    value = unit(90, 100, 0, 9);
    rejected(value, [](auto& copy) { apply_strength_damage(copy, -1); });
    rejected(value, [&](auto& copy) { award_damage_experience(copy, infantry, -1); });
    rejected(value, [](auto& copy) { award_damage_experience(copy, {}, 1000); });
    rejected(value, [](auto& copy) { award_damage_experience(copy, definitions(static_cast<ArmyCategory>(5)), 1); });
}

template<class T> T read(std::istream& stream) {
    T value;
    if (!(stream >> value)) throw std::runtime_error("Malformed/truncated progression observation");
    return value;
}
void expect(std::istream& stream, const char* word) {
    require(read<std::string>(stream) == word, std::string("Expected ") + word);
}
std::array<int, 4> fields(std::istream& stream) {
    std::array<int, 4> result;
    for (auto& item : result) item = read<int>(stream);
    return result;
}

void original(char** argv) {
    std::ifstream catalog_stream(argv[1]);
    const auto catalog = content::read_combat_catalog(catalog_stream);
    const auto world = reference::read_world_map(tools::read_file(argv[2]));
    const auto initial = reference::read_saved_battle(tools::read_file(argv[3]));
    const auto saved = reference::read_saved_battle(tools::read_file(argv[4]));
    const auto position = content::initialize_combat_snapshot(initial.battle, world, catalog);
    const auto restored = content::initialize_combat_snapshot(saved.battle, world, catalog);
    std::ifstream fixture(argv[5]);
    expect(fixture, "EW4-UNIT-PROGRESSION");
    require(read<int>(fixture) == 1, "Unsupported progression fixture");
    expect(fixture, "TRACE");
    require(read<std::string>(fixture).size() == 64, "Missing trace digest");
    expect(fixture, "LOADED");
    const int initial_count = read<int>(fixture);
    require(initial_count > 0 && initial_count == static_cast<int>(initial.battle.armies.size()), "Incomplete initial coverage");
    std::set<int> seen;
    for (int i = 0; i < initial_count; ++i) {
        const int id = read<int>(fixture);
        require(seen.insert(id).second, "Duplicate initial unit");
        const auto expected = fields(fixture);
        const auto& value = position.tiles.at(static_cast<std::size_t>(id)).unit.value();
        check(value, expected[0], expected[1], expected[2], expected[3], "Loaded unit differs at " + std::to_string(id));
    }
    expect(fixture, "EVENTS");
    const int events = read<int>(fixture);
    require(events > 0, "No observed unit effects");
    for (int i = 0; i < events; ++i) {
        const auto kind = read<std::string>(fixture);
        const int category = read<int>(fixture);
        const bool commander = read<bool>(fixture);
        const int damage = read<int>(fixture);
        const auto before = fields(fixture);
        const auto after = fields(fixture);
        const bool expected_result = read<bool>(fixture);
        auto value = unit(before[0], before[1], before[2], before[3], commander);
        bool result;
        if (kind == "DAMAGE") result = apply_strength_damage(value, damage);
        else if (kind == "EXPERIENCE") result = award_damage_experience(value, definitions(static_cast<ArmyCategory>(category)), damage).has_value();
        else throw std::runtime_error("Unknown unit effect " + kind);
        require(result == expected_result, "Observed effect result differs at " + std::to_string(i));
        check(value, after[0], after[1], after[2], after[3], "Observed effect state differs at " + std::to_string(i));
    }
    expect(fixture, "SAVED");
    const int saved_count = read<int>(fixture);
    require(saved_count > 0 && saved_count == static_cast<int>(saved.battle.armies.size()), "Incomplete saved coverage");
    seen.clear();
    for (int i = 0; i < saved_count; ++i) {
        const int id = read<int>(fixture);
        require(seen.insert(id).second, "Duplicate saved unit");
        const auto expected = fields(fixture);
        const reference::ArmyRecord* record = nullptr;
        for (const auto& candidate : saved.battle.armies) if (candidate.tile_id() == id) record = &candidate;
        require(record != nullptr, "Live unit absent from original save");
        require(record->stored_strength() == expected[0] && record->stored_max_strength() == expected[1]
                && std::to_integer<int>(record->raw[12]) == expected[2] && record->damage_experience() == expected[3],
                "Saved progression differs at " + std::to_string(id));
        const auto& value = restored.tiles.at(static_cast<std::size_t>(id)).unit.value();
        require(value.veteran_level == expected[2] && value.damage_experience == expected[3], "Restored progression differs");
        // Original load rescales general HP; it is deliberately not compared
        // to the pre-load strength here. POSITION-LOADING tests that rule.
    }
    expect(fixture, "END");
    std::string extra;
    require(!(fixture >> extra), "Unexpected trailing progression observations");
    std::cout << "PASS: " << initial_count << " loaded units, " << events << " natural unit effects, "
              << saved_count << " live-to-save progression records\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) { natural_cases(); boundaries(); }
        else if (argc == 6) original(argv);
        else throw std::runtime_error("Usage: unit-progression-test [catalog world initial-save final-save observation]");
        std::cout << "PASS: damage, veteran thresholds, healing, single upgrade, cap and failures\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
