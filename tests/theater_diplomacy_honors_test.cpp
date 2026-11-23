#include "persistence/game_save.hpp"
#include "persistence/save_validation.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_execution.hpp"
#include "rules/attack_targets.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include "rules/strategy_random.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {
using namespace ew4;
using namespace rules;
using namespace persistence;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

CombatDefinitions make_defs() {
    CombatDefinitions d;
    d.armies.push_back({0, ArmyCategory::infantry, 0, 22, 28, 0, 1, 1, 160, 8, 5});
    d.armies.push_back({6, ArmyCategory::cavalry, 0, 26, 32, 0, 1, 1, 180, 12, 6});
    d.terrain_type_by_id[0] = 0;
    d.terrain_penalties[0] = {0, 0, 0};
    d.terrain_movement[0] = 2;
    d.construction_income[0] = {{20, 4, 0}, {30, 8, 0}, {45, 12, 0}, {60, 16, 0}};
    d.construction_income[3] = {{15, 5, 0}, {25, 10, 0}};
    d.capital_tax[0] = 40;
    d.cards[0] = {CardKind::recruit, 0, 0, 40, 10, 0};
    d.army_sets["fra"][{0, 0}] = {0};
    d.army_sets["fra"][{6, 0}] = {1};
    d.army_sets["gbr"][{0, 0}] = {0};
    d.army_sets["others"][{0, 0}] = {0};
    d.army_sets["others"][{6, 0}] = {1};
    d.commanders[101] = CommanderDefinition{{1, 8, 0, 0}};
    d.commanders[102] = CommanderDefinition{{3, 32, 0, 0}};
    return d;
}

runtime::GameState make_diplomacy_state() {
    runtime::GameState s;
    s.content_id = "diplomacy-honors-test/v1";
    s.position.grid = {24, 4};
    s.position.tiles.resize(96);
    s.position.city_industry = true;
    s.position.ruleset = BattleRuleset::steady;
    s.battle = {2, 1, 30, 0, {}};
    s.turn.current_country = 0;
    s.battle.command_centers = {2 + 1 * 24, 11 + 1 * 24, 20 + 1 * 24};
    s.position.player_sector = 0;
    s.bounds = {0, 0, 24, 4};

    CombatCountrySnapshot fra{1, false, 0.0f};
    fra.name = "fra";
    fra.army_country_name = "fra";
    fra.resources = {360, 120, 500};

    CombatCountrySnapshot aus{2, true, 0.0f};
    aus.name = "aus";
    aus.army_country_name = "aus";
    aus.resources = {300, 100, 500};

    CombatCountrySnapshot gbr{2, true, 0.0f};
    gbr.name = "gbr";
    gbr.army_country_name = "gbr";
    gbr.resources = {320, 110, 450};

    CombatCountrySnapshot hai{2, true, 0.0f};
    hai.name = "hai";
    hai.army_country_name = "others";
    hai.resources = {85, 35, 220};

    s.position.countries.emplace(0, fra);
    s.position.countries.emplace(1, aus);
    s.position.countries.emplace(2, gbr);
    s.position.countries.emplace(3, hai);

    s.position.geographic_sectors.resize(96);
    for (int i = 0; i < 96; ++i) {
        auto& tile = s.position.tiles[i];
        tile.active = true;
        tile.terrain_id = 0;
        tile.movement_cost = 2;
        const int d0 = s.position.grid.distance(i, s.battle.command_centers[0]);
        const int d1 = s.position.grid.distance(i, s.battle.command_centers[1]);
        const int d2 = s.position.grid.distance(i, s.battle.command_centers[2]);
        s.position.geographic_sectors[i] = static_cast<std::uint8_t>(
            (d0 <= d1 && d0 <= d2) ? 0 : (d1 <= d2 ? 1 : 2));
    }
    return s;
}

std::uint64_t add_unit(runtime::GameState& s, int country, int tile, std::size_t def_idx, int strength, int sector) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
    CombatUnitSnapshot u{};
    u.definition_index = def_idx;
    u.strength = strength;
    u.maximum_strength = strength;
    u.movement = def_idx == 1 ? 12 : 8;
    u.identity = allocate_unit_identity(s.position);
    u.command_sector = sector;
    cell.unit = u;
    return u.identity;
}

