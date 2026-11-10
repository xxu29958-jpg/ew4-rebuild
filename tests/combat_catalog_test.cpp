#include "content/combat_catalog.hpp"

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

const std::string synthetic =
    "EW4-COMBAT-CATALOG 7\n"
    "ARMY_SETS 2\n"
    "others 1\n0 0 0 50 4 2 8 0 1 1 3\n"
    "test 1\n0 0 0 60 6 3 9 0 1 1 4\n"
    "ALIASES 1\nally test\n"
    "COMMANDERS 1\n900 2 1 0 1 2 3 4 5 6 7 13 -1 18 -1 999 -1\n"
    "ITEMS 1\n999 11 2 -1\n"
    "TERRAIN_TYPES 1\n0 3 0 0 0\n"
    "TERRAIN_IDS 1\n0 0\n"
    "TERRAIN_VARIANTS 1\n0 2 1 3\n"
    "CONSTRUCTIONS 1\n0 1 3\n"
    "CONSTRUCTION_SUPPLY 1\n0 1 2\n"
    "CONSTRUCTION_INCOME 1\n0 1 3 0 0\nCAPITALS 1\n5 69\n"
    "INSTALLATIONS 1\n0 20 0 0\nDIALOGUES 1\n17 900 42 1\n"
    "CARDS 2\n0 0 0 0 60 0 0\n46 3 -1 0 40 0 0\n"
    "CONSTRUCTION_RECRUITS 1\n0 1\n1 0 0\nCONSTRUCTION_MAXIMUM_LEVEL 1\n0 1\nEND\n";

void rejects(std::string input) {
    std::istringstream stream(input);
    bool rejected = false;
    try { (void)ew4::content::read_combat_catalog(stream); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Malformed content catalog was accepted");
}

void embedded() {
    std::istringstream stream(synthetic);
    const auto catalog = ew4::content::read_combat_catalog(stream);
    require(catalog.find_army("ally", 0, 0) == catalog.find_army("test", 0, 0), "Alias did not share its definition");
    require(catalog.definitions.armies.at(catalog.find_army("unlisted", 0, 0)->definition_index).base_strength == 50,
            "Unknown country did not use others");
    require(catalog.definitions.construction_supply.at(0) == std::vector<std::int32_t>{2}, "Construction supply lost");
    require(catalog.definitions.construction_income.at(0).at(0) == ew4::rules::ResourceAmounts{3,0,0}
            && catalog.definitions.capital_tax.at(5) == 69
            && catalog.definitions.armies.at(catalog.find_army("test",0,0)->definition_index).consumption == 4,
            "Income, capital or consumption definition lost");
    require(catalog.find_army("test", 0, 1) == nullptr, "Absent grade acquired a fallback unit");
    bool rejected = false;
    try { (void)catalog.find_army("test", 22, 0); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Out-of-bounds army lookup accepted");
    const auto commander = catalog.make_scenario_commander(900);
    require(catalog.terrain_variant_counts.at(0) == std::vector<std::int32_t>{1, 3}, "Terrain variants lost");
    require(commander.active_skill_count == 2 && catalog.definitions.commanders.at(900).skills[1] == -1
            && commander.abilities[6] == 7 && commander.items[0] == 999,
            "Scenario general initializer compacted skill slots or lost definition data");
    require(catalog.definitions.dialogues.at(17).commander == 900
            && catalog.definitions.dialogues.at(17).text_id == 42 && catalog.definitions.dialogues.at(17).left,
            "Dialogue content lost");
    require(catalog.definitions.cards.at(46).money==40
            && catalog.definitions.construction_recruits.at(0).at(0)==std::vector<ew4::rules::RecruitDefinition>{{0,0}},"Card/recruit content lost");
    auto missing_recruits=synthetic;missing_recruits.erase(missing_recruits.find("CONSTRUCTION_RECRUITS"));rejects(missing_recruits);
    auto duplicate_card=synthetic;duplicate_card.replace(duplicate_card.find("CARDS 2"),7,"CARDS 3\n0 0 0 0 60 0 0");rejects(duplicate_card);
    auto duplicate_dialogue = synthetic;
    duplicate_dialogue.replace(duplicate_dialogue.find("DIALOGUES 1"), 11, "DIALOGUES 2\n17 900 42 1");
    rejects(duplicate_dialogue);
    auto invalid_side = synthetic;
    invalid_side.replace(invalid_side.find("17 900 42 1"), 11, "17 900 42 2");
    rejects(invalid_side);
    rejects(synthetic.substr(0, synthetic.find("INSTALLATIONS")));
    rejects(synthetic + "unconsumed\n");
    rejects(synthetic.substr(0,synthetic.find("CAPITALS")));
    auto missing_income = synthetic;
    const auto income_start = missing_income.find("CONSTRUCTION_INCOME");
    missing_income.erase(income_start,missing_income.find("CAPITALS") - income_start);
    rejects(missing_income);
    auto bad = synthetic;
    bad.replace(bad.find("CATALOG 7"), 9, "CATALOG 5");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("CONSTRUCTION_SUPPLY 1\n0 1 2"), 27, "CONSTRUCTION_SUPPLY 0\n");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("CONSTRUCTION_SUPPLY 1\n0 1 2"), 27, "CONSTRUCTION_SUPPLY 2\n0 1 2\n0 1 2\n");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("ally test"), 9, "ally absent");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("ITEMS 1\n999"), 11, "ITEMS 1\n998");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("ARMY_SETS 2"), 11, "ARMY_SETS -1");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("test 1"), 6, "others 1");
    rejects(bad);
    bad = synthetic;
    bad.replace(bad.find("TERRAIN_VARIANTS 1\n0 2 1 3"), 26, "TERRAIN_VARIANTS 0\n");
    rejects(bad);
}

