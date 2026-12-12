#include "rules/field_supply.hpp"
#include "rules/ai_surge_execution.hpp"
#include "persistence/game_save.hpp"
#include "persistence/save_limits.hpp"
#include "persistence/save_validation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace ew4::persistence {
namespace {
using namespace rules;
bool command_kind(AiCommandKind kind) {
    return kind == AiCommandKind::steady_attack || kind == AiCommandKind::move || kind == AiCommandKind::attack || kind == AiCommandKind::card ||
           kind == AiCommandKind::commander || kind == AiCommandKind::trade || kind == AiCommandKind::reform || kind == AiCommandKind::manufacture ||
           kind == AiCommandKind::dispatch || kind == AiCommandKind::repair;
}
} // namespace

void validate_game_state(const runtime::GameState &s, const CombatDefinitions &definitions) {
    try {
        validate_commander_ownership(s.position, s.headquarters);
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::invalid_state, error.what());
    }
    require_save_state(!s.content_id.empty() && s.content_id.size() <= 4096, "Save requires a content manifest identity");
    const auto check_commander = [&](const CommanderSnapshot &c) {
        require_save_state(definitions.commanders.contains(c.definition_id), "Saved commander definition missing");
        require_save_state(c.rank >= 0 && c.rank <= 14 && c.nobility_rank >= 0 && c.nobility_rank <= 9 &&
                    c.active_skill_count >= 0 && c.active_skill_count <= 4,
                "Invalid saved commander progression");
        if (c.traits) {
            require_save_state(
                c.traits->risk_appetite >= -2 && c.traits->risk_appetite <= 2 &&
                c.traits->concentration_bias >= -2 && c.traits->concentration_bias <= 2 &&
                c.traits->reserve_threshold >= -2 && c.traits->reserve_threshold <= 2 &&
                c.traits->retreat_threshold >= -2 && c.traits->retreat_threshold <= 2 &&
                c.traits->style_tag.size() <= 64,
                "Invalid saved commander traits");
        }
    };
    for (const auto &[id, c] : s.headquarters.reserve_commanders) {
        (void)id;
        check_commander(c);
    }
    const auto &p = s.position;
    require_save_state(p.ruleset == BattleRuleset::classic ||
            (p.ruleset == BattleRuleset::steady && offline_battle_rules(s.battle.game_mode) == BattleRuleset::steady),
            "Invalid combat rules for saved battle mode");
    require_save_state(p.grid.width > 0 && p.grid.height > 0 &&
                static_cast<std::int64_t>(p.grid.width) * p.grid.height <= maximum_elements,
            "Save grid dimensions exceed supported limits");
    validate_territory_order(p);
    require_save_state(!p.countries.empty() && p.countries.size() <= 256, "Invalid saved country count");
    const auto valid_sector = [&](int sector) {
        return sector >= 0 && static_cast<std::size_t>(sector) < s.battle.command_centers.size();
    };
    if (p.player_sector == -1) {
        require_save_state(p.geographic_sectors.empty() && !p.delegated_turn, "Unexpected theater data");
    } else {
        require_save_state(valid_sector(p.player_sector) && p.geographic_sectors.size() == p.tiles.size() &&
            std::all_of(p.geographic_sectors.begin(), p.geographic_sectors.end(), valid_sector),
            "Invalid saved theater geography");
        require_save_state(!p.delegated_turn || !p.countries.at(s.turn.current_country).ai_controlled,
            "Delegated command outside player country's turn");
    }
    if (p.dynamic_battlefield)
        require_save_state(p.city_industry && p.player_sector >= 0, "Dynamic battlefield requires theater mode");
    if (p.city_industry)
        require_save_state(p.player_sector >= 0 && p.depots.empty() && p.consignments.empty(),
            "Unexpected physical stores in a city industry game");
    for (const auto& tile : p.tiles) {
        require_save_state(tile.installation_durability >= 0 && tile.installation_durability <= 100,
            "Invalid saved fortification durability");
        if (tile.construction) {
            require_save_state(
                tile.construction->population >= 0 && tile.construction->population <= 50000 &&
                tile.construction->prosperity >= 0 && tile.construction->prosperity <= 100 &&
                tile.construction->durability >= 0 && tile.construction->durability <= 100,
                "Invalid saved construction dynamic state");
        }
        if (tile.industry_disrupted)
            require_save_state(p.city_industry && tile.construction && tile.construction->type <= 4,
                "Disruption requires a captured facility");
        if (!tile.unit) continue;
        const auto& unit = *tile.unit;
        require_save_state(unit.turns_isolated >= 0 && unit.turns_isolated <= 4 && unit.supply_cost >= -1 &&
            unit.supply_cost <= theater_sea_supply_limit &&
            unit.extended_sea_supply == (unit.supply_cost > theater_land_supply_limit) &&
            (!unit.extended_sea_supply || unit.turns_isolated == 0) && unit.industrial_replacements >= 0 &&
            (!p.city_industry || unit.equipment == OrdnanceId::none), "Invalid unit industry or supply status");
        if (!p.city_industry) require_save_state(unit.turns_isolated == 0 && unit.supply_cost == -1 &&
            unit.industrial_replacements == 0, "Unexpected theater supply in a legacy battle");
    }
    std::set<int> centers;
    for (int tile : s.battle.command_centers)
        require_save_state(tile >= 0 && tile < p.grid.tile_count() && centers.insert(tile).second,
                           "Invalid strategic theater center");
    const int entry_code = static_cast<int>(s.battle.entry_mode);
    require_save_state(entry_code >= 0 && entry_code <= 2, "Invalid saved conquest entry mode");
    require_save_state(s.battle.entry_mode == ConquestEntryMode::classic || !s.battle.command_centers.empty(),
                       "Non-classic entry mode requires world theater centers");
    const auto& heg = s.battle.hegemony;
    if (s.battle.entry_mode == ConquestEntryMode::hegemony_objectives) {
        require_save_state(heg.goal_version >= 1 && heg.hold_rounds_required >= 1 && heg.hold_rounds_required <= 20 &&
                               heg.hold_rounds_current >= 0 && heg.hold_rounds_current <= heg.hold_rounds_required &&
                               heg.last_checked_round >= 0 &&
                               heg.last_checked_round <= std::max(1, s.battle.round),
                           "Invalid saved hegemony hold state");
        require_save_state((!heg.achieved && heg.achieved_round == 0) ||
                               (heg.achieved && heg.achieved_round >= 1 &&
                                heg.achieved_round <= std::max(1, s.battle.round)),
                           "Invalid saved hegemony achievement round");
        require_save_state(!heg.continuing_after_victory || heg.achieved,
                           "Continuing after hegemony victory requires achieved status");
        std::set<int> req_tiles;
        for (int tile : heg.required_tiles) {
            require_save_state(tile >= 0 && tile < p.grid.tile_count() && p.tiles.at(tile).active &&
                                   req_tiles.insert(tile).second,
                               "Invalid or duplicate saved hegemony required tile");
        }
    } else {
        require_save_state(!heg.achieved && !heg.continuing_after_victory,
                           "Unexpected hegemony achievement outside hegemony entry mode");
    }
    int ordinal = 0;
    for (const auto &[id, country] : p.countries) {
        for (int level : country.reforms)
            require_save_state(level <= maximum_reform_level,"Invalid national reform level");
        ResourceAmounts earmarked{};
        for (const auto& [sector, budget] : country.sector_budgets) {
            require_save_state(p.city_industry && valid_sector(sector) && budget.food == 0 && budget.money >= 0 &&
                budget.industry >= 0 && budget.money <= 9999 && budget.industry <= 9999, "Invalid sector balance");
            earmarked.money += budget.money;
            earmarked.industry += budget.industry;
        }
        if (p.city_industry) require_save_state(earmarked.money <= country.resources.money &&
            earmarked.industry <= country.resources.industry, "Sector balances exceed national holdings");
        require_save_state(country.support_sector == -1 || (p.city_industry && valid_sector(country.support_sector)),
            "Invalid national support recipient");
        const auto& order = country.front;
        for (auto assigned : {order.expedition_transport,order.expedition_ship})
            if (assigned) require_save_state(order.target>=0 && order.mission==FrontMission::advance &&
                assigned!=order.reserve_unit && (p.next_unit_identity==0 || assigned<p.next_unit_identity),
                "Invalid saved expedition assignment");
        require_save_state(!order.expedition_ship || order.expedition_ship!=order.expedition_transport,
                           "A ship cannot also carry the expedition's ground formation");
        require_save_state(order.reserve_city >= -1 && order.reserve_city < p.grid.tile_count() &&
            (order.reserve_city==-1 ? order.reserve_unit==0 :
                order.target>=0 && order.reserve_unit>0 && (p.next_unit_identity==0 || order.reserve_unit<p.next_unit_identity)),
            "Invalid saved reserve assignment");
        require_save_state(order.reviewed_round >= order.issued_round && order.issued_round >= 0 &&
            order.reviewed_round <= s.battle.round && order.approach >= -1 && order.stalled >= 0 &&
            order.stalled <= order.reviewed_round && order.target >= -1 && order.target < p.grid.tile_count() &&
            (order.target < 0 ? order.sector == -1 : order.sector >= 0 &&
             static_cast<std::size_t>(order.sector) < s.battle.command_centers.size()) &&
            (order.mission == FrontMission::advance || order.mission == FrontMission::defend ||
             order.mission == FrontMission::regroup || order.mission == FrontMission::restore_supply), "Invalid saved theater order");
        for (const auto& [identity, contact] : country.observed_contacts) {
            require_save_state(p.city_industry && identity > 0 && p.countries.contains(contact.owner) &&
                contact.last_tile >= 0 && contact.last_tile < p.grid.tile_count() && contact.strength > 0 &&
                contact.seen_round >= 0 && contact.seen_round <= s.battle.round &&
                contact.category >= -1 && contact.category <= 4 &&
                contact.movement >= 0 && contact.movement <= 32 &&
                contact.prev_tile >= -1 && contact.prev_tile < p.grid.tile_count() &&
                contact.prev_strength >= 0 &&
                contact.prev_seen_round >= 0 && contact.prev_seen_round <= s.battle.round &&
                ((contact.min_range == -1 && contact.max_range == -1) ||
                 (contact.min_range >= 0 && contact.max_range >= contact.min_range)),
                "Invalid last observed theater contact");
        }
        for (const auto& [posture_sec, probs] : country.sector_posture_prior) {
            require_save_state(p.city_industry && valid_sector(posture_sec), "Invalid saved sector posture prior key");
            int sum = 0;
            for (const std::int16_t pr : probs) {
                require_save_state(pr >= 0 && pr <= 1000, "Invalid saved sector posture probability");
                sum += pr;
            }
            require_save_state(sum == 1000, "Saved sector posture prior must sum to 1000");
        }
        std::set<std::uint64_t> committed_reserves;
        for (const auto& [sec_key, dir] : country.theater_directives) {
            require_save_state(p.city_industry && !s.battle.command_centers.empty(),
                               "Unexpected theater directive outside city industry mode");
            require_save_state(sec_key == dir.sector && valid_sector(dir.sector) &&
                (dir.mission == FrontMission::advance || dir.mission == FrontMission::defend ||
                 dir.mission == FrontMission::regroup || dir.mission == FrontMission::restore_supply) &&
                dir.target >= -1 && dir.target < p.grid.tile_count() &&
                dir.committed_round >= 0 && dir.reviewed_round >= dir.committed_round &&
                dir.reviewed_round <= s.battle.round &&
                dir.budget_floor.money >= 0 && dir.budget_floor.money <= 1000000 &&
                dir.budget_floor.industry >= 0 && dir.budget_floor.industry <= 1000000 &&
                dir.budget_floor.food >= 0 && dir.budget_floor.food <= 1000000,
                "Invalid saved theater directive");
            require_save_state(dir.lead_commander_id == -1 || definitions.commanders.contains(dir.lead_commander_id),
                               "Unknown commander on a saved theater directive");
            if (!country.ai_controlled && p.player_sector >= 0 && dir.sector == p.player_sector) {
                require_save_state(dir.assigned_reserves.empty(),
                                   "Player theater directive cannot seize reserves");
            }
            for (const auto reserve_id : dir.assigned_reserves) {
                require_save_state(reserve_id > 0 &&
                                   (p.next_unit_identity == 0 || reserve_id < p.next_unit_identity) &&
                                   committed_reserves.insert(reserve_id).second,
                                   "Invalid or duplicated reserve identity across theater directives");
            }
            for (const auto& [reserve, tile] : dir.reserve_departures) {
                require_save_state(tile >= 0 && tile < p.grid.tile_count() &&
                    std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), reserve) != dir.assigned_reserves.end(),
                    "Invalid departure for a saved theater reserve");
            }
        }
        if (!country.ai_controlled && p.player_sector >= 0 && !committed_reserves.empty()) {
            for (const int tile_idx : formation_tiles(p, id)) {
                const auto& u = p.tiles.at(tile_idx).unit;
                if (u && u->command_sector == p.player_sector) {
                    require_save_state(!committed_reserves.contains(u->identity),
                                       "Theater directive cannot usurp player-commanded unit");
                }
            }
        }
        require_save_state(id == ordinal++, "Saved countries must retain record order");
        require_save_state(std::isfinite(country.defense_bonus) && std::isfinite(country.income_multiplier),
                "Non-finite country value");
        require_save_state(!country.last_food_paid || *country.last_food_paid >= 0, "Negative saved ration total");
        require_save_state(!country.headquarters_deployment_capacity || *country.headquarters_deployment_capacity <= 6,
                "Saved headquarters deployment capacity exceeds original maximum");
        if (country.headquarters_deployments) {
            const auto& deployed = *country.headquarters_deployments;
            require_save_state(deployed.size() <= CombatCountrySnapshot::headquarters_deployment_limit,
                    "Saved headquarters deployment list exceeds battle limit");
            std::set<int> unique_commanders;
            for (int commander : deployed)
                require_save_state(definitions.commanders.contains(commander) && unique_commanders.insert(commander).second,
                        "Missing or duplicate commander in saved headquarters deployment list");
        }
        const int doctrine_code = static_cast<int>(country.opening_doctrine);
        require_save_state(
            doctrine_code >= 0 && doctrine_code <= 4 &&
            country.doctrine_committed_round >= 0 &&
            (country.doctrine_committed_round == 0 || country.doctrine_committed_round <= s.battle.round) &&
            (country.strategic_bias_sector == -1 || (p.city_industry && valid_sector(country.strategic_bias_sector))),
            "Invalid saved country opening doctrine");
    }
    const auto valid_dipl_status = [](DiplomaticStatus st) {
        const int v = static_cast<int>(st);
        return v >= 0 && v <= 4;
    };
    for (const auto& [pair_key, rel] : p.diplomacy) {
        require_save_state(
            pair_key.a >= 0 && pair_key.b > pair_key.a &&
            p.countries.contains(pair_key.a) && p.countries.contains(pair_key.b),
            "Invalid saved diplomacy pair key");
        require_save_state(
            valid_dipl_status(rel.status) &&
            rel.since_round >= 0 && rel.since_round <= std::max(1, s.battle.round) &&
            rel.expires_round >= 0 &&
            rel.trust >= -100 && rel.trust <= 100 &&
            rel.aid_commitment.money >= 0 && rel.aid_commitment.industry >= 0 && rel.aid_commitment.food == 0 &&
            rel.aid_until_round >= 0,
            "Invalid saved diplomacy relation");
        require_save_state(
            (rel.aid_donor == -1 && rel.aid_recipient == -1 &&
             rel.aid_commitment.money == 0 && rel.aid_commitment.industry == 0) ||
            (rel.aid_donor != rel.aid_recipient &&
             (rel.aid_donor == pair_key.a || rel.aid_donor == pair_key.b) &&
             (rel.aid_recipient == pair_key.a || rel.aid_recipient == pair_key.b)),
            "Invalid saved diplomatic aid endpoints");
    }
    for (const auto& ev : p.diplomatic_events) {
        require_save_state(
            ev.round >= 0 &&
            p.countries.contains(ev.actor_a) && p.countries.contains(ev.actor_b) && ev.actor_a != ev.actor_b &&
            valid_dipl_status(ev.old_status) && valid_dipl_status(ev.new_status) &&
            ev.aid_transferred.money >= 0 && ev.aid_transferred.industry >= 0 && ev.aid_transferred.food == 0,
            "Invalid saved diplomatic event");
    }
    std::set<std::string> seen_merit_keys;
    for (const auto& m : p.merit_ledger) {
        const int mk = static_cast<int>(m.kind);
        require_save_state(
            m.round >= 0 && p.countries.contains(m.country) && mk >= 0 && mk <= 4 &&
            m.merit_points > 0 && !m.fact_key.empty() && seen_merit_keys.insert(m.fact_key).second &&
            (m.sector == -1 || valid_sector(m.sector)) &&
            (m.opponent_country == -1 || p.countries.contains(m.opponent_country)) &&
            m.causal_parent_index >= -1 &&
            m.causal_parent_index < static_cast<std::int32_t>(p.merit_ledger.size()),
            "Invalid or duplicate saved war merit entry");
    }
    std::set<std::tuple<int, int, std::string>> seen_honors;
    for (const auto& h : p.national_honors) {
        const int hp = static_cast<int>(h.provenance);
        require_save_state(
            !h.award_id.empty() && !h.title.empty() && !h.source_note.empty() &&
            (hp == 0 || hp == 1) && h.round_awarded >= 0 && p.countries.contains(h.country) &&
            seen_honors.emplace(h.country, h.commander_id, h.award_id).second,
            "Invalid or duplicate saved national honor award");
        for (const std::int32_t idx : h.source_merit_indices) {
            require_save_state(idx >= 0 && idx < static_cast<std::int32_t>(p.merit_ledger.size()),
                               "Invalid saved honor merit source index");
        }
    }
    const auto field_item = [](OrdnanceId id) {
        return std::find(field_equipment.begin(),field_equipment.end(),id) != field_equipment.end();
    };
    std::set<std::uint64_t> recipients;
    for (const auto& [tile,depot]:p.depots) {
        require_save_state(tile>=0 && tile<p.grid.tile_count() && !s.battle.command_centers.empty(),
                           "Invalid field depot location");
        for (int i=0;i<8;++i)
            require_save_state(depot.stock[i]>=0 && depot.stock[i]<=100000 &&
                (depot.stock[i]==0 || field_item(static_cast<OrdnanceId>(i))),"Invalid field depot inventory");
        require_save_state(depot.production==OrdnanceId::none ? depot.ready_round==0 :
            field_item(depot.production) && depot.ready_round>0,"Invalid manufacturing order");
    }
    for (const auto& cargo:p.consignments) {
        require_save_state(!s.battle.command_centers.empty() && p.countries.contains(cargo.country) &&
            cargo.tile>=0 && cargo.tile<p.grid.tile_count() && cargo.destination>=0 && cargo.destination<p.grid.tile_count() &&
            cargo.recipient>0 && recipients.insert(cargo.recipient).second && field_item(cargo.item),"Invalid supply shipment");
        const auto& route=cargo.last_route;
        require_save_state(route.size()<=p.tiles.size() && (route.empty() || route.front()==cargo.tile),
                           "Invalid supply itinerary origin or length");
        for (std::size_t i=0;i<route.size();++i)
            require_save_state(route[i]>=0 && route[i]<p.grid.tile_count() && p.tiles[route[i]].active &&
                               (i==0 || p.grid.distance(route[i-1],route[i])==1),"Invalid supply itinerary step");
    }
    std::set<std::uint64_t> identities;
    for (const auto &tile : p.tiles)
        if (tile.unit) {
            const auto &unit = *tile.unit;
            require_save_state(p.player_sector < 0 ? unit.command_sector == -1 : valid_sector(unit.command_sector),
                "Invalid saved unit theater");
            require_save_state(unit.identity != 0 && identities.insert(unit.identity).second,
                    "Missing or duplicate saved unit identity");
            require_save_state(p.next_unit_identity == 0 || unit.identity < p.next_unit_identity,
                    "Saved unit allocator would reuse an identity");
            require_save_state(unit.equipment==OrdnanceId::none || (!s.battle.command_centers.empty() &&
                 unit.definition_index<definitions.armies.size() &&
                 fits_field_unit(unit.equipment,definitions.armies[unit.definition_index].category)),
                 "Incompatible unit equipment");
            require_save_state(unit.definition_index < definitions.armies.size(),
                    "Saved unit references missing army content");
            require_save_state(unit.strength >= 0 && unit.maximum_strength > 0 &&
                        unit.strength <= unit.maximum_strength && unit.veteran_level >= 0 &&
                        unit.veteran_level <= 5,
                    "Invalid saved unit strength or veteran level");
            if (unit.commander)
                check_commander(*unit.commander);
        }
    require_save_state(s.battle.game_mode == 1 || s.battle.game_mode == 2 || s.battle.game_mode == 4,
            "Independent saves currently support offline modes only");
    require_save_state(p.countries.contains(s.turn.current_country), "Saved active country missing");
    require_save_state(s.turn.prompt == TurnPrompt::none || s.turn.prompt == TurnPrompt::round_notice ||
                s.turn.prompt == TurnPrompt::dialogue || s.turn.prompt == TurnPrompt::country_eliminated ||
                s.turn.prompt == TurnPrompt::commander_quote,
            "Unknown saved turn prompt");
    require_save_state((s.turn.prompt == TurnPrompt::dialogue) == s.turn.dialogue.has_value(),
            "Saved dialogue prompt is inconsistent");
    require_save_state((s.turn.prompt == TurnPrompt::commander_quote) == s.turn.quote.has_value(),
            "Saved commander quote prompt is inconsistent");
    if (s.turn.quote) {
        const auto &quote = *s.turn.quote;
        require_save_state(quote_variant_count(quote.kind) > 0 &&
                    p.countries.contains(quote.country) && definitions.commanders.contains(quote.commander) &&
                    quote.variant >= 1 && quote.variant <= quote_variant_count(quote.kind) && !s.ai.submitted,
                "Invalid saved commander quote");
    }
    require_save_state((s.turn.prompt == TurnPrompt::country_eliminated) == s.turn.eliminated_country.has_value(),
            "Saved country elimination prompt is inconsistent");
    if (s.turn.eliminated_country) {
        const auto country = p.countries.find(*s.turn.eliminated_country);
        require_save_state(country != p.countries.end() && country->second.elimination_reported &&
                    country->second.territory_order.empty() && country->second.relationship_group != 4 &&
                    !s.battle.player_won && !s.ai.submitted,
                "Saved elimination does not describe a reported, idle country");
    }
    require_save_state(s.bounds.left >= 0 && s.bounds.top >= 0 && s.bounds.right <= p.grid.width &&
                s.bounds.bottom <= p.grid.height && s.bounds.left < s.bounds.right &&
                s.bounds.top < s.bounds.bottom,
            "Saved AI bounds outside map");
    for (const auto &tavern : s.battle.taverns) {
        require_save_state(tavern.count >= 0 && tavern.count <= 5, "Invalid saved tavern offer count");
        p.grid.require_tile(tavern.tile);
    }
    if (s.item_shops) {
        std::set<int> locations;
        for (const auto &shop : *s.item_shops) {
            p.grid.require_tile(shop.tile);
            require_save_state(p.tiles.at(shop.tile).active && locations.insert(shop.tile).second,
                    "Invalid or duplicate saved battle shop location");
            for (const auto &offer : shop.offers)
                require_save_state((offer.item == -1 && offer.quantity == 0) ||
                            (definitions.items.contains(offer.item) && offer.quantity >= 0 && offer.quantity <= 1),
                        "Invalid saved battle shop offer");
        }
    }
    if (s.ai.submitted) {
        const auto &command = *s.ai.submitted;
        require_save_state(command_kind(command.kind) && !command.instant && command.country == s.turn.current_country,
                "Invalid saved submitted AI command");
        if (command.kind==AiCommandKind::reform)
            require_save_state(command.card>=0 && command.card<static_cast<int>(reform_tracks.size()) &&
                               !s.battle.command_centers.empty(),"Invalid pending national reform");
        if (command.kind==AiCommandKind::trade)
            require_save_state(command.card>=0 && command.card<8 && !s.battle.command_centers.empty(),
                               "Invalid pending market order");
        if (command.kind==AiCommandKind::manufacture || command.kind==AiCommandKind::dispatch)
            require_save_state(command.card>0 && command.card<8 && field_item(static_cast<OrdnanceId>(command.card)) &&
                !s.battle.command_centers.empty(),"Invalid pending field supply order");
        if (command.kind == AiCommandKind::repair)
            require_save_state(p.dynamic_battlefield, "Invalid pending repair order");
        p.grid.require_tile(command.source);
        p.grid.require_tile(command.target);
        require_save_state(!command.entry_guard || restored_entry_guard(p, s.battle.round, command) == command.entry_guard,
                           "Pending second-echelon identity does not match the v28 assignment");
        if (p.player_sector >= 0) {
            require_save_state(computer_turn(p,command.country), "Pending AI command during direct command");
            if (p.delegated_turn) {
                bool authorized = false;
                switch (command.kind) {
                case AiCommandKind::move:
                case AiCommandKind::attack:
                case AiCommandKind::steady_attack:
                case AiCommandKind::dispatch:
                case AiCommandKind::commander:
                    authorized = commands_unit(p, command.country, command.source);
                    break;
                case AiCommandKind::card:
                    if (definitions.cards.contains(command.card)) {
                        const auto &cdef = definitions.cards.at(command.card);
                        const bool site_order =
                            cdef.kind == CardKind::recruit || cdef.kind == CardKind::fortress || command.card == 44;
                        authorized = site_order ? commands_site(p, command.country, command.target)
                                                : commands_unit(p, command.country, command.source);
                    }
                    break;
                case AiCommandKind::reform:
                case AiCommandKind::trade:
                case AiCommandKind::manufacture:
                    authorized = commands_site(p, command.country, command.target);
                    break;
                case AiCommandKind::repair:
                    authorized = p.dynamic_battlefield && commands_site(p, command.country, command.target);
                    break;
                }
                require_save_state(authorized, "Pending order outside delegated formation command");
            }
        }
    }
    if (s.ai.followup)
        require_save_state(s.ai.followup->kind == AiCommandKind::attack || s.ai.followup->kind == AiCommandKind::card,
                "Invalid saved AI continuation kind");
}