void add_city(runtime::GameState& s, int country, int tile, int level, int capital_id = -1, int objective = 0) {
    auto& cell = s.position.tiles.at(tile);
    cell.country = country;
    cell.construction = ConstructionSnapshot{0, level, capital_id, false, 0};
    cell.objective = objective;
    auto& order = s.position.countries.at(country).territory_order;
    if (std::find(order.begin(), order.end(), tile) == order.end()) order.push_back(tile);
}

void test_strategy_random_isolation_and_bounded_floor() {
    StrategyRandom sr(1805);
    const BattleRandom br_before(77);
    const PlatformRandom pr_before(88);
    BattleRandom br = br_before;
    PlatformRandom pr = pr_before;

    std::vector<StrategyRandom::BoundedFloorOption> opts = {
        {1, 70, true},
        {2, 20, true},
        {3, 10, true},
        {4, 500, false},
    };
    std::set<int> chosen;
    for (int i = 0; i < 250; ++i) {
        const int pick = sr.choose_with_bounded_floor(opts, 80);
        expect(pick != 4, "Bounded-floor dice must never select an infeasible option");
        expect(pick >= 1 && pick <= 3, "Bounded-floor dice returned unexpected option");
        chosen.insert(pick);
    }
    expect(chosen.size() == 3, "Bounded-floor dice failed to preserve non-zero tail exploration");
    expect(br.state() == br_before.state(), "StrategyRandom mutated BattleRandom");
    expect(pr.state().words == pr_before.state().words && pr.state().rear == pr_before.state().rear,
           "StrategyRandom mutated PlatformRandom");

    const auto defs = make_defs();
    std::set<std::pair<OpeningDoctrine, int>> distinct_openings;
    for (std::uint64_t seed : {1805ULL, 1806ULL, 1812ULL, 1815ULL, 9999ULL}) {
        auto s = make_diplomacy_state();
        add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
        add_unit(s, 0, 11 + 1 * 24, 0, 140, 1);
        add_unit(s, 0, 20 + 1 * 24, 0, 140, 2);
        add_city(s, 1, 12 + 1 * 24, 2);
        add_city(s, 2, 21 + 1 * 24, 2);
        add_city(s, 3, 22 + 1 * 24, 1);
        s.strategy_random.seed(seed);
        initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
        distinct_openings.emplace(s.position.countries.at(0).opening_doctrine,
                                  s.position.countries.at(0).strategic_bias_sector);
    }
    expect(distinct_openings.size() >= 2, "Expected distinct multi-seed opening doctrines or theater biases");
}

void test_atomic_diplomatic_change_and_cache() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 12 + 1 * 24, 2, -1, 1);
    add_city(s, 2, 20 + 1 * 24, 2, -1, 1);
    add_city(s, 3, 22 + 1 * 24, 1);
    add_unit(s, 0, 10 + 1 * 24, 0, 150, 1); // Adjacent to both tile 11 and tile 12.
    add_unit(s, 1, 11 + 1 * 24, 0, 120, 1);
    add_unit(s, 2, 9 + 1 * 24, 0, 120, 1);  // Adjacent enemy GBR at tile 9.
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    expect(countries_hostile(s.position, 0, 1), "Expected initial FRA-AUS war");
    expect(countries_hostile(s.position, 0, 2), "Expected initial FRA-GBR war");
    const auto initial_targets = attack_targets(s.position, defs, 10 + 1 * 24);
    expect(std::find(initial_targets.begin(), initial_targets.end(), 11 + 1 * 24) != initial_targets.end(),
           "Expected AUS unit targetable before truce");
    expect(std::find(initial_targets.begin(), initial_targets.end(), 9 + 1 * 24) != initial_targets.end(),
           "Expected GBR unit targetable before truce");

    auto& fra = s.position.countries.at(0);
    fra.front = {FrontMission::advance, 12 + 1 * 24, 1, 1, 1};
    fra.theater_directives[1] = {1, FrontMission::advance, 12 + 1 * 24, 80, {}, 1, 1, {}};
    fra.theater_directives[2] = {2, FrontMission::advance, 20 + 1 * 24, 70, {}, 1, 1, {}};
    s.ai.submitted = AiCommand{AiCommandKind::attack, 0, -1, 10 + 1 * 24, 11 + 1 * 24, 0, false};
    s.ai.followup = AiFollowup{AiCommandKind::attack, -1, 10 + 1 * 24, 11 + 1 * 24, 0};

    expect(apply_diplomatic_change(s.position, defs, &s.ai, 0, 1, DiplomaticStatus::truce, 2, "danube_truce", 4),
           "Truce transition should succeed");
    expect(!countries_hostile(s.position, 0, 1), "FRA-AUS must no longer be hostile under truce");
    expect(countries_hostile(s.position, 0, 2), "Third-party FRA-GBR war must stay intact");
    expect(!fra.theater_directives.contains(1), "Offensive directive targeting truce partner must be purged");
    expect(fra.theater_directives.contains(2), "Directive targeting active war enemy GBR must survive");
    expect(!s.ai.submitted.has_value() && !s.ai.followup.has_value(),
           "Pending AI attack against truce partner must be cleared atomically");
    const auto truce_targets = attack_targets(s.position, defs, 10 + 1 * 24);
    expect(std::find(truce_targets.begin(), truce_targets.end(), 11 + 1 * 24) == truce_targets.end(),
           "Truce partner must disappear from attack_targets");
    expect(std::find(truce_targets.begin(), truce_targets.end(), 9 + 1 * 24) != truce_targets.end(),
           "Active enemy GBR must remain targetable after AUS truce");

    // Advancing round to expiry (round 4) converts truce to neutral automatically.
    s.battle.round = 4;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 0, &s.strategy_random, &s.ai);
    expect(diplomatic_status(s.position, 0, 1) == DiplomaticStatus::neutral,
           "Expired truce should transition cleanly to neutral");
    expect(s.position.diplomatic_events.size() >= 2, "Diplomatic transitions should log events");
}

