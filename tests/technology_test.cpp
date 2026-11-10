#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/card_action.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
using namespace ew4;
namespace fs = std::filesystem;
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string text(const fs::path &p) {
    std::ifstream f(p);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}
struct Fixture {
    fs::path assets;
    content::CombatCatalog content;
    runtime::CampaignCatalog campaigns;
    runtime::CampaignTechnologyCatalog technology;
    std::string pack, profile;
    Fixture(fs::path a) : assets(std::move(a)) {
        std::istringstream c(text(assets / "combat-catalog.txt")), p(text(assets / "campaigns.txt")),
            t(text(assets / "technology.txt"));
        content = content::read_combat_catalog(c);
        campaigns = runtime::read_campaign_catalog(p, text(assets / "campaign-content-id.txt"));
        technology = runtime::read_campaign_technology(t, text(assets / "technology-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    runtime::CareerState load(const fs::path &p) {
        return persistence::decode_career_save(tools::read_file(p), pack, profile, content.definitions).state;
    }
    void save(const fs::path &p, const runtime::CareerState &c) {
        check(!fs::exists(p), "Output exists");
        fs::create_directories(p);
        persistence::save_career(p, c, content.definitions, 0);
        check(persistence::load_career(p, pack, profile, content.definitions).saved->state == c,
              "Save roundtrip differs");
    }
};
void compare_reference(Fixture &f, const fs::path &path, runtime::CareerState c) {
    runtime::initialize_campaign_technology(c, f.technology);
    for (auto &line : c.campaign->lines)
        for (auto &mission : line) {
            mission.best_stars = 1;
            mission.unlocked = true;
        }
    std::ifstream in(path);
    std::string tag;
    int version;
    check(bool(in >> tag >> version) && tag == "EW4-TECHNOLOGY" && version == 1, "Reference header");
    int count = 0;
    while (in >> tag && tag == "BUY") {
        int line, type, level, balance, price, eligible, result, next, left;
        check(bool(in >> line >> type >> level >> balance >> price >> eligible >> result >> next >> left),
              "Reference row");
        c.technology->levels.at(line).at(type) = level;
        c.inventory.slots[0].quantity = balance;
        const auto before = c;
        auto expected = c;
        expected.technology->levels.at(line).at(type) = next;
        expected.inventory.slots[0].quantity = left;
        auto cost = runtime::campaign_technology_price(f.technology, type, level);
        check(cost.value_or(-1) == price && (cost && balance >= *cost) == bool(eligible),
              "Original price/eligibility differs");
        check(runtime::upgrade_campaign_technology(c, f.campaigns, f.technology, line, type) == bool(result) &&
                  c == expected,
              "Original technology purchase or complete state differs");
        if (!result)
            check(c == before, "Rejected purchase mutated state");
        ++count;
    }
    check(tag == "COUNTRY", "Country framing");
    runtime::CampaignTechnologyLevels levels{};
    for (auto &value : levels)
        check(bool(in >> value), "Country row");
    auto game = *c.battle;
    game.battle.game_mode = 1;
    auto expected = game;
    for (auto &[id, country] : expected.position.countries) {
        (void)id;
        if (country.ai_controlled)
            continue;
        for (int i = 0; i < 22; ++i)
            country.army_technology[i] = levels[i];
        country.income_technology.food = levels[22];
        country.income_technology.money = levels[23];
        country.income_technology.industry = levels[24];
        country.transport_technology = levels[25];
        break;
    }
    runtime::apply_campaign_technology(game, levels);
    check(game == expected, "Original 26-word consumer changes unexpected state");
    check(bool(in >> tag) && tag == "END" && !(in >> tag), "Reference end");
    check(!runtime::campaign_technology_price(f.technology, -1, 0) &&
              !runtime::campaign_technology_price(f.technology, 26, 0),
          "Invalid type");
    std::cout << count << " original price/eligibility/purchase cases and 26-word country consumer match\n";
}
void qualify(Fixture &f, const fs::path &input, const fs::path &reference_path, const fs::path &out) {
    check(!fs::exists(out), "Qualification output exists");
    auto original = f.load(input);
    compare_reference(f, reference_path, original);
    auto c = original;
    check(runtime::initialize_campaign_technology(c, f.technology), "Expected old-format profile");
    auto expected = original;
    expected.technology = runtime::CampaignTechnologyState{f.technology.content_id, f.technology.initial};
    check(c == expected, "Migration changed prior state");
    check(!runtime::initialize_campaign_technology(c, f.technology) && c == expected,
          "Repeated initialization changed state");
    f.save(out / "migrated", c);
    // Exercise actual old-format write protection and byte-identical backup.
    fs::create_directories(out / "migration");
    fs::copy_file(input, out / "migration/slot-a.ew4save");
    auto old = persistence::load_career(out / "migration", f.pack, f.profile, f.content.definitions);
    persistence::save_career(out / "migration", c, f.content.definitions, old.saved->generation);
    bool backed = false;
    for (const auto &e : fs::directory_iterator(out / "migration"))
        if (e.path().filename().string().starts_with("format-v5-"))
            backed = tools::read_file(e.path()) == tools::read_file(input);
    check(backed, "Original format5 bytes not retained");
    auto invalid = c;
    invalid.technology->levels[0][0] = 4;
    bool rejected = false;
    try {
        persistence::encode_career_save(invalid, 1, f.content.definitions);
    } catch (const persistence::SaveError &) {
        rejected = true;
    }
    check(rejected, "Invalid technology save accepted");
    const auto unchanged = c;
    check(!runtime::upgrade_campaign_technology(c, f.campaigns, f.technology, 5, 0) && c == unchanged,
          "Locked line changed");
    c.inventory.slots[0].quantity = 14;
    f.save(out / "initial", c);
    expected = c;
    expected.technology->levels[0][0] = 2;
    expected.inventory.slots[0].quantity = 8;
    check(runtime::upgrade_campaign_technology(c, f.campaigns, f.technology, 0, 0) && c == expected,
          "Militia purchase differs");
    f.save(out / "after-militia", c);
    expected.technology->levels[0][5] = 0;
    expected.inventory.slots[0].quantity = 0;
    check(runtime::upgrade_campaign_technology(c, f.campaigns, f.technology, 0, 5) && c == expected,
          "Machine gun unlock differs");
    f.save(out / "after-unlock", c);
    check(!runtime::upgrade_campaign_technology(c, f.campaigns, f.technology, 0, 0) && c == expected,
          "Insufficient stars changed state");
    auto data = reference::read_battle_data(tools::read_file(f.assets / "campaign1_01.btl"),
                                            reference::PayloadKind::scenario);
    auto world = reference::read_world_map(tools::read_file(f.assets / "europe.bin"));
    auto next = runtime::new_game(data, world, f.content, f.pack, 1, -1, 1729, &c.technology->levels[0]);
    const auto &owner = next.position.countries.at(next.turn.current_country);
    check(owner.army_technology[0] == 2 && owner.army_technology[5] == 0,
          "New campaign did not consume HQ technology");
    bool recruited = false;
    for (int tile : owner.territory_order)
        for (const auto &[id, card] : f.content.definitions.cards) {
            if (recruited || card.army_type != 0 ||
                !rules::can_play_card(next.position, f.content.definitions, next.turn.current_country, id, tile))
                continue;
            auto purchase = rules::execute_card_purchase(next.position, f.content.definitions,
                                                         next.turn.current_country, id, tile);
            if (purchase.recruited) {
                check(next.position.tiles.at(tile).unit->veteran_level == 2,
                      "Recruitment did not use upgraded technology");
                recruited = true;
            }
        }
    check(recruited, "No actual recruit consumer executed");
    std::cout << "Format5 bytes backed up; format6 roundtrip/invalid/locked/insufficient guards passed; two "
                 "upgrades only alter Star and their technology; new campaign recruitment uses veteran level2\n";
}
int main(int argc, char **argv) {
    try {
        check(argc >= 4, "technology-test --qualify assets save reference output | --compare/--migrated/--start "
                         "assets expected actual");
        Fixture f(argv[2]);
        std::string mode = argv[1];
        if (mode == "--qualify" && argc == 6)
            qualify(f, argv[3], argv[4], argv[5]);
        else if (mode == "--resume-test" && argc == 4) {
            auto c = f.load(argv[3]);
            check(c.active_campaign_file == "campaign1_01.btl", "Expected recorded career campaign");
            c.technology->levels[0][0] = 3;
            c.technology->levels[1][0] = -1;
            auto expected = c;
            for (auto &[id, country] : expected.battle->position.countries) {
                (void)id;
                if (!country.ai_controlled) {
                    country.army_technology[0] = 3;
                    break;
                }
            }
            check(runtime::synchronize_campaign_technology(c, f.campaigns) && c == expected,
                  "Resume changed wrong country, line, existing units or other state");
            check(!runtime::synchronize_campaign_technology(c, f.campaigns) && c == expected,
                  "Repeated resume changed state");
            std::cout << "Suspended campaign selects its own line; only the human technology changes, existing "
                         "recruited unit and other state remain\n";
        } else if (argc == 5) {
            auto expected = f.load(argv[3]), actual = f.load(argv[4]);
            if (mode == "--migrated")
                runtime::initialize_campaign_technology(expected, f.technology);
            else if (mode == "--start") {
                const auto slot = actual.battle_slot;
                const auto split = slot.rfind('-');
                const auto file = actual.active_campaign_file;
                const auto seed = static_cast<std::uint32_t>(std::stoull(slot.substr(split + 1)));
                const auto data = reference::read_battle_data(tools::read_file(f.assets / file),
                                                              reference::PayloadKind::scenario);
                const auto world = reference::read_world_map(
                    tools::read_file(f.assets / (data.header.map_id() == 1 ? "europe.bin" : "america.bin")));
                const auto &levels = expected.technology->levels.at(f.campaigns.scenarios.at(file).line);
                auto next = runtime::new_game(data, world, f.content, f.pack, 1, -1, seed, &levels);
                runtime::start_campaign_battle(expected, std::move(next), slot, f.campaigns, file);
            } else if (mode == "--recruit") {
                auto &battle = *expected.battle;
                int prompts = 0;
                while (battle.turn.prompt != rules::TurnPrompt::none) {
                    check(++prompts <= 10, "Prompt loop");
                    rules::acknowledge_turn_prompt(battle.position, f.content.definitions, battle.battle,
                                                   battle.turn, battle.battle_random);
                }
                check(rules::can_play_card(battle.position, f.content.definitions, battle.turn.current_country, 0,
                                           2551),
                      "Militia not selectable");
                check(rules::execute_card_purchase(battle.position, f.content.definitions,
                                                   battle.turn.current_country, 0, 2551)
                          .recruited,
                      "Militia purchase did not recruit");
                check(battle.position.tiles.at(2551).unit->veteran_level == 2,
                      "Upgraded recruitment lost veteran level");
            } else
                check(mode == "--compare", "Unknown comparison mode");
            check(expected == actual, "Complete career states differ");
            std::cout << "Complete career states match\n";
        } else
            throw std::runtime_error("Unknown arguments");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
