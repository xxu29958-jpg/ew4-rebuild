#include "file_bytes.hpp"
#include "persistence/save_store.hpp"
#include "rules/commander_assignment.hpp"
#include "rules/item_action.hpp"
#include "rules/unit_turn.hpp"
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
    std::ifstream f(p);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}
struct Inputs {
    content::CombatCatalog combat;
    runtime::ItemCatalog items;
    std::string pack, profile;
    explicit Inputs(const fs::path &assets) {
        std::ifstream a(assets / "combat-catalog.txt"), b(assets / "items.txt");
        combat = content::read_combat_catalog(a);
        items = runtime::read_item_catalog(b, text(assets / "item-content-id.txt"));
        pack = text(assets / "content-id.txt");
        profile = text(assets / "profile-content-id.txt");
    }
    runtime::CareerState fresh() const {
        auto c = runtime::new_career(pack, profile);
        runtime::initialize_item_inventory(c, items);
        for (auto &s : c.inventory.slots)
            s.quantity = 0;
        return c;
    }
};
void compare_dump(std::istream &in, const runtime::CareerState &c, const runtime::ItemCatalog &items,
                  bool all_flags) {
    std::string tag;
    in >> tag;
    check(tag == "BANK", "Bank framing");
    for (const auto &s : c.inventory.slots) {
        int id, qty;
        in >> id >> qty;
        check(id == s.item && qty == s.quantity, "Original bank differs");
    }
    in >> tag;
    check(tag == "STORE", "Store framing");
    for (int i = 0; i < 14; ++i) {
        int id, qty, available;
        in >> id >> qty >> available;
        check(id == c.inventory.shop[i].item && qty == c.inventory.shop[i].quantity, "Original stock differs");
        if (all_flags || id >= 0)
            check(bool(available) == runtime::shop_item_available(c, items, i), "Original availability differs");
    }
    check(bool(in), "Truncated original item observation");
}
void compare_reference(const Inputs &data, const fs::path &matrix) {
    std::ifstream in(matrix);
    std::string tag;
    int version;
    in >> tag >> version;
    check(tag == "EW4-ITEM-REFERENCE" && version == 1, "Reference header");
    int cases = 0;
    runtime::CareerState previous;
    while (in >> tag && tag != "END") {
        auto c = data.fresh();
        if (tag == "STOCK") {
            int v, next;
            in >> v >> next;
            if (v & 1)
                c.inventory.slots[6] = {0, 1};
            if (v & 2) {
                auto commander = rules::make_headquarters_commander(data.combat.definitions, 195);
                commander.items = {1, -1};
                c.idle_headquarters.commander_roster = {195};
                c.idle_headquarters.reserve_commanders[195] = commander;
            }
            c.inventory.idle_random = rules::PlatformRandom(19 + v * 101).state();
            check(runtime::refresh_item_shop(c, data.items, 1261010), "Stock refresh");
            rules::PlatformRandom r;
            r.restore(c.inventory.idle_random);
            check(r.next() == next, "Stock random consumption");
            compare_dump(in, c, data.items, true);
            const auto before = c;
            check(!runtime::refresh_item_shop(c, data.items, 1261010) && c == before, "Same date rerolled stock");
        } else if (tag == "BUY") {
            int v, ok, medals;
            in >> v >> ok >> medals;
            int id = v == 2 || v == 3 ? 13 : v == 4 ? 53 : 23;
            c.inventory.shop[0] = {id, 1};
            c.idle_headquarters.medals = v == 1 ? 69 : 1000;
            if (v == 2)
                c.inventory.slots[3].quantity = 99;
            if (v == 4)
                c.inventory.slots[0].quantity = 999;
            if (v == 5)
                for (int i = 6; i < 28; ++i)
                    c.inventory.slots[i] = {i + 10000, 1};
            // v6 forces an impossible derived flag without ownership. This is
            // a reference UI-cache observation, not an authoritative C++ state.
            if (v == 6) {
                std::string discard;
                std::getline(in, discard);
                check(!ok && medals == 1000, "Forced cache fixture");
                continue;
            }
            const auto before = c;
            check(runtime::can_buy_item(c, data.items, 0) == bool(ok) && c == before,
                  "Purchase eligibility differs or changes state");
            check(runtime::buy_item(c, data.items, 0) == bool(ok) && c.idle_headquarters.medals == medals,
                  "Original purchase differs");
            if (!ok)
                check(c == before, "Rejected purchase mutated state");
            compare_dump(in, c, data.items, false);
            previous = c;
        } else if (tag == "SELL") {
            int ok, medals;
            in >> ok >> medals;
            check(runtime::sell_item(previous, data.items, 23) == bool(ok) &&
                      previous.idle_headquarters.medals == medals,
                  "Original sale differs");
            compare_dump(in, previous, data.items, true);
        } else if (tag == "EQUIP") {
            int v, id, ok, slot, first, second, removed;
            in >> v >> id >> ok >> slot >> first >> second >> removed;
            auto defs = data.combat.definitions;
            auto commander = rules::make_headquarters_commander(defs, 195);
            commander.items = v == 3 ? std::array<int, 2>{23, 24} : std::array<int, 2>{-1, -1};
            commander.active_skill_count = v == 1 ? 1 : 0;
            defs.commanders[195].skills[0] = 0;
            c.idle_headquarters.commander_roster = {195};
            c.idle_headquarters.reserve_commanders[195] = commander;
            c.inventory.slots[id == 13 ? 3 : 6] = {id, 1};
            const auto before = c;
            check(runtime::can_equip_item(c, defs, data.items, 195, id) == bool(ok) && c == before,
                  "Equipment query differs from original or changes state");
            check(runtime::equip_item(c, defs, data.items, 195, id) == bool(ok),
                  "Original equipment eligibility differs");
            check(c.idle_headquarters.reserve_commanders.at(195).items == std::array<int, 2>{first, second},
                  "Original equipment slots differ");
            if (ok) {
                const auto equipped = c;
                check(runtime::can_unequip_item(c, data.items, 195, slot) && c == equipped,
                      "Unequip query changed state or rejected return");
                check(removed == id && runtime::unequip_item(c, defs, data.items, 195, slot) && c == before,
                      "Unequip inventory transfer");
            } else
                check(c == before, "Rejected equip mutated state");
        } else
            throw std::runtime_error("Unknown reference record");
        ++cases;
    }
    check(cases == 17 && tag == "END", "Incomplete reference cases");
    std::cout << "17 original state comparisons passed; forced stale cache fixture reported separately\n";
}
void qualify(const Inputs &data, const fs::path &legacy, const fs::path &output) {
    const auto old_bytes = tools::read_file(legacy);
    const auto old = persistence::decode_career_save(old_bytes, data.pack, data.profile, data.combat.definitions);
    check(old.format_version < 3 && old.state.battle, "Expected old active career");
    auto c = old.state;
    check(runtime::initialize_item_inventory(c, data.items), "Inventory migration missing");
    auto prior = c;
    prior.inventory = old.state.inventory;
    check(prior == old.state, "Inventory migration changed existing battle/profile");
    check(c.inventory.slots[0].quantity == old.state.inventory.slots[0].quantity &&
              c.inventory.slots[1].quantity == 2 && c.inventory.slots[3].quantity == 2 &&
              c.inventory.slots[4].quantity == 1,
          "Starter inventory or old stars lost");
    const auto migrated = c;
    check(!runtime::initialize_item_inventory(c, data.items) && c == migrated, "Repeated gifts");
    fs::create_directories(output / "migration");
    fs::copy_file(legacy, output / "migration/slot-a.ew4save");
    persistence::save_career(output / "migration", c, data.combat.definitions, old.generation);
    check(tools::read_file(output / "migration" /
                           ("format-v" + std::to_string(old.format_version) + "-generation-" +
                            std::to_string(old.generation) + ".ew4save")) == old_bytes,
          "Migration backup changed bytes");
    auto restored =
        persistence::load_career(output / "migration", data.pack, data.profile, data.combat.definitions);
    check(restored.saved->format_version == persistence::current_career_format && restored.saved->state == c,
          "Inventory save roundtrip");
    auto broken = c;
    broken.inventory.slots[6] = {23, 1};
    broken.inventory.slots[7] = {23, 1};
    bool rejected = false;
    try {
        persistence::encode_career_save(broken, 1, data.combat.definitions);
    } catch (const persistence::SaveError &) {
        rejected = true;
    }
    check(rejected, "Duplicate equipment persisted");
    if (c.battle->battle.player_won) {
        std::cout << "Terminal career migration preserved star balance " << c.inventory.slots[0].quantity
                  << " and receipt\n";
        return;
    }
    // A controlled QA balance and stock; only the separately packaged QA app
    // receives this fixture. Existing main player data is never replaced.
    runtime::headquarters(c).medals = 2000;
    c.inventory.shop_day = 1261010;
    c.inventory.shop[7] = {23, 1};
    c.inventory.shop[8] = {16, 1};
    auto &s = *c.battle;
    int tile_id = -1;
    for (int i = 0; i < int(s.position.tiles.size()); ++i) {
        auto &tile = s.position.tiles[i];
        if (tile.unit && !tile.unit->commander && tile.country == s.turn.current_country &&
            data.combat.definitions.armies.at(tile.unit->definition_index).category ==
                rules::ArmyCategory::infantry) {
            tile_id = i;
            break;
        }
    }
    check(tile_id >= 0 && runtime::deploy_commander(c, data.combat.definitions, tile_id, 195),
          "QA infantry deployment");
    fs::create_directories(output / "fixture");
    persistence::save_career(output / "fixture", c, data.combat.definitions, 0);
    check(runtime::buy_item(c, data.items, 7) && runtime::buy_item(c, data.items, 8), "QA gear purchases");
    check(runtime::equip_item(c, data.combat.definitions, data.items, 195, 23) &&
              runtime::equip_item(c, data.combat.definitions, data.items, 195, 16),
          "QA equip");
    check(s.position.tiles[tile_id].unit->movement ==
              data.combat.definitions.armies.at(s.position.tiles[tile_id].unit->definition_index).movement +
                  rules::commander_movement_bonus(*s.position.tiles[tile_id].unit, data.combat.definitions),
          "Equipment movement not updated");
    auto full = c;
    int fill = 6;
    for (const auto &[id, item] : data.items.items)
        if (!item.consumable && id != 23 && id != 16 && fill < 28)
            full.inventory.slots[fill++] = {id, 1};
    const auto before_full = full;
    check(!runtime::unequip_item(full, data.combat.definitions, data.items, 195, 0) && full == before_full,
          "Full bank lost equipped item");
    auto spent = c;
    spent.battle->position.tiles[tile_id].unit->movement = 0;
    check(runtime::unequip_item(spent, data.combat.definitions, data.items, 195, 1) &&
              spent.battle->position.tiles[tile_id].unit->movement == 0,
          "Unequip refreshed exhausted movement");
    auto carried = c;
    auto next = *old.state.battle;
    next.headquarters = {};
    next.platform_random = rules::PlatformRandom(7);
    runtime::start_career_battle(carried, next, "next");
    check(carried.battle->platform_random.state() == c.battle->platform_random.state() &&
              carried.inventory == c.inventory &&
              carried.battle->headquarters.reserve_commanders.at(195).items == std::array<int, 2>{23, 16},
          "Next battle lost inventory, equipment or random stream");
    const auto equipped = c;
    check(!runtime::buy_item(c, data.items, 7) && c == equipped, "Owned equipment duplicated");
    check(persistence::decode_career_save(persistence::encode_career_save(c, 1, data.combat.definitions),
                                          data.pack, data.profile, data.combat.definitions)
                  .state == c,
          "Deployed gear not persisted");
    fs::create_directories(output / "equipped");
    persistence::save_career(output / "equipped", c, data.combat.definitions, 0);
    check(runtime::unequip_item(c, data.combat.definitions, data.items, 195, 0) &&
              runtime::sell_item(c, data.items, 23),
          "QA sale after unequip");
    check(runtime::headquarters(c).medals == 1602 && runtime::shop_item_available(c, data.items, 7),
          "Original sale balance and reavailability");
    fs::create_directories(output / "sold");
    persistence::save_career(output / "sold", c, data.combat.definitions, 0);
    std::cout << "Migrated format " << old.format_version << ", retained stars " << c.inventory.slots[0].quantity
              << "; QA tile " << tile_id << "; balances 2000 -> 1560 -> 1602\n";
}