void test_conserved_aid_and_multiround_schedule() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 11 + 1 * 24, 2);
    add_city(s, 2, 18 + 1 * 24, 3, 2, 1);
    add_city(s, 3, 22 + 1 * 24, 1);
    add_unit(s, 2, 19 + 1 * 24, 0, 140, 2);
    add_unit(s, 3, 22 + 1 * 24, 0, 110, 2);
    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    allocate_theater_income(s.position, defs, 2, s.position.countries.at(2).resources, true);
    allocate_theater_income(s.position, defs, 3, s.position.countries.at(3).resources, true);

    const int total_m_before =
        s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money;
    const int total_i_before =
        s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry;

    s.battle.round = 2;
    expect(grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 2, 3, "caribbean_subsidy"),
           "Allied subsidy GBR->HAI must succeed");
    const auto& gbr = s.position.countries.at(2);
    const auto& hai = s.position.countries.at(3);
    expect(gbr.resources.money + hai.resources.money == total_m_before, "Money must be strictly conserved");
    expect(gbr.resources.industry + hai.resources.industry == total_i_before, "Industry must be strictly conserved");
    expect(hai.sector_budgets.at(2).money >= 25 && hai.sector_budgets.at(2).industry >= 8,
           "Recipient focus theater must receive credited subsidy");

    const auto key = make_diplomatic_key(2, 3);
    expect(s.position.diplomacy.at(key).aid_until_round == 4, "3-round subsidy from round 2 ends round 4");
    validate_game_state(s, defs);

    // Round 3 recurring payment must preserve aid_until_round == 4 and conserve totals.
    s.battle.round = 3;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 2, &s.strategy_random, nullptr);
    expect(s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money == total_m_before,
           "Recurring round 3 subsidy must conserve money");
    expect(s.position.diplomacy.at(key).aid_until_round == 4,
           "Recurring round 3 payment must not truncate aid_until_round");

    // Round 5 clears expired commitment.
    s.battle.round = 5;
    evaluate_theater_diplomacy(s.position, defs, s.battle, 2, &s.strategy_random, nullptr);
    expect(s.position.diplomacy.at(key).aid_until_round == 0 && s.position.diplomacy.at(key).aid_donor == -1,
           "Completed subsidy should clear after aid_until_round");

    // Near-9999 cap check: aid must clamp to 9999 headroom so recipient's next turn never overflows sector claims.
    s.position.countries.at(3).resources = {9990, 9995, 100};
    s.position.countries.at(3).sector_budgets.clear();
    s.position.countries.at(3).sector_budgets[2] = {7500, 7500, 0};
    const int cap_total_m = s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money;
    const int cap_total_i = s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry;
    expect(grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 5, 1, "capped_subsidy"),
           "Subsidy near 9999 cap with positive headroom must clamp and succeed");
    expect(s.position.countries.at(3).resources.money == 9999 &&
               s.position.countries.at(3).resources.industry == 9999,
           "Recipient resources must clamp at 9999");
    expect(s.position.countries.at(2).resources.money + s.position.countries.at(3).resources.money == cap_total_m &&
               s.position.countries.at(2).resources.industry + s.position.countries.at(3).resources.industry == cap_total_i,
           "Clamped subsidy must strictly conserve donor + recipient totals");
    validate_game_state(s, defs);
    expect(!grant_diplomatic_aid(s.position, 2, 3, {25, 8, 0}, 5, 1, "at_cap_subsidy"),
           "Subsidy to a recipient already at 9999/9999 must return false cleanly");
}

