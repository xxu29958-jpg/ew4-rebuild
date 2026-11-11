#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/new_game.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void check(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    check(input.good(), "Missing fixture input");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void write_bytes(const fs::path &path, const std::vector<std::byte> &bytes) {
    check(!fs::exists(path), "Refusing to replace retained test evidence");
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    check(output.good(), "Cannot write test fixture");
}
struct Inputs {
    fs::path assets;
    content::CombatCatalog combat;
    runtime::ItemCatalog items;
    std::string pack, profile;
    explicit Inputs(fs::path root) : assets(std::move(root)) {
        std::istringstream definitions(text(assets / "combat-catalog.txt"));
        combat = content::read_combat_catalog(definitions);
        std::istringstream item_data(text(assets / "items.txt"));
        items = runtime::read_item_catalog(item_data, text(assets / "item-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    reference::BattleData scenario(const std::string &file) const {
        return reference::read_battle_data(tools::read_file(assets / file), reference::PayloadKind::scenario);
    }
    reference::WorldMap world(const reference::BattleData &battle) const {
        return reference::read_world_map(tools::read_file(assets / (battle.header.map_id() == 1 ? "europe.bin" : "america.bin")));
    }
    runtime::CareerState fresh() const {
        auto c = runtime::new_career(pack, profile);
        runtime::initialize_item_inventory(c, items);
        auto initial = scenario("campaign1_01.btl");
        auto battle = runtime::new_game(initial, world(initial), combat, pack, 1, -1, 1);
        for (int i = 0; battle.turn.prompt != rules::TurnPrompt::none && i < 10; ++i)
            rules::acknowledge_turn_prompt(battle.position, combat.definitions, battle.battle,
                                           battle.turn, battle.battle_random);
        check(battle.turn.prompt == rules::TurnPrompt::none, "Initial battle prompt did not finish");
        runtime::start_career_battle(c, std::move(battle), "campaign1_01.btl");
        return c;
    }
};
void compare_dump(std::istream &in, const runtime::CareerState &c, const runtime::ItemCatalog &items,
                  bool duplicate_equipment_cache) {
    std::string tag;
    in >> tag;
    check(tag == "BANK", "Reference bank framing");
    for (const auto &slot : c.inventory.slots) {
        int item, quantity;
        in >> item >> quantity;
        check(item == slot.item && quantity == slot.quantity, "Original bank differs");
    }
    in >> tag;
    check(tag == "STORE", "Reference shelf framing");
    const auto &offers = runtime::battle_shop_offers(c, 2783);
    for (int i = 0; i < 14; ++i) {
        int item, quantity, available;
        in >> item >> quantity >> available;
        check(item == offers[i].item && quantity == offers[i].quantity, "Original shelf differs");
        // Original updates only the bought equipment slot's UI cache. A second
        // identical slot is stale until refresh, but bank uniqueness rejects it.
        if (!(duplicate_equipment_cache && i == 1))
            check(bool(available) == runtime::battle_shop_item_available(c, items, 2783, i),
                  "Original availability differs");
    }
    check(bool(in), "Truncated reference dump");
}
void compare_reference(const Inputs &data, const fs::path &path) {
    std::ifstream in(path);
    std::string tag;
    int version, quotes = 0, transactions = 0;
    in >> tag >> version;
    check(tag == "EW4-BATTLE-SHOP" && version == 1, "Reference header");
    auto base = data.fresh();
    check(runtime::can_open_battle_shop(base, 2783), "Toulon shop not accessible");
    runtime::CareerState previous;
    while (in >> tag && tag != "END") {
        auto c = base;
        auto &tile = c.battle->position.tiles.at(2783);
        check(tile.unit && tile.unit->commander, "Missing Toulon garrison fixture");
        auto &commander = *tile.unit->commander;
        if (tag == "QUOTE") {
            int ai, nobility, business, item;
            runtime::BattleShopQuote expected{};
            in >> ai >> nobility >> business >> item >> expected.buy_price >> expected.buy_discount
               >> expected.sell_price >> expected.sell_bonus;
            c.battle->position.countries.at(*tile.country).ai_controlled = ai != 0;
            commander.nobility_rank = nobility;
            commander.abilities[5] = business;
            const auto before = c;
            check(runtime::quote_battle_shop_item(c, data.items, 2783, item) == expected && c == before,
                  "Original quote differs or query mutates state");
            ++quotes;
        } else if (tag == "NO_COMMANDER") {
            int no_map;
            runtime::BattleShopQuote expected{};
            in >> no_map >> expected.buy_price >> expected.buy_discount >> expected.sell_price >> expected.sell_bonus;
            tile.unit->commander.reset();
            if (no_map) c.battle.reset();
            check(runtime::quote_battle_shop_item(c, data.items, 2783, 13) == expected, "Unstaffed shop price");
            ++quotes;
        } else if (tag == "BUY") {
            int variant, success, balance;
            in >> variant >> success >> balance;
            for (auto &slot : c.inventory.slots) slot.quantity = 0;
            commander.nobility_rank = 0;
            commander.abilities[5] = 3;
            runtime::BattleItemShop shop;
            shop.tile = 2783;
            const int item = variant < 5 ? 13 : 23;
            shop.offers[0] = {item, variant == 3 ? 0 : 1};
            shop.offers[1] = {item, 1};
            c.battle->item_shops = std::vector<runtime::BattleItemShop>{shop};
            runtime::headquarters(c).medals = variant == 1 ? 13 : 350;
            if (variant == 2 || variant == 4) c.inventory.slots[3].quantity = variant == 2 ? 99 : 98;
            if (variant == 6) {
                auto owner = rules::make_headquarters_commander(data.combat.definitions, 195);
                owner.items = {23, -1};
                runtime::headquarters(c).commander_roster = {195};
                runtime::headquarters(c).reserve_commanders[195] = owner;
            }
            if (variant == 7)
                for (int i = 6; i < 28; ++i) c.inventory.slots[i] = {10000 + i, 1};
            const auto before = c;
            check(runtime::can_buy_battle_shop_item(c, data.items, 2783, 0) == bool(success) && c == before,
                  "Original purchase eligibility differs");
            check(runtime::buy_battle_shop_item(c, data.items, 2783, 0) == bool(success) &&
                  runtime::headquarters(c).medals == balance, "Original purchase differs");
            if (!success) check(c == before, "Failed purchase changes state");
            compare_dump(in, c, data.items, variant == 5);
            if (variant == 5)
                check(!runtime::can_buy_battle_shop_item(c, data.items, 2783, 1), "Duplicate equipment allowed");
            previous = c;
            ++transactions;
        } else if (tag == "SELL") {
            int variant, success, balance;
            in >> variant >> success >> balance;
            check(runtime::sell_battle_shop_item(previous, data.items, 2783, variant == 0 ? 13 : 23) == bool(success) &&
                  runtime::headquarters(previous).medals == balance, "Original sale differs");
            compare_dump(in, previous, data.items, false);
            ++transactions;
        } else throw std::runtime_error("Unknown reference row");
        check(bool(in), "Truncated reference row");
    }
    check(tag == "END" && quotes == 702 && transactions == 10, "Incomplete source matrix");
    std::cout << "PASS: 702 source quotes and 10 transactions, complete bank and shelf comparison\n";
}
void qualify(const Inputs &data, const fs::path &output, const fs::path &legacy_path) {
    check(!fs::exists(output), "Qualification output already exists; preserve previous evidence");
    fs::create_directories(output / "atomic");
    auto c = data.fresh();
    const auto &defs = data.combat.definitions;
    const auto initial = data.scenario("campaign1_01.btl");
    const auto world = data.world(initial);
    std::istringstream files(text(data.assets / "scenario-files.txt"));
    int scenario_count = 0, shop_count = 0;
    for (std::string file; std::getline(files, file);) {
        if (!file.empty() && file.back() == '\r') file.pop_back();
        if (file.empty() || file.starts_with("multiplay")) continue;
        const auto source = data.scenario(file);
        const int mode = file.starts_with("conquest") ? 2 : file.starts_with("tutorials") ? 4 : 1;
        const auto loaded = runtime::new_game(source, data.world(source), data.combat, data.pack, mode, 0, 1);
        shop_count += static_cast<int>(loaded.item_shops->size());
        ++scenario_count;
    }
    check(scenario_count == 95 && shop_count == 151, "Playable content shop coverage differs");
    check(c.battle->item_shops->size() == 2, "Toulon stock not loaded");
    auto empty_garrison = c;
    empty_garrison.battle->position.tiles[2783].unit.reset();
    check(runtime::can_open_battle_shop(empty_garrison, 2783), "Unstaffed friendly shop rejected");
    for (int variant = 0; variant < 6; ++variant) {
        auto invalid = c;
        if (variant == 0) invalid.battle->position.tiles[2783].country = 1;
        if (variant == 1) invalid.battle->position.tiles[2783].construction->facility = 1;
        if (variant == 2) invalid.battle->turn.prompt = rules::TurnPrompt::dialogue;
        if (variant == 3) invalid.battle->battle.player_won = true;
        if (variant == 4) invalid.battle->item_shops.reset();
        if (variant == 5) invalid.battle->position.countries.at(invalid.battle->turn.current_country).ai_controlled = true;
        const auto before = invalid;
        check(!runtime::buy_battle_shop_item(invalid, data.items, 2783, 0) &&
              !runtime::sell_battle_shop_item(invalid, data.items, 2783, 13) && invalid == before,
              "Unavailable shop changed state");
    }
    check(runtime::quote_battle_shop_item(c, data.items, 2783, 13) == runtime::BattleShopQuote{14,12,10,12},
          "Natural Toulon quote differs from original UI");
    const auto before = c;
    auto generation = persistence::save_career(output / "atomic", c, defs, 0);
    auto candidate = c;
    check(runtime::buy_battle_shop_item(candidate, data.items, 2783, 0), "Purchase fixture rejected");
    bool failed = false;
    try {
        persistence::save_career(output / "atomic", candidate, defs, generation, [](persistence::SaveStage stage) {
            if (stage == persistence::SaveStage::pending_flushed) throw std::runtime_error("Injected durable-write interruption");
        });
    } catch (const std::exception &) { failed = true; }
    auto restored = persistence::load_career(output / "atomic", data.pack, data.profile, defs);
    check(failed && c == before && restored.saved->state == before, "Failed commit lost transaction atomicity");
    generation = persistence::save_career(output / "atomic", candidate, defs, generation);
    c = candidate;
    restored = persistence::load_career(output / "atomic", data.pack, data.profile, defs);
    check(restored.saved->state == c && restored.saved->format_version == persistence::current_career_format,
          "Committed purchase not restored completely");
    check(runtime::headquarters(c).medals == 336 && c.inventory.slots[3].quantity == 3 &&
          runtime::battle_shop_offers(c, 2783)[0].quantity == 0 &&
          runtime::battle_shop_offers(c, 2783)[1].quantity == 1, "Purchase replayed or consumed wrong slot");
    const auto purchased = c;
    check(!runtime::buy_battle_shop_item(c, data.items, 2783, 0) && c == purchased, "Sold-out slot bought twice");
    check(!runtime::restore_initial_battle_content(*c.battle, initial, world, data.combat) && c == purchased,
          "Current stock reset during upgrade");
    check(runtime::sell_battle_shop_item(c, data.items, 2783, 13) && runtime::headquarters(c).medals == 346,
          "Natural sale differs from original UI");
    persistence::save_career(output / "atomic", c, defs, generation);
    check(persistence::load_career(output / "atomic", data.pack, data.profile, defs).saved->state == c,
          "Sale cold restore differs");
    auto manually_loaded = runtime::restore_career_battle(c, before);
    check(manually_loaded.inventory == c.inventory && runtime::headquarters(manually_loaded) == runtime::headquarters(c) &&
          manually_loaded.battle->item_shops == before.battle->item_shops, "Manual load rewinds global bank/HQ");
    const auto bytes = persistence::encode_game_save(*c.battle, 1, defs);
    check(persistence::decode_game_save(bytes, data.pack, defs).state == *c.battle, "Standalone battle shop codec");
    auto bad = c;
    bad.battle->item_shops->push_back(bad.battle->item_shops->front());
    bool rejected = false;
    try { persistence::encode_career_save(bad, 1, defs); } catch (const persistence::SaveError &) { rejected = true; }
    check(rejected, "Duplicate shop locations accepted");
    const auto legacy_bytes = tools::read_file(legacy_path);
    auto old = persistence::decode_career_save(legacy_bytes, data.pack, data.profile, defs);
    check(old.format_version == 10 && old.state.battle && !old.state.battle->item_shops,
          "v10 legacy missing-stock sentinel lost");
    auto upgraded = old.state;
    const auto suffix = upgraded.battle_slot.find(".btl");
    check(suffix != std::string::npos, "Legacy scenario identity missing");
    const auto original = data.scenario(upgraded.battle_slot.substr(0, suffix + 4));
    check(runtime::restore_initial_battle_content(*upgraded.battle, original, data.world(original), data.combat),
          "Legacy shop initialization missing");
    auto retained = upgraded;
    retained.battle->item_shops.reset();
    for (auto& [id, country] : retained.battle->position.countries)
        country.headquarters_deployment_capacity = old.state.battle->position.countries.at(id).headquarters_deployment_capacity;
    check(retained == old.state, "Legacy upgrade changed existing progress");
    fs::create_directories(output / "upgrade");
    write_bytes(output / "upgrade/slot-a.ew4save", legacy_bytes);
    persistence::save_career(output / "upgrade", upgraded, defs, old.generation);
    check(persistence::load_career(output / "upgrade", data.pack, data.profile, defs).saved->state == upgraded,
          "Upgraded whole career differs");
    const auto backup = output / "upgrade" / ("format-v10-generation-" + std::to_string(old.generation) + ".ew4save");
    check(tools::read_file(backup) == legacy_bytes, "Legacy original-byte backup missing");
    write_bytes(output / "ui-seed.ew4save", persistence::encode_career_save(before, 1, defs));
    write_bytes(output / "ui-expected.ew4save", persistence::encode_career_save(c, 3, defs));
    std::cout << "PASS: shop gates, atomic failed-write/retry, complete cold restore, manual-slot ownership, v10 byte-preserving upgrade\n";
}
int main(int argc, char **argv) {
    try {
        if (argc == 5 && std::string(argv[1]) == "--upgrade-expected") {
            const Inputs data(argv[2]);
            auto c = persistence::decode_career_save(tools::read_file(argv[3]), data.pack, data.profile,
                                                     data.combat.definitions).state;
            check(c.battle && c.campaign && c.conquest && c.academy && c.technology &&
                  c.inventory.content_id == data.items.content_id, "Expected an initialized installed career");
            c.battle->battle_random = rules::BattleRandom{};
            c.battle->platform_random = rules::PlatformRandom{};
            const auto suffix = c.battle_slot.find(".btl");
            check(suffix != std::string::npos, "Installed battle scenario missing");
            const auto initial = data.scenario(c.battle_slot.substr(0, suffix + 4));
            check(runtime::restore_initial_battle_content(*c.battle, initial, data.world(initial), data.combat),
                  "Installed career did not need shop migration");
            write_bytes(argv[4], persistence::encode_career_save(c, 1, data.combat.definitions));
            std::cout << "Wrote expected installed career upgrade, including existing cold-start stream contract\n";
            return 0;
        }
        if (argc == 5 && std::string(argv[1]) == "--ui-expected") {
            const Inputs data(argv[2]);
            auto c = persistence::decode_career_save(tools::read_file(argv[3]), data.pack, data.profile,
                                                     data.combat.definitions).state;
            check(runtime::buy_battle_shop_item(c, data.items, 2783, 0), "Expected UI purchase");
            check(runtime::sell_battle_shop_item(c, data.items, 2783, 13), "Expected UI sale");
            write_bytes(argv[4], persistence::encode_career_save(c, 1, data.combat.definitions));
            std::cout << "Wrote complete expected career after source-verified buy/sell\n";
            return 0;
        }
        check(argc == 5, "Usage: battle-shop-test assets source-matrix output legacy-v10");
        const Inputs data(argv[1]);
        compare_reference(data, argv[2]);
        qualify(data, argv[3], argv[4]);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
