#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream in(path);
    std::ostringstream result;
    result << in.rdbuf();
    return result.str();
}
rules::CommanderSnapshot read_commander(std::istream &in, const char *expected) {
    std::string tag;
    rules::CommanderSnapshot c{};
    check(bool(in >> tag) && tag == expected, "Commander framing");
    in >> c.definition_id >> c.rank >> c.nobility_rank >> c.rank_experience >> c.nobility_experience;
    for (auto &a : c.abilities)
        in >> a;
    in >> c.training >> c.active_skill_count >> c.items[0] >> c.items[1] >> c.headquarters_owned;
    check(bool(in), "Truncated commander");
    return c;
}
struct Sample {
    rules::CommanderSnapshot recipient, donor, after;
};
std::map<std::string, Sample> compare_reference(const fs::path &path, const rules::CombatDefinitions &defs) {
    std::ifstream in(path);
    std::string tag, label;
    int version, removed;
    check(bool(in >> tag >> version) && tag == "EW4-REGROUP-REFERENCE" && version == 1, "Reference header");
    std::map<std::string, Sample> samples;
    while (in >> tag && tag != "END") {
        check(tag == "CASE" && bool(in >> label), "Case framing");
        Sample sample{read_commander(in, "SOURCE"), read_commander(in, "DONOR"), read_commander(in, "AFTER")};
        check(bool(in >> tag >> removed) && tag == "REMOVED" && removed == 1, "Original removal failed");
        check(rules::regrouped_commander(sample.recipient, sample.donor, defs) == sample.after,
              "Original regroup differs: " + label);
        check(samples.emplace(label, sample).second, "Duplicate reference case");
    }
    check(tag == "END" && samples.size() == 65 && !(in >> tag), "Reference incomplete");
    return samples;
}
int main(int argc, char **argv) {
    try {
        check(argc == 3 || argc == 5, "regroup-test assets reference [career new-output]");
        const fs::path assets(argv[1]);
        std::ifstream input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto &defs = catalog.definitions;
        const auto samples = compare_reference(argv[2], defs);
        std::cout << "65 frozen original regroup transfers and removals match\n";
        if (argc == 3)
            return 0;
        auto c = persistence::decode_career_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                 text(assets / "profile-content-id.txt"), defs)
                     .state;
        const fs::path output(argv[4]);
        check(!fs::exists(output), "Output already exists");
        auto &hq = runtime::headquarters(c);
        check(c.battle && hq.commander_roster == std::vector<int>{195}, "Expected preserved main sample");
        const auto &sample = samples.at("ability-26-4");
        hq.reserve_commanders.at(195) = sample.recipient;
        hq.reserve_commanders.emplace(26, sample.donor);
        hq.reserve_commanders.emplace(25, rules::make_headquarters_commander(defs, 25));
        hq.commander_roster = {195, 26, 25};
        for (int i = 6; i < 28; ++i)
            c.inventory.slots[i] = {};
        const auto initial = c;
        for (int id : {-1, 195, 26, 25})
            for (int donor : {-1, 195, 26, 25})
                (void)runtime::preview_regroup(c, defs, id, donor);
        check(c == initial, "Preview changed state");
        check(!runtime::regroup_commander(c, defs, 195, 195) && !runtime::regroup_commander(c, defs, 195, -1) &&
                  c == initial,
              "Rejected regroup mutated state");
        auto deployed = c;
        int deployment = -1;
        for (int i = 0; i < static_cast<int>(deployed.battle->position.tiles.size()); ++i)
            if (runtime::can_deploy_commander(deployed, i, 26)) {
                deployment = i;
                break;
            }
        check(deployment >= 0 && runtime::deploy_commander(deployed, defs, deployment, 26), "Deployment fixture");
        check(runtime::preview_regroup(deployed, defs, 195, 26) == sample.after,
              "Deployed donor preview differs from original growth");
        check(runtime::regroup_commander(deployed, defs, 195, 26) &&
                  !deployed.battle->position.tiles[deployment].unit->commander &&
                  runtime::headquarters(deployed).reserve_commanders.at(195) == sample.after,
              "Deployed donor was not reconciled with HQ");
        auto save = [&](const char *name, const runtime::CareerState &state) {
            const auto dir = output / name;
            fs::create_directories(dir);
            persistence::save_career(dir, state, defs, 0);
            check(persistence::load_career(dir, c.content_id, c.profile_content_id, defs).saved->state == state,
                  "Full save roundtrip differs");
        };
        save("initial", c);
        auto expected = initial;
        auto &expected_hq = runtime::headquarters(expected);
        expected_hq.reserve_commanders.at(195) = sample.after;
        expected_hq.reserve_commanders.erase(26);
        expected_hq.commander_roster = {195, 25};
        check(runtime::regroup_commander(c, defs, 195, 26) && c == expected,
              "Original result/removal or unrelated career field differs");
        save("after", c);
        auto playing = c;
        int infantry = -1;
        for (int i = 0; i < static_cast<int>(playing.battle->position.tiles.size()); ++i) {
            const auto &unit = playing.battle->position.tiles[i].unit;
            if (unit && defs.armies.at(unit->definition_index).category == rules::ArmyCategory::infantry &&
                runtime::can_deploy_commander(playing, i, 195)) {
                infantry = i;
                break;
            }
        }
        check(infantry >= 0 && runtime::deploy_commander(playing, defs, infantry, 195), "Regroup deployment");
        const auto &unit = *playing.battle->position.tiles[infantry].unit;
        check(
            unit.commander == sample.after &&
                rules::resolve_damage_unit(playing.battle->position, defs, infantry).commander_category_ability ==
                    5 &&
                unit.maximum_strength == defs.armies.at(unit.definition_index).base_strength + 10 &&
                rules::commander_nobility_recovery(unit.commander->nobility_rank) == 1,
            "Regroup state did not reach authoritative combat/AI inputs and strength");
        save("after-deploy", playing);
        std::cout << "Regrouped commander feeds combat/AI inputs at infantry tile " << infantry << '\n';
        const auto after = c;
        check(!runtime::regroup_commander(c, defs, 195, 26) && c == after, "Double consumption accepted");
        // Damaged reference detection proves comparisons do not merely count rows.
        auto incorrect = sample.after;
        ++incorrect.rank_experience;
        check(rules::regrouped_commander(sample.recipient, sample.donor, defs) != incorrect,
              "Changed original expectation was accepted");
        std::cout
            << "Read-only previews, invalid/duplicate refusal, deployed donor binding, original whole-state "
               "result and "
               "save recovery passed; donor equipment removed, other inventory/currency/RNG/battle unchanged\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
