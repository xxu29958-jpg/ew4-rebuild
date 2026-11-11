#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/attack_targets.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/morale.hpp"
#include "runtime/new_game.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
using Record = std::array<int, 22>;
struct Sample {
    int category, movement, strength, donor;
    Record keep_before, remove_before, keep_after, remove_after;
    rules::CommanderSnapshot hq;
};
Record read_record(std::istream &in, const char *expected) {
    std::string tag;
    Record r{};
    check(bool(in >> tag) && tag == expected, "Record framing");
    for (auto &value : r)
        check(bool(in >> value), "Truncated unit record");
    check(r[17] == 1, "Original HQ-source unit flag changed");
    return r;
}
rules::CommanderSnapshot before_commander(const rules::CombatDefinitions &defs, int id, bool recipient) {
    auto c = rules::make_headquarters_commander(defs, id);
    c.rank = recipient ? 2 : 0;
    c.nobility_rank = c.nobility_experience = 0;
    c.rank_experience = recipient ? 1199 : 0;
    if (recipient)
        c.abilities[6] = 4;
    else
        c.items = {0, 23};
    return c;
}
void apply_record(rules::CombatUnitSnapshot &u, const Record &r) {
    u.strength = r[1];
    u.maximum_strength = r[2];
    u.movement = r[3];
    u.veteran_level = r[4];
    u.damage_experience = r[5];
    u.base_morale = r[6];
    u.morale_duration = r[7];
    u.morale = r[8];
    u.morale_situation = r[9];
    u.fire = r[10];
    u.objective = r[11];
    u.fort_cooldown = r[12];
    u.behavior = r[13];
    u.pending_behavior = r[14];
    u.behavior_round = r[15];
    u.death_event = r[16];
    u.transported = r[18] != 0;
    u.attack_blocked = r[19] != 0;
    u.recovery_requested = r[20] != 0;
    u.attack_available_cached = r[21] != 0;
    u.facing_positive = true;
}
void compare_record(const rules::CombatUnitSnapshot &actual, const Record &record) {
    auto expected = actual;
    apply_record(expected, record);
    check(actual == expected && (actual.commander ? actual.commander->definition_id : -1) == record[0],
          "Restored unit differs from original save/release/regroup/load path");
}
std::vector<Sample> compare_reference(const fs::path &file, const rules::CombatDefinitions &definitions) {
    std::ifstream in(file);
    std::string tag;
    int version;
    check(bool(in >> tag >> version) && tag == "EW4-REGROUP-RESUME" && version == 2, "Reference header");
    std::vector<Sample> result;
    while (in >> tag && tag != "END") {
        Sample s{};
        check(tag == "CASE" && bool(in >> s.category >> s.movement >> s.strength >> s.donor), "Case framing");
        s.keep_before = read_record(in, "KEEP_BEFORE");
        s.remove_before = read_record(in, "REMOVE_BEFORE");
        check(bool(in >> tag) && tag == "HQ", "HQ framing");
        auto &c = s.hq;
        in >> c.definition_id >> c.rank >> c.nobility_rank >> c.rank_experience >> c.nobility_experience;
        for (auto &a : c.abilities)
            in >> a;
        in >> c.training >> c.active_skill_count >> c.items[0] >> c.items[1] >> c.headquarters_owned;
        check(bool(in), "HQ truncation");
        s.keep_after = read_record(in, "KEEP_AFTER");
        s.remove_after = read_record(in, "REMOVE_AFTER");
        auto defs = definitions;
        auto army = defs.armies.front();
        army.category = static_cast<rules::ArmyCategory>(s.category);
        army.base_strength = s.strength;
        army.movement = 6;
        defs.armies.push_back(army);
        rules::CombatUnitSnapshot keep{}, remove{};
        keep.definition_index = remove.definition_index = defs.armies.size() - 1;
        keep.commander = before_commander(defs, 195, true);
        remove.commander = before_commander(defs, s.donor, false);
        apply_record(keep, s.keep_before);
        apply_record(remove, s.remove_before);
        const auto merged = rules::regrouped_commander(*keep.commander, *remove.commander, defs);
        check(merged == s.hq, "Original global HQ result differs");
        rules::rebind_headquarters_commander(keep, defs, merged);
        rules::rebind_headquarters_commander(remove, defs, std::nullopt);
        rules::CombatCountrySnapshot country{};
        country.morale_pressure = 1;
        rules::recalculate_morale(keep, defs, country);
        rules::recalculate_morale(remove, defs, country);
        compare_record(keep, s.keep_after);
        compare_record(remove, s.remove_after);
        result.push_back(s);
    }
    check(tag == "END" && result.size() == 24 && !(in >> tag), "Reference count or trailing data");
    std::cout << "24 original save/release/regroup/restore cases match, including two HP truncations, spent "
                 "movement and lost morale immunity\n";
    return result;
}
std::string text(const fs::path &p) {
    std::ifstream in(p);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
int main(int argc, char **argv) {
    try {
        check(argc == 3 || argc == 5 || argc == 6,
              "regroup-resume-test assets reference [career new-output | --compare before after]");
        const fs::path assets(argv[1]);
        std::ifstream input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto &defs = catalog.definitions;
        auto samples = compare_reference(argv[2], defs);
        if (argc == 3)
            return 0;
        if (argc == 6) {
            check(std::string(argv[3]) == "--compare", "Unknown comparison mode");
            auto load = [&](const char *path) {
                return persistence::decode_career_save(tools::read_file(path), text(assets / "content-id.txt"),
                                                      text(assets / "profile-content-id.txt"), defs).state;
            };
            auto expected = load(argv[4]);
            check(runtime::regroup_commander(expected, defs, 195, 26), "Expected UI regroup rejected");
            check(expected == load(argv[5]), "Android regroup differs from complete suspended career");
            std::cout << "PASS: actual HQ regroup matches complete suspended career before battle entry\n";
            return 0;
        }
        const auto found = std::find_if(samples.begin(), samples.end(), [](const auto &s) {
            return s.category == 0 && s.movement == 1 && s.strength == 120;
        });
        check(found != samples.end(), "Production sample missing");
        const auto sample = *found;
        auto c = persistence::decode_career_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                 text(assets / "profile-content-id.txt"), defs)
                     .state;
        const fs::path output(argv[4]);
        check(!fs::exists(output), "Output exists");
        auto &hq = runtime::headquarters(c);
        check(c.battle && hq.commander_roster == std::vector<int>{195}, "Expected preserved main profile");
        hq.reserve_commanders.at(195) = before_commander(defs, 195, true);
        hq.reserve_commanders.emplace(26, before_commander(defs, 26, false));
        hq.commander_roster.push_back(26);
        for (int i = 6; i < 28; ++i)
            c.inventory.slots[i] = {};
        std::vector<int> tiles;
        for (int i = 0; i < static_cast<int>(c.battle->position.tiles.size()); ++i) {
            const auto &u = c.battle->position.tiles[i].unit;
            if (u && defs.armies.at(u->definition_index).category == rules::ArmyCategory::infantry &&
                defs.armies.at(u->definition_index).base_strength == 120 &&
                defs.armies.at(u->definition_index).movement == 6 && runtime::can_deploy_commander(c, i, 195))
                tiles.push_back(i);
        }
        check(!tiles.empty(), "Original infantry archetype required");
        if (tiles.size() == 1) {
            // Controlled QA fixture: put a second owned infantry on the same
            // frozen archetype, so both units use the original scalar oracle.
            const auto definition = c.battle->position.tiles[tiles.front()].unit->definition_index;
            for (int i = 0; i < static_cast<int>(c.battle->position.tiles.size()); ++i) {
                auto &unit = c.battle->position.tiles[i].unit;
                if (i != tiles.front() && unit &&
                    defs.armies.at(unit->definition_index).category == rules::ArmyCategory::infantry &&
                    runtime::can_deploy_commander(c, i, 195)) {
                    unit->definition_index = definition;
                    tiles.push_back(i);
                    break;
                }
            }
        }
        check(tiles.size() >= 2, "Two owned infantry locations required");
        for (int i = 0; i < 2; ++i) {
            check(runtime::deploy_commander(c, defs, tiles[i], i ? 26 : 195), "Deploy fixture");
            apply_record(*c.battle->position.tiles[tiles[i]].unit, i ? sample.remove_before : sample.keep_before);
        }
        const auto initial = c;
        check(runtime::preview_regroup(c, defs, 195, 26) == sample.hq && c == initial,
              "Preview mutated state or differs");
        auto expected = c;
        auto &keep = *expected.battle->position.tiles[tiles[0]].unit;
        auto &remove = *expected.battle->position.tiles[tiles[1]].unit;
        keep.commander = sample.hq;
        remove.commander.reset();
        runtime::headquarters(expected).commander_roster = {195};
        check(runtime::regroup_commander(c, defs, 195, 26) && c == expected,
              "Regroup must change only the authoritative commanders, before battle entry");
        auto save = [&](const char *name, const runtime::CareerState &state) {
            const auto path = output / name;
            fs::create_directories(path);
            persistence::save_career(path, state, defs, 0);
            check(persistence::load_career(path, c.content_id, c.profile_content_id, defs).saved->state == state,
                  "Roundtrip differs");
        };
        save("initial", initial);
        save("suspended", expected);
        check(!runtime::regroup_commander(c, defs, 195, 26) && c == expected,
              "Repeated consumption changed state");
        runtime::restore_battle_entry_units(c.battle.value(), defs);
        compare_record(*c.battle->position.tiles[tiles[0]].unit, sample.keep_after);
        compare_record(*c.battle->position.tiles[tiles[1]].unit, sample.remove_after);
        save("after", c);
        std::cout << "Two deployed commanders reconciled at " << tiles[0] << " and " << tiles[1] << "; source "
                  << c.battle->position.tiles[tiles[0]].unit->strength << '/' << sample.keep_after[2]
                  << ", consumed unit " << c.battle->position.tiles[tiles[1]].unit->strength << '/'
                  << sample.remove_after[2] << "; suspended edit and disk entry separately verified\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
