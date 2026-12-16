#pragma once

#include "algorithms/matching.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_food_renewal.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

namespace ew4::rules::service {
using algorithms::matching::Market;
using algorithms::matching::Row;
using algorithms::matching::Value;
using algorithms::matching::Work;

// Limited economic projection. A slot is one specific cash-producing site,
// never an extra point for distance, a new formation or another path.
// At home only immediate occupation prevents unopposed entry before our
// next turn. Abroad the first possible revenue follows a later capture.
// No current cash, subsequent victory or actual reservation is inferred.
struct Job {
    int target, proceeds;
    bool urgent;
    std::set<int> sectors;
};

inline std::vector<Job> mandates(const CombatSnapshot& b, const CombatDefinitions& defs, int actor,
                                 int round, const FrontOrder& front, std::span<const std::uint8_t> vis) {
    constexpr int periods = JointSearchConfig{}.reserve_reach_turns;
    const auto& n = b.countries.at(actor);
    std::map<int, Job> tasks;
    auto add = [&](int target, int sector, bool now) {
        if (!commands_sector(b, actor, sector) || target < 0 || target >= b.grid.tile_count() ||
            !is_tile_directly_visible(b, vis, target)) return;
        auto t = b.tiles.at(target);
        if (!t.active || !t.construction || t.unit || !t.country || t.fire > 0) return;
        if (now) {
            if (*t.country != actor || !city_entry_threatened(b, defs, target, vis)) return;
        } else {
            if (!countries_hostile(b, actor, *t.country) || !can_claim_territory(b, actor, t)) return;
            if (b.dynamic_battlefield) apply_city_capture_effects(t);
        }
        // Same pre-multiplier units as the sector's production basis.
        // Ignore any commander, technology, conquest windfall and resale.
        const auto flow = tile_income(t, defs, b.dynamic_battlefield).money;
        if (flow <= 0 || flow > resource_cap) return;
        auto& task = tasks.try_emplace(target, Job{target, flow*(periods-int(!now)), now, {}}).first->second;
        task.sectors.insert(sector);
    };
    for (int tile : n.territory_order) {
        if (!b.tiles[tile].construction || !commands_site(b,actor,tile)) continue;
        add(tile, site_sector(b,tile), true);
    }
    for (const auto& [sector, d] : n.theater_directives)
        if (d.reviewed_round == round && d.mission == FrontMission::advance)
            add(d.target, sector, false);
    if (front.reviewed_round == round && front.mission == FrontMission::advance && front.target >= 0)
        add(front.target, front.sector, false);
    std::vector<Job> out;
    for (auto& [id, j] : tasks) out.push_back(std::move(j));
    return out;
}

inline std::optional<AiPlan> evaluate(const CombatSnapshot& b, const CombatDefinitions& defs, int actor,
                                     int round, const FrontOrder& front, std::span<const std::uint8_t> vis) {
    if (!b.city_industry || !CandidateDecision::active(actor) || vis.size() != b.tiles.size()) return {};
    const auto& n = b.countries.at(actor);
    if (n.morale_pressure > 0) return {};
    const auto income = country_income(b, defs, actor);
    const int use = country_food_consumption(b, defs, actor);
    // This trial only reopens import-dependent choices on an ordinary pass.
    if (income.food >= use) return {};
    note_operator(actor, "replacement_pass");
    auto jobs = mandates(b, defs, actor, round, front, vis);
    if (jobs.empty()) return {};
    note_operator(actor, "replacement_jobs", static_cast<Value>(jobs.size()));
    const FoodRenewal funds(b, actor, income, use);
    const auto base = funds.assess(-1,0,0);
    if (!base.funded()) return {};
    const auto locked = [&](std::uint64_t unit) -> int {
        for (const auto& [sector, d] : n.theater_directives)
            if (std::find(d.assigned_reserves.begin(), d.assigned_reserves.end(), unit) != d.assigned_reserves.end())
                return d.target;
        if (unit && unit == front.reserve_unit) return front.reserve_city;
        return -1;
    };
    bool truncated = false;
    const auto bids = [&](int tile, const CombatUnitSnapshot& u, bool hire) {
        Row row(jobs.size());
        const int sector = u.command_sector >= 0 ? u.command_sector : site_sector(b, tile);
        const int dedicated = hire ? -1 : locked(u.identity);
        std::optional<MovementSearch> march;
        for (std::size_t j = 0; j < jobs.size(); ++j) {
            const auto& t = jobs[j];
            if (t.urgent) {
                // No other unit can move after an actual pass. It cannot
                // block entry this turn by arriving on the following turn.
                if (hire && tile == t.target) row[j] = t.proceeds;
                continue;
            }
            if (dedicated >= 0 ? dedicated != t.target : !t.sectors.contains(sector)) continue;
            // Existing units get the benefit of resupply. A fresh unit can
            // suffer at most its first isolated settlement before moving.
            const int movement = supplied_movement(u,defs);
            if (movement <= 0) continue;
            if (!march) {
                march = query_movement(b,defs,tile,u,{actor,true,movement,vis,
                                                      MovementVisibilityMode::restrict_to_visible});
                note_operator(actor,"replacement_graph",static_cast<Value>(march->nodes.size()));
                truncated |= march->capacity_reached;
            }
            const auto& ends = march->destinations;
            if (std::find(ends.begin(),ends.end(),t.target) != ends.end()) row[j] = t.proceeds;
        }
        return row;
    };
    std::vector<Row> rows;
    for (int tile : formation_tiles(b,actor)) {
        if (!commands_unit(b,actor,tile)) continue;
        const auto& u = *b.tiles[tile].unit;
        if (u.identity && (u.identity == front.expedition_transport || u.identity == front.expedition_ship)) continue;
        if (b.tiles[tile].construction && city_entry_threatened(b,defs,tile,vis)) continue;
        rows.push_back(bids(tile,u,false));
    }
    if (truncated) return {};
    Work work;
    const Market market(jobs.size(),rows,work);
    std::optional<AiPlan> winner;
    std::tuple<Value,int,int,int> best{};
    int selected = -1, selected_cost = 0;
    for (int tile : n.territory_order) {
        const auto& t = b.tiles[tile];
        if (!t.construction || !commands_site(b,actor,tile) || !is_tile_directly_visible(b,vis,tile) ||
            !has_recruitment_space(t) || t.fire > 0) continue;
        const int sector = site_sector(b,tile);
        if (std::none_of(jobs.begin(),jobs.end(),[&](const Job& j) {
                return j.urgent ? j.target == tile : j.sectors.contains(sector);
            })) continue;
        const auto local = sector_funds(b,actor,sector);
        const auto request = n.theater_directives.find(sector);
        const auto floor = request == n.theater_directives.end() ? ResourceAmounts{} : request->second.budget_floor;
        for (const auto& [card, def] : defs.cards) {
            if (def.kind != CardKind::recruit) continue;
            note_operator(actor,"replacement_inquiries");
            const auto offer = quote_recruit(b,defs,actor,card,tile);
            if (!offer) continue;
            const auto cost = offer->price;
            if (cost.food || local.money-cost.money < floor.money ||
                local.industry-cost.industry < floor.industry || cost.industry > income.industry) continue;
            const auto after = funds.assess(sector, cost.money, offer->upkeep);
            if (!after.funded()) continue;
            note_operator(actor,"replacement_payable");
            const auto* spec = find_army(defs,n.army_country_name,def.army_type,def.grade);
            if (!spec) continue;
            CombatUnitSnapshot u{};
            u.definition_index = spec->definition_index;
            u.transported = recruit_has_transport(n,offer->category);
            u.command_sector = sector;
            const auto row = bids(tile,u,true);
            const auto gain = market.marginal(row,work);
            if (gain.job < 0) continue;
            note_operator(actor,"replacement_service");
            const int expense = cost.money + JointSearchConfig{}.reserve_reach_turns *
                std::max(0,after.bill.cost-base.bill.cost);
            const auto key = std::tuple{gain.gross-expense, -cost.industry, -offer->upkeep, -cost.money};
            if (gain.gross <= expense || (winner && key <= best)) continue;
            best = key;
            winner = AiPlan{card,tile,tile,tile,AiPlanKind::card};
            selected = gain.job;
            selected_cost = expense;
        }
    }
    note_operator(actor,"replacement_bids",static_cast<Value>(work.bids));
    note_operator(actor,"replacement_redirects",static_cast<Value>(work.displacements));
    note_operator(actor,"replacement_scans",static_cast<Value>(work.scans));
    if (truncated) return {};
    if (winner) {
        note_operator(actor,"meter_service_target",jobs[selected].target);
        note_operator(actor,"meter_service_charge",selected_cost);
        note_operator(actor,"meter_service_margin",std::get<0>(best));
    }
    return winner;
}
} // namespace ew4::rules::service
