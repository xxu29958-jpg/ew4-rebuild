#include "duel_record.hpp"
#include "recorded_harvest.hpp"
#include "operator_fixture.hpp"
#include "rules/card_action.hpp"

namespace {
using namespace operator_test;
namespace fs = std::filesystem;

using Row = std::map<std::string, std::string>;
std::vector<Row> read_rows(const fs::path& path) {
    std::ifstream in(path);
    std::string header, line;
    expect(bool(std::getline(in, header)), "missing record header");
    std::vector<Row> rows;
    while (std::getline(in, line)) {
        std::istringstream names(header), values(line);
        std::string name, value;
        auto& row = rows.emplace_back();
        while (std::getline(names, name, '\t')) {
            expect(bool(std::getline(values, value, '\t')), "missing record value");
            row.emplace(name, value);
        }
    }
    return rows;
}

void verify(const fs::path& dir) {
    Fixture f;
    auto& g = f.g;
    auto& board = g.position;
    board.tiles[17].unit.reset();
    board.dynamic_battlefield = false;
    f.defs.cards[0] = {CardKind::recruit, 0, 0, 0, 0, 0};
    f.defs.construction_recruits.at(0).at(0).push_back({0, 0});
    const auto historical = g;
    const auto recruit = board.next_unit_identity;
    {
        tools::DuelRecord record(dir, "fixture", 0, 1, 1, "enhanced", "enhanced",
                                 true, true, 2, g.content_id, "standard", "");
        record.enable_exchanges();
        record.snapshot(g, f.defs);
        expect(execute_card_purchase(board, f.defs, 1, 0, 17).purchased, "recruit failed");
        record.observe_recruitment(board, f.defs, 17, recruit);
        const auto next = board.next_unit_identity;
        expect(!execute_card_purchase(board, f.defs, 1, 0, 17).purchased, "occupied purchase accepted");
        record.observe_recruitment(board, f.defs, 17, next);
        board.tiles[17].unit->strength = 1;
        const auto pair = record.participants(board, 1, g.battle.round, 0, 16, 17);
        const auto attack = execute_attack(board, f.defs, {0, 16, 17, true}, g.battle,
                                           g.headquarters, g.battle_random, g.platform_random);
        expect(attack.status == AttackStatus::applied && !board.tiles[17].unit, "expected fatal hit");
        record.observe_attack(attack, pair);
        const auto empty = record.participants(board, 2, g.battle.round, 0, 3, 17);
        const auto rejected = execute_attack(board, f.defs, {0, 3, 17, true}, g.battle,
                                             g.headquarters, g.battle_random, g.platform_random);
        expect(rejected.status == AttackStatus::no_unit, "expected the second target to be gone");
        record.observe_attack(rejected, empty);
        ++g.battle.round;
        record.snapshot(g, f.defs);
        ++g.battle.round;
        record.snapshot(g, f.defs);
        record.complete(2, &g, &f.defs);
    }
    const auto hits = read_rows(dir / "exchanges.tsv");
    expect(hits.size() == 2 && hits[0].at("applied") == "1" && hits[0].at("defender") == "1" &&
           hits[0].at("victim") == std::to_string(recruit) && hits[0].at("victim_loss") == "1",
           "use the defeated unit's actual seat and cap direct damage by its remaining strength");
    expect(hits[1].at("applied") == "0" && hits[1].at("victim") == "0" &&
           hits[1].at("actor_loss") == "0" && hits[1].at("victim_loss") == "0",
           "rejected follow-up cannot inherit the previous target or damage");
    int found = 0;
    for (const auto& row : read_rows(dir / "unit-lineage.tsv")) {
        if (row.at("unit_identity") != std::to_string(recruit)) continue;
        ++found;
        expect(row.at("country") == "1" && row.at("army_type") == "0" &&
               row.at("battles_fought") == "1", "lost recruit owner or final engagement");
    }
    expect(found == 1, "expected one record for the short-lived recruit");
    int snapshots = 0;
    for (const auto& row : read_rows(dir / "rounds.tsv")) {
        if (row.at("seat") != "1") continue;
        ++snapshots;
        const auto expected = row.at("round") == "2" ? "1" : "0";
        expect(row.at("units_created") == expected && row.at("units_removed") == expected,
               "creation and removal must each be counted once");
    }
    expect(snapshots == 3, "missing country snapshot");

    // Seek by byte position across repeated checks. Text-mode CRLF
    // translation otherwise invalidates this offset on MinGW.
    std::ifstream snapshots_in(dir / "rounds.tsv", std::ios::binary);
    std::string header;
    expect(bool(std::getline(snapshots_in, header)), "missing harvest snapshot");
    harvest::check_round(snapshots_in, historical.battle.round, historical.position, f.defs);
    harvest::check_round(snapshots_in, g.battle.round - 1, board, f.defs);
    const auto last = snapshots_in.tellg();
    auto reject = [&] {
        snapshots_in.clear();
        snapshots_in.seekg(last);
        try {
            harvest::check_round(snapshots_in, g.battle.round, board, f.defs);
        } catch (const std::runtime_error&) {
            return;
        }
        throw std::runtime_error("corrupt recorded window accepted");
    };
    ++board.countries.at(1).resources.food;
    reject();
    --board.countries.at(1).resources.food;
    ++board.tiles[16].unit->strength;
    reject();
    --board.tiles[16].unit->strength;
    ++g.battle.round;
    reject();
    --g.battle.round;
    snapshots_in.clear();
    snapshots_in.seekg(last);
    harvest::check_round(snapshots_in, g.battle.round, board, f.defs);
    std::istringstream empty;
    try {
        harvest::check_round(empty, g.battle.round, board, f.defs);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("missing record accepted");
}
}

int main(int argc, char** argv) try {
    expect(argc == 2, "expected scratch directory");
    verify(fs::path(argv[1]) / ("recruit-" + std::to_string(tools::DuelRecord::Clock::now().time_since_epoch().count())));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