template<class T> T read(std::istream& input) {
    T value;
    if (!(input >> value)) throw std::runtime_error("Malformed original lookup expectations");
    return value;
}

void original(const char* catalog_path, const char* expected_path) {
    std::ifstream catalog_file(catalog_path);
    std::ifstream expected(expected_path);
    require(catalog_file.good() && expected.good(), "Private catalog or original expectations missing");
    const auto catalog = ew4::content::read_combat_catalog(catalog_file);
    require(read<std::string>(expected) == "EW4-ARMY-LOOKUPS" && read<int>(expected) == 2, "Wrong lookup fixture version");
    const auto count = read<int>(expected);
    require(count > 0 && count < 100000, "Invalid original lookup count");
    int present = 0;
    for (int i = 0; i < count; ++i) {
        const auto country = read<std::string>(expected);
        const auto type = read<int>(expected);
        const auto grade = read<int>(expected);
        const auto exists = read<bool>(expected);
        const auto* profile = catalog.find_army(country, type, grade);
        require((profile != nullptr) == exists, "Original lookup presence differs");
        if (!profile) continue;
        ++present;
        const auto& army = catalog.definitions.armies.at(profile->definition_index);
        const std::array<int, 11> actual{
            army.type, static_cast<int>(army.category), army.grade, army.base_strength, army.movement,
            army.minimum_attack, army.maximum_attack, army.weapon, army.minimum_range, army.maximum_range, army.consumption};
        for (const auto value : actual) {
            if (value != read<int>(expected)) {
                throw std::runtime_error("Original army definition differs: " + country + "/" + std::to_string(type) + "/" + std::to_string(grade));
            }
        }
    }
    require(read<std::string>(expected) == "TERRAIN_IDS", "Missing terrain mapping expectations");
    const auto terrains = read<int>(expected);
    require(terrains == 10, "Frozen terrain mapping coverage changed");
    for (int i = 0; i < terrains; ++i) {
        const auto id = read<int>(expected);
        require(catalog.definitions.terrain_type_by_id.at(id) == read<int>(expected), "Original terrain mapping differs");
    }
    require(read<std::string>(expected) == "END", "Missing lookup end marker");
    std::string extra;
    require(!(expected >> extra), "Trailing original lookup data");
    require(catalog.definitions.armies.size() == 369 && catalog.definitions.commanders.size() == 588
            && catalog.definitions.items.size() == 228, "Frozen combat content coverage changed");
    std::cout << "Original army lookups matched: " << count << ", present " << present
              << "; loaded 369 armies, 588 commanders, 228 items; 10 original terrain mappings matched\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 1 && argc != 3) throw std::invalid_argument("Usage: combat-catalog-test [catalog original-lookups]");
        embedded();
        if (argc == 3) original(argv[1], argv[2]);
        std::cout << "PASS: independent content loading, aliases, missing grades and invalid content\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