void test_commander_synergy_attribution() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 0, 11 + 1 * 24, 2);
    add_city(s, 0, 20 + 1 * 24, 2);
    add_city(s, 1, 14 + 1 * 24, 2, -1, 1);
    add_city(s, 1, 23 + 1 * 24, 2, -1, 1);
    add_city(s, 2, 16 + 1 * 24, 1);
    add_city(s, 3, 17 + 1 * 24, 1);

    // Sector 1: aggressive noble cavalry commander; Sector 2: cautious fortress specialist.
    const int sec1_tile = 10 + 1 * 24;
    const int sec2_tile = 19 + 1 * 24;
    add_unit(s, 0, sec1_tile, 1, 160, 1);
    add_unit(s, 0, sec2_tile, 0, 160, 2);
    s.position.tiles[sec1_tile].unit->commander = CommanderSnapshot{
        101, {3, 5, 4, 0, 1, 4, 2}, 2, {-1, -1}, 6, 5, false, 0, 500, 300, std::nullopt};
    s.position.tiles[sec2_tile].unit->commander = CommanderSnapshot{
        102, {2, 1, 1, 0, 5, 1, 2}, 2, {-1, -1}, 4, 2, false, 0, 300, 100, std::nullopt};
    add_unit(s, 1, 14 + 1 * 24, 0, 120, 1);
    add_unit(s, 1, 23 + 1 * 24, 0, 120, 2);

    s.strategy_random.seed(1805);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    const auto syn1 = evaluate_sector_commander_synergy(s.position, defs, 0, 1);
    const auto syn2 = evaluate_sector_commander_synergy(s.position, defs, 0, 2);
    expect(syn1.lead_commander_id == 101 && syn2.lead_commander_id == 102, "Unexpected sector lead commanders");
    expect(syn1.traits.style_tag == "锐进集中" && syn2.traits.style_tag == "稳守筑垒",
           "Realistic 0-5 commander abilities must map to expected style tags");
    expect(syn1.traits.risk_appetite > syn2.traits.risk_appetite,
           "Cavalry assault commander must have higher risk_appetite than fort defender");
    expect(syn1.nobility_weight > syn2.nobility_weight, "Non-merged nobility weights must stay distinct");
    expect(syn1.command_alignment != syn2.command_alignment, "Command specialization must remain separate");

    const auto trace = evaluate_theater_joint_tree(s.position, defs, s.battle, 0);
    const auto* picked = trace.chosen();
    expect(picked != nullptr && picked->feasible, "Expected feasible joint candidate with commander synergy");
    expect(!picked->doctrine_tag.empty(), "Chosen candidate must carry doctrine_tag");
    expect(picked->commander_attribution.find("c101") != std::string::npos ||
               picked->commander_attribution.find("c102") != std::string::npos,
           "Chosen candidate must retain attributable commander influence string");
}

