#include "algorithms/allocation.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/card_action.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_joint_tree.hpp"
#include "search/group_selection.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace ew4::rules {
ProductionAccount production_account(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     int country, const AiPlan& plan) {
    // After stepping aside the city is empty. Neither the departing unit
    // nor its new location pays for the recruit.
    const bool vacated = plan.kind == AiPlanKind::move_card && definitions.cards.at(plan.card).kind == CardKind::recruit;
    const int site = vacated ? plan.destination : plan.intermediate;
    const int sector = CandidateDecision::active(country) && plan.kind == AiPlanKind::card
        ? card_sector(position, plan.card, site) : site_sector(position, site);
    return {site, sector};
}

namespace {
struct ProductionPlanner {
    const CombatSnapshot& position;
    const CombatDefinitions& definitions;
    int country_id;
    AiSearchBounds bounds;
    const AiProductionAvailability& availability;
    PlatformRandom& random;
    std::span<const std::uint8_t> vis;

    const CombatCountrySnapshot& country() const { return position.countries.at(country_id); }
    int group(int id) const {
        const auto owner = position.tiles.at(id).country;
        return owner ? position.countries.at(*owner).relationship_group : 5;
    }
    bool allied(int source, int target) const {
        if (uses_theater_diplomacy(position)) {
            const auto& st = position.tiles.at(source);
            const auto& dt = position.tiles.at(target);
            const auto src_c = is_tile_directly_visible(position, vis, source) ? st.force_country() : st.country;
            const auto dst_c = is_tile_directly_visible(position, vis, target) ? dt.force_country() : dt.country;
            return src_c && dst_c && countries_allied(position, *src_c, *dst_c);
        }
        return group(source) != 5 && group(source) == group(target);
    }
    bool enemy(int source, int target) const {
        if (uses_theater_diplomacy(position)) {
            const auto& st = position.tiles.at(source);
            const auto& dt = position.tiles.at(target);
            const auto src_c = is_tile_directly_visible(position, vis, source) ? st.force_country() : st.country;
            const auto dst_c = is_tile_directly_visible(position, vis, target) ? dt.force_country() : dt.country;
            return src_c && dst_c && countries_hostile(position, *src_c, *dst_c);
        }
        return !allied(source, target) && group(target) != 4 && group(target) != 5;
    }
    std::vector<int> nearby(int source, int radius) const {
        const int x = source % position.grid.width, y = source / position.grid.width;
        std::vector<int> result;
        for (int row = std::max(bounds.top, y - radius); row <= std::min(bounds.bottom - 1, y + radius); ++row) {
            for (int column = std::max(bounds.left, x - radius); column <= std::min(bounds.right - 1, x + radius); ++column) {
                const int id = row * position.grid.width + column;
                const int distance = position.grid.distance(source, id);
                if (distance > 0 && distance <= radius && position.tiles.at(id).active) result.push_back(id);
            }
        }
        return result;
    }
    std::vector<int> enemies(int source, int radius = 4) const {
        auto result = nearby(source, radius);
        std::erase_if(result, [&](int id) {
            if (position.city_industry && !is_tile_directly_visible(position, vis, id)) return true;
            return !position.tiles.at(id).unit || !enemy(source, id);
        });
        return result;
    }
    int sea_count(int source, int radius) const {
        const auto tiles = nearby(source, radius);
        return static_cast<int>(std::count_if(tiles.begin(), tiles.end(), [&](int id) {
            return position.tiles.at(id).terrain_id == 1;
        }));
    }
    bool coastal(int source) const {
        if (position.tiles.at(source).terrain_id == 1) return false;
        for (const int id : position.grid.neighbors(source)) {
            if (id >= 0 && position.tiles.at(id).terrain_id == 1) return true;
        }
        return false;
    }
    std::optional<AiPlan> card_plan(int card, int target, bool destination = true) const {
        if (position.city_industry && !definitions.cards.contains(card)) return std::nullopt;
        (void)definitions.cards.at(card);
        return AiPlan{card, target, target, destination ? target : -1, AiPlanKind::card};
    }
    std::optional<AiPlan> transport() const {
        // A national full-price estimate cannot authorize a specific unit or
        // rule out a discounted purchase. Preserve the original category draw.
        const bool specific = CandidateDecision::active(country_id) && position.city_industry;
        if (specific ? !definitions.cards.contains(46) : availability.transport == 0) return {};
        const bool scoped = position.city_industry || position.player_sector >= 0;
        int best = -1, target = -1;
        const auto formations = specific ? formation_tiles(position, country_id) : std::vector<int>{};
        for (const int id : specific ? formations : country().territory_order) {
            const auto& tile = position.tiles.at(id);
            if (!tile.unit || tile.unit->transported || !coastal(id) || tile.fire > 0
                || definitions.armies.at(tile.unit->definition_index).category == ArmyCategory::fort) continue;
            if (specific ? !can_play_card(position, definitions, country_id, 46, id)
                         : scoped && !commands_unit(position, country_id, id)) continue;
            const int count = sea_count(id, 1);
            if (count != 0 && count > best) { best = count; target = id; }
        }
        return target < 0 ? std::nullopt : card_plan(46, target);
    }
    std::optional<AiPlan> installation() {
        const int preferred = random.draw(3);
        const bool scoped = position.city_industry || position.player_sector >= 0;
        int best = -1, target = -1, selected = -1, capacity = 0;
        constexpr std::array<int, 3> cards{41, 42, 43}, slots{0, 2, 1};
        constexpr std::array<ArmyCategory, 5> categories{ArmyCategory::infantry, ArmyCategory::cavalry,
            ArmyCategory::artillery, ArmyCategory::navy, ArmyCategory::fort};
        constexpr std::array<int, 5> score_index{0, 1, 2, 2, 2}, draws{3, 5, 6, 6, 3};
        for (const int id : country().territory_order) {
            const auto& tile = position.tiles.at(id);
            if (tile.construction || tile.installation || tile.terrain_id == 1 || !tile.unit || tile.fire > 0) continue;
            if (scoped && !commands_unit(position, country_id, id)) continue;
            const auto& unit = *tile.unit;
            if (unit.fort_cooldown > 0 || unit.attack_blocked
                || definitions.armies.at(unit.definition_index).category != ArmyCategory::infantry) continue;
            const auto targets = enemies(id);
            if (targets.empty()) continue;
            std::array<int, 3> scores{-20, -20, -20};
            scores[preferred == 0 ? 0 : preferred == 1 ? 2 : 1] = -1;
            for (std::size_t category = 0; category < categories.size(); ++category) {
                const int index = score_index[category];
                if (availability.installations[slots[index]] <= 0) continue;
                for (const int other : targets) {
                    if (definitions.armies.at(position.tiles.at(other).unit->definition_index).category == categories[category]) {
                        scores[index] += random.draw(draws[category]);
                    }
                }
            }
            for (int index = 0; index < 3; ++index) {
                if (scores[index] > best) {
                    best = scores[index]; target = id; selected = cards[index];
                    capacity = availability.installations[slots[index]];
                }
            }
        }
        if (target < 0 || random.draw(100) < 100 - 10 * std::min(capacity, 10)) return {};
        if (position.city_industry ? !can_play_card(position, definitions, country_id, selected, target)
                                   : (!can_afford_card(country(), definitions, selected)
                                      || !can_place_card(position, definitions, country_id, selected, target)))
            return {};
        return card_plan(selected, target);
    }
    std::optional<AiPlan> upgrade() {
        const bool scoped = position.city_industry || position.player_sector >= 0;
        std::vector<int> candidates;
        int weight = 0;
        for (const int id : country().territory_order) {
            const auto& tile = position.tiles.at(id);
            if (!tile.construction || tile.fire > 0) continue;
            if (scoped && !commands_site(position, country_id, id)) continue;
            const int threat = ai_nearby_threat(position, definitions, id, bounds, vis);
            int own = 0;
            for (const int other : nearby(id, 4)) {
                if (position.city_industry && !is_tile_directly_visible(position, vis, other)) continue;
                const auto& neighbor = position.tiles.at(other);
                if (neighbor.unit && tile.country && neighbor.force_country() == tile.country) {
                    own += ai_effective_strength(neighbor, definitions) / position.grid.distance(id, other);
                }
            }
            if (own <= 4 * threat) {
                const int threshold = own > 3 * threat ? 1 : own > 2 * threat ? 2 : own > threat ? 3 : 4;
                if (own < threat || random.draw(10) <= threshold) continue;
            }
            const auto& building = *tile.construction;
            if (position.dynamic_battlefield && building.durability < 50) continue;
            const auto price = card_cost(definitions, 44, &tile);
            const auto funds = sector_funds(position, country_id, site_sector(position, id));
            if (building.used || building.level >= definitions.construction_maximum_level.at(building.type)
                || funds.money < price.money || funds.industry < price.industry) continue;
            if (building.type < 0 || building.type > 4) continue;
            candidates.push_back(id);
            weight += building.type < 3 ? 3 : building.type == 3 ? 2 : 1;
        }
        if (candidates.empty() || random.draw(100) > (weight < 10 ? 20 : weight < 20 ? 30 : weight < 30 ? 40 : weight < 40 ? 50 : 60)) return {};
        const int target = candidates.at(random.draw(static_cast<int>(candidates.size())));
        if (!can_play_card(position, definitions, country_id, 44, target)) return {};
        return card_plan(44, target, false);
    }
    std::optional<AiPlan> fortress() {
        if (country().turn_flag78) return {};
        const bool scoped = position.city_industry || position.player_sector >= 0;
        const int roll = random.draw(9);
        const int preferred = roll <= 2 ? 0 : roll <= 4 ? 1 : roll <= 6 ? 2 : 3;
        int best = -1, target = -1, selected = -1, capacity = 0;
        constexpr std::array<int, 4> types{21, 18, 19, 20}, cards{40, 37, 38, 39};
        for (const int id : country().territory_order) {
            const auto& tile = position.tiles.at(id);
            if (tile.installation || tile.construction || tile.terrain_id == 1 || tile.unit || tile.fire > 0) continue;
            if (scoped && !commands_site(position, country_id, id)) continue;
            bool adjacent_fort = false;
            for (const int other : position.grid.neighbors(id)) {
                if (other >= 0 && is_tile_directly_visible(position, vis, other) && position.tiles.at(other).unit
                    && definitions.armies.at(position.tiles.at(other).unit->definition_index).category == ArmyCategory::fort) adjacent_fort = true;
            }
            if (adjacent_fort) continue;
            std::array<int, 4> scores{};
            if (preferred == 0) {
                if (coastal(id)) {
                    int navies = 0;
                    for (const int other : enemies(id)) {
                        if (definitions.armies.at(position.tiles.at(other).unit->definition_index).category == ArmyCategory::navy) ++navies;
                    }
                    scores[0] = 5 + (availability.recruitment[21] > 0 ? 15 * navies : 0)
                        + (tile.terrain_id == 0 ? 6 : 0) + 3 * sea_count(id, 4);
                }
            } else {
                const int penalty = 3 * static_cast<int>(enemies(id, 6).size());
                scores[1] = scores[2] = scores[3] = -penalty;
                for (const int other : nearby(id, 4)) {
                    const auto& neighbor = position.tiles.at(other);
                    const bool seen_unit = is_tile_directly_visible(position, vis, other) && neighbor.unit.has_value();
                    if (neighbor.terrain_id == 1 || seen_unit || !allied(id, other)) continue;
                    scores[preferred] += neighbor.construction ? 3 * (neighbor.construction->level + 1) : 3;
                    if (neighbor.terrain_id == 0) scores[preferred] += 6;
                }
            }
            for (int index = 0; index < 4; ++index) {
                if (scores[index] > best) {
                    best = scores[index]; target = id; selected = cards[index]; capacity = availability.recruitment[types[index]];
                }
            }
        }
        if (best <= 11 || target < 0 || random.draw(60) < 60 - 10 * std::min(capacity, 6)) return {};
        if (position.city_industry ? !can_play_card(position, definitions, country_id, selected, target)
                                   : (!can_place_card(position, definitions, country_id, selected, target)
                                      || !can_afford_card(country(), definitions, selected)))
            return {};
        return card_plan(selected, target, false);
    }
    bool step_aside() const {
        return definitions.ai_ablation.operator_trial.can_step_aside(country_id);
    }
    int move_out(int source) {
        const auto& origin = position.tiles.at(source);
        const bool check_reach = step_aside() ||
            (position.city_industry && !country().ai_controlled && position.player_sector >= 0 && !position.delegated_turn);
        const auto legal_reach = check_reach
                                     ? query_movement(position, definitions, source,
                                                      {country_id, true, -1, vis, MovementVisibilityMode::restrict_to_visible})
                                     : MovementSearch{};
        std::vector<int> candidates;
        for (const int id : position.grid.neighbors(source)) {
            if (id < 0) continue;
            const auto& tile = position.tiles.at(id);
            if (CandidateDecision::active(country_id) && !is_tile_directly_visible(position, vis, id)) continue;
            if (!tile.active || tile.unit) continue;
            if (check_reach) {
                if (tile.fire > 0) continue;
                if (std::find(legal_reach.destinations.begin(), legal_reach.destinations.end(), id) ==
                    legal_reach.destinations.end()) {
                    continue;
                }
            }
            if (origin.terrain_id == 1 ? tile.terrain_id != 1 : (!origin.unit->transported && tile.terrain_id == 1)) continue;
            if (allied(source, id) && origin.country != tile.country && tile.construction) continue;
            candidates.push_back(id);
        }
        return candidates.empty() ? -1 : candidates.at(random.draw(static_cast<int>(candidates.size())));
    }
    struct RecruitOption {
        int card;
        int rank; // Within one army type, in descending grade order.
    };
    bool deferred_recruit_available(int target, int card, std::optional<int> food_limit) const {
        // Original pricing for the baseline and the separate step-aside trial.
        // The trial checks the vacated site only after its move is selected.
        const auto& tile = position.tiles.at(target);
        const auto& payer = position.countries.at(*tile.country);
        const bool scoped = position.city_industry || position.player_sector >= 0;
        const auto price = affordable_card_cost(payer, definitions, card, scoped ? &tile : nullptr);
        if (!price) return false;
        if (!position.city_industry) return true;
        const auto funds = sector_funds(position, country_id, site_sector(position, target));
        if (funds.money < price->money || funds.industry < price->industry) return false;
        if (!food_limit) return true;
        const auto& spec = definitions.cards.at(card);
        const auto* profile = find_army(definitions, country().army_country_name, spec.army_type, spec.grade);
        return profile && definitions.armies.at(profile->definition_index).consumption <= *food_limit;
    }
    std::vector<RecruitOption> recruit_options(int target, bool navy, std::optional<int> food_limit,
                                               bool require_playable) const {
        const auto& tile = position.tiles.at(target);
        // Screen first to preserve its draws. A blocked site needs no catalog expansion.
        if (require_playable && !has_recruitment_space(tile)) return {};
        auto recruits = definitions.construction_recruits.at(tile.construction->type).at(tile.construction->level - 1);
        if (city_remounts(country(),tile)) recruits.push_back({6,0});
        std::vector<RecruitOption> options;
        for (const auto& recruit : recruits) {
            if (country().army_technology.at(recruit.army_type) < 0) continue;
            int affordable = 0;
            for (int grade = navy ? 0 : recruit.grade; grade >= 0; --grade) {
                const auto card = army_card(definitions, recruit.army_type, grade);
                if (!card) continue;
                if (require_playable) {
                    const auto offer = quote_recruit(position, definitions, country_id, *card, target);
                    if (!offer || (food_limit && offer->upkeep > *food_limit)) continue;
                } else if (!deferred_recruit_available(target, *card, food_limit)) continue;
                options.push_back({*card, ++affordable});
            }
        }
        return options;
    }
    struct RecruitSite {
        int score;
        int target;
        int move;
        std::vector<RecruitOption> offers;
    };
    std::optional<RecruitSite> screen_site(int id, bool navy) {
        const bool scoped = position.city_industry || position.player_sector >= 0;
        const auto& tile = position.tiles.at(id);
        if (!tile.construction || (navy ? tile.construction->type != 3 : tile.construction->type < 0 || tile.construction->type > 2)) return {};
        if (scoped && !commands_site(position, country_id, id)) return {};
        int move = -1;
        if (tile.unit) {
            if ((position.delegated_turn || step_aside()) && !commands_unit(position, country_id, id)) return {};
            const auto& unit = *tile.unit;
            if (unit.movement <= 0 || unit.morale == -3 || unit.behavior == 3) return {};
            if (step_aside() && (unit.behavior < 0 || unit.behavior > 2)) return {};
            move = move_out(id);
            if (move < 0) return {};
        }
        const int value = ai_tile_value(tile);
        const int threat = ai_nearby_threat(position, definitions, id, bounds, vis);
        int strength = ai_effective_strength(tile, definitions);
        if (threat == 0 && tile.fire != 0) strength /= 2;
        const int budget = value + threat;
        int category;
        if (strength >= budget) category = 5;
        else if (static_cast<float>(strength) >= 0.75f * static_cast<float>(budget)) category = 4;
        else if (static_cast<float>(strength) >= 0.5f * static_cast<float>(budget)) category = 3;
        else if (static_cast<float>(strength) >= 0.25f * static_cast<float>(budget)) category = 2;
        else category = 1;
        const int chance = random.draw(100);
        bool accepted = category == 1 || (category == 2 && chance > 20) || (category == 3 && chance > 40)
            || (category == 4 && chance > 55) || (category == 5 && chance > 70);
        if (value <= 49 && threat == 0 && strength != 0) {
            const int extra = random.draw(100);
            accepted = accepted && extra > 49;
        }
        if (!accepted || budget < strength) return {};
        return RecruitSite{budget - strength, id, move, {}};
    }
    std::optional<AiPlan> deferred_recruit(int target, int target_move, int card) const {
        if (position.tiles.at(target).unit && step_aside()) {
            if (target_move < 0 || definitions.cards.at(card).kind != CardKind::recruit) return {};
            // Only the site occupancy changes for this quote. No purchase,
            // move, or claim is committed until the real commands settle.
            auto vacated = position;
            vacated.tiles.at(target).unit.reset();
            if (!can_play_card(vacated, definitions, country_id, card, target)) return {};
            return AiPlan{card, target, target_move, target, AiPlanKind::move_card};
        }
        if (!can_place_card(position, definitions, country_id, card, target)) return {};
        if (position.tiles.at(target).unit) {
            if (target_move < 0) return {};
            return AiPlan{card, target, target_move, target, AiPlanKind::move_card};
        }
        return card_plan(card, target);
    }

