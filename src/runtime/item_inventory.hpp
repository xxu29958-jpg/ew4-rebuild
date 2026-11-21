#pragma once
#include "rules/combat_inputs.hpp"
#include "rules/platform_random.hpp"
#include "runtime/item_stock.hpp"
#include <istream>

namespace ew4::runtime {
struct CareerState;
struct ItemInventory {
    std::string content_id;
    std::array<InventorySlot, 28> slots = [] {
        std::array<InventorySlot, 28> result{};
        for (int i = 0; i < 6; ++i)
            result[i].item = i == 0 ? 53 : 10 + i;
        return result;
    }();
    std::array<InventorySlot, 14> shop{};
    std::int32_t shop_day = -1;
    // Used only before the first battle. An active battle owns the platform stream.
    rules::PlatformRandom::State idle_random = rules::PlatformRandom{}.state();
    bool operator==(const ItemInventory &) const = default;
};
struct ItemPrice {
    int price;
    bool consumable, flag;
};
struct ItemCatalog {
    std::string content_id;
    std::map<int, ItemPrice> items;
};
ItemCatalog read_item_catalog(std::istream &, std::string content_id);
bool initialize_item_inventory(CareerState &, const ItemCatalog &);
void validate_item_inventory(const CareerState &, const rules::CombatDefinitions &);
bool refresh_item_shop(CareerState &, const ItemCatalog &, int local_day);
bool shop_item_available(const CareerState &, const ItemCatalog &, int offer);
bool can_buy_item(const CareerState &, const ItemCatalog &, int offer);
bool buy_item(CareerState &, const ItemCatalog &, int offer);
bool sell_item(CareerState &, const ItemCatalog &, int item);
struct BattleShopQuote {
    int buy_price, buy_discount, sell_price, sell_bonus;
    bool operator==(const BattleShopQuote &) const = default;
};
bool can_open_battle_shop(const CareerState &, int tile);
const std::array<InventorySlot, 14> &battle_shop_offers(const CareerState &, int tile);
BattleShopQuote quote_battle_shop_item(const CareerState &, const ItemCatalog &, int tile, int item);
bool battle_shop_item_available(const CareerState &, const ItemCatalog &, int tile, int offer);
bool can_buy_battle_shop_item(const CareerState &, const ItemCatalog &, int tile, int offer);
bool buy_battle_shop_item(CareerState &, const ItemCatalog &, int tile, int offer);
bool sell_battle_shop_item(CareerState &, const ItemCatalog &, int tile, int item);
// Eligibility and execution share the same rules; queries do not change state.
bool can_equip_item(const CareerState &, const rules::CombatDefinitions &, const ItemCatalog &, int commander, int item);
bool can_unequip_item(const CareerState &, const ItemCatalog &, int commander, int slot);
bool equip_item(CareerState &, const rules::CombatDefinitions &, const ItemCatalog &, int commander, int item);
bool unequip_item(CareerState &, const rules::CombatDefinitions &, const ItemCatalog &, int commander, int slot);
bool can_use_inventory_item(const CareerState &, const rules::CombatDefinitions &, int tile, int item);
bool use_inventory_item(CareerState &, const rules::CombatDefinitions &, int tile, int item);
} // namespace ew4::runtime
