#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream in(path);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
struct Inputs {
    content::CombatCatalog combat;
    runtime::ConquestCatalog conquest;
    std::string pack, profile;
    explicit Inputs(const fs::path &assets) {
        std::ifstream a(assets / "combat-catalog.txt"), b(assets / "conquests.txt");
        combat = content::read_combat_catalog(a);
        conquest = runtime::read_conquest_catalog(b, text(assets / "conquest-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    persistence::SavedCareer read(const fs::path &path) const {
        return persistence::decode_career_save(tools::read_file(path), pack, profile, combat.definitions);
    }
    runtime::CareerState fresh() const {
        auto c = runtime::new_career(pack, profile);
        runtime::initialize_conquest_progress(c, conquest);
        return c;
    }
};
void compare_reference(const Inputs &data, const fs::path &path) {
    std::ifstream in(path);
    std::string tag;
    int version;
    in >> tag >> version;
    check(tag == "EW4-CONQUEST-REFERENCE" && version == 1, "Original reference framing");
    int scores = 0, awards = 0, countries = 0;
    auto records = data.fresh();
    while (in >> tag && tag != "END") {
        auto c = data.fresh();
        if (tag == "S") {
            int continent, round, count, rank, noble, stars, money, industry, food, normal, asia, eligible;
            in >> continent >> round >> count >> rank >> noble >> stars >> money >> industry >> food >> normal >>
                asia >> eligible;
            c.battle.emplace();
            c.battle->battle.round = round;
            c.battle->position.countries[0].resources = {money, industry, food};
            c.battle->position.countries[0].ai_controlled = false;
            for (int i = 0; i < count; ++i) {
                c.battle->headquarters.commander_roster.push_back(i);
                auto &commander = c.battle->headquarters.reserve_commanders[i];
                commander.rank = rank;
                commander.nobility_rank = noble;
            }
            c.campaign.emplace();
            for (int i = 0; i < 160; ++i)
                c.campaign->lines[i / 20][i % 20].best_stars = i < stars / 5 ? 5 : i == stars / 5 ? stars % 5 : 0;
            if (runtime::conquest_score(c, continent, false) != normal ||
                runtime::conquest_score(c, continent, true) != asia)
                throw std::runtime_error("Original score mismatch at case " + std::to_string(scores));
            check(runtime::conquest_asia_available(round, continent) == bool(eligible),
                  "Original Asia eligibility mismatch");
            ++scores;
        } else if (tag == "A") {
            int continent, score, mask, old, best, expected_mask, unlocked;
            in >> continent >> score >> mask >> old >> best >> expected_mask >> unlocked;
            auto &p = *c.conquest;
            p.best_scores[continent] = old;
            for (int i = 0; i < 8; ++i)
                p.princess_unlocked[i] = (mask >> i) & 1;
            const int actual = runtime::record_conquest_score(p, data.conquest, continent, score);
            int actual_mask = 0;
            for (int i = 0; i < 8; ++i)
                actual_mask |= int(p.princess_unlocked[i]) << i;
            check(actual == unlocked && actual_mask == expected_mask && p.best_scores[continent] == best,
                  "Original princess unlock/best mismatch");
            ++awards;
        } else if (tag == "C") {
            std::string name;
            int count;
            in >> name >> count;
            std::vector<std::string> expected(count);
            for (auto &entry : expected)
                in >> entry;
            runtime::record_conquest_country(*records.conquest, 2, name);
            check(records.conquest->completed_countries[2] == expected, "Original country history differs");
            ++countries;
        } else
            throw std::runtime_error("Unknown reference row");
        check(bool(in), "Truncated reference observation");
    }
    check(tag == "END" && scores == 156 && awards == 17 && countries == 9, "Incomplete original observations");
    std::cout << "Matched 156 paired original normal/Asia scores and eligibility, 17 unlock boundaries, 9 country "
                 "records\n";
}
void qualify(const Inputs &data, const fs::path &legacy, const fs::path &output) {
    const auto old = data.read(legacy);
    check(old.format_version == 3 && old.state.battle && !old.state.battle->battle.player_won,
          "Expected existing ongoing v3 career");
    auto c = old.state;
    check(runtime::initialize_conquest_progress(c, data.conquest) && c.active_conquest_file == "conquest1.btl",
          "Ongoing conquest migration not attached");
    auto prior = c;
    prior.conquest.reset();
    prior.active_conquest_file.clear();
    check(prior == old.state, "Migration changed existing career state");
    fs::create_directories(output / "migration");
    fs::copy_file(legacy, output / "migration/slot-a.ew4save");
    persistence::save_career(output / "migration", c, data.combat.definitions, old.generation);
    check(tools::read_file(output / "migration" /
                           ("format-v3-generation-" + std::to_string(old.generation) + ".ew4save")) ==
              tools::read_file(legacy),
          "Old career bytes not backed up");
    check(persistence::load_career(output / "migration", data.pack, data.profile, data.combat.definitions)
                  .saved->state == c,
          "Migrated state changed on restore");
    auto save = [&](const std::string &name) {
        fs::create_directories(output / name);
        persistence::save_career(output / name, c, data.combat.definitions, 0);
        check(persistence::load_career(output / name, data.pack, data.profile, data.combat.definitions)
                      .saved->state == c,
              "Conquest state roundtrip differs");
    };
    save("main-expected");
    auto &s = *c.battle;
    while (s.turn.prompt != rules::TurnPrompt::none)
        rules::acknowledge_turn_prompt(s.position, data.combat.definitions, s.battle, s.turn, s.battle_random);
    int source = -1, target = -1;
    for (int i = 0; i < int(s.position.tiles.size()) && source < 0; ++i) {
        if (!s.position.tiles[i].unit || s.position.tiles[i].country != s.turn.current_country)
            continue;
        for (int id : rules::attack_targets(s.position, data.combat.definitions, i))
            if (s.position.tiles[id].unit) {
                source = i;
                target = id;
                break;
            }
    }
    if (source < 0) {
        int enemy_country = -1;
        const int group = s.position.countries.at(s.turn.current_country).relationship_group;
        for (const auto &[id, country] : s.position.countries)
            if (country.ai_controlled && country.relationship_group != group) {
                enemy_country = id;
                break;
            }
        check(enemy_country >= 0, "Conquest fixture has no opposing country");
        for (int i = 0; i < int(s.position.tiles.size()) && source < 0; ++i) {
            const auto &tile = s.position.tiles[i];
            if (tile.country != s.turn.current_country || !tile.unit || tile.unit->commander ||
                tile.unit->attack_blocked ||
                data.combat.definitions.armies.at(tile.unit->definition_index).category !=
                    rules::ArmyCategory::infantry)
                continue;
            for (int adjacent : s.position.grid.neighbors(i)) {
                if (adjacent < 0)
                    continue;
                auto &next = s.position.tiles[adjacent];
                if (!next.active || next.unit || next.terrain_id == 1)
                    continue;
                rules::change_territory_owner(s.position, adjacent, enemy_country);
                next.unit = *tile.unit;
                next.unit->identity = rules::allocate_unit_identity(s.position);
                source = i;
                target = adjacent;
                break;
            }
        }
    }
    check(source >= 0, "Cannot prepare controlled adjacent enemy");
    const int enemy = *s.position.tiles[target].country;
    const int human_group = s.position.countries.at(s.turn.current_country).relationship_group;
    // Explicit controlled near-win fixture: one remaining hostile country/unit.
    // This tests terminal consumers, not a natural complete conquest playthrough.
    for (auto &[id, country] : s.position.countries)
        if (id != enemy)
            country.relationship_group = human_group;
    s.position.countries.at(enemy).survival_mode = 1;
    for (int i = 0; i < int(s.position.tiles.size()); ++i)
        if (i != target && s.position.tiles[i].country == enemy)
            s.position.tiles[i].unit.reset();
    s.position.tiles[target].unit->strength = 1;
    s.battle.events.clear();
    for (const auto &[id, country] : s.position.countries) {
        (void)country;
        rules::refresh_country_attack_cache(s.position, data.combat.definitions, id);
    }
    check(!rules::refresh_battle_result(s.position, s.battle), "Conquest fixture prematurely terminal");
    const int medals = s.headquarters.medals;
    save("fixture");
    auto ongoing = c;
    check(!runtime::settle_conquest_battle(c, data.conquest) && c == ongoing, "Ongoing conquest settled");
    const auto attack =
        rules::execute_attack(s.position, data.combat.definitions, {s.turn.current_country, source, target, false},
                              s.battle, s.headquarters, s.battle_random, s.platform_random);
    std::cout << "Controlled attack status " << int(attack.status) << " won "
              << s.battle.player_won.value_or(false) << " source " << source << " target " << target
              << " targetHP " << (s.position.tiles[target].unit ? s.position.tiles[target].unit->strength : 0)
              << " enemy " << enemy << " group " << s.position.countries.at(enemy).relationship_group
              << " defeated " << rules::country_is_defeated(s.position, enemy) << '\n';
    check(attack.status == rules::AttackStatus::applied && rules::country_is_defeated(s.position, enemy),
          "Final attack did not eliminate controlled enemy");
    save("after-attack");
    // The original country-transfer branch deliberately skips immediate victory
    // refresh. Drive the existing AI/turn consumers until they report victory.
    rules::advance_battle_turn(s.position, data.combat.definitions, s.battle, s.turn, s.battle_random);
    int ticks = 0;
    while (!s.battle.player_won && s.position.countries.at(s.turn.current_country).ai_controlled) {
        check(++ticks < 10000, "Conquest terminal scheduler did not return");
        while (s.turn.prompt != rules::TurnPrompt::none)
            rules::acknowledge_turn_prompt(s.position, data.combat.definitions, s.battle, s.turn, s.battle_random);
        if (s.ai.submitted)
            rules::settle_ai_command(s.position, data.combat.definitions, s.battle, s.turn, s.headquarters, s.ai,
                                     s.battle_random, s.platform_random);
        else {
            (void)rules::report_next_elimination(s.position, s.battle, false);
            rules::advance_ai_tick(s.position, data.combat.definitions, s.battle, s.turn, s.headquarters, s.ai,
                                   s.bounds, s.battle_random, s.platform_random, false);
        }
    }
    check(s.battle.player_won == true, "Existing AI/turn consumers did not settle conquest victory");
    std::cout << "Conquest victory after " << ticks << " AI steps, round " << s.battle.round << '\n';
    const int after_attack_medals = s.headquarters.medals;
    check(runtime::settle_conquest_battle(c, data.conquest), "Victory not settled");
    check(c.conquest_result->selected_continent == -1 &&
              c.conquest->best_scores == std::array<std::int32_t, 3>{} &&
              s.headquarters.medals == after_attack_medals,
          "Pending choice awarded early or changed medals");
    save("pending");
    const auto pending = c;
    check(!runtime::settle_conquest_battle(c, data.conquest) && c == pending, "Repeated victory changed progress");
    bool rejected = false;
    try {
        runtime::start_career_battle(c, {}, "new");
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    check(rejected && c == pending, "Unresolved choice lost on new battle");
    check(runtime::choose_conquest_result(c, data.conquest, false), "Normal conquest choice rejected");
    check(c.conquest_result->unlocked_princess == 0 &&
              c.conquest->completed_countries[0] == std::vector<std::string>{"fra"},
          "Expected first European unlock/country");
    save("normal");
    const auto normal = c;
    check(!runtime::choose_conquest_result(c, data.conquest, true) && c == normal &&
              !runtime::settle_conquest_battle(c, data.conquest),
          "Choice/reward applied twice");
    for (auto stage : {persistence::SaveStage::pending_written, persistence::SaveStage::pending_flushed}) {
        bool interrupted = false;
        try {
            persistence::save_career(output / "pending", normal, data.combat.definitions, 1, [&](auto actual) {
                if (stage == actual) {
                    interrupted = true;
                    throw std::runtime_error("injected write interruption");
                }
            });
        } catch (const std::runtime_error &) {
        }
        check(interrupted &&
                  persistence::load_career(output / "pending", data.pack, data.profile, data.combat.definitions)
                          .saved->state == pending,
              "Partial conquest result survived failed write");
    }
    auto full = c;
    full.unlocked_commander_slots = int(runtime::headquarters(full).commander_roster.size());
    const auto full_before = full;
    check(!runtime::claim_princess(full, data.combat.definitions, data.conquest, 0) && full == full_before,
          "Full HQ consumed princess");
    check(!runtime::claim_princess(c, data.combat.definitions, data.conquest, 1) && c == normal,
          "Locked princess claimed");
    check(runtime::claim_princess(c, data.combat.definitions, data.conquest, 0), "Unlocked princess claim failed");
    const auto claimed = c;
    check(!runtime::claim_princess(c, data.combat.definitions, data.conquest, 0) && c == claimed &&
              runtime::headquarters(c).medals == after_attack_medals,
          "Princess duplicate/charge");
    save("claimed");
    c = pending;
    check(runtime::choose_conquest_result(c, data.conquest, true) && c.conquest_result->selected_continent == 2 &&
              c.conquest->best_scores[0] == 0 && c.conquest->best_scores[2] == c.conquest_result->asia_score,
          "Asia choice mixed record categories");
    save("asia");
    auto defeated = ongoing;
    defeated.battle->battle.player_won = false;
    check(runtime::settle_conquest_battle(defeated, data.conquest) &&
              defeated.conquest_result->normal_score == 0 && defeated.conquest->completed_countries[0].empty(),
          "Defeat earned conquest progress");
    c = defeated;
    save("defeated");
    auto late = ongoing;
    late.battle->battle.player_won = true;
    late.battle->battle.round = 66;
    check(runtime::settle_conquest_battle(late, data.conquest) && late.conquest_result->selected_continent == 0 &&
              late.conquest_result->asia_score == 0,
          "Late victory offered Asia");
    std::ofstream out(output / "fixture.json");
    out << "{\"source\":" << source << ",\"target\":" << target
        << ",\"normal\":" << normal.conquest_result->normal_score
        << ",\"asia\":" << pending.conquest_result->asia_score << ",\"medals_before_attack\":" << medals
        << ",\"medals_after_attack\":" << after_attack_medals << '}';
    std::cout << "Migration/backup, final attack " << source << "->" << target
              << ", pending/restart/choice, duplicate protection, atomic save failure, princess capacity/claim, "
                 "loss/late victory passed. Scores "
              << normal.conquest_result->normal_score << '/' << pending.conquest_result->asia_score << '\n';
}
int main(int argc, char **argv) {
    try {
        check(argc >= 4, "conquest-test --reference assets matrix | --qualify assets legacy output | --compare "
                         "assets expected actual");
        const Inputs data(argv[2]);
        if (std::string(argv[1]) == "--ui-fixtures" && argc == 5) {
            const auto source = data.read(argv[3]).state;
            const fs::path output = argv[4];
            check(source.battle && !source.active_conquest_file.empty() && !fs::exists(output),
                  "UI fixtures require an active conquest and a new output directory");
            fs::create_directories(output);
            for (const auto &name : {"choice", "late", "defeat"}) {
                auto c = source;
                c.conquest_result.reset();
                c.battle->battle.player_won = std::string(name) != "defeat";
                c.battle->battle.round = std::string(name) == "late" ? 70 : 40;
                c.battle->turn.prompt = rules::TurnPrompt::none;
                c.battle->turn.dialogue.reset();
                check(runtime::settle_conquest_battle(c, data.conquest), "Fixture settlement failed");
                check(c.conquest_result->selected_continent ==
                          (std::string(name) == "choice" ? -1 : data.conquest.scenarios.at(c.active_conquest_file).continent),
                      "Unexpected fixture result branch");
                const auto bytes = persistence::encode_career_save(c, 1, data.combat.definitions);
                std::ofstream file(output / (std::string(name) + ".ew4save"), std::ios::binary);
                file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
                check(bool(file), "Fixture write failed");
                std::cout << name << " controlled terminal round " << c.battle->battle.round
                          << " normal " << c.conquest_result->normal_score << " asia "
                          << c.conquest_result->asia_score << '\n';
            }
        } else if (std::string(argv[1]) == "--ui-compare" && argc == 6) {
            auto expected = data.read(argv[3]).state;
            const std::string action = argv[5];
            if (action == "entry") {
                runtime::prepare_battle_entry_random(*expected.battle);
                runtime::restore_battle_entry_units(*expected.battle, data.combat.definitions);
                runtime::select_battle_music(*expected.battle);
            }
            else if (action == "asia" || action == "local")
                check(runtime::choose_conquest_result(expected, data.conquest, action == "asia"),
                      "Expected choice rejected");
            else check(action == "same", "Unknown UI comparison action");
            check(expected == data.read(argv[4]).state, "Full career differs from conquest UI expectation");
            std::cout << "Complete career matches " << action << "; battle, scores, unlocks, HQ and both RNG streams included\n";
        } else if (std::string(argv[1]) == "--reference")
            compare_reference(data, argv[3]);
        else if (std::string(argv[1]) == "--qualify" && argc == 5)
            qualify(data, argv[3], argv[4]);
        else if (std::string(argv[1]) == "--compare" && argc == 5) {
            check(data.read(argv[3]).state == data.read(argv[4]).state,
                  "Full Android career differs from expected conquest state");
            std::cout << "Complete Android battle, profile, conquest, princess, inventory and RNG state equal\n";
        } else if (std::string(argv[1]) == "--next" && argc == 5) {
            const auto prior = data.read(argv[3]).state, next = data.read(argv[4]).state;
            check(next.battle && !next.battle->battle.player_won && next.battle->battle.round == 1 &&
                      next.battle->battle.game_mode == 2 && next.active_conquest_file == "conquest1.btl" &&
                      next.battle_slot != prior.battle_slot && !next.conquest_result &&
                      next.conquest == prior.conquest && next.campaign == prior.campaign &&
                      next.inventory == prior.inventory &&
                      runtime::headquarters(next) == runtime::headquarters(prior) &&
                      next.battle->platform_random.state() == prior.battle->platform_random.state(),
                  "Next conquest lost persistent reward/bank/commanders or reused terminal state");
            check(runtime::headquarters(next).reserve_commanders.contains(202) &&
                      next.conquest->princess_claimed[0],
                  "Claimed princess did not enter next conquest");
            std::cout << "Fresh conquest round 1 retained scores, countries, princess, HQ, inventory, campaign "
                         "and platform stream\n";
        } else
            throw std::runtime_error("Unknown arguments");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