    // Keep rule queries, the historical grade probabilities and the mapping
    // back to a command outside the reusable group comparison.
    struct Recruitment {
        using Choice = AiPlan;
        using Group = RecruitSite;
        static constexpr int tickets_per_option = 20;
        ProductionPlanner& planner;
        bool navy;
        std::optional<int> food_limit;
        bool immediate;

        const auto& sources() const { return planner.country().territory_order; }
        std::optional<Group> screen(int id) { return planner.screen_site(id, navy); }
        bool prepare(Group& group) const {
            if (!immediate) return true;
            group.offers = planner.recruit_options(group.target, navy, food_limit, true);
            return !group.offers.empty();
        }
        auto& options(Group& group) const {
            if (!immediate) group.offers = planner.recruit_options(group.target, navy, food_limit, false);
            return group.offers;
        }
        bool admit(const RecruitOption& option, PlatformRandom& rng) const {
            return navy || option.rank == 1 || rng.draw(100) > (option.rank == 2 ? 20 : 50);
        }
        std::optional<AiPlan> propose(const Group& site, const RecruitOption& option, PlatformRandom& rng) const {
            const int card = option.card;
            if (card == 33 && rng.draw(10) <= 7) return {};
            if (immediate) return planner.card_plan(card, site.target);
            return planner.deferred_recruit(site.target, site.move, card);
        }
    };
    std::optional<AiPlan> recruitment(bool navy) {
        const int consumption = country_food_consumption(position, definitions, country_id);
        const int food_inc = country_income(position, definitions, country_id).food;
        const int balance = food_inc - consumption;
        const bool exact = position.city_industry && CandidateDecision::active(country_id);
        std::optional<int> food_limit;
        constexpr int legacy_estimate = 4;
        if (position.city_industry && (exact || balance < legacy_estimate)) {
            const int imports = ai_food_markets(position, country_id).import_capacity();
            if (!imports && food_inc == 0) {
                // Existing stock-only exception. No recurring income to price against.
                if (country().resources.food < 3 * std::max(1, consumption)) return {};
            } else {
                const int room = balance + imports;
                // Keep the early return (and the draw sequence) when nothing can fit.
                if (room < 0) return {};
                if (room < legacy_estimate) {
                    if (!exact) return {};
                    const auto fits = [room](const ArmyDefinition& army) {
                        return army.category != ArmyCategory::fort && army.consumption <= room;
                    };
                    if (std::none_of(definitions.armies.begin(), definitions.armies.end(), fits)) return {};
                }
                if (exact) food_limit = room;
            }
        }
        constexpr algorithms::StockPolicy policy{40, 4, 30, 20};
        const int score = policy.score(balance, country().resources.food, consumption);
        if (!policy.admit(score, random.draw(100))) return {};
        Recruitment offers{*this, navy, food_limit, exact && !step_aside()};
        return search::select_group(offers, random);
    }
};
} // namespace

