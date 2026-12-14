// Offline inventory of the later limit saves only. No country turns or player orders.
// Accepted input: asset directory and one or more V29 final.ew4save files.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/territory.hpp"
#include "rules/theater_belief.hpp"
#include "rules/unit_turn.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string text(const fs::path& file) {
    const auto bytes = tools::read_file(file);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

struct Result {
    int place = 0, legal = 0, target = -1, planned_card = -1;
};

Result inspect(const runtime::GameState& g, const CombatDefinitions& defs, int seat, int site,
               bool remove_guest, bool add_population, bool repair) {
    const CandidateDecision owner(seat, true);
    auto b = g.position;
    const auto& n = b.countries.at(seat);
    b.delegated_turn = !n.ai_controlled && b.player_sector >= 0 && site_sector(b, site) != b.player_sector;
    require(commands_site(b, seat, site), "facility scope");
    auto& t = b.tiles.at(site);
    if (remove_guest && t.unit) {
        require(t.guest_country && !commands_unit(b, seat, site), "unexpected home unit");
        t.unit.reset();
        set_guest_country(b, site, std::nullopt);
    }
    // The population and durability contrasts are diagnostics only.
    if (add_population) t.construction->population = 270;
    if (repair) t.construction->durability = 30;
    Result result;
    for (const auto& [id, card] : defs.cards) {
        if (card.kind != CardKind::recruit) continue;
        result.place += can_place_card(b, defs, seat, id, site);
        result.legal += can_play_card(b, defs, seat, id, site);
    }
    const auto plan = recover_field_army(b, defs, g.battle, seat, g.bounds);
    if (plan) {
        result.target = plan->intermediate;
        result.planned_card = plan->card;
        require(plan->kind == AiPlanKind::card &&
                can_play_card(b, defs, seat, result.planned_card, result.target), "recovery emitted illegal card");
    }
    return result;
}

struct Visitor {
    int seat = -1, ai = -1, pass = -1, allowed = -1, allowance = -1, visible = -1, capped = -1;
    int threat = -1, guard = -1, adjacent = 0, enemies = 0;
};

Visitor guest_options(const runtime::GameState& g, const CombatDefinitions& defs, int host, int site) {
    Visitor v;
    const auto& src = g.position.tiles.at(site);
    for (int x : g.position.grid.neighbors(site)) {
        if (x < 0) continue;
        const auto& tile = g.position.tiles.at(x);
        const auto owner = tile.force_country();
        if (!tile.active || !tile.unit || !owner || !countries_hostile(g.position, host, *owner)) continue;
        ++v.adjacent;
        if (src.guest_country && countries_hostile(g.position, *src.guest_country, *owner)) ++v.enemies;
    }
    if (!src.unit) return v;
    require(src.guest_country && *src.guest_country != host, "invalid garrison");
    v.seat = *src.guest_country;
    const CandidateDecision visitor(v.seat, true);
    auto b = g.position;
    const auto& n = b.countries.at(v.seat);
    v.ai = n.ai_controlled;
    v.pass = countries_can_pass(b, v.seat, host);
    b.delegated_turn = !n.ai_controlled && b.player_sector >= 0 && src.unit->command_sector != b.player_sector;
    v.allowed = commands_unit(b, v.seat, site);
    if (!v.allowed) return v;
    auto& unit = *b.tiles.at(site).unit;
    begin_unit_turn(unit, defs, n, g.battle.round);
    const auto sight = compute_theater_visibility(b, defs, v.seat);
    const auto moves = query_movement(b, defs, site, {v.seat, true, -1, sight,
                                                      MovementVisibilityMode::restrict_to_visible});
    v.allowance = unit.movement;
    v.visible = static_cast<int>(moves.destinations.size());
    v.capped = moves.capacity_reached;
    v.threat = city_entry_threatened(b, defs, site, sight);
    v.guard = reserve_ai_garrison(b, defs, site, true, sight);
    return v;
}