void test_merit_idempotent_honors_and_v21_save() {
    const auto defs = make_defs();
    auto s = make_diplomacy_state();
    add_city(s, 0, 2 + 1 * 24, 3, 1, 1);
    add_city(s, 1, 11 + 1 * 24, 2);
    add_city(s, 2, 18 + 1 * 24, 2);
    add_city(s, 3, 21 + 1 * 24, 1);
    s.strategy_random.seed(1815);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);

    // Anti-farming: unique fact_key accepted once, repeat rejected.
    expect(record_war_merit(s.position, {1, 0, 101, 10, MeritEventKind::objective_captured, 11 + 24, 22, "cap:0:35"}),
           "First unique capture merit must succeed");
    expect(!record_war_merit(s.position, {2, 0, 101, 10, MeritEventKind::objective_captured, 11 + 24, 22, "cap:0:35"}),
           "Repeat capture of identical objective fact_key must be rejected");
    expect(record_war_merit(s.position, {1, 0, 101, 10, MeritEventKind::city_relieved, 2 + 24, 15, "relief:0:26:r1"}),
           "Relief merit must succeed");
    expect(record_war_merit(s.position, {1, 3, -1, 0, MeritEventKind::objective_captured, 20 + 24, 32, "cap:3:44"}),
           "Haiti breakthrough merit must succeed");

    const auto fra_first = evaluate_national_honors(s.position, 0, 1);
    expect(fra_first.size() >= 2, "Expected both historical French order and original relief cross");
    expect(std::any_of(fra_first.begin(), fra_first.end(), [](const NationalHonorAward& h) {
               return h.award_id == "fra_legion_honneur" && h.provenance == HonorProvenance::historical;
           }),
           "France must receive historical Legion d'Honneur provenance");
    expect(std::any_of(fra_first.begin(), fra_first.end(), [](const NationalHonorAward& h) {
               return h.award_id == "orig_bastion_relief_cross" && h.provenance == HonorProvenance::game_original;
           }),
           "Relief cross must declare game_original provenance");

    // Re-evaluating with shifted secondary merit must stay idempotent for national thresholds.
    expect(record_war_merit(s.position, {2, 0, 102, 11, MeritEventKind::major_victory, 12 + 24, 16, "kill:0:u99"}),
           "Secondary commander merit must record");
    const auto fra_repeat = evaluate_national_honors(s.position, 0, 2);
    expect(fra_repeat.empty(), "Re-evaluating threshold honors must remain strictly idempotent");

    const auto hai_awards = evaluate_national_honors(s.position, 3, 1);
    expect(std::any_of(hai_awards.begin(), hai_awards.end(), [](const NationalHonorAward& h) {
               return h.provenance == HonorProvenance::game_original;
           }),
           "Countries without specific historical order dataset must receive game_original honors");

    const auto encoded = encode_game_save(s, 1, defs);
    const auto decoded = decode_game_save(encoded, s.content_id, defs);
    expect(decoded.format_version == current_game_format && current_game_format >= 21,
           "Expected save schema version >= 21");
    expect(decoded.state == s, "v21 save/load roundtrip must match completely");
    auto different_strategy = decoded.state;
    (void)different_strategy.strategy_random.next_u64();
    expect(different_strategy.battle_random.state() == s.battle_random.state() &&
               different_strategy.platform_random.state() == s.platform_random.state(),
           "A strategy draw must preserve the battle and platform random states");
    expect(different_strategy != s, "A strategy-only change must fail complete replay equality");
    const auto changed = encode_game_save(different_strategy, 1, defs);
    const auto restored = decode_game_save(changed, s.content_id, defs);
    expect(restored.state == different_strategy && restored.state != decoded.state,
           "The independent strategy state must survive a save and reload");

    // Negative validation checks: corrupted diplomacy key and duplicate merit fact_key.
    auto bad_key = s;
    bad_key.position.diplomacy.emplace(DiplomaticPairKey{2, 1}, DiplomaticRelation{});
    bool rejected = false;
    try {
        validate_game_state(bad_key, defs);
    } catch (const SaveError&) {
        rejected = true;
    }
    expect(rejected, "Save validator must reject non-canonical diplomacy key");

    auto bad_merit = s;
    bad_merit.position.merit_ledger.push_back(bad_merit.position.merit_ledger.front());
    rejected = false;
    try {
        validate_game_state(bad_merit, defs);
    } catch (const SaveError&) {
        rejected = true;
    }
    expect(rejected, "Save validator must reject duplicate merit fact_key");
}