std::optional<AiPlan> plan_ai_production_category(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds,
    const AiProductionAvailability& availability, AiProductionCategory category, PlatformRandom& random,
    std::span<const std::uint8_t> visible) {
    if (bounds.left < 0 || bounds.top < 0 || bounds.right > position.grid.width || bounds.bottom > position.grid.height
        || bounds.left >= bounds.right || bounds.top >= bounds.bottom) throw std::invalid_argument("AI search bounds are outside the scenario map");
    std::vector<std::uint8_t> local_vis;
    std::span<const std::uint8_t> vis = visible;
    if (position.city_industry && vis.empty() && position.countries.contains(country)) {
        local_vis = compute_theater_visibility(position, definitions, country);
        vis = local_vis;
    }
    ProductionPlanner planner{position, definitions, country, bounds, availability, random, vis};
    switch (category) {
    case AiProductionCategory::land: return planner.recruitment(false);
    case AiProductionCategory::navy: return planner.recruitment(true);
    case AiProductionCategory::fortress: return planner.fortress();
    case AiProductionCategory::installation: return planner.installation();
    case AiProductionCategory::upgrade: return planner.upgrade();
    case AiProductionCategory::transport: return planner.transport();
    }
    throw std::invalid_argument("Unknown AI production category");
}

std::optional<AiPlan> plan_ai_production(const CombatSnapshot& position,
    const CombatDefinitions& definitions, int country, AiSearchBounds bounds, PlatformRandom& random,
    std::span<const std::uint8_t> visible) {
    const auto availability = ai_production_availability(position, definitions, country);
    const auto& flags = availability.category_flags;
    std::array<int, 6> weights{flags[0] || flags[1] || flags[2] ? 64 : 32,
        flags[3] ? 8 : 4, flags[4] ? 6 : 3, 9, 6, availability.transport >= 0 ? 7 : 3};
    if (position.city_industry && position.countries.contains(country)) {
        const auto wp = resolve_doctrine_profile(definitions, position.countries.at(country), country);
        weights[1] = std::max(1, (weights[1] * wp.amphibious_projection) / 100); // navy
        weights[2] = std::max(1, (weights[2] * wp.depth_defense) / 100);         // fortress
        weights[3] = std::max(1, (weights[3] * wp.depth_defense) / 100);         // installation
        weights[4] = std::max(1, (weights[4] * wp.economic_development) / 100);  // upgrade
        weights[5] = std::max(1, (weights[5] * wp.amphibious_projection) / 100); // transport
    }
    int total = 0;
    for (const int weight : weights) total += weight;
    const float scale = 100.0f / static_cast<float>(total);
    // Native thresholds are normalized to 100, but the draw is bounded by the
    // unnormalized total (96 when transport is absent). Preserve both facts.
    const int roll = random.draw(total);
    constexpr std::array<AiProductionCategory, 6> categories{AiProductionCategory::land, AiProductionCategory::navy,
        AiProductionCategory::fortress, AiProductionCategory::installation, AiProductionCategory::upgrade, AiProductionCategory::transport};
    int boundary = 0;
    for (std::size_t index = 0; index < categories.size() - 1; ++index) {
        boundary += static_cast<int>(static_cast<float>(weights[index]) * scale);
        if (roll < boundary) return plan_ai_production_category(position, definitions, country, bounds, availability, categories[index], random, visible);
    }
    return plan_ai_production_category(position, definitions, country, bounds, availability, AiProductionCategory::transport, random, visible);
}
} // namespace ew4::rules
