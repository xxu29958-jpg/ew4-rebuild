#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/new_game.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void compare_reference(const fs::path &path) {
    std::ifstream in(path);
    std::string tag;
    int version, count = 0;
    check(bool(in >> tag >> version) && tag == "EW4-PROMOTION-REFERENCE" && version == 1, "Reference header");
    while (in >> tag && tag != "END") {
        std::array<int, 15> row{};
        for (auto &value : row)
            check(bool(in >> value), "Truncated reference row");
        const auto kind = static_cast<rules::CommanderPromotion>(row[0]);
        rules::CommanderSnapshot c{};
        c.rank = row[2];
        c.nobility_rank = row[3];
        c.rank_experience = row[4];
        c.nobility_experience = row[5];
        const auto before = c;
        int medals = row[1];
        for (int k = 0; k < 3; ++k)
            check(rules::commander_promotion_cost(c, static_cast<rules::CommanderPromotion>(k)) == row[6 + k],
                  "Original quote differs");
        const bool ok = rules::purchase_commander_promotion(c, medals, kind);
        check(ok == bool(row[9]) && medals == row[10] && c.rank == row[11] && c.nobility_rank == row[12] &&
                  c.rank_experience == row[13] && c.nobility_experience == row[14],
              "Original purchase differs");
        if (!ok)
            check(c == before && medals == row[1], "Rejected purchase mutated state");
        ++count;
    }
    check(tag == "END" && count == 108 && !(in >> tag), "Reference framing/count");
    std::cout << "108 frozen original promotion quotes and transactions match\n";
}
void compare_deployed_reference(const fs::path &path) {
    std::ifstream in(path);
    std::string tag;
    int version;
    check(bool(in >> tag >> version) && tag == "EW4-PROMOTION-DEPLOYED" && version == 1, "Deployed header");
    for (int i = 0; i < 3; ++i) {
        int kind, ok, same, hp, maximum, rank, noble;
        check(bool(in >> kind >> ok >> same >> hp >> maximum >> rank >> noble) && kind == i,
              "Deployed record framing");
        rules::CombatUnitSnapshot unit{};
        unit.strength = 63;
        unit.maximum_strength = 125;
        unit.commander = rules::CommanderSnapshot{};
        unit.commander->rank = unit.commander->nobility_rank = 2;
        auto before = unit;
        int medals = 10000;
        check(rules::purchase_commander_promotion(*unit.commander, medals,
                                                  static_cast<rules::CommanderPromotion>(kind)) == bool(ok) &&
                  unit.strength == hp && unit.maximum_strength == maximum && unit.commander->rank == rank &&
                  unit.commander->nobility_rank == noble,
              "Deployed original transaction differs");
        before.commander = unit.commander;
        check((unit == before) == bool(same), "Deployed unit changed outside commander");
    }
    check(bool(in >> tag) && tag == "END" && !(in >> tag), "Deployed reference trailing data");
    std::cout << "3 frozen original deployed purchases preserve all unit fields outside commander\n";
}
std::string text(const fs::path &path) {
    std::ifstream in(path);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
void qualify(const fs::path &assets, const fs::path &save, const fs::path &out) {
    std::ifstream input(assets / "combat-catalog.txt");
    const auto catalog = content::read_combat_catalog(input);
    const auto &defs = catalog.definitions;
    auto c = persistence::decode_career_save(tools::read_file(save), text(assets / "content-id.txt"),
                                             text(assets / "profile-content-id.txt"), defs)
                 .state;
    check(c.battle && runtime::headquarters(c).reserve_commanders.contains(195),
          "Expected protected Caradja career sample");
    auto &hq = runtime::headquarters(c);
    hq.medals = 4000;
    auto &commander = hq.reserve_commanders.at(195);
    commander.rank = commander.nobility_rank = commander.nobility_experience = 0;
    commander.rank_experience = 38;
    auto write = [&](const std::string &name, const runtime::CareerState &state) {
        check(!fs::exists(out / name), "Qualification output already exists");
        fs::create_directories(out / name);
        persistence::save_career(out / name, state, defs, 0);
        const auto restored =
            persistence::load_career(out / name, state.content_id, state.profile_content_id, defs);
        check(restored.saved && restored.saved->state == state &&
                  restored.saved->format_version == persistence::current_career_format,
              "Promotion complete career roundtrip");
    };
    write("reserve-fixture", c);
    auto rejected = c;
    check(!runtime::promote_commander(c, 99999, rules::CommanderPromotion::rank) && c == rejected,
          "Unowned commander accepted");
    hq.medals = 3;
    rejected = c;
    check(!runtime::promote_commander(c, 195, rules::CommanderPromotion::rank) && c == rejected,
          "Insufficient balance mutated career");
    hq.medals = 4000;
    const auto base = c;
    for (int kind = 0; kind < 3; ++kind) {
        check(runtime::promote_commander(c, 195, static_cast<rules::CommanderPromotion>(kind)),
              "Reserve promotion refused");
        check(hq.medals == std::array{3996, 3976, 376}[kind], "Reserve debit differs from literal expectation");
        check(commander.rank == (kind == 2 ? 14 : 1) &&
                  commander.nobility_rank == (kind == 0   ? 0
                                              : kind == 1 ? 1
                                                          : 9) &&
                  commander.rank_experience == 0 && commander.nobility_experience == 0,
              "Reserve progression fields");
        write("reserve-after-" + std::to_string(kind), c);
    }
    rejected = c;
    for (int kind = 0; kind < 3; ++kind)
        check(!runtime::promote_commander(c, 195, static_cast<rules::CommanderPromotion>(kind)) && c == rejected,
              "Hidden zero-cost/maxed offer accepted by UI transaction");
    c = base;
    auto &s = *c.battle;
    int tile = -1;
    for (std::size_t i = 0; i < s.position.tiles.size(); ++i)
        if (s.position.tiles[i].unit && !s.position.tiles[i].unit->commander &&
            defs.armies.at(s.position.tiles[i].unit->definition_index).category == rules::ArmyCategory::infantry &&
            runtime::deploy_commander(c, defs, static_cast<int>(i), 195)) {
            tile = static_cast<int>(i);
            break;
        }
    check(tile >= 0, "No eligible deployment fixture");
    auto &unit = *s.position.tiles[tile].unit;
    unit.commander->rank = unit.commander->nobility_rank = 2;
    unit.commander->rank_experience = 0;
    rules::begin_unit_turn(unit, defs, s.position.countries.at(s.turn.current_country), s.battle.round);
    unit.strength = unit.maximum_strength / 2;
    const auto old_unit = unit;
    write("deployed-fixture", c);
    const auto deployed = c;
    s.position.countries.at(s.turn.current_country).ai_controlled = true;
    rejected = c;
    check(!runtime::promote_commander(c, 195, rules::CommanderPromotion::rank) && c == rejected,
          "Enemy-turn deployed upgrade accepted");
    c = deployed;
    for (int kind = 0; kind < 2; ++kind) {
        check(runtime::promote_commander(c, 195, static_cast<rules::CommanderPromotion>(kind)),
              "Deployed upgrade refused");
        const auto &now = *c.battle->position.tiles[tile].unit;
        auto expected = old_unit;
        expected.commander->rank = 3;
        expected.commander->nobility_rank = kind == 0 ? 2 : 3;
        check(now == expected && runtime::headquarters(c).medals == (kind == 0 ? 3990 : 3930),
              "Paid upgrade immediately changed unit fields or wrong bank");
        write("deployed-after-" + std::to_string(kind), c);
    }
    auto &upgraded = *c.battle->position.tiles[tile].unit;
    rules::begin_unit_turn(upgraded, defs, c.battle->position.countries.at(c.battle->turn.current_country),
                           c.battle->battle.round + 1);
    const int next_max = defs.armies.at(upgraded.definition_index).base_strength + 20;
    check(upgraded.maximum_strength == next_max &&
              upgraded.strength == old_unit.strength * next_max / old_unit.maximum_strength,
          "Paid rank did not reach next-turn strength consumer");
    check(rules::commander_nobility_recovery(3) == 3 && rules::commander_nobility_recovery(9) == 10,
          "Nobility recovery consumer");
    std::cout << "Reserve/deployed paid promotions, whole-career recovery, rejected actions and delayed HP "
                 "refresh passed; tile "
              << tile << '\n';
}
int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--reference")
            compare_reference(argv[2]);
        else if (argc == 3 && std::string(argv[1]) == "--deployed-reference")
            compare_deployed_reference(argv[2]);
        else if (argc == 5 && std::string(argv[1]) == "--qualify")
            qualify(argv[2], argv[3], argv[4]);
        else
            throw std::runtime_error("promotion-test --reference matrix | --qualify assets career output");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