void validate_viewport(const std::optional<BattleViewport> &viewport) {
    if (!viewport) return;
    require_save_state(std::isfinite(viewport->x) && std::isfinite(viewport->y) &&
                std::isfinite(viewport->scale) && viewport->scale > 0,
            "Invalid saved battle viewport");
}
void validate_career_state(const runtime::CareerState &s, const CombatDefinitions &definitions) {
    require_save_state(!s.content_id.empty() && !s.profile_content_id.empty(), "Career requires both content identities");
    require_save_state(s.badges >= 0 && s.unlocked_commander_slots >= 0 && s.unlocked_commander_slots <= 12,
            "Invalid career balance or commander slots");
    require_save_state(s.battle.has_value() == !s.battle_slot.empty(), "Career battle identity mismatch");
    try {
        runtime::validate_item_inventory(s, definitions);
        runtime::validate_academy(s, definitions);
        runtime::validate_campaign_technology(s);
    } catch (const std::exception &e) {
        throw SaveError(SaveErrorKind::invalid_state, e.what());
    }
    if (s.campaign) {
        require_save_state(!s.campaign->content_id.empty(), "Invalid campaign identity");
        for (const auto &line : s.campaign->lines)
            for (const auto &mission : line)
                require_save_state(mission.best_stars >= 0 && mission.best_stars <= 5, "Invalid campaign best stars");
    }
    require_save_state(s.active_campaign_file.empty() || (s.campaign && s.battle && s.battle->battle.game_mode == 1),
            "Tracked campaign requires progress and a campaign battle");
    if (s.campaign_result) {
        const auto &result = *s.campaign_result;
        require_save_state(!s.active_campaign_file.empty() && s.battle->battle.player_won &&
                    result.round == s.battle->battle.round && result.stars >= 0 && result.stars <= 5 &&
                    result.previous_best >= 0 && result.previous_best <= 5 && result.awarded_medals >= 0 &&
                    result.awarded_medals <= 50 && (result.stars > 0) == *s.battle->battle.player_won &&
                    (result.stars > 0 || result.awarded_medals == 0),
                "Invalid campaign settlement receipt");
        if (result.completion) {
            const auto &award = *result.completion;
            require_save_state(result.stars > 0 && (award.medals == 0 || award.medals == 50) &&
                        award.badges >= 0 && award.badges <= 1 && award.refreshes >= 0 && award.refreshes <= 1,
                    "Invalid campaign completion receipt");
        }
    }
    if (s.conquest) {
        require_save_state(!s.conquest->content_id.empty(), "Invalid conquest identity");
        for (int score : s.conquest->best_scores)
            require_save_state(score >= 0 && score <= 1000, "Invalid conquest best score");
        for (const auto &countries : s.conquest->completed_countries) {
            require_save_state(countries.size() <= 7 &&
                        std::set<std::string>(countries.begin(), countries.end()).size() == countries.size(),
                    "Invalid conquest country records");
            for (const auto &name : countries)
                require_save_state(!name.empty() && name.size() <= 7, "Invalid completed country");
        }
        for (int i = 0; i < 8; ++i)
            require_save_state(!s.conquest->princess_claimed[i] || s.conquest->princess_unlocked[i],
                    "Claimed locked princess");
    }
    require_save_state(s.active_conquest_file.empty() ||
                (s.conquest && s.battle && s.battle->battle.game_mode == 2 && s.active_campaign_file.empty()),
            "Tracked conquest requires progress and a conquest battle");
    if (s.conquest_result) {
        const auto &r = *s.conquest_result;
        require_save_state(!s.active_conquest_file.empty() && s.battle->battle.player_won &&
                    r.round == s.battle->battle.round && r.source_continent >= 0 && r.source_continent <= 1 &&
                    r.normal_score >= 0 && r.normal_score <= 1000 && r.asia_score >= 0 && r.asia_score <= 1000 &&
                    r.unlocked_princess >= -1 && r.unlocked_princess < 8 &&
                    (r.selected_continent == -1 || r.selected_continent == r.source_continent ||
                     r.selected_continent == 2) &&
                    (r.normal_score > 0) == *s.battle->battle.player_won &&
                    (!r.asia_score || (*s.battle->battle.player_won &&
                                       runtime::conquest_asia_available(r.round, r.source_continent))) &&
                    (r.selected_continent != -1 || (r.asia_score > 0 && r.unlocked_princess == -1)) &&
                    (r.selected_continent != 2 || r.asia_score > 0) &&
                    (r.unlocked_princess == -1 || s.conquest->princess_unlocked[r.unlocked_princess]),
                "Invalid conquest settlement receipt");
        if (r.selected_continent >= 0)
            require_save_state(s.conquest->best_scores[r.selected_continent] >=
                        (r.selected_continent == 2 ? r.asia_score : r.normal_score),
                    "Conquest receipt exceeds recorded best");
    }
    const auto &hq = s.battle ? s.battle->headquarters : s.idle_headquarters;
    require_save_state(hq.medals >= 0 && hq.commander_roster.size() <= static_cast<std::size_t>(s.unlocked_commander_slots),
            "Invalid career medals or roster capacity");
    if (s.battle) {
        require_save_state(s.idle_headquarters == HeadquartersState{}, "Career has two headquarters authorities");
        require_save_state(s.battle->content_id == s.content_id, "Career battle content mismatch");
        validate_game_state(*s.battle, definitions);
    } else {
        try {
            validate_commander_ownership({}, hq);
        } catch (const std::exception &error) {
            throw SaveError(SaveErrorKind::invalid_state, error.what());
        }
        for (const auto &[id, commander] : hq.reserve_commanders) {
            require_save_state(definitions.commanders.contains(id) && commander.rank >= 0 && commander.rank <= 14 &&
                        commander.nobility_rank >= 0 && commander.nobility_rank <= 9 &&
                        commander.active_skill_count >= 0 && commander.active_skill_count <= 4,
                    "Invalid career reserve commander");
        }
    }
}
} // namespace ew4::persistence
