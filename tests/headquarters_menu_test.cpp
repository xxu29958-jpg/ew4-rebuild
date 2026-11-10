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
int main(int argc, char **argv) {
    try {
        check(argc == 5, "headquarters-menu-test assets career new-output target-tile");
        const fs::path assets(argv[1]), output(argv[3]);
        const int tile = std::stoi(argv[4]);
        std::ifstream input(assets / "combat-catalog.txt"), items_input(assets / "items.txt");
        const auto catalog = content::read_combat_catalog(input);
        const auto &defs = catalog.definitions;
        const auto items = runtime::read_item_catalog(items_input, text(assets / "item-content-id.txt"));
        auto c = persistence::decode_career_save(tools::read_file(argv[2]), text(assets / "content-id.txt"),
                                                 text(assets / "profile-content-id.txt"), defs)
                     .state;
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
            check(loaded.saved && loaded.saved->format_version == 5 && loaded.saved->state == c,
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
