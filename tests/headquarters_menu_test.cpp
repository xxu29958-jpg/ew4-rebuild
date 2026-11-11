#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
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
std::string text(const fs::path &p) {
    std::ifstream in(p);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
void qualify_store(const fs::path &assets, runtime::CareerState c, const fs::path &output, int day,
                   const rules::CombatDefinitions &defs, const runtime::ItemCatalog &items) {
    std::ifstream input(assets / "conquests.txt");
    const auto conquests = runtime::read_conquest_catalog(input, text(assets / "conquest-content-id.txt"));
    check(c.conquest && runtime::headquarters(c).commander_roster.size() == 3,
          "Expected three-commander QA career");
    runtime::headquarters(c).medals = 4000;
    for (int i = 6; i < 28; ++i)
        c.inventory.slots[i] = {};
    c.inventory.shop = {};
    c.inventory.shop[0] = {11, 1};
    c.inventory.shop[7] = {23, 1};
    c.inventory.shop[8] = {0, 1};
    c.inventory.shop_day = day;
    check(runtime::record_conquest_score(*c.conquest, conquests, 0, 450) == 0, "Controlled princess unlock");
    const auto initial = c;
    for (int slot = -1; slot <= 14; ++slot)
        (void)runtime::can_buy_item(c, items, slot);
    for (int id = -1; id <= 8; ++id)
        (void)runtime::can_claim_princess(c, conquests, id);
    check(c == initial && runtime::can_buy_item(c, items, 7) && runtime::can_claim_princess(c, conquests, 0),
          "Store/claim queries changed state or rejected valid input");
    auto full = c;
    full.unlocked_commander_slots = 3;
    const auto full_before = full;
    check(!runtime::can_claim_princess(full, conquests, 0) && !runtime::claim_princess(full, defs, conquests, 0) &&
              full == full_before,
          "Full headquarters accepted claim");
    auto write = [&](const char *name) {
        const auto path = output / name;
        check(!fs::exists(path), "Output exists");
        fs::create_directories(path);
        persistence::save_career(path, c, defs, 0);
        const auto loaded = persistence::load_career(path, c.content_id, c.profile_content_id, defs);
        check(loaded.saved && loaded.saved->state == c, "Store/claim roundtrip differs");
    };
    write("fixture");
    check(!runtime::refresh_item_shop(c, items, day) && c == initial, "Same-day opening changed stock/RNG");
    check(runtime::buy_item(c, items, 7) && runtime::headquarters(c).medals == 3930, "Buy bayonet debit");
    write("after-buy");
    const auto bought = c;
    check(!runtime::can_buy_item(c, items, 7) && !runtime::buy_item(c, items, 7) && c == bought,
          "Duplicate equipment purchase");
    check(runtime::sell_item(c, items, 23) && runtime::headquarters(c).medals == 3972 &&
              runtime::can_buy_item(c, items, 7),
          "Sell/reavailability differs");
    write("after-sell");
    check(runtime::buy_item(c, items, 0) &&
              c.inventory.slots[1].quantity == initial.inventory.slots[1].quantity + 1,
          "Consumable quantity differs");
    write("after-consumable");
    const auto consumed = c;
    check(!runtime::can_buy_item(c, items, 0) && !runtime::buy_item(c, items, 0) && c == consumed,
          "Sold consumable purchased again");
    check(runtime::claim_princess(c, defs, conquests, 0) &&
              runtime::headquarters(c).commander_roster.size() == 4 &&
              runtime::headquarters(c).medals == runtime::headquarters(consumed).medals,
          "Princess claim/charge differs");
    write("after-claim");
    const auto claimed = c;
    check(!runtime::can_claim_princess(c, conquests, 0) && !runtime::claim_princess(c, defs, conquests, 0) &&
              c == claimed,
          "Princess duplicate claim");
    std::cout << "Store/princess queries are read-only; equipment buy/sell, consumable stock, capacity, claim and "
                 "restart state passed. "
              << runtime::headquarters(c).medals << " medals, princess " << conquests.princesses[0].commander
              << '\n';
}
int main(int argc, char **argv) {
    try {
        check(argc == 5 || argc == 6, "headquarters-menu-test assets career new-output target-tile | assets "
                                      "career new-output shop-day --store");
        const fs::path assets(argv[1]), output(argv[3]);
        const int tile = std::stoi(argv[4]);
        std::ifstream input(assets / "combat-catalog.txt"), items_input(assets / "items.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto &defs = catalog.definitions;
        const auto items = runtime::read_item_catalog(items_input, text(assets / "item-content-id.txt"));
        auto c = persistence::decode_career_save(tools::read_file(argv[2]), text(assets / "content-id.txt"),
                                                 text(assets / "profile-content-id.txt"), defs)
                     .state;
        if (argc == 6) {
            if (std::string(argv[5]) == "--shop-open") {
                const auto before = c;
                const bool changed = runtime::refresh_item_shop(c, items, tile);
                auto normalized = c;
                normalized.inventory.shop = before.inventory.shop;
                normalized.inventory.shop_day = before.inventory.shop_day;
                normalized.inventory.idle_random = before.inventory.idle_random;
                if (normalized.battle)
                    normalized.battle->platform_random = before.battle->platform_random;
                check(normalized == before, "Shop opening changed unrelated career state");
                check(!fs::exists(output), "Output exists");
                fs::create_directories(output);
                persistence::save_career(output, c, defs, 0);
                check(persistence::load_career(output, c.content_id, c.profile_content_id, defs).saved->state == c,
                      "Refreshed shop roundtrip differs");
                std::cout << "Shop open changed " << changed << ", day " << before.inventory.shop_day << " -> "
                          << c.inventory.shop_day << "; only offers, date and shared random stream may differ\n";
                return 0;
            }
            check(std::string(argv[5]) == "--store", "Unknown qualification mode");
            qualify_store(assets, c, output, tile, defs, items);
            return 0;
        }
        check(c.battle && c.academy && runtime::headquarters(c).commander_roster.size() == 3,
              "Expected protected academy QA sample");
        auto &hq = runtime::headquarters(c);
        hq.medals = 4000;
        for (int i = 6; i < 28; ++i)
            c.inventory.slots[i] = {};
        c.inventory.slots[6] = {23, 1};
        c.inventory.slots[7] = {0, 1};
        int flag = -1;
        for (const auto &[id, item] : items.items)
            if (item.flag) {
                flag = id;
                break;
            }
        check(flag >= 0, "No flag definition");
        c.inventory.slots[8] = {flag, 1};
        auto &caradja = hq.reserve_commanders.at(195);
        check(caradja.items == std::array<int, 2>{-1, -1} && caradja.rank == 0 && caradja.rank_experience == 38,
              "Expected Caradja progression");
        const auto before_queries = c;
        for (int id : hq.commander_roster) {
            for (const auto &slot : c.inventory.slots)
                (void)runtime::can_equip_item(c, defs, items, id, slot.item);
            for (int slot = -1; slot < 3; ++slot)
                (void)runtime::can_unequip_item(c, items, id, slot);
            (void)runtime::can_deploy_commander(c, tile, id);
        }
        check(c == before_queries, "Snapshot queries mutated career");
        check(!runtime::can_equip_item(c, defs, items, 195, flag) &&
                  !runtime::can_equip_item(c, defs, items, 195, 11) &&
                  !runtime::can_equip_item(c, defs, items, -1, 23),
              "Invalid equipment eligible");
        check(runtime::can_deploy_commander(c, tile, 195), "QA deployment target unavailable");
        check(!runtime::can_deploy_commander(c, -1, 195) && !runtime::can_deploy_commander(c, tile, -1),
              "Invalid deployment eligible");
        auto ai = c;
        ai.battle->position.countries.at(ai.battle->turn.current_country).ai_controlled = true;
        const auto ai_before = ai;
        check(!runtime::can_deploy_commander(ai, tile, 195) && !runtime::deploy_commander(ai, defs, tile, 195) &&
                  ai == ai_before,
              "AI deployment mutation");
        auto write = [&](const char *name) {
            const auto path = output / name;
            check(!fs::exists(path), "Output exists");
            fs::create_directories(path);
            persistence::save_career(path, c, defs, 0);
            const auto loaded = persistence::load_career(path, c.content_id, c.profile_content_id, defs);
            check(loaded.saved && loaded.saved->format_version == persistence::current_career_format && loaded.saved->state == c,
                  "Headquarters full state roundtrip differs");
        };
        write("fixture");
        check(runtime::equip_item(c, defs, items, 195, 23), "Equip bayonet");
        write("after-bayonet");
        check(runtime::unequip_item(c, defs, items, 195, 0) && c == before_queries, "Unequip return differs");
        write("after-unequip");
        check(runtime::equip_item(c, defs, items, 195, 0), "Equip horse");
        write("after-horse");
        check(runtime::promote_commander(c, 195, rules::CommanderPromotion::rank) &&
                  runtime::headquarters(c).medals == 3996,
              "Promotion debit differs");
        write("after-rank");
        check(runtime::deploy_commander(c, defs, tile, 195), "Deployment failed");
        write("after-deploy");
        const auto deployed = c;
        check(!runtime::can_deploy_commander(c, tile, 145) && !runtime::deploy_commander(c, defs, tile, 145) &&
                  c == deployed,
              "Occupied deployment target changed state");
        check(runtime::can_unequip_item(c, items, 195, 0) && runtime::unequip_item(c, defs, items, 195, 0),
              "Deployed unequip");
        write("after-deployed-unequip");
        std::cout << "Snapshot queries preserve full state; equip, unequip, promotion, deployment and deployed "
                     "gear roundtrip passed. Tile "
                  << tile << " flag " << flag << '\n';
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