void inventory(const CombatDefinitions& defs, const std::string& id, const fs::path& file) {
    const auto bytes = tools::read_file(file);
    const auto saved = persistence::decode_game_save(bytes, id, defs);
    const auto& g = saved.state;
    const auto& b = g.position;
    const auto name = file.parent_path().filename().string();
    require(saved.format_version == 29 && g.battle.round == 1000 && g.battle.round_limit == 999 &&
            g.battle.player_won == false && g.battle.entry_mode == ConquestEntryMode::global_conquest &&
            b.dynamic_battlefield && b.city_industry, "expected V29 limit checkpoint");
    int empty = 0;
    for (const auto& [seat, nation] : b.countries) {
        if (country_is_defeated(b, seat) || !formation_tiles(b, seat).empty()) continue;
        ++empty;
        int facilities = 0;
        for (const int tile : nation.territory_order) {
            const auto& cell = b.tiles.at(tile);
            if (!cell.construction || cell.construction->type > 3) continue;
            ++facilities;
            const auto& c = *cell.construction;
            const auto here = inspect(g, defs, seat, tile, false, false, false);
            const auto vacant = inspect(g, defs, seat, tile, true, false, false);
            const auto pop = inspect(g, defs, seat, tile, false, true, false);
            const auto both = inspect(g, defs, seat, tile, true, true, false);
            const auto patched = c.durability < 30 ? inspect(g, defs, seat, tile, true, true, true) : both;
            const auto fix = c.durability < 30 ? inspect(g, defs, seat, tile, true, false, true) : vacant;
            const auto v = guest_options(g, defs, seat, tile);
            auto local = b;
            const int sector = site_sector(local, tile);
            local.delegated_turn = !nation.ai_controlled && b.player_sector >= 0 && sector != b.player_sector;
            const auto funds = sector_funds(local, seat, sector);
            std::cout << name << '\t' << seat << '\t' << nation.name << '\t' << nation.ai_controlled
                      << '\t' << tile << '\t' << c.type << '\t' << c.level << '\t' << c.population
                      << '\t' << c.durability << '\t' << cell.fire << '\t' << cell.industry_disrupted
                      << '\t' << sector << '\t' << local.delegated_turn << '\t' << funds.money
                      << '\t' << funds.industry << '\t' << funds.food << '\t' << nation.morale_pressure
                      << '\t' << v.seat << '\t' << (cell.unit ? cell.unit->identity : 0)
                      << '\t' << v.ai << '\t' << v.pass << '\t' << v.allowed << '\t' << v.allowance
                      << '\t' << v.visible << '\t' << v.capped << '\t' << v.threat << '\t' << v.guard
                      << '\t' << v.adjacent << '\t' << v.enemies
                      << '\t' << here.place << '\t' << here.legal << '\t' << here.target << '\t' << here.planned_card
                      << '\t' << vacant.place << '\t' << vacant.legal << '\t' << vacant.target
                      << '\t' << vacant.planned_card << '\t' << pop.legal << '\t' << both.place
                      << '\t' << both.legal << '\t' << both.target << '\t' << fix.legal
                      << '\t' << patched.place << '\t' << patched.legal << '\t' << patched.target << '\n';
        }
        std::cerr << name << '\t' << seat << '\t' << nation.name << '\t' << nation.ai_controlled
                  << '\t' << nation.territory_order.size() << '\t' << facilities << '\n';
    }
    require(empty > 0 && persistence::encode_game_save(g, saved.generation, defs, saved.viewport) == bytes,
            "original end save changed");
}
}

int main(int argc, char** argv) try {
    require(argc >= 3, "asset root and V29 final save(s) required");
    const fs::path assets = argv[1];
    std::istringstream catalog(text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = text(assets / "content-id.txt");
    std::cout << "game\tseat\tcountry\tai\ttile\ttype\tlevel\tpopulation\tdurability\tfire\tdisrupted"
                 "\tsector\tdelegated\tmoney\tindustry\tfood\tmorale_pressure\tguest\tguest_unit"
                 "\tguest_ai\tguest_access\tcommands\tallowance\tguest_visible_stops\tcapped\tthreat\tguard"
                 "\tadjacent_hostiles\tshared_hostiles\tplace\tlegal\trecovery_target\tcard\tvacant_place"
                 "\tif_vacant\tvacant_target\tvacant_card\tif_pop270\tboth_place\tif_both\tboth_target"
                 "\tif_vacant_repaired\tall_place\tif_all\tall_target\n";
    std::cerr << "game\tseat\tcountry\tai\ttiles\tsites\n";
    for (int i = 2; i < argc; ++i) inventory(defs, id, argv[i]);
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
