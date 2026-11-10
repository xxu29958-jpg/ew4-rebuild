#include "runtime/item_inventory.hpp"
#include "rules/attack_targets.hpp"
#include "rules/item_action.hpp"
#include "rules/unit_turn.hpp"
#include "runtime/career_state.hpp"
#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>

namespace ew4::runtime {
namespace {
void require_catalog(const CareerState &c, const ItemCatalog &data) {
    if (data.content_id.empty() || c.inventory.content_id != data.content_id)
        throw std::invalid_argument("Inventory content mismatch");
}
int bank_slot(const ItemInventory &bank, int id) {
    for (int i = 0; i < 28; ++i)
        if (bank.slots[i].item == id)
            return i;
    return -1;
}
int receiving_slot(const ItemInventory &bank, const ItemCatalog &data, int id) {
    const auto found = data.items.find(id);
    if (found == data.items.end())
        return -1;
    const int existing = bank_slot(bank, id);
    if (found->second.consumable)
        return existing >= 0 && bank.slots[existing].quantity < (existing == 0 ? 999 : 99) ? existing : -1;
    if (existing >= 0)
        return -1;
    for (int i = 6; i < 28; ++i)
        if (bank.slots[i].item < 0 && bank.slots[i].quantity == 0)
            return i;
    return -1;
}
void take_one(InventorySlot &slot, const ItemCatalog &data) {
    if (--slot.quantity == 0 && !data.items.at(slot.item).consumable)
        slot.item = -1;
}
bool equipped(const CareerState &c, int id) {
    for (const auto &[key, commander] : headquarters(c).reserve_commanders) {
        (void)key;
        if (std::find(commander.items.begin(), commander.items.end(), id) != commander.items.end())
            return true;
    }
    if (c.battle)
        for (const auto &tile : c.battle->position.tiles)
            if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned) {
                const auto &items = tile.unit->commander->items;
                if (std::find(items.begin(), items.end(), id) != items.end())
                    return true;
            }
    return false;
}
void update_unit(CareerState &c, CommanderTarget target, const rules::CombatDefinitions &data) {
    if (!target.unit)
        return;
    if (target.unit->movement > 0) {
        target.unit->movement = data.armies.at(target.unit->definition_index).movement;
        if (target.unit->movement > 0)
            target.unit->movement += rules::commander_movement_bonus(*target.unit, data);
    }
    rules::refresh_country_attack_cache(c.battle->position, data, c.battle->turn.current_country);
}
} // namespace
ItemCatalog read_item_catalog(std::istream &in, std::string content_id) {
    ItemCatalog result{std::move(content_id), {}};
    std::string magic;
    int version, count;
    if (!(in >> magic >> version >> count) || magic != "EW4-ITEMS" || version != 1 || count < 6 || count > 10000)
        throw std::runtime_error("Invalid item catalog header");
    for (int i = 0; i < count; ++i) {
        int id, price, consumable, flag;
        if (!(in >> id >> price >> consumable >> flag) || id < 0 || price <= 0 || price > 1000000 ||
            consumable < 0 || consumable > 1 || flag < 0 || flag > 1 ||
            !result.items.emplace(id, ItemPrice{price, consumable != 0, flag != 0}).second)
            throw std::runtime_error("Invalid item catalog entry");
    }
    for (const auto &[id, item] : result.items)
        if (item.consumable != (id == 53 || (id >= 11 && id <= 15)))
            throw std::runtime_error("Unsupported reserved inventory layout");
    for (int id : {53, 11, 12, 13, 14, 15})
        if (!result.items.contains(id))
            throw std::runtime_error("Missing reserved item");
    if (in >> magic)
        throw std::runtime_error("Trailing item data");
    return result;
}
bool initialize_item_inventory(CareerState &c, const ItemCatalog &data) {
    if (!c.inventory.content_id.empty()) {
        require_catalog(c, data);
        return false;
    }
    c.inventory.content_id = data.content_id;
    c.inventory.slots[1].quantity = 2;
    c.inventory.slots[3].quantity = 2;
    c.inventory.slots[4].quantity = 1;
    return true;
}
void validate_item_inventory(const CareerState &c, const rules::CombatDefinitions &data) {
    auto check = [](bool ok) {
        if (!ok)
            throw std::invalid_argument("Invalid career inventory");
    };
    const auto &bank = c.inventory;
    std::set<int> equipment;
    for (int i = 0; i < 28; ++i) {
        const auto &s = bank.slots[i];
        if (i < 6)
            check(s.item == (i == 0 ? 53 : 10 + i) && s.quantity >= 0 && s.quantity <= (i ? 99 : 999));
        else
            check((s.item == -1 && s.quantity == 0) ||
                  (s.item >= 0 && s.quantity == 1 && !(s.item == 53 || (s.item >= 11 && s.item <= 15)) &&
                   equipment.insert(s.item).second));
        if (s.quantity && !bank.content_id.empty())
            check(data.items.contains(s.item));
        if (bank.content_id.empty())
            check(i == 0 || s.quantity == 0);
    }
    auto check_commander = [&](const rules::CommanderSnapshot &commander) {
        for (int id : commander.items)
            if (id >= 0) {
                check(data.items.contains(id));
                if (!bank.content_id.empty())
                    check(equipment.insert(id).second && id != 53 && (id < 11 || id > 15));
            }
    };
    const auto &hq = c.battle ? c.battle->headquarters : c.idle_headquarters;
    for (const auto &[id, commander] : hq.reserve_commanders) {
        (void)id;
        check_commander(commander);
    }
    if (c.battle)
        for (const auto &tile : c.battle->position.tiles)
            if (tile.unit && tile.unit->commander && tile.unit->commander->headquarters_owned)
                check_commander(*tile.unit->commander);
    check(bank.shop_day >= -1);
    for (const auto &s : bank.shop) {
        check((s.item == -1 && s.quantity == 0) ||
              (s.item >= 0 && data.items.contains(s.item) && s.quantity >= 0 && s.quantity <= 1));
        if (bank.content_id.empty() || bank.shop_day == -1)
            check(s.item == -1 && s.quantity == 0);
    }
    rules::PlatformRandom random;
    random.restore(bank.idle_random);
    if (c.battle)
        check(bank.idle_random == rules::PlatformRandom{}.state());
}
bool refresh_item_shop(CareerState &c, const ItemCatalog &data, int local_day) {
    require_catalog(c, data);
    if (local_day < 0)
        throw std::invalid_argument("Invalid shop date");
    if (local_day == c.inventory.shop_day)
        return false;
    rules::PlatformRandom idle;
    idle.restore(c.inventory.idle_random);
    auto &random = c.battle ? c.battle->platform_random : idle;
    std::vector<int> consumables, equipment;
    for (const auto &[id, item] : data.items)
        if (item.consumable)
            consumables.push_back(id);
        else if (bank_slot(c.inventory, id) < 0 && !equipped(c, id))
            equipment.push_back(id);
    c.inventory.shop = {};
    for (int i = 0; i < 5; ++i)
        c.inventory.shop[i] = {consumables.at(random.draw(static_cast<int>(consumables.size()))), 1};
    if (equipment.size() > 1) {
        const int count = static_cast<int>(equipment.size());
        const int first = random.draw(count);
        int second = random.draw(count);
        if (second == first)
            second = (first + 1) % count;
        c.inventory.shop[7] = {equipment[first], 1};
        c.inventory.shop[8] = {equipment[second], 1};
    }
    if (!c.battle)
        c.inventory.idle_random = idle.state();
    c.inventory.shop_day = local_day;
    return true;
}
bool shop_item_available(const CareerState &c, const ItemCatalog &data, int offer) {
    require_catalog(c, data);
    if (offer < 0 || offer >= 14)
        return false;
    const auto &s = c.inventory.shop[offer];
    if (s.item < 0)
        return false;
    return data.items.at(s.item).consumable ? s.quantity > 0
                                            : bank_slot(c.inventory, s.item) < 0 && !equipped(c, s.item);
}
bool can_buy_item(const CareerState &c, const ItemCatalog &data, int offer) {
    if (!shop_item_available(c, data, offer))
        return false;
    const auto &stock = c.inventory.shop[offer];
    const auto &item = data.items.at(stock.item);
    const int slot = receiving_slot(c.inventory, data, stock.item);
    return stock.quantity && slot >= 0 && headquarters(c).medals >= item.price;
}
bool buy_item(CareerState &c, const ItemCatalog &data, int offer) {
    if (!can_buy_item(c, data, offer))
        return false;
    auto &stock = c.inventory.shop[offer];
    const auto &item = data.items.at(stock.item);
    const int slot = receiving_slot(c.inventory, data, stock.item);
    auto &hq = headquarters(c);
    c.inventory.slots[slot].item = stock.item;
    ++c.inventory.slots[slot].quantity;
    hq.medals -= item.price;
    if (item.consumable)
        stock.quantity = 0;
    return true;
}
bool sell_item(CareerState &c, const ItemCatalog &data, int id) {
    require_catalog(c, data);
    const int slot = bank_slot(c.inventory, id);
    if (slot < 0 || c.inventory.slots[slot].quantity <= 0)
        return false;
    const int credit = data.items.at(id).price * 60 / 100;
    auto &hq = headquarters(c);
    if (hq.medals > std::numeric_limits<int>::max() - credit)
        throw std::overflow_error("Medal balance overflow");
    take_one(c.inventory.slots[slot], data);
    hq.medals += credit;
    return true;
}
bool can_equip_item(CareerState &c, const rules::CombatDefinitions &defs, const ItemCatalog &data, int id, int item) {
    require_catalog(c, data);
    const auto record = data.items.find(item);
    const int slot = bank_slot(c.inventory, item);
    auto target = editable_commander(c, id);
    if (!target.commander || record == data.items.end() || record->second.consumable || slot < 0 ||
        c.inventory.slots[slot].quantity < 1)
        return false;
    auto &commander = *target.commander;
    if (std::find(commander.items.begin(), commander.items.end(), item) != commander.items.end())
        return false;
    const auto empty = std::find(commander.items.begin(), commander.items.end(), -1);
    if (empty == commander.items.end())
        return false;
    const auto &skills = defs.commanders.at(id).skills;
    if (record->second.flag && std::find(skills.begin(), skills.begin() + commander.active_skill_count, 0) ==
                                   skills.begin() + commander.active_skill_count)
        return false;
    return true;
}
bool equip_item(CareerState &c, const rules::CombatDefinitions &defs, const ItemCatalog &data, int id, int item) {
    if (!can_equip_item(c, defs, data, id, item))
        return false;
    auto target = editable_commander(c, id);
    const auto empty = std::find(target.commander->items.begin(), target.commander->items.end(), -1);
    *empty = item;
    take_one(c.inventory.slots[bank_slot(c.inventory, item)], data);
    update_unit(c, target, defs);
    return true;
}
bool can_unequip_item(CareerState &c, const ItemCatalog &data, int id, int slot) {
    require_catalog(c, data);
    auto target = editable_commander(c, id);
    if (!target.commander || slot < 0 || slot >= 2)
        return false;
    auto &item = target.commander->items[slot];
    if (item < 0)
        return false;
    const int destination = receiving_slot(c.inventory, data, item);
    return destination >= 0;
}
bool unequip_item(CareerState &c, const rules::CombatDefinitions &defs, const ItemCatalog &data, int id,
                  int slot) {
    if (!can_unequip_item(c, data, id, slot))
        return false;
    auto target = editable_commander(c, id);
    auto &item = target.commander->items[slot];
    const int destination = receiving_slot(c.inventory, data, item);
    c.inventory.slots[destination] = {item, 1};
    item = -1;
    update_unit(c, target, defs);
    return true;
}
bool can_use_inventory_item(const CareerState &c, const rules::CombatDefinitions &defs, int tile, int item) {
    if (!c.battle || c.inventory.content_id.empty())
        return false;
    const auto &s = *c.battle;
    if (tile < 0 || tile >= static_cast<int>(s.position.tiles.size()) || s.battle.player_won ||
        s.turn.prompt != rules::TurnPrompt::none || s.ai.submitted ||
        s.position.countries.at(s.turn.current_country).ai_controlled)
        return false;
    const auto &target = s.position.tiles[tile];
    if (!target.active || !target.unit || target.country != s.turn.current_country)
        return false;
    const int slot = bank_slot(c.inventory, item);
    return slot >= 1 && slot <= 5 && c.inventory.slots[slot].quantity > 0 &&
           rules::can_use_item(*target.unit, defs, item);
}
bool use_inventory_item(CareerState &c, const rules::CombatDefinitions &defs, int tile, int item) {
    if (!can_use_inventory_item(c, defs, tile, item))
        return false;
    auto &s = *c.battle;
    rules::use_item(*s.position.tiles[tile].unit, defs, item);
    --c.inventory.slots[bank_slot(c.inventory, item)].quantity;
    return true;
}
} // namespace ew4::runtime