void consumable_reference(const Inputs &data, const fs::path &matrix) {
    std::ifstream input(matrix);
    std::string tag;
    int version;
    input >> tag >> version;
    check(tag == "EW4-ITEM-USE" && version == 1, "Item-use header");
    int count = 0;
    while (input >> tag && tag != "END") {
        check(tag == "USE", "Item-use record");
        int id, blocked, allowed, applied, next_random;
        rules::CombatUnitSnapshot initial{};
        input >> id >> initial.strength >> initial.maximum_strength >> initial.movement >> blocked >>
            initial.fort_cooldown >> initial.base_morale >> initial.morale_duration >> initial.morale >>
            initial.morale_situation >> allowed >> applied;
        initial.attack_blocked = blocked != 0;
        // Non-target state must survive, not just the numeric effect being tested.
        initial.damage_experience = 71;
        initial.fire = 2;
        initial.identity = 17;
        auto expected = initial;
        input >> expected.strength >> expected.maximum_strength >> expected.movement >> expected.base_morale >>
            expected.morale_duration >> expected.morale >> expected.morale_situation >> expected.fort_cooldown >>
            blocked >> next_random;
        expected.attack_blocked = blocked != 0;
        check(bool(input), "Truncated use observation");
        auto unit = initial;
        check(rules::can_use_item(unit, data.combat.definitions, id) == bool(allowed) && unit == initial,
              "Original item eligibility mismatch");
        check(rules::use_item(unit, data.combat.definitions, id) == bool(applied) && unit == expected,
              "Original item effect mismatch");
        check(next_random == rules::PlatformRandom(77).next(),
              "Original consumption unexpectedly used randomness");
        ++count;
    }
    check(count == 18 && tag == "END", "Missing original consumption cases");
    std::cout
        << "18 original item-use eligibility/effect cases matched including action, morale and HP boundaries\n";
}
void consumable_qualification(const Inputs &data, const fs::path &source, const fs::path &output) {
    auto c =
        persistence::decode_career_save(tools::read_file(source), data.pack, data.profile, data.combat.definitions)
            .state;
    check(c.battle && !c.inventory.content_id.empty(), "Requires active inventory career");
    auto &s = *c.battle;
    std::vector<int> targets;
    for (int id = 0; id < int(s.position.tiles.size()) && targets.size() < 3; ++id) {
        auto &tile = s.position.tiles[id];
        if (tile.country == s.turn.current_country && tile.unit &&
            data.combat.definitions.armies.at(tile.unit->definition_index).category ==
                rules::ArmyCategory::infantry)
            targets.push_back(id);
    }
    check(targets.size() == 3, "Need three distinct infantry for controlled consumable fixture");
    c.inventory.slots[2].quantity = 1; // Separate QA-only provision of Spirit.
    for (int id : targets) {
        auto &u = *s.position.tiles[id].unit;
        u.movement = 5;
        u.attack_blocked = false;
        u.fort_cooldown = 0;
    }
    auto &medic = *s.position.tiles[targets[0]].unit;
    medic.strength = 20;
    auto &wine = *s.position.tiles[targets[1]].unit;
    wine.base_morale = wine.morale = -2;
    wine.morale_duration = 1;
    auto &spirit = *s.position.tiles[targets[2]].unit;
    spirit.base_morale = spirit.morale = spirit.morale_duration = 0;
    auto save = [&](const char *name) {
        fs::create_directories(output / name);
        persistence::save_career(output / name, c, data.combat.definitions, 0);
    };
    save("fixture");
    const auto initial = c;
    for (int id : {-1, 99999})
        check(!runtime::use_inventory_item(c, data.combat.definitions, id, 13) && c == initial,
              "Invalid tile consumed inventory");
    for (int id : {53, 23, 999})
        check(!runtime::use_inventory_item(c, data.combat.definitions, targets[0], id) && c == initial,
              "Non-consumable accepted");
    auto rejected = c;
    rejected.inventory.slots[3].quantity = 0;
    auto before = rejected;
    check(!runtime::use_inventory_item(rejected, data.combat.definitions, targets[0], 13) && rejected == before,
          "Empty bank altered unit");
    for (int gate = 0; gate < 5; ++gate) {
        rejected = c;
        if (gate == 0)
            rejected.battle->turn.prompt = rules::TurnPrompt::round_notice;
        if (gate == 1)
            rejected.battle->battle.player_won = true;
        if (gate == 2)
            rejected.battle->position.countries.at(s.turn.current_country).ai_controlled = true;
        if (gate == 3)
            rejected.battle->position.tiles[targets[0]].country = -1;
        if (gate == 4)
            rejected.battle->position.tiles[targets[0]].active = false;
        before = rejected;
        check(!runtime::use_inventory_item(rejected, data.combat.definitions, targets[0], 13) &&
                  rejected == before,
              "Career authority gate failed");
    }
    for (int i = 0; i < 3; ++i) {
        const int item = std::array<int, 3>{13, 11, 12}[i];
        const int bank = std::array<int, 3>{3, 1, 2}[i];
        auto expected = c;
        auto &u = *expected.battle->position.tiles[targets[i]].unit;
        u.movement = 0;
        u.attack_blocked = true;
        if (i == 0)
            u.strength = std::min(85, u.maximum_strength);
        else {
            u.base_morale = u.morale = i == 1 ? 0 : 1;
            u.morale_duration = 3;
        }
        --expected.inventory.slots[bank].quantity;
        check(runtime::use_inventory_item(c, data.combat.definitions, targets[i], item) && c == expected,
              "Combined unit/bank action differs or unrelated state changed");
        const auto after = c;
        check(!runtime::use_inventory_item(c, data.combat.definitions, targets[i], item) && c == after,
              "Spent unit used item twice");
        check(rules::attack_targets(s.position, data.combat.definitions, targets[i]).empty(),
              "Consumed unit still attacks");
        const auto restored =
            persistence::decode_career_save(persistence::encode_career_save(c, 1, data.combat.definitions),
                                            data.pack, data.profile, data.combat.definitions)
                .state;
        check(restored == c, "Consumption not preserved by save");
        save(i == 0 ? "medic" : i == 1 ? "wine" : "spirit");
    }
    std::cout << "Controlled QA targets " << targets[0] << ' ' << targets[1] << ' ' << targets[2]
              << "; medical HP 20->" << medic.strength
              << "; Wine -2->0; Spirit 0->1; all spend movement and attack; inventory 13/11/12 now "
              << c.inventory.slots[3].quantity << '/' << c.inventory.slots[1].quantity << '/'
              << c.inventory.slots[2].quantity << '\n';
}
void advance_consumed_career(const Inputs &data, const fs::path &source, const fs::path &output) {
    auto c =
        persistence::decode_career_save(tools::read_file(source), data.pack, data.profile, data.combat.definitions)
            .state;
    auto &s = *c.battle;
    const auto bank = c.inventory;
    rules::advance_battle_turn(s.position, data.combat.definitions, s.battle, s.turn, s.battle_random);
    int ticks = 0;
    while (!s.battle.player_won && s.position.countries.at(s.turn.current_country).ai_controlled) {
        check(++ticks < 10000, "Consumed career AI did not return to player");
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
    check(c.inventory == bank, "Country transition reset or refilled inventory");
    fs::create_directories(output);
    persistence::save_career(output, c, data.combat.definitions, 0);
    std::cout << "Consumed career returned to round " << s.battle.round << " after " << ticks
              << " AI steps with inventory unchanged\n";
}
int main(int argc, char **argv) {
    try {
        check(argc >= 4, "Usage: inventory-test --reference assets matrix | --qualify assets legacy output | "
                         "--compare assets expected actual");
        const Inputs data(argv[2]);
        if (std::string(argv[1]) == "--advance-consumed" && argc == 5)
            advance_consumed_career(data, argv[3], argv[4]);
        else if (std::string(argv[1]) == "--consume-reference")
            consumable_reference(data, argv[3]);
        else if (std::string(argv[1]) == "--consume-qualify" && argc == 5)
            consumable_qualification(data, argv[3], argv[4]);
        else if (std::string(argv[1]) == "--reference")
            compare_reference(data, argv[3]);
        else if (std::string(argv[1]) == "--qualify" && argc == 5)
            qualify(data, argv[3], argv[4]);
        else if (std::string(argv[1]) == "--compare" && argc == 5) {
            auto read = [&](const char *p) {
                return persistence::decode_career_save(tools::read_file(p), data.pack, data.profile,
                                                       data.combat.definitions)
                    .state;
            };
            check(read(argv[3]) == read(argv[4]), "Entire Android career differs from expected C++ state");
            std::cout << "Entire Android career matches expected battle, bank, equipment, campaign and RNG\n";
        } else
            throw std::runtime_error("Unknown arguments");
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