void test_autonomous_ai_diplomacy_and_sovereignty() {
    const auto defs = make_defs();
    runtime::GameState s = make_diplomacy_state();
    // Add neutral Prussia-like actor (country 4, group 4) next to Austria (1) and France (0)
    CombatCountrySnapshot pru{4, true, 0.0f};
    pru.name = "pru";
    pru.army_country_name = "others";
    pru.resources = {320, 110, 500};
    s.position.countries.emplace(4, pru);

    add_city(s, 0, 2 + 1 * 24, 4, 1, 1);  // fra (human)
    add_city(s, 1, 12 + 1 * 24, 3, 2, 1); // aus
    add_city(s, 2, 20 + 1 * 24, 3, 3, 1); // gbr
    add_city(s, 3, 22 + 1 * 24, 1);       // hai
    add_city(s, 4, 8 + 1 * 24, 3, -1, 1); // pru adjacent to war zone
    add_unit(s, 4, 9 + 1 * 24, 1, 260, 1);
    add_unit(s, 0, 10 + 1 * 24, 0, 200, 1);
    add_unit(s, 1, 11 + 1 * 24, 0, 180, 1);

    s.strategy_random.seed(1806);
    initialize_theater_diplomacy(s.position, defs, s.battle, s.strategy_random);
    expect(diplomatic_status(s.position, 1, 4) == DiplomaticStatus::neutral, "PRU must start neutral to AUS");

    // Simulate rounds 3..14 for PRU & AUS; verify autonomous alignment/war/truce events fire cleanly
    // and that AI never unilaterally declares exhaustion truce on non-AI human France.
    bool saw_alignment_or_war = false;
    for (int r = 3; r <= 14; ++r) {
        s.battle.round = r;
        evaluate_theater_diplomacy(s.position, defs, s.battle, 4, &s.strategy_random, &s.ai);
        if (diplomatic_status(s.position, 1, 4) != DiplomaticStatus::neutral ||
            diplomatic_status(s.position, 0, 4) == DiplomaticStatus::war) {
            saw_alignment_or_war = true;
            break;
        }
    }
    expect(saw_alignment_or_war, "Expected autonomous AI neutral alignment or war declaration across rounds 3..14");

    // Exhaustion truce test: AI AUS (1) overextended by 2 AI wars signs AI-vs-AI truce, never forces truce on human FRA (0).
    auto ex = make_diplomacy_state();
    add_city(ex, 0, 2 + 1 * 24, 4, 1, 1);  // fra (human!)
    add_city(ex, 1, 12 + 1 * 24, 3, 2, 1); // aus (AI)
    add_city(ex, 2, 22 + 1 * 24, 3, 3, 1); // distant AI foe
    ex.position.countries.at(2).relationship_group = 3; // Make country 2 a second AI enemy of AUS
    add_unit(ex, 0, 10 + 1 * 24, 0, 200, 1);            // threaten AUS city
    add_unit(ex, 2, 14 + 1 * 24, 0, 200, 1);            // threaten AUS city from 2nd AI foe
    add_city(ex, 1, 13 + 1 * 24, 2);                    // second threatened AUS city
    ex.strategy_random.seed(1805);
    initialize_theater_diplomacy(ex.position, defs, ex.battle, ex.strategy_random);
    // Disable subsidies cleanly so only status decisions are tested over several rounds.
    ex.position.countries.at(1).resources.money = 80;
    ex.position.countries.at(1).resources.industry = 20;
    ex.position.countries.at(1).theater_directives[2] = {2, FrontMission::advance, 22 + 1 * 24, 80, {}, 1, 1, {}};
    bool ai_truce_signed = false;
    for (int r = 5; r <= 20; ++r) {
        ex.battle.round = r;
        evaluate_theater_diplomacy(ex.position, defs, ex.battle, 1, &ex.strategy_random, &ex.ai);
        expect(diplomatic_status(ex.position, 0, 1) == DiplomaticStatus::war,
               "AI exhaustion truce must never unilaterally end war with human player");
        if (diplomatic_status(ex.position, 1, 2) == DiplomaticStatus::truce) {
            ai_truce_signed = true;
            expect(!ex.position.countries.at(1).theater_directives.contains(2),
                   "Autonomous exhaustion truce must atomically purge offensive directive against truce partner");
            break;
        }
    }
    expect(ai_truce_signed, "Expected overextended AI to negotiate AI-vs-AI exhaustion truce");
}
} // namespace

int main() {
    try {
        test_strategy_random_isolation_and_bounded_floor();
        test_atomic_diplomatic_change_and_cache();
        test_conserved_aid_and_multiround_schedule();
        test_commander_synergy_attribution();
        test_merit_idempotent_honors_and_v21_save();
        test_autonomous_ai_diplomacy_and_sovereignty();
        std::cout << "theater-diplomacy-honors: all 6 tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
