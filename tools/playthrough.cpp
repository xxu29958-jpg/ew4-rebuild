#include "stage0b_trace.hpp"
#include "stage0b_checkpoint.hpp"
#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "duel_record.hpp"
#include "combat_harvest.hpp"
#include "recorded_harvest.hpp"
#include "guarded_entry.hpp"
#include "joint_execution_record.hpp"
#include "search/conditional_table.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_production_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/ai_tactics.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/battle_turn.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/ai_engagement.hpp"
#include "rules/field_supply.hpp"
#include "rules/territory.hpp"
#include "rules/trade.hpp"
#include "persistence/game_save.hpp"
#include "rules/commander_assignment.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/career_state.hpp"
#include "runtime/new_game.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_map>

// Advice, forecast and input replay use copied careers. Outputs stay on the
// host; no mode writes into an installed application or qualifies device play.
namespace {
using namespace ew4;
using namespace rules;
namespace fs = std::filesystem;
void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
    std::ifstream input(path);
    require(bool(input), "Cannot read input");
    std::ostringstream result;
    result << input.rdbuf();
    return result.str();
}
struct Advice {
    std::string kind = "end";
    int source = -1, target = -1, card = -1, offer = -1;
};
Advice advise(const runtime::GameState &state, const CombatDefinitions &defs,
              std::set<int> &ignored, PlatformRandom *advisor_random = nullptr,
              AiPolicy policy = AiPolicy::enhanced, FrontOrder* prior_order = nullptr,
              tools::Stage0bTrace* trace = nullptr) {
    auto planning = state;
    // Optional variation belongs only to the human command search. The actual
    // battle, combat random stream and enemy planner retain their saved state.
    if (advisor_random) planning.platform_random = *advisor_random;
    const auto finish = [&](Advice answer) {
        if (advisor_random) *advisor_random = planning.platform_random;
        return answer;
    };
    const int country = planning.turn.current_country;
    const CandidateDecision advisory(country, candidate_theater_policy(planning.position, planning.battle, policy));
    for (int tile : ignored) {
        auto &unit = planning.position.tiles.at(tile).unit;
        if (unit) { unit->movement = 0; unit->attack_blocked = true; }
    }
    if (policy == AiPolicy::enhanced && planning.position.player_sector < 0) {
        auto& order=planning.position.countries.at(country).front;
        if (prior_order) order=*prior_order;
        review_front(planning.position,defs,planning.battle,country);
        if (prior_order) *prior_order=order;
    } else if (policy == AiPolicy::enhanced && planning.position.player_sector >= 0 && planning.position.city_industry) {
        auto& order = planning.position.countries.at(country).front;
        if (prior_order) order = *prior_order;
        order = plan_player_sector_front(planning.position, defs, planning.battle, country);
        if (prior_order) *prior_order = order;
    }
    // AI tavern admission intentionally ignores the human medal price. Advice
    // must instead select an offer the player can actually buy at this moment.
    for (auto &tavern : planning.battle.taverns) {
        bool affordable = false;
        for (int i = 0; i < tavern.count; ++i)
            affordable |= can_purchase_tavern_commander(state.position, state.battle,
                                                        state.headquarters, tavern.tile, i);
        if (!affordable) tavern.count = 0;
    }
    for (std::size_t attempt = 0; attempt <= planning.position.tiles.size(); ++attempt) {
        auto plan = plan_ai_action(planning.position, defs, planning.battle, country,
                                   planning.bounds, planning.platform_random, policy);
        if (plan && plan->kind == AiPlanKind::card) {
            auto trial = state;
            if (!execute_card_purchase(trial.position, defs, country, plan->card,
                                        plan->intermediate).purchased) {
                if (trace) trace->finish_choice(false,"advisor_purchase_rejected");
                plan = plan_ai_unit(planning.position, defs, country, planning.bounds,
                                    planning.platform_random, policy == AiPolicy::enhanced && !planning.battle.command_centers.empty());
                if (trace) {
                    PlanObservation replacement;
                    replacement.planner_owner = "strategic_unit";
                    trace->opportunity(planning.position,defs,country,replacement,plan);
                }
            }
        }
        if (!plan) return finish({});
        if (prior_order && plan->new_front) *prior_order = *plan->new_front;
        Advice answer{"", plan->source, plan->intermediate, plan->card};
        switch (plan->kind) {
        case AiPlanKind::card: answer.kind = "card"; return finish(answer);
        case AiPlanKind::reform: answer.kind="reform"; return finish(answer);
        case AiPlanKind::trade: answer.kind="trade"; return finish(answer);
        case AiPlanKind::manufacture: answer.kind="manufacture"; return finish(answer);
        case AiPlanKind::dispatch: answer.kind="dispatch"; return finish(answer);
        case AiPlanKind::repair: answer.kind="repair"; return finish(answer);
        case AiPlanKind::commander: {
            for (const auto &tavern : state.battle.taverns)
                if (tavern.tile == plan->source)
                    for (int i = 0; i < tavern.count; ++i)
                        if (can_purchase_tavern_commander(state.position, state.battle,
                                                         state.headquarters, tavern.tile, i)) {
                            answer.kind = "commander";
                            answer.offer = i;
                            return finish(answer);
                        }
            throw std::runtime_error("Advice selected an unaffordable commander");
        }
        case AiPlanKind::attack: answer.kind = "attack"; return finish(answer);
        case AiPlanKind::move_or_wait:
        case AiPlanKind::move_attack:
        case AiPlanKind::move_card:
            if (plan->source != plan->intermediate) {
                answer.kind = "move";
                return finish(answer);
            }
            if (trace) trace->finish_choice(false,"advisor_wait_ignored");
            require(ignored.insert(plan->source).second, "Advice repeated an ignored unit");
            auto &unit = planning.position.tiles.at(plan->source).unit;
            require(bool(unit), "Wait advice has no unit");
            unit->movement = 0;
            unit->attack_blocked = true;
            break;
        }
    }
    throw std::runtime_error("Advice did not converge");
}
void apply(runtime::GameState &game, const CombatDefinitions &defs, const Advice &advice,
           tools::DuelRecord* record = nullptr, int step = 0) {
    if (game.position.player_sector >= 0)
        require(!computer_turn(game.position, game.turn.current_country) && !game.ai.submitted &&
                !game.battle.player_won && game.turn.prompt == TurnPrompt::none,
                "Player command outside the commander's turn");
    if (advice.kind == "move") {
        if (decision_observer) decision_observer->before_action(game.position,game.turn.current_country,"move",advice.source,advice.target);
        const auto result = execute_movement(game.position, defs, game.turn.current_country,
            advice.source, advice.target, game.battle, game.battle_random, game.platform_random, false, &game.headquarters);
        if (decision_observer) decision_observer->after_action(game.position,result.status == MovementStatus::applied,nullptr);
        require(result.status == MovementStatus::applied, "Forecast move rejected");
        runtime::present_action_dialogue(game, defs, result);
    } else if (advice.kind == "attack") {
        tools::DuelRecord::Exchange pair{};
        if (record) pair = record->participants(game.position, step, game.battle.round,
                                                 game.turn.current_country, advice.source, advice.target);
        if (decision_observer) decision_observer->before_action(game.position,game.turn.current_country,"attack",advice.source,advice.target);
        const auto result = execute_attack(game.position, defs,
            {game.turn.current_country, advice.source, advice.target, false}, game.battle,
            game.headquarters, game.battle_random, game.platform_random);
        if (decision_observer) decision_observer->after_action(game.position,result.status == AttackStatus::applied,&result);
        require(result.status == AttackStatus::applied, "Forecast attack rejected");
        if (record) record->observe_attack(result, pair);
        runtime::present_action_dialogue(game, defs, result);
    } else if (advice.kind == "reform") {
        require(!game.battle.command_centers.empty() && develop_country(game.position,game.turn.current_country,
                advice.target,static_cast<ReformTrack>(advice.card)),"National development rejected");
    } else if (advice.kind == "trade") {
        require(execute_trade(game.position,game.turn.current_country,advice.target,game.battle.game_mode,advice.card),
                "Market trade rejected");
    } else if (advice.kind == "manufacture" || advice.kind == "dispatch") {
        const auto item=static_cast<OrdnanceId>(advice.card);
        require(!game.battle.command_centers.empty(),"Field supply requires a world conquest");
        const bool accepted = advice.kind=="manufacture"
            ? order_manufacture(game.position,game.turn.current_country,advice.target,item,game.battle.round)
            : dispatch_equipment(game.position,defs,game.turn.current_country,advice.target,item);
        require(accepted,"Field supply command rejected");
    } else if (advice.kind == "card") {
        require(execute_card_purchase(game.position, defs, game.turn.current_country,
                                       advice.card, advice.target).purchased, "Forecast purchase rejected");
    } else if (advice.kind == "repair") {
        require(execute_repair_construction(game.position, game.turn.current_country, advice.target),
                "Forecast repair rejected");
    } else if (advice.kind == "commander") {
        require(execute_tavern_purchase(game.position, defs, game.battle, game.headquarters,
                                        advice.target, advice.offer), "Forecast commander purchase rejected");
    } else if (advice.kind == "end") {
        advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random, &game.strategy_random);
    } else throw std::invalid_argument("Unknown advice");
}
void print_advice(const Advice &advice, const std::set<int> &ignored) {
    std::cout << "{\"kind\":\"" << advice.kind << "\",\"source\":" << advice.source
              << ",\"target\":" << advice.target << ",\"card\":" << advice.card
              << ",\"offer\":" << advice.offer << ",\"ignored\":[";
    bool first = true;
    for (int tile : ignored) {
        if (!first) std::cout << ',';
        std::cout << tile;
        first = false;
    }
    std::cout << "]}\n";
}
void computer_step(runtime::GameState &game, const CombatDefinitions &defs, AiPolicy policy = AiPolicy::enhanced) {
    if (runtime::present_country_elimination(game)) return;
    runtime::advance_computer_play(game, defs, policy);
}

AiPolicy read_policy(std::string_view value) {
    if (value == "classic") return AiPolicy::classic;
    if (value == "enhanced") return AiPolicy::enhanced;
    if (value == "local") return AiPolicy::local;
    throw std::invalid_argument("Use classic, local or enhanced for the AI policy");
}

BattleRuleset read_ruleset(std::string_view value) {
    if (value == "classic") return BattleRuleset::classic;
    if (value == "steady" || value == "revised") return BattleRuleset::steady;
    throw std::invalid_argument("Use classic or steady for the combat rules");
}

runtime::GameState start_duel(const fs::path& assets, const content::CombatCatalog& catalog, const std::string& scenario,
                              int human_country, std::uint32_t seed, BattleRuleset ruleset, bool world_domination) {
    auto battle = content::load_scenario_setup(scenario,human_country,[&](const auto& file){return tools::read_file(assets/file);});
    if (world_domination) content::set_world_domination(battle);
    const auto world = reference::read_world_map(tools::read_file(assets / content::scenario_map_file(scenario, battle.header)));
    const int mode = content::world_scenario(scenario) || scenario.starts_with("conquest") ? 2 : 1;
    auto game = runtime::new_game(battle, world, catalog, text(assets / "content-id.txt"), mode, human_country, seed,
                                  nullptr, ruleset);
    if (content::world_scenario(scenario)) {
        runtime::prepare_world_command(game,text(assets/content::world_asset_directory(scenario)/"command-centers.txt"));
        if (scenario == content::theater_conquest_file)
            runtime::assign_theater_commands(game,text(assets/"theater/command-roster.txt"),catalog.definitions);
        runtime::prepare_battle_entry_random(game);
        runtime::select_battle_music(game);
    }
    return game;
}

std::optional<std::uint32_t> recover_initial_campaign_seed(const runtime::GameState& game) noexcept {
    constexpr std::uint64_t kSalt = 0x517CC1B727220A95ULL;
    constexpr std::uint64_t kGold = 0x9E3779B97F4A7C15ULL;
    constexpr std::uint64_t kInvGold = 0xF1DE83E19937733DULL;
    constexpr std::uint64_t kLcgC = 2531011ULL;
    constexpr std::uint64_t kLcgAm1 = 214012ULL;
    constexpr std::uint64_t kInvLcg = 0x33532B79B9B33155ULL;
    constexpr std::uint64_t kLcgPow1024 = 0xB6D0475C1673D001ULL;
    const auto mix64 = [](std::uint64_t z) noexcept {
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    };
    const auto unmix = [](std::uint64_t z) noexcept {
        z ^= (z >> 31) ^ (z >> 62);
        z *= 0x319642B2D24D8EC3ULL;
        z ^= (z >> 27) ^ (z >> 54);
        z *= 0x96DE1B173F119089ULL;
        z ^= (z >> 30) ^ (z >> 60);
        return z;
    };
    const auto strat_init = [&](std::uint32_t seed) noexcept {
        const std::uint64_t m = mix64(std::uint64_t{seed} ^ kSalt);
        return m != 0ULL ? m : kSalt;
    };
    const std::uint64_t br = game.battle_random.state();
    const std::uint64_t sr = game.strategy_random.state();
    if ((br >> 31) == 0ULL || (br >> 31) == 0x1FFFFFFFFULL) {
        const auto cand0 = static_cast<std::uint32_t>(br & 0xFFFFFFFFULL);
        if ((sr - strat_init(cand0)) * kInvGold < 512ULL)
            return cand0;
    }
    std::array<std::uint32_t, 16> cands{};
    std::size_t n_cands = 0;
    std::uint64_t s = sr;
    for (std::uint64_t k = 0; k < 65536ULL; ++k) {
        const std::uint64_t cand64 = unmix(s) ^ kSalt;
        if ((cand64 >> 32) == 0ULL) {
            const auto c32 = static_cast<std::uint32_t>(cand64);
            if (strat_init(c32) == s && n_cands < cands.size())
                cands[n_cands++] = c32;
        }
        s -= kGold;
    }
    if (n_cands == 0) return std::nullopt;
    std::array<std::uint64_t, 1024> baby{};
    std::uint64_t cur = br * kLcgAm1 + kLcgC;
    for (auto& slot : baby) {
        slot = cur;
        cur *= kInvLcg;
    }
    std::sort(baby.begin(), baby.end());
    for (std::size_t idx = 0; idx < n_cands; ++idx) {
        const std::uint32_t c32 = cands[idx];
        const std::uint64_t b0 = (c32 < 0x80000000U) ? std::uint64_t{c32} : (0xFFFFFFFF00000000ULL | std::uint64_t{c32});
        std::uint64_t g = b0 * kLcgAm1 + kLcgC;
        for (int i = 0; i < 1024; ++i) {
            if (std::binary_search(baby.begin(), baby.end(), g))
                return c32;
            g *= kLcgPow1024;
        }
    }
    return std::nullopt;
}

std::vector<std::string> split_tsv_row(std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::vector<std::string> cols;
    std::size_t start = 0;
    for (;;) {
        const auto pos = line.find('\t', start);
        if (pos == std::string::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return cols;
}

template<class T> T read_decimal(std::string_view value, const char* error) {
    T result{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    require(parsed.ec == std::errc{} && parsed.ptr == end, error);
    return result;
}

const char* world_map_of(const runtime::GameState& game) {
    return game.position.player_sector >= 0 || game.position.city_industry
        ? content::theater_conquest_file : content::world_conquest_file;
}

void check_recorded_identity(const fs::path& folder, const std::vector<std::string>& meta,
                             const std::optional<std::string>& advisor) {
    const auto suffix = "\t" + meta[1] + "\t" + meta[2] + "\t" + advisor.value_or("") + "\t" + meta[0];
    bool marked = false, witnessed = false;
    for (const auto name : {"rounds.tsv", "country-turns.tsv", "commands.tsv"}) {
        std::ifstream ledger(folder / name);
        std::string header, row;
        if (!std::getline(ledger, header)) continue;
        if (header.ends_with('\r')) header.pop_back();
        if (!header.ends_with(tools::DuelRecord::identity_columns)) continue;
        marked = true;
        while (std::getline(ledger, row)) {
            if (row.ends_with('\r')) row.pop_back();
            require(advisor.has_value() && row.ends_with(suffix), "Experiment identity differs from recording");
            witnessed = true;
        }
    }
    require(!marked || witnessed, "Incomplete recording identity");
}

void play_duel(runtime::GameState game, const content::CombatCatalog& catalog, const std::string& scenario,
               std::optional<std::uint32_t> campaign_seed, std::uint32_t advisor_seed, AiPolicy human_policy, AiPolicy opposition,
               const fs::path& directory, int limit, const std::string& tuning, const std::string& changes,
               const tools::Stage0bOptions* stage = nullptr) {
    const auto human = std::find_if(game.position.countries.begin(), game.position.countries.end(),
        [](const auto& entry) { return !entry.second.ai_controlled; });
    require(human != game.position.countries.end() &&
            std::none_of(std::next(human), game.position.countries.end(),
                         [](const auto& entry) { return !entry.second.ai_controlled; }),
            "Duel needs exactly one playable country");
    const int friendly_group = human->second.relationship_group;
    PlatformRandom advisor(advisor_seed);
    FrontOrder advisor_order;
    std::set<int> ignored;
    const int starting_step = stage && !stage->resume.empty()
        ? tools::restore_duel_sidecar(stage->resume,game,advisor,advisor_order,ignored,stage->experiment) : 0;
    require(!stage || !stage->stop || stage->stop > starting_step,"Stop must follow the resumed step");
    std::optional<tools::DuelRecord> record;
    std::ofstream guarded_entries;
    if (!directory.empty()) {
        record.emplace(directory, scenario, human->first, campaign_seed, advisor_seed,
                       human_policy == AiPolicy::local ? "local" : human_policy == AiPolicy::enhanced ? "enhanced" : "classic",
                       opposition == AiPolicy::local ? "local" : opposition == AiPolicy::enhanced ? "enhanced" : "classic",
                       content::world_scenario(scenario) && game.battle.victory_mode != 0,
                       game.position.ruleset == BattleRuleset::steady, limit, game.content_id, tuning, changes, stage != nullptr);
        if (!stage && CandidateDecision::built) {
            // The supervisor checks this header when it sees the first round.
            // An empty set of orders is valid, a missing stream is not.
            guarded_entries.exceptions(std::ios::failbit | std::ios::badbit);
            guarded_entries.open(directory / "guarded-entries.tsv");
            guarded_entries << tools::guarded_entry_header << std::flush;
            record->enable_exchanges();
        }
        record->checkpoint(game,catalog.definitions,"initial.ew4save");
        record->snapshot(game,catalog.definitions);
    }
    std::optional<tools::Stage0bTrace> trace;
    std::optional<tools::Stage0bCheckpoints> checkpoints;
    if (stage) {
        checkpoints.emplace(*stage,directory);
        if (!stage->trace.empty()) trace.emplace(stage->trace);
    }
    int steps = starting_step, round_start_step = steps, observed_round = game.battle.round;
    const auto checkpoint = [&] {
        if (checkpoints) checkpoints->observe(steps,game,catalog.definitions,advisor,advisor_order,ignored);
    };
    checkpoint();
    try {
    for (; !game.battle.player_won && (!record || game.battle.round <= limit) &&
           (!stage || !stage->stop || steps < stage->stop); checkpoint()) {
        if (record) record->country_boundary(game.battle.round,game.turn.current_country,steps);
        if (game.battle.round != observed_round) {
            if (record) {
                record->finish_round(observed_round);
                record->snapshot(game,catalog.definitions,&advisor_order);
            }
            round_start_step = steps;
            observed_round = game.battle.round;
        }
        ++steps;
        if (trace) trace->step(steps,game.battle.round,game.turn.current_country,game.ai);
        require(steps-round_start_step <= 1000000, "Duel stopped advancing within a round");
        if (game.turn.prompt != TurnPrompt::none) {
            acknowledge_turn_prompt(game.position, catalog.definitions, game.battle, game.turn, game.battle_random);
            continue;
        }
        if (runtime::present_country_elimination(game)) continue;
        const int acting_country = game.turn.current_country;
        const auto next_identity = game.position.next_unit_identity;
        const auto& current = game.position.countries.at(acting_country);
        if (computer_turn(game.position, game.turn.current_country)) {
            const auto start = tools::DuelRecord::Clock::now();
            const bool planning = !game.ai.submitted;
            const auto actor_id = stage ? tools::JointExecutionRecord::submitted_actor(game.position,game.ai) : 0;
            const int actor_round = game.battle.round;
            std::optional<tools::CommandTelemetry> pre_tele;
            tools::DuelRecord::Exchange pair{};
            if (record && game.ai.submitted) {
                const auto& pending = *game.ai.submitted;
                if (pending.kind == AiCommandKind::attack || pending.kind == AiCommandKind::steady_attack)
                    pair = record->participants(game.position, steps, actor_round, pending.country,
                                                pending.source, pending.target);
                pre_tele = tools::classify_command_telemetry(
                    game.position, catalog.definitions, pending.country, true,
                    std::to_string(static_cast<int>(pending.kind)),
                    pending.source, pending.target, pending.card);
            }
            const auto tick = runtime::advance_computer_play(game, catalog.definitions,
                current.relationship_group == friendly_group ? human_policy : opposition);
            if (trace) trace->ai_tick(tick,game.ai);
            if (record) {
                record->timed(planning,start);
                if (guarded_entries.is_open())
                    tools::write_guarded_entry(guarded_entries, steps, tick, game.ai, game.position);
                if (tick.action) {
                    const auto& c = tick.action->command;
                    if (const auto* attack = std::get_if<AttackResult>(&tick.action->action))
                        record->observe_attack(*attack, pair);
                    if (c.kind == AiCommandKind::card)
                        record->observe_recruitment(game.position,catalog.definitions,c.target,next_identity);
                    if (stage) record->actor(steps,actor_round,acting_country,actor_id,c.source,c.target,
                                             std::to_string(static_cast<int>(c.kind)));
                    if (c.kind == AiCommandKind::move || c.kind == AiCommandKind::attack || c.kind == AiCommandKind::steady_attack)
                        record->observe_cities(game,steps);
                    const auto tele = pre_tele
                        ? *pre_tele
                        : tools::classify_command_telemetry(
                              game.position, catalog.definitions, c.country, true,
                              std::to_string(static_cast<int>(c.kind)), c.source, c.target, c.card);
                    record->command(steps,game.battle.round,c.country,std::to_string(static_cast<int>(c.kind)),
                                    c.source,c.target,c.card,c.offer,tele);
                }
            }
        } else {
            const auto action = advise(game, catalog.definitions, ignored, &advisor, human_policy, &advisor_order, trace ? &*trace : nullptr);
            if (record) {
                if (stage && action.source >= 0 && (action.kind == "move" || action.kind == "attack" || action.kind == "steady_attack")) {
                    const auto& src = game.position.tiles.at(action.source);
                    if (src.unit) record->actor(steps,game.battle.round,acting_country,src.unit->identity,action.source,action.target,action.kind);
                }
                const auto tele = tools::classify_command_telemetry(
                    game.position, catalog.definitions, game.turn.current_country, false,
                    action.kind, action.source, action.target, action.card);
                record->command(steps,game.battle.round,game.turn.current_country,action.kind,
                                action.source,action.target,action.card,action.offer,tele);
            }
            apply(game, catalog.definitions, action, record ? &*record : nullptr, steps);
            if (record && action.kind == "card")
                record->observe_recruitment(game.position,catalog.definitions,action.target,next_identity);
            if (trace) trace->finish_choice(true,"advisor_accepted");
            if (record && (action.kind == "move" || action.kind == "attack")) record->observe_cities(game,steps);
            if (action.kind == "end") ignored.clear();
        }
    }
    } catch (const std::exception& error) {
        if (trace) trace->finish_choice(false,"failed");
        if (record) {
            std::ostringstream reason;
            reason << error.what() << " at step " << steps << " round " << game.battle.round
                   << " country " << game.turn.current_country;
            if (game.ai.submitted) {
                const auto& c = *game.ai.submitted;
                reason << " pending " << static_cast<int>(c.kind) << " source " << c.source
                       << " target " << c.target << " card " << c.card;
            }
            record->failure(reason.str());
            record->checkpoint(game,catalog.definitions,"failure.ew4save");
        }
        throw;
    }
    if (record) {
        if (guarded_entries.is_open()) guarded_entries.close();
        record->country_boundary(game.battle.round,-1,steps);
        record->finish_round(observed_round);
        record->snapshot(game,catalog.definitions,&advisor_order);
        record->checkpoint(game,catalog.definitions,"final.ew4save");
        record->complete(steps, &game, &catalog.definitions);
    }
    std::cout << "{\"player_won\":" << (game.battle.player_won ? (*game.battle.player_won ? "true" : "false") : "null")
              << ",\"round\":" << game.battle.round << ",\"steps\":" << steps << "}\n";
}
void duel(const fs::path& assets, const content::CombatCatalog& catalog, const std::string& scenario,
          int human_country, std::uint32_t seed, AiPolicy human_policy, AiPolicy opposition, BattleRuleset ruleset,
          bool world_domination, const fs::path& directory = {}, int limit = 0,
          const std::string& tuning = "standard", const std::string& changes = {}) {
    auto game = start_duel(assets,catalog,scenario,human_country,seed,ruleset,world_domination);
    play_duel(std::move(game),catalog,scenario,seed,seed,human_policy,opposition,directory,limit,tuning,changes);
}

// Measure a single real saved position repeatedly. Each planning sample receives the
// same front and random state; output timing never enters the command executor.
void profile_world(const runtime::GameState& saved, const CombatDefinitions& defs, int country, int samples) {
    require(!saved.battle.command_centers.empty() && samples>=5 && samples<=10000,
            "Expected an 1805 board and 5..10000 samples");
    auto game=saved;
    review_front(game.position,defs,game.battle,country);
    const auto request=first_ai_unit(game.position,country);
    require(request.has_value(),"Saved country has no ready unit to profile");
    const auto& order=game.position.countries.at(country).front;
    const auto source=request->source;
    int total_units = 0;
    for (const auto& [cid, nation] : game.position.countries) {
        (void)cid;
        for (const int tile_id : nation.territory_order) {
            if (game.position.tiles.at(tile_id).unit) ++total_units;
        }
    }
    std::cout << "board_tiles\t" << game.position.grid.tile_count() << "\nround\t" << game.battle.round
              << "\ncountry\t" << country << "\nunit_tile\t" << source << "\nfront\t" << order.target
              << "\nunit_count\t" << total_units
              << "\ntile_array_bytes\t" << game.position.tiles.size()*sizeof(CombatTileSnapshot)
              << "\nmetric\tsamples\tp50_ns\tp95_ns\tchecksum\n";
    auto measure=[&](const char* name,auto operation) {
        std::vector<long long> times;
        times.reserve(samples);
        std::uint64_t checksum=0;
        for (int i=-3;i<samples;++i) {
            const auto start=std::chrono::steady_clock::now();
            const auto value=operation();
            const auto stop=std::chrono::steady_clock::now();
            if (i<0) continue;
            times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count());
            checksum+=static_cast<std::uint64_t>(value);
        }
        std::sort(times.begin(),times.end());
        std::cout << name << '\t' << samples << '\t' << times[(samples-1)/2] << '\t'
                  << times[(95*samples+99)/100-1] << '\t' << checksum << '\n';
    };
    measure("copy_destroy_position",[&]{
        auto copy=game.position;
        return copy.tiles.at(source).unit->strength;
    });
    measure("reachable_cells",[&]{return query_movement(game.position,defs,source,{country,true,-1}).destinations.size();});
    measure("nearby_threat",[&]{return ai_nearby_threat(game.position,defs,source,game.bounds);});
    measure("unit_engagement",[&]{
        const auto plan=plan_ai_engagement(game.position,defs,country,game.bounds,*request,order.target<0?nullptr:&order);
        return plan ? static_cast<int>(plan->kind) : 0;
    });
    measure("country_decision",[&]{
        auto rng=game.platform_random;
        const auto plan=plan_ai_action(game.position,defs,game.battle,country,game.bounds,rng,AiPolicy::enhanced);
        return plan ? static_cast<int>(plan->kind) : 0;
    });
    if (game.position.city_industry) {
        measure("theater_joint_tree",[&]{
            const auto eval=evaluate_theater_joint_tree(game.position,defs,game.battle,country);
            return eval.nodes_evaluated + eval.chosen_candidate_id + 1000;
        });
        std::vector<long long> sup_times;
        sup_times.reserve(samples);
        std::uint64_t sup_checksum=0;
        for (int i=-3;i<samples;++i) {
            auto work=game.position;
            const auto start=std::chrono::steady_clock::now();
            settle_theater_support(work,defs,country);
            const auto stop=std::chrono::steady_clock::now();
            if (i<0) continue;
            sup_times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count());
            if (work.tiles.at(source).unit)
                sup_checksum+=static_cast<std::uint64_t>(work.tiles.at(source).unit->supply_cost+100);
        }
        std::sort(sup_times.begin(),sup_times.end());
        std::cout << "theater_supply_support\t" << samples << '\t' << sup_times[(samples-1)/2] << '\t'
                  << sup_times[(95*samples+99)/100-1] << '\t' << sup_checksum << '\n';
    }
}

// A harvest can stop before the end of an existing recording. Verify the
// committed commands plus independent economic and force witnesses at every
// round boundary. Only replaying to the end verifies all saved random states.
struct HarvestPrefix {
    std::string scenario;
    int seat;
    std::uint32_t seed;
    int endpoint;
    std::function<void(const runtime::GameState&)> observe;
};

// Replay committed human commands from the initial save. The enemy planner must
// independently reproduce each command and all saved random states.
void replay_observation(const fs::path& assets, content::CombatCatalog& catalog, const fs::path& folder,
                        int before_step, const fs::path& output, const HarvestPrefix* prefix = nullptr) {
    const auto pack = text(assets/"content-id.txt");
    auto& defs = catalog.definitions;
    std::ifstream meta(folder/"experiment.tsv"), actions(folder/"commands.tsv");
    std::string header, meta_row;
    require(bool(std::getline(meta,header)) && bool(std::getline(meta,meta_row)),"Invalid experiment");
    const auto hcols = split_tsv_row(header), rcols = split_tsv_row(meta_row);
    require(hcols.size() >= 9 && rcols.size() == hcols.size(), "Invalid experiment");
    const std::array<std::string_view, 9> fields{"scenario","seat","seed","player_policy","enemy_policy",
                                                 "domination","steady","observation_rounds","content"};
    require(std::equal(fields.begin(), fields.end(), hcols.begin()) &&
            std::set<std::string>(hcols.begin(), hcols.end()).size() == hcols.size() &&
            !std::getline(meta, meta_row), "Ambiguous experiment metadata");
    const int seat = read_decimal<int>(rcols[1], "Invalid experiment seat");
    const auto home_policy = read_policy(rcols[3]), away_policy = read_policy(rcols[4]);
    (void)std::stoi(rcols[5]); (void)std::stoi(rcols[6]); (void)std::stoi(rcols[7]);
    require(rcols[8] == pack, "Experiment content differs");
    std::string tuning = "standard";
    std::optional<std::string> advisor;
    for (std::size_t idx = 0; idx < hcols.size(); ++idx) {
        if (hcols[idx] == "tuning" && !rcols[idx].empty()) tuning = rcols[idx];
        if (hcols[idx] == "advisor_seed") {
            (void)read_decimal<std::uint32_t>(rcols[idx], "Invalid experiment advisor seed");
            advisor = rcols[idx];
        }
    }
    check_recorded_identity(folder, rcols, advisor);
    const auto changes = tools::apply_balance_trial(defs,tuning);
    if (!changes.empty() || fs::exists(folder/"catalog-changes.tsv"))
        require(changes==text(folder/"catalog-changes.tsv"),"Source or candidate catalog values differ");
    auto initial = persistence::decode_game_save(tools::read_file(folder/"initial.ew4save"),pack,defs);
    auto& game = initial.state;
    const auto expected = persistence::decode_game_save(tools::read_file(folder/"final.ew4save"),pack,defs).state;
    require(game.position.countries.contains(seat) && !game.position.countries.at(seat).ai_controlled,
            "Experiment seat differs from the checkpoint player");
    if (!game.battle.command_centers.empty()) {
        const bool historical_map_label = !advisor && initial.format_version == 26 && game.battle.round > 1 &&
            rcols[0] == content::world_conquest_file && world_map_of(game) == std::string_view(content::theater_conquest_file);
        require(rcols[0] == world_map_of(game) || historical_map_label, "Experiment scenario differs from checkpoint");
        const auto campaign = recover_initial_campaign_seed(game);
        require(rcols[2] == (campaign ? std::to_string(*campaign) : ""), "Experiment seed differs from checkpoint");
    }
    std::ifstream rounds;
    if (prefix) {
        require(before_step == 0 && output.empty() && prefix->scenario == rcols[0] && prefix->seat == seat &&
                    rcols[2] == std::to_string(prefix->seed) && game.battle.round == 1 &&
                    !game.battle.command_centers.empty() && !game.battle.player_won &&
                    home_policy == AiPolicy::enhanced && away_policy == AiPolicy::enhanced &&
                    advisor == rcols[2] && tuning == "standard" && rcols[6] == "1" &&
                    game.position.ruleset == BattleRuleset::steady &&
                    rcols[5] == (content::world_scenario(rcols[0]) && game.battle.victory_mode != 0 ? "1" : "0"),
                "Harvest requires the matching recorded enhanced campaign");
        rounds.open(folder / "rounds.tsv");
        std::string row;
        require(bool(std::getline(rounds, row)), "Missing round witnesses");
        if (row.ends_with('\r')) row.pop_back();
        require(row.ends_with(tools::DuelRecord::identity_columns) &&
                    row.starts_with("round\tseat\tcountry\tgold\tindustry\tfood\ttiles\tcities\tports\tunits\tships\tstrength\t"),
                "Missing round witnesses");
    }
    const int side = game.position.countries.at(seat).relationship_group;
    require(bool(std::getline(actions,header)), "Missing command log");
    if (prefix) {
        if (header.ends_with('\r')) header.pop_back();
        require(header.starts_with("step\tround\tseat\tkind\tsource\ttarget\tcard\toffer\t") &&
                    header.ends_with(tools::DuelRecord::identity_columns), "Invalid recorded command header");
    }
    int step=0, round=0, country=-1;
    Advice command;
    const auto next = [&]() {
        std::string line;
        if (!std::getline(actions,line)) return false;
        std::istringstream row(line);
        require(bool(row >> step >> round >> country >> command.kind >> command.source >> command.target
                         >> command.card >> command.offer),"Invalid recorded command");
        return true;
    };
    bool has = next();
    const int total = std::stoi(text(folder/"steps.txt"));
    std::optional<runtime::GameState> checkpoint;
    if (!output.empty()) {
        require(before_step >= 1 && before_step <= total,"Checkpoint step outside the recorded game");
        require(!fs::exists(output),"Checkpoint directory already exists");
    }
    // The rule clock can advance through 999 turns, each with all 32 countries.
    // A total-cap would reject valid long replays; use the same per-round bound as recording.
    require(total >= 0 && static_cast<long long>(total) <=
            1000000LL * (expected.battle.round-game.battle.round+1), "Invalid step count");
    int last_round = 0, verified_commands = 0;
    const auto observe = [&](int i) {
        prefix->observe(game);
        if (game.battle.round < prefix->endpoint) return false;
        require(game.battle.round == prefix->endpoint, "Harvest endpoint skipped");
        std::cout << "Recorded prefix steps=" << i - 1 << " commands=" << verified_commands
                  << " round=" << last_round << " verified=commands-and-rounds\n";
        return true;
    };
    for (int i=1; i<=total; ++i) try {
        if (prefix && game.battle.round != last_round) {
            require(game.battle.round == last_round + 1, "Missing round");
            harvest::check_round(rounds, game.battle.round, game.position, defs);
            last_round = game.battle.round;
        }
        if (i == before_step) checkpoint = game;
        const bool recorded = has && step == i;
        require(!has || step>=i,"Recorded command order changed");
        if (recorded)
            require(round==game.battle.round && country==game.turn.current_country,"Command turn mismatch");
        if (game.turn.prompt != TurnPrompt::none) {
            require(!recorded,"Unexpected command during a prompt");
            acknowledge_turn_prompt(game.position,defs,game.battle,game.turn,game.battle_random);
        } else if (runtime::present_country_elimination(game)) {
            require(!recorded,"Unexpected command during an elimination");
        } else if (computer_turn(game.position, game.turn.current_country)) {
            if (prefix && observe(i)) return;
            const int group = game.position.countries.at(game.turn.current_country).relationship_group;
            const auto tick = runtime::advance_computer_play(game,defs,group==side ? home_policy : away_policy);
            require(tick.action.has_value()==recorded,"AI settlement timing differs");
            if (tick.action) {
                const auto& c = tick.action->command;
                require(command.kind==std::to_string(static_cast<int>(c.kind)) && command.source==c.source &&
                        command.target==c.target && command.card==c.card && command.offer==c.offer,
                        "AI command differs from recorded play");
            }
        } else {
            if (prefix && observe(i)) return;
            require(recorded,"Missing player command");
            apply(game,defs,command);
        }
        if (recorded) {
            has = next();
            ++verified_commands;
        }
    } catch (const std::exception& e) {
        throw std::runtime_error("Replay step " + std::to_string(i) + ", round " +
                                 std::to_string(game.battle.round) + ", seat " +
                                 std::to_string(game.turn.current_country) + ". " + e.what());
    }
    require(!has && game==expected,"Replayed authoritative state or random streams differ");
    if (prefix) {
        require(game.battle.player_won.has_value(), "Recorded prefix ends before the observation window");
        prefix->observe(game);
        std::cout << "Recorded terminal steps=" << total << " commands=" << verified_commands
                  << " round=" << game.battle.round << " verified=complete-state\n";
    }
    if (checkpoint) {
        require(fs::create_directory(output),"Checkpoint directory already exists");
        tools::write_checkpoint(output/"checkpoint.partial",*checkpoint,defs);
        fs::rename(output/"checkpoint.partial",output/"checkpoint.ew4save");
    }
    std::cout << "Replayed " << total << " steps, complete state and battle, platform and strategy random states match\n";
}
} // namespace

static persistence::BattleViewport camera_at(const HexGrid& grid,int tile,float scale=1) {
    grid.require_tile(tile);
    const int row=tile/grid.width;
    return {float((tile%grid.width)*64-(row%2==0 ? 32 : 0)),float((row-1)*54),scale};
}

namespace {
const char* mission_name(FrontMission m) {
    switch (m) {
    case FrontMission::advance: return "advance";
    case FrontMission::defend: return "defend";
    case FrontMission::regroup: return "regroup";
    case FrontMission::restore_supply: return "restore_supply";
    }
    return "unknown";
}

std::string format_directives(const std::vector<TheaterDirective>& dirs) {
    std::ostringstream os;
    for (std::size_t i = 0; i < dirs.size(); ++i) {
        if (i) os << ';';
        os << dirs[i].sector << ':' << mission_name(dirs[i].mission) << '@' << dirs[i].target
           << "[p=" << dirs[i].priority << ",m=" << dirs[i].budget_floor.money
           << ",i=" << dirs[i].budget_floor.industry << "]";
    }
    return os.str();
}

std::string format_reserves(const std::vector<TheaterDirective>& dirs) {
    std::ostringstream os;
    bool first = true;
    for (const auto& d : dirs) {
        for (const auto id : d.assigned_reserves) {
            if (!first) os << ';';
            first = false;
            os << d.sector << "<-u" << id;
        }
    }
    return os.str();
}

void write_joint_header(std::ostream& out) {
    out << "record_kind\tevent\tround\tcountry\tcandidate_id\tlabel\tfeasible\tinfeasibility_reason\tchosen"
        << "\tfell_back\tfallback_reason\tnodes_evaluated\tbase_score\tadversary_kind\tadversary_sector"
        << "\tadversary_penalty\tcounter_mitigation\tcounter_sectors\tswitch_penalty\ttotal_score"
        << "\tdirectives\treserves\tsupport_sector\tsupport_money\tsupport_industry\tmoney\tindustry"
        << "\tdoctrine\tcommander_attribution\tcounteraction_kind\tprojected_cities_delta\tprojected_supply_delta"
        << "\texecution_bindings\n";
}

void write_joint_trace_rows(std::ostream& out, const CombatSnapshot& board, const JointDecisionTrace& trace,
                            const std::string& event_name) {
    if (trace.country < 0 || !board.countries.contains(trace.country)) return;
    const auto& nation = board.countries.at(trace.country);
    auto write_common_tail = [&](const std::string& dirs, const std::string& res,
                                 const std::string& doctrine, const std::string& attr,
                                 const std::string& counter_kind, int cities_delta, int supply_delta,
                                 const std::string& exec_bindings) {
        out << '\t' << dirs << '\t' << res << '\t' << nation.support_sector << '\t'
            << nation.support_grant.money << '\t' << nation.support_grant.industry << '\t'
            << nation.resources.money << '\t' << nation.resources.industry << '\t'
            << doctrine << '\t' << attr << '\t' << counter_kind << '\t'
            << cities_delta << '\t' << supply_delta << '\t' << exec_bindings << '\n';
    };
    if (trace.candidates.empty()) {
        out << "online_prediction\t" << event_name << '\t' << trace.round << '\t' << trace.country << '\t'
            << -1 << "\tnone\t0\t\t0\t" << (trace.fell_back_to_local ? 1 : 0) << '\t' << trace.fallback_reason << '\t'
            << trace.nodes_evaluated << "\t0\tnone\t-1\t0\t0\t\t0\t0";
        write_common_tail("", "", opening_doctrine_name(nation.opening_doctrine), "", "none", 0, 0, "");
        return;
    }
    for (const auto& cand : trace.candidates) {
        std::ostringstream mit_sectors;
        for (std::size_t i = 0; i < cand.counter_mitigation_sectors.size(); ++i) {
            if (i) mit_sectors << ',';
            mit_sectors << cand.counter_mitigation_sectors[i];
        }
        out << "online_prediction\t" << event_name << '\t' << trace.round << '\t' << trace.country << '\t'
            << cand.id << '\t' << cand.label << '\t' << (cand.feasible ? 1 : 0) << '\t' << cand.infeasibility_reason << '\t'
            << (cand.id == trace.chosen_candidate_id ? 1 : 0) << '\t' << (trace.fell_back_to_local ? 1 : 0) << '\t'
            << trace.fallback_reason << '\t' << trace.nodes_evaluated << '\t' << cand.base_score << '\t'
            << (cand.anticipated_counter.kind.empty() ? "none" : cand.anticipated_counter.kind) << '\t'
            << cand.anticipated_counter.target_sector << '\t' << cand.adversary_penalty << '\t'
            << cand.counter_mitigation_bonus << '\t' << mit_sectors.str() << '\t' << cand.switch_penalty << '\t'
            << cand.total_score;
        write_common_tail(format_directives(cand.directives), format_reserves(cand.directives),
                          cand.doctrine_tag.empty() ? opening_doctrine_name(nation.opening_doctrine) : cand.doctrine_tag,
                          cand.commander_attribution,
                          cand.counteraction_kind.empty() ? "none" : cand.counteraction_kind,
                          cand.projected_cities_held_delta, cand.projected_supply_delta,
                          cand.execution_bindings);
    }
}

void write_settled_joint_row(std::ostream& out, const CombatSnapshot& board, const BattleRulesContext& battle,
                             int country, const std::string& event_name) {
    if (!board.countries.contains(country)) return;
    const auto& nation = board.countries.at(country);
    std::vector<TheaterDirective> dirs;
    for (const auto& [sector, dir] : nation.theater_directives) {
        (void)sector;
        dirs.push_back(dir);
    }
    std::ostringstream reserve_pos;
    // A reserve may be stationed on an ally’s territory.
    const auto formations = formation_tiles(board, country);
    bool first = true;
    for (const auto& d : dirs) {
        for (const auto rid : d.assigned_reserves) {
            if (!first) reserve_pos << ';';
            first = false;
            int found_tile = -1;
            int strength = 0;
            for (const int t : formations) {
                const auto& u = board.tiles[t].unit;
                if (u && u->identity == rid) {
                    found_tile = t;
                    strength = u->strength;
                    break;
                }
            }
            reserve_pos << d.sector << "<-u" << rid << '@' << found_tile << '(' << strength << ')';
        }
    }
    out << "offline_settled\t" << event_name << '\t' << battle.round << '\t' << country << '\t'
        << -1 << "\tsettled_state\t1\t\t1\t" << (dirs.empty() ? 1 : 0) << "\t\t0\t0\tnone\t-1\t0\t0\t\t0\t0\t"
        << format_directives(dirs) << '\t' << reserve_pos.str() << '\t' << nation.support_sector << '\t'
        << nation.support_grant.money << '\t' << nation.support_grant.industry << '\t'
        << nation.resources.money << '\t' << nation.resources.industry << '\t'
        << opening_doctrine_name(nation.opening_doctrine) << '\t' << "\tnone\t0\t0\t"
        << '\n';
}
} // namespace

// A scene is a sequence of real player commands. Only the camera and the
// checkpoint names are presentation data. Other nations play their normal AI.
static void replay_world_scene(runtime::GameState game,const content::CombatCatalog& catalog,
                               int seat,const fs::path& script,const fs::path& output) {
    const auto& defs=catalog.definitions;
    std::ifstream commands(script);
    require(bool(commands),"Cannot open scene commands");
    fs::create_directories(output);
    std::ofstream trace(output/"observations.tsv");
    trace.exceptions(std::ios::failbit|std::ios::badbit);
    trace<<"frame\tround\ttile\tidentity\tstrength\tequipment\tin_transit\tstock\tmoney\tindustry\tfood\tunit_sector\tplayer_sector\tdelegated\tpending_from\tpending_to\tsector\tlocal_money\tlocal_industry\tgranted_sector\tgranted_money\tgranted_industry\tisolated\tlink_cost\treplacements\n";
    std::ofstream joint_trace(output / "joint-decisions.tsv");
    joint_trace.exceptions(std::ios::failbit | std::ios::badbit);
    write_joint_header(joint_trace);
    std::set<std::tuple<int, int, int>> settled_turns;
    tools::JointExecutionRecord execution_record(output);
    const auto step_computer = [&] {
        const int actor = game.turn.current_country;
        const int round_before = game.battle.round;
        const int del_before = game.position.delegated_turn ? 1 : 0;
        const bool was_computer = computer_turn(game.position, actor);
        if (game.turn.prompt != TurnPrompt::none) {
            acknowledge_turn_prompt(game.position,defs,game.battle,game.turn,game.battle_random);
        } else if (was_computer) {
            if (!runtime::present_country_elimination(game)) {
                JointDecisionTrace decision;
                const auto actor_id = execution_record.submitted_actor(game.position, game.ai);
                const auto tick = runtime::advance_computer_play(game, defs, AiPolicy::enhanced, &decision);
                if (decision.country >= 0) {
                    write_joint_trace_rows(joint_trace, game.position, decision, "pre_turn");
                    execution_record.predicted(decision);
                }
                execution_record.settled(round_before, actor_id, tick, game.position);
            }
        } else throw std::runtime_error("Already at a player command");
        if (game.position.city_industry && was_computer &&
            (game.turn.current_country != actor || game.battle.round != round_before ||
             (game.position.delegated_turn ? 1 : 0) != del_before ||
             !computer_turn(game.position, game.turn.current_country))) {
            const auto skey = std::tuple{round_before, actor, del_before};
            if (settled_turns.insert(skey).second) {
                write_settled_joint_row(joint_trace, game.position, game.battle, actor, "post_turn");
            }
        }
    };
    const auto ready=[&] {
        if (game.battle.player_won) return;
        for (int tick=0;tick<200000 && !game.battle.player_won;++tick) {
            if (game.turn.prompt == TurnPrompt::none && game.turn.current_country == seat &&
                !computer_turn(game.position, seat)) return;
            step_computer();
        }
        if (game.battle.player_won) return;
        throw std::runtime_error("Scene did not return to its player");
    };
    if (!game.position.delegated_turn && !game.battle.player_won) ready();
    int line_number=0;
    for (std::string line;std::getline(commands,line);) {
        ++line_number;
        std::istringstream words(line);
        std::string op,extra;
        if (!(words>>op) || op.starts_with("#")) continue;
        try {
            if (op=="next" || op=="end") {
                apply(game,defs,{"end"});
                if (op=="next") ready();
            } else if (op == "continue-hegemony") {
                require(continue_after_hegemony_victory(game.position, game.battle),
                        "Cannot continue after hegemony victory");
                if (!game.position.countries.at(game.turn.current_country).turn_started) {
                    begin_battle_turn(game.position, defs, game.battle, game.turn,
                                      game.battle_random, &game.strategy_random);
                }
                ready();
            } else if (op=="step") {
                step_computer();
            } else if (op=="ready") {
                ready();
            } else if (op=="frame") {
                std::string name;
                int tile,depot;
                if (!(words>>name>>tile>>depot) || name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=std::string::npos)
                    throw std::runtime_error("Expected frame NAME TILE DEPOT [SCALE]");
                float cam_scale = 1.0f;
                if (words >> cam_scale) {
                    require(cam_scale > 0.25f && cam_scale <= 4.0f, "Camera scale out of range");
                } else {
                    words.clear();
                }
                const auto& cell=game.position.tiles.at(tile);
                auto camera=camera_at(game.position.grid,tile);
                camera.scale = cam_scale;
                const auto path=output/(name+".ew4save");
                require(!fs::exists(path),"Choose a fresh scene output directory");
                tools::write_checkpoint(path,game,defs,camera);
                const auto id=cell.unit ? cell.unit->identity : 0;
                const auto cargo=std::count_if(game.position.consignments.begin(),game.position.consignments.end(),
                    [&](const auto& c){return c.recipient==id && c.item==OrdnanceId::gribeauval_carriage;});
                const auto arsenal=game.position.depots.find(depot);
                const auto funds=game.position.countries.at(seat).resources;
                trace<<name<<'\t'<<game.battle.round<<'\t'<<tile<<'\t'<<id<<'\t'<<(cell.unit ? cell.unit->strength : 0)
                     <<'\t'<<(cell.unit ? static_cast<int>(cell.unit->equipment) : 0)<<'\t'<<cargo<<'\t'
                     <<(arsenal==game.position.depots.end() ? 0 : arsenal->second.stock.at(static_cast<int>(OrdnanceId::gribeauval_carriage)))
                     <<'\t'<<funds.money<<'\t'<<funds.industry<<'\t'<<funds.food
                     <<'\t'<<(cell.unit ? cell.unit->command_sector : -1)<<'\t'<<game.position.player_sector
                     <<'\t'<<game.position.delegated_turn<<'\t'<<(game.ai.submitted ? game.ai.submitted->source : -1)
                     <<'\t'<<(game.ai.submitted ? game.ai.submitted->target : -1);
                const int sector = cell.unit ? cell.unit->command_sector : site_sector(game.position,tile);
                const auto& nation = game.position.countries.at(seat);
                const auto local = sector_funds(game.position,seat,sector);
                trace<<'\t'<<sector<<'\t'<<local.money<<'\t'<<local.industry<<'\t'<<nation.support_sector
                     <<'\t'<<nation.support_grant.money<<'\t'<<nation.support_grant.industry
                     <<'\t'<<(cell.unit ? cell.unit->turns_isolated : 0)<<'\t'<<(cell.unit ? cell.unit->supply_cost : -1)
                     <<'\t'<<(cell.unit ? cell.unit->industrial_replacements : 0)<<'\n';
            } else if (op == "diplomacy") {
                int a = -1, b = -1;
                std::string st_name;
                require(bool(words >> a >> b >> st_name), "Expected diplomacy A B STATUS [EXPIRES_ROUND]");
                std::string maybe_exp;
                int exp_round = 0;
                if (words >> maybe_exp) {
                    std::size_t parsed = 0;
                    exp_round = std::stoi(maybe_exp, &parsed);
                    require(parsed == maybe_exp.size(), "Invalid diplomacy expiry round");
                } else {
                    words.clear();
                }
                DiplomaticStatus st = DiplomaticStatus::neutral;
                if (st_name == "war") st = DiplomaticStatus::war;
                else if (st_name == "allied") st = DiplomaticStatus::allied;
                else if (st_name == "military_access") st = DiplomaticStatus::military_access;
                else if (st_name == "neutral") st = DiplomaticStatus::neutral;
                else if (st_name == "truce") st = DiplomaticStatus::truce;
                else throw std::runtime_error("Unknown diplomatic status");
                require(apply_diplomatic_change(game.position, defs, &game.ai, a, b, st, game.battle.round,
                                                "scene_directive", exp_round),
                        "Diplomatic change rejected");
            } else if (op == "aid") {
                int donor = -1, rec = -1, money = 0, ind = 0;
                require(bool(words >> donor >> rec >> money >> ind), "Expected aid DONOR RECIPIENT MONEY INDUSTRY [DURATION]");
                std::string maybe_dur;
                int duration = 1;
                if (words >> maybe_dur) {
                    std::size_t parsed = 0;
                    duration = std::stoi(maybe_dur, &parsed);
                    require(parsed == maybe_dur.size(), "Invalid diplomatic aid duration");
                } else {
                    words.clear();
                }
                require(grant_diplomatic_aid(game.position, donor, rec, ResourceAmounts{money, ind, 0},
                                             game.battle.round, duration, "scene_aid"),
                        "Diplomatic aid rejected");
            } else if (op == "repair") {
                int source = -1;
                require(bool(words >> source), "Expected repair TILE");
                require(execute_repair_construction(game.position, seat, source), "Repair rejected");
                ready();
            } else {
                int source,argument;
                require(bool(words>>source>>argument),"Expected a player command and two integers");
                if (op=="card")
                    require(can_play_card(game.position,defs,seat,argument,source),"Card unavailable to this player");
                if (op=="attack" || op=="move") apply(game,defs,{op,source,argument});
                else if (op=="manufacture" || op=="dispatch" || op=="card" || op=="reform" || op=="trade")
                    apply(game,defs,{op,source,source,argument});
                else throw std::runtime_error("Unknown player command");
                ready();
            }
            require(!(words>>extra),"Unexpected trailing scene argument");
        } catch(const std::exception& error) {
            throw std::runtime_error(script.string()+":"+std::to_string(line_number)+" "+line+": "+error.what());
        }
    }
    {
        std::ofstream doc_out(output / "doctrines.tsv");
        doc_out.exceptions(std::ios::failbit | std::ios::badbit);
        doc_out << "country\tname\tgroup\tdoctrine\tstrategic_bias_sector\tresources_money\tresources_industry\n";
        for (const auto& [cid, nation] : game.position.countries) {
            doc_out << cid << '\t' << (nation.name.empty() ? nation.army_country_name : nation.name) << '\t'
                    << nation.relationship_group << '\t' << opening_doctrine_name(nation.opening_doctrine) << '\t'
                    << nation.strategic_bias_sector << '\t' << nation.resources.money << '\t'
                    << nation.resources.industry << '\n';
        }
        std::ofstream dip_out(output / "diplomacy-events.tsv");
        dip_out.exceptions(std::ios::failbit | std::ios::badbit);
        dip_out << "round\tactor_a\tactor_b\told_status\tnew_status\taid_money\taid_industry\treason\n";
        for (const auto& ev : game.position.diplomatic_events) {
            dip_out << ev.round << '\t' << ev.actor_a << '\t' << ev.actor_b << '\t'
                    << diplomatic_status_name(ev.old_status) << '\t' << diplomatic_status_name(ev.new_status) << '\t'
                    << ev.aid_transferred.money << '\t' << ev.aid_transferred.industry << '\t' << ev.reason << '\n';
        }
        std::ofstream hon_out(output / "honors.tsv");
        hon_out.exceptions(std::ios::failbit | std::ios::badbit);
        hon_out << "round\tcountry\tcountry_name\tcommander_id\taward_id\ttitle\tprovenance\tsource_note\tfact_summary\n";
        for (const auto& h : game.position.national_honors) {
            const std::string cname = game.position.countries.contains(h.country)
                ? (game.position.countries.at(h.country).name.empty()
                       ? game.position.countries.at(h.country).army_country_name
                       : game.position.countries.at(h.country).name)
                : "";
            hon_out << h.round_awarded << '\t' << h.country << '\t' << cname << '\t' << h.commander_id << '\t'
                    << h.award_id << '\t' << h.title << '\t'
                    << (h.provenance == HonorProvenance::historical ? "historical" : "game_original") << '\t'
                    << h.source_note << '\t' << h.fact_summary << '\n';
        }
        std::ofstream heg_out(output / "hegemony.tsv");
        heg_out.exceptions(std::ios::failbit | std::ios::badbit);
        heg_out << "round\tentry_mode\tcontrolled\ttotal\thold_current\thold_required\tachieved\tachieved_round\tcontinuing\treward_settled\tplayer_won\thonors_count\n";
        const char* entry_label =
            game.battle.entry_mode == ConquestEntryMode::hegemony_objectives ? "hegemony_objectives"
            : game.battle.entry_mode == ConquestEntryMode::global_conquest ? "global_conquest"
                                                                           : "classic";
        const auto prog = evaluate_hegemony_progress(game.position, game.battle);
        const int laurel_count = static_cast<int>(std::count_if(
            game.position.national_honors.begin(), game.position.national_honors.end(),
            [&](const NationalHonorAward& h) { return h.country == seat && h.award_id == "orig_hegemony_laurel"; }));
        heg_out << game.battle.round << '\t' << entry_label << '\t' << prog.controlled << '\t' << prog.total << '\t'
                << prog.hold_current << '\t' << prog.hold_required << '\t'
                << (game.battle.hegemony.achieved ? 1 : 0) << '\t' << game.battle.hegemony.achieved_round << '\t'
                << (game.battle.hegemony.continuing_after_victory ? 1 : 0) << '\t'
                << (game.battle.hegemony.reward_settled ? 1 : 0) << '\t'
                << (game.battle.player_won ? (*game.battle.player_won ? 1 : 0) : -1) << '\t'
                << laurel_count << '\n';
    }
}

int main(int argc, char **argv) {
    try {
        require(argc >= 4, "Usage: ew4-playthrough duel assets scenario country seed player-policy enemy-policy [classic|steady [domination]] | advise assets career [ignored tiles] | start assets career scenario country seed new-output.ew4save | forecast assets career new-directory max-round [lean [advisor-seed|passive]] | replay assets career player-actions.tsv new-output.ew4save [AI-policy [combat-rules]] | verify-prefix|verify-resumed assets career checkpoint [AI-policy [combat-rules]]");
        const std::string mode = argv[1];
        const fs::path assets = argv[2];
        std::istringstream input(text(assets / "combat-catalog.txt"));
        auto catalog = content::read_combat_catalog(input);
        if (mode=="focus-checkpoint") {
            require(argc==6,"focus-checkpoint ASSETS SAVED-GAME TILE NEW-DIRECTORY");
            const auto source=persistence::decode_game_save(tools::read_file(argv[3]),text(assets/"content-id.txt"),catalog.definitions);
            std::size_t parsed=0;
            const int tile=std::stoi(argv[4],&parsed);
            require(parsed==std::string_view(argv[4]).size(),"Invalid camera tile");
            const auto camera=camera_at(source.state.position.grid,tile,source.viewport ? source.viewport->scale : 1);
            const fs::path output=argv[5];
            require(fs::create_directory(output),"Choose a fresh checkpoint output directory");
            tools::write_checkpoint(output/"checkpoint.ew4save",source.state,catalog.definitions,camera,source.generation);
            return 0;
        }
        if (mode == "make-hegemony-checkpoint") {
            require(argc == 6, "make-hegemony-checkpoint ASSETS SEAT SEED OUTPUT.ew4save");
            const int seat = std::stoi(argv[3]);
            const auto seed = static_cast<std::uint32_t>(std::stoull(argv[4]));
            auto game = start_duel(assets, catalog, content::theater_conquest_file, seat, seed, BattleRuleset::steady, false);
            require(game.battle.entry_mode == ConquestEntryMode::hegemony_objectives &&
                    !game.battle.hegemony.required_tiles.empty(),
                    "Expected hegemony objectives on world1805-theater.btl");
            const auto& nation = game.position.countries.at(seat);
            const auto* inf_profile = find_army(catalog.definitions, nation.army_country_name, 0, 0);
            const auto* ship_profile = find_army(catalog.definitions, nation.army_country_name, 14, 0);
            require(inf_profile != nullptr, "Missing infantry definition for hegemony checkpoint garrison");
            const int focus_tile = game.battle.hegemony.required_tiles.back();
            for (const int obj_tile : game.battle.hegemony.required_tiles) {
                const auto existing_owner = game.position.tiles.at(obj_tile).country;
                if (existing_owner != seat) {
                    auto& cur_obj = game.position.tiles.at(obj_tile);
                    if (cur_obj.unit && (!cur_obj.unit->commander || !cur_obj.unit->commander->headquarters_owned)) {
                        cur_obj.unit.reset();
                    }
                    for (int tid = 0; tid < game.position.grid.tile_count(); ++tid) {
                        if (tid == obj_tile || game.position.grid.distance(tid, obj_tile) > 2) continue;
                        auto& near_tile = game.position.tiles.at(tid);
                        if (near_tile.unit && near_tile.country != seat) {
                            near_tile.unit->strength = std::min(near_tile.unit->strength, 10);
                        }
                    }
                    change_territory_owner(game.position, obj_tile, seat);
                }
                auto& obj_cell = game.position.tiles.at(obj_tile);
                if (!obj_cell.unit) {
                    const bool is_sea = obj_cell.terrain_id == 1 && obj_cell.construction && obj_cell.construction->type == 3;
                    const auto* profile = (is_sea && ship_profile) ? ship_profile : inf_profile;
                    CombatUnitSnapshot garrison{};
                    garrison.definition_index = profile->definition_index;
                    garrison.strength = 220;
                    garrison.maximum_strength = 220;
                    garrison.morale = 1;
                    garrison.command_sector = site_sector(game.position, obj_tile);
                    garrison.identity = game.position.next_unit_identity++;
                    obj_cell.unit = garrison;
                }
            }
            game.battle.hegemony.hold_rounds_current = std::max(0, game.battle.hegemony.hold_rounds_required - 1);
            game.battle.hegemony.last_checked_round = std::max(1, game.battle.round);
            persistence::validate_game_state(game, catalog.definitions);
            const fs::path out_path(argv[5]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            tools::write_checkpoint(out_path, game, catalog.definitions, camera_at(game.position.grid, focus_tile), 1);
            return 0;
        }
        if (mode=="world-scene") {
            require(argc==7 || argc==8 || (argc==9 && std::string_view(argv[8])=="domination"),
                    "world-scene ASSETS SEAT SEED COMMANDS OUTPUT [WORLD-SCENARIO [domination]]");
            const std::string scenario = argc>=8 ? argv[7] : content::world_conquest_file;
            const bool domination = argc==9 && std::string_view(argv[8])=="domination";
            require(content::world_scenario(scenario),"Expected a world scenario");
            const auto seat=std::stoi(argv[3]);
            auto game=start_duel(assets,catalog,scenario,seat,std::stoul(argv[4]),BattleRuleset::steady,domination);
            replay_world_scene(std::move(game),catalog,seat,argv[5],argv[6]);
            return 0;
        }
        if (mode=="resume-world-scene") {
            require(argc==6,"resume-world-scene ASSETS SAVED-GAME COMMANDS OUTPUT");
            auto game=persistence::decode_game_save(tools::read_file(argv[3]),text(assets/"content-id.txt"),catalog.definitions).state;
            int seat = -1;
            for (const auto& [cid, nation] : game.position.countries) {
                if (!nation.ai_controlled) { seat = cid; break; }
            }
            if (seat < 0) seat = game.turn.current_country;
            require(!game.battle.command_centers.empty() && !game.position.countries.at(seat).ai_controlled,
                    "Expected a world player checkpoint before a command");
            replay_world_scene(std::move(game),catalog,seat,argv[4],argv[5]);
            return 0;
        }
        if (mode == "profile-world") {
            require(argc==6,"profile-world ASSETS SAVE COUNTRY SAMPLES");
            auto saved=persistence::decode_game_save(tools::read_file(argv[3]),text(assets/"content-id.txt"),catalog.definitions);
            profile_world(saved.state,catalog.definitions,std::stoi(argv[4]),std::stoi(argv[5]));
            return 0;
        }
        if (mode == "joint-trace" || mode == "joint-values") {
            require(argc >= 6 && argc <= 10,
                    "joint-trace|joint-values ASSETS SAVED-GAME COUNTRY OUTPUT-TSV [MAX-CANDIDATES [NODE-BUDGET]] [--trial SPEC]");
            const auto saved = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                             catalog.definitions);
            const int target_country = std::stoi(argv[4]);
            JointSearchConfig cfg{};
            std::string trial_spec;
            int pos_arg = 0;
            for (int i = 6; i < argc; ++i) {
                if (std::string_view(argv[i]) == "--trial") {
                    require(i + 1 < argc, "Missing --trial value");
                    trial_spec = argv[++i];
                } else if (pos_arg == 0) {
                    cfg.max_candidates = std::stoi(argv[i]);
                    ++pos_arg;
                } else if (pos_arg == 1) {
                    cfg.max_node_budget = std::stoi(argv[i]);
                    ++pos_arg;
                } else {
                    throw std::invalid_argument("Unexpected joint-trace argument");
                }
            }
            CombatDefinitions defs = catalog.definitions;
            if (!trial_spec.empty()) (void)tools::apply_balance_trial(defs, trial_spec);
            const CandidateDecision scope(target_country,
                candidate_theater_policy(saved.state.position, saved.state.battle, AiPolicy::enhanced));
            const auto eval = evaluate_theater_joint_tree(saved.state.position, defs, saved.state.battle,
                                                          target_country, cfg);
            const fs::path out_path(argv[5]);
            if (mode == "joint-values") require(!fs::exists(out_path), "Choose a new joint-values output file");
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open joint-trace output");
            if (mode == "joint-values") {
                ew4::search::write_conditional_header(out);
                ew4::search::write_conditional_rows(out, eval, eval.round, eval.country, eval.info_set_hash);
                require(bool(out.flush()), "Cannot write joint values");
            } else {
                write_joint_header(out);
                write_joint_trace_rows(out, saved.state.position, eval, "snapshot_eval");
            }
            return 0;
        }
        if (mode == "joint-rollout-eval") {
            require(argc == 7, "joint-rollout-eval ASSETS SAVED-GAME COUNTRY HORIZON-ROUNDS OUTPUT-TSV");
            auto fork_state = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                            catalog.definitions)
                                  .state;
            const int target_country = std::stoi(argv[4]);
            const int horizon = std::stoi(argv[5]);
            require(fork_state.position.countries.contains(target_country) && horizon >= 1 && horizon <= 25,
                    "Invalid country or rollout horizon");
            PlatformRandom adv_rng(1805u);
            FrontOrder adv_order;
            std::set<int> adv_ignored;
            for (int pre_steps = 0;
                 !fork_state.battle.player_won &&
                 (fork_state.turn.current_country != target_country || fork_state.turn.prompt != TurnPrompt::none);
                 ++pre_steps) {
                require(pre_steps < 200000, "Could not advance save to target country's turn");
                if (fork_state.turn.prompt != TurnPrompt::none) {
                    acknowledge_turn_prompt(fork_state.position, catalog.definitions, fork_state.battle, fork_state.turn,
                                            fork_state.battle_random);
                } else if (runtime::present_country_elimination(fork_state)) {
                    continue;
                } else if (computer_turn(fork_state.position, fork_state.turn.current_country)) {
                    (void)runtime::advance_computer_play(fork_state, catalog.definitions, AiPolicy::enhanced);
                } else {
                    const auto act = advise(fork_state, catalog.definitions, adv_ignored, &adv_rng, AiPolicy::enhanced, &adv_order);
                    apply(fork_state, catalog.definitions, act);
                    if (act.kind == "end") adv_ignored.clear();
                }
            }
            const int start_round = fork_state.battle.round;
            const auto cal_eval = evaluate_theater_joint_tree(fork_state.position, catalog.definitions, fork_state.battle,
                                                              target_country);
            auto legacy_defs = catalog.definitions;
            legacy_defs.ai_ablation.legacy_joint_eval = true;
            const auto leg_eval = evaluate_theater_joint_tree(fork_state.position, legacy_defs, fork_state.battle,
                                                              target_country);
            auto lanch_defs = catalog.definitions;
            lanch_defs.ai_ablation.use_lanchester_uncalibrated = true;
            lanch_defs.ai_ablation.disable_scsa_subfronts = true;
            const auto lanch_eval = evaluate_theater_joint_tree(fork_state.position, lanch_defs, fork_state.battle,
                                                                target_country);
            std::set<int> initial_foes;
            for (const auto& [cid, nat_entry] : fork_state.position.countries) {
                (void)nat_entry;
                if (cid != target_country && countries_hostile(fork_state.position, target_country, cid)) {
                    initial_foes.insert(cid);
                }
            }
            const auto count_metrics = [&](const CombatSnapshot& pos) {
                int cities = 0, key_cities = 0, own_str = 0, foe_str = 0, isolated = 0;
                for (const auto& [cid, nat] : pos.countries) {
                    const bool is_self = (cid == target_country);
                    const bool is_foe = initial_foes.contains(cid);
                    if (!is_self && !is_foe) continue;
                    for (int tid : territory_and_posts(pos, cid)) {
                        const auto& cell = pos.tiles[tid];
                        if (is_self && cell.country == cid && cell.construction && cell.construction->type != 4) {
                            ++cities;
                            if (cell.construction->capital_id >= 0 || cell.objective == 1) ++key_cities;
                        }
                        if (cell.unit && cell.force_country() == cid) {
                            if (is_self) {
                                own_str += cell.unit->strength;
                                if (cell.unit->turns_isolated > 0) ++isolated;
                            } else {
                                foe_str += cell.unit->strength;
                            }
                        }
                    }
                }
                return std::tuple{cities, key_cities, own_str, foe_str, isolated};
            };
            const auto [c0, k0, os0, fs0, iso0] = count_metrics(fork_state.position);
            (void)iso0;
            const fs::path out_path(argv[6]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open joint-rollout-eval output");
            out << "country\tstart_round\thorizon\tcand_id\tlabel\tply1_score\tlegacy_score\tcalibrated_score"
                << "\tlanchester_score\tscsa_bayesian_score\tchosen_legacy\tchosen_lanchester\tchosen_calibrated"
                << "\treal_cities_delta\treal_key_delta\treal_own_str_delta"
                << "\treal_foe_str_lost\treal_isolated\trealized_utility\n";
            for (const auto& cand : cal_eval.candidates) {
                if (!cand.feasible) continue;
                int leg_score = cand.base_score - cand.switch_penalty;
                for (const auto& lc : leg_eval.candidates) {
                    if (lc.label == cand.label && lc.feasible) {
                        leg_score = lc.total_score;
                        break;
                    }
                }
                int lanch_score = leg_score;
                bool lanch_chosen = false;
                for (const auto& lc : lanch_eval.candidates) {
                    if (lc.label == cand.label && lc.feasible) {
                        lanch_score = lc.total_score;
                        lanch_chosen = (lanch_eval.chosen_candidate_id == lc.id);
                        break;
                    }
                }
                const int ply1_score = cand.base_score - cand.switch_penalty;
                auto sim = fork_state;
                commit_theater_joint_candidate(sim.position, catalog.definitions, sim.battle, target_country, cal_eval,
                                               &cand);
                PlatformRandom sim_adv(1805u);
                FrontOrder sim_order;
                std::set<int> sim_ignored;
                for (int steps = 0; !sim.battle.player_won && sim.battle.round < start_round + horizon; ++steps) {
                    require(steps < 500000, "Rollout exceeded step budget");
                    if (sim.turn.prompt != TurnPrompt::none) {
                        acknowledge_turn_prompt(sim.position, catalog.definitions, sim.battle, sim.turn, sim.battle_random);
                    } else if (runtime::present_country_elimination(sim)) {
                        continue;
                    } else if (computer_turn(sim.position, sim.turn.current_country)) {
                        (void)runtime::advance_computer_play(sim, catalog.definitions, AiPolicy::enhanced);
                    } else {
                        const auto act = advise(sim, catalog.definitions, sim_ignored, &sim_adv, AiPolicy::enhanced, &sim_order);
                        apply(sim, catalog.definitions, act);
                        if (act.kind == "end") sim_ignored.clear();
                    }
                }
                const auto [c1, k1, os1, fs1, iso1] = count_metrics(sim.position);
                const int cd = c1 - c0;
                const int kd = k1 - k0;
                const int osd = os1 - os0;
                const int fsl = fs0 - fs1;
                const int utility = 120 * cd + 180 * kd + (osd + fsl) / 6 - 25 * iso1;
                out << target_country << '\t' << start_round << '\t' << horizon << '\t' << cand.id << '\t'
                    << cand.label << '\t' << ply1_score << '\t' << leg_score << '\t' << cand.total_score << '\t'
                    << lanch_score << '\t' << cand.total_score << '\t'
                    << (leg_eval.chosen_candidate_id == cand.id ? 1 : 0) << '\t'
                    << (lanch_chosen ? 1 : 0) << '\t'
                    << (cal_eval.chosen_candidate_id == cand.id ? 1 : 0) << '\t'
                    << cd << '\t' << kd << '\t' << osd << '\t' << fsl << '\t' << iso1 << '\t' << utility << '\n';
            }
            return 0;
        }
        if (mode == "counterfactual-agency") {
            require(argc == 7, "counterfactual-agency ASSETS SAVED-GAME COUNTRY HORIZON OUTPUT-TSV");
            auto fork_state = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                            catalog.definitions)
                                  .state;
            const int target_country = std::stoi(argv[4]);
            const int horizon = std::stoi(argv[5]);
            require(fork_state.position.countries.contains(target_country) && horizon >= 1 && horizon <= 25,
                    "Invalid country or counterfactual agency horizon");
            PlatformRandom adv_rng(1805u);
            FrontOrder adv_order;
            std::set<int> adv_ignored;
            for (int pre_steps = 0;
                 !fork_state.battle.player_won &&
                 (fork_state.turn.current_country != target_country || fork_state.turn.prompt != TurnPrompt::none);
                 ++pre_steps) {
                require(pre_steps < 200000, "Could not advance save to target country's turn");
                if (fork_state.turn.prompt != TurnPrompt::none) {
                    acknowledge_turn_prompt(fork_state.position, catalog.definitions, fork_state.battle, fork_state.turn,
                                            fork_state.battle_random);
                } else if (runtime::present_country_elimination(fork_state)) {
                    continue;
                } else if (computer_turn(fork_state.position, fork_state.turn.current_country)) {
                    (void)runtime::advance_computer_play(fork_state, catalog.definitions, AiPolicy::enhanced);
                } else {
                    const auto act = advise(fork_state, catalog.definitions, adv_ignored, &adv_rng, AiPolicy::enhanced, &adv_order);
                    apply(fork_state, catalog.definitions, act);
                    if (act.kind == "end") adv_ignored.clear();
                }
            }
            const int start_round = fork_state.battle.round;
            const std::string decision_id = "c" + std::to_string(target_country) + "_r" + std::to_string(start_round);

            std::set<int> initial_allies;
            std::set<int> initial_foes;
            for (const auto& [cid, nat_entry] : fork_state.position.countries) {
                (void)nat_entry;
                if (cid == target_country) continue;
                if (countries_allied(fork_state.position, target_country, cid)) initial_allies.insert(cid);
                else if (countries_hostile(fork_state.position, target_country, cid)) initial_foes.insert(cid);
            }

            struct AgencySnapshot {
                int cities = 0;
                int strength = 0;
                double econ = 0.0;
                int ally_cities = 0;
                int foe_strength = 0;
                int aid_given = 0;
                int city_levels = 0;
                int reform_levels = 0;
                std::set<int> owned_cities;
                std::set<int> front_tiles;
            };
            auto measure_agency = [&](const CombatSnapshot& pos) -> AgencySnapshot {
                AgencySnapshot a{};
                for (const auto& [cid, nat] : pos.countries) {
                    const bool is_self = (cid == target_country);
                    const bool is_ally = initial_allies.contains(cid);
                    const bool is_foe = initial_foes.contains(cid);
                    if (is_self) {
                        a.econ = static_cast<double>(nat.resources.money) +
                                 static_cast<double>(nat.resources.industry) +
                                 0.5 * static_cast<double>(nat.resources.food);
                        for (auto r : nat.reforms) a.reform_levels += static_cast<int>(r);
                        for (const auto& [sec, dir] : nat.theater_directives) {
                            (void)sec;
                            if (dir.target >= 0) a.front_tiles.insert(dir.target);
                        }
                        if (nat.front.target >= 0) a.front_tiles.insert(nat.front.target);
                    }
                    if (!is_self && !is_ally && !is_foe) continue;
                    for (int tid : territory_and_posts(pos, cid)) {
                        const auto& cell = pos.tiles[static_cast<std::size_t>(tid)];
                        if (cell.country == cid && cell.construction && cell.construction->type != 4) {
                            if (is_self) {
                                ++a.cities;
                                a.city_levels += cell.construction->level;
                                a.owned_cities.insert(tid);
                            } else if (is_ally) {
                                ++a.ally_cities;
                            }
                        }
                        if (cell.unit && cell.force_country() == cid) {
                            if (is_self) {
                                a.strength += cell.unit->strength;
                                a.front_tiles.insert(tid);
                            } else if (is_foe) {
                                a.foe_strength += cell.unit->strength;
                            }
                        }
                    }
                }
                for (const auto& e : pos.diplomatic_events) {
                    if (e.actor_a == target_country) {
                        a.aid_given += e.aid_transferred.money + e.aid_transferred.industry;
                    }
                }
                return a;
            };

            const AgencySnapshot base = measure_agency(fork_state.position);

            struct AgencyBranch {
                const char* option;
                OpeningDoctrine doctrine;
                DoctrineWeightProfile weights;
            };
            const std::array<AgencyBranch, 4> branches{{
                {"offensive_push", OpeningDoctrine::continental_push,
                 DoctrineWeightProfile{165, 65, 145, 95, 75, 80, 65, 140}},
                {"defensive_withdrawal", OpeningDoctrine::defensive_depth,
                 DoctrineWeightProfile{60, 175, 85, 75, 100, 125, 165, 80}},
                {"economic_development", OpeningDoctrine::balanced,
                 DoctrineWeightProfile{80, 120, 85, 85, 105, 195, 130, 85}},
                {"coalition_aid_or_diplomacy", OpeningDoctrine::coalition_support,
                 DoctrineWeightProfile{85, 115, 90, 100, 195, 115, 115, 95}},
            }};

            auto join_int_set = [](const std::set<int>& s) -> std::string {
                if (s.empty()) return "none";
                std::string out;
                bool first = true;
                for (int v : s) {
                    if (!first) out.push_back(',');
                    first = false;
                    out += std::to_string(v);
                }
                return out;
            };

            const fs::path out_path(argv[6]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open counterfactual-agency output");
            out << "decision_id\tcountry\tstart_round\thorizon\toption\tcities_delta\tfront_shift"
                << "\tstrength_delta\tecon_delta\towned_cities\tfront_tiles\tfinal_cities\tfinal_strength"
                << "\tecon_score\taxis_territory\taxis_force\taxis_economy\taxis_coalition\n";

            for (const auto& br : branches) {
                auto sim = fork_state;
                auto branch_defs = catalog.definitions;
                auto& ov = branch_defs.ai_ablation.seat_style_overrides[target_country];
                ov.forced_doctrine = br.doctrine;
                ov.weights = br.weights;
                ov.lock_profile = true;
                sim.position.countries.at(target_country).opening_doctrine = br.doctrine;

                // Apply an immediate legal strategic opening move matching each human branch before rollout.
                if (std::string_view(br.option) == "economic_development") {
                    // Legal immediate domestic reform or city upgrade in commanded sector if affordable.
                    const auto& nat = sim.position.countries.at(target_country);
                    bool invested = false;
                    for (int tid : nat.territory_order) {
                        const auto& cell = sim.position.tiles[static_cast<std::size_t>(tid)];
                        if (!cell.construction || cell.construction->type != 0 || cell.fire > 0) continue;
                        if (sim.position.player_sector >= 0 && !commands_site(sim.position, target_country, tid)) continue;
                        for (auto tr : {ReformTrack::admin_mob, ReformTrack::ordnance_fort, ReformTrack::army_org}) {
                            if (can_develop(sim.position, target_country, tid, tr)) {
                                if (develop_country(sim.position, target_country, tid, tr)) {
                                    invested = true;
                                    break;
                                }
                            }
                        }
                        if (invested) break;
                        if (branch_defs.cards.contains(44) &&
                            can_play_card(sim.position, branch_defs, target_country, 44, tid)) {
                            (void)execute_card_purchase(sim.position, branch_defs, target_country, 44, tid);
                            break;
                        }
                    }
                } else if (std::string_view(br.option) == "coalition_aid_or_diplomacy") {
                    // Legal immediate coalition subsidy to the most pressured allied partner (or access alignment).
                    int best_ally = -1;
                    int lowest_money = std::numeric_limits<int>::max();
                    for (const auto& [oid, onat] : sim.position.countries) {
                        if (oid == target_country || onat.territory_order.empty()) continue;
                        if (!countries_allied(sim.position, target_country, oid)) continue;
                        if (onat.resources.money < lowest_money) {
                            lowest_money = onat.resources.money;
                            best_ally = oid;
                        }
                    }
                    if (best_ally >= 0) {
                        (void)grant_diplomatic_aid(sim.position, target_country, best_ally,
                                                   ResourceAmounts{34, 12, 0}, start_round, 3,
                                                   "counterfactual_coalition_subsidy");
                    } else {
                        for (const auto& [oid, onat] : sim.position.countries) {
                            if (oid == target_country || onat.territory_order.empty()) continue;
                            if (diplomatic_status(sim.position, target_country, oid) == DiplomaticStatus::neutral) {
                                (void)apply_diplomatic_change(sim.position, branch_defs, &sim.ai,
                                                              target_country, oid, DiplomaticStatus::military_access,
                                                              start_round, "counterfactual_coalition_access", 0);
                                break;
                            }
                        }
                    }
                } else if (std::string_view(br.option) == "defensive_withdrawal") {
                    // Force immediate defensive review on commanded theater directives.
                    for (auto& [sec, dir] : sim.position.countries.at(target_country).theater_directives) {
                        (void)sec;
                        if (dir.mission == FrontMission::advance) dir.mission = FrontMission::defend;
                    }
                    if (sim.position.countries.at(target_country).front.mission == FrontMission::advance) {
                        sim.position.countries.at(target_country).front.mission = FrontMission::defend;
                    }
                }

                // Re-anchor theater joint directives under this branch's doctrine weights.
                if (sim.position.city_industry && !sim.battle.command_centers.empty()) {
                    (void)apply_theater_joint_plan(sim.position, branch_defs, sim.battle, target_country);
                    sim.position.countries.at(target_country).front.reviewed_round = start_round;
                }

                PlatformRandom sim_adv(1805u);
                FrontOrder sim_order;
                std::set<int> sim_ignored;
                for (int steps = 0; !sim.battle.player_won && sim.battle.round < start_round + horizon; ++steps) {
                    require(steps < 500000, "Counterfactual agency rollout exceeded step budget");
                    if (sim.turn.prompt != TurnPrompt::none) {
                        acknowledge_turn_prompt(sim.position, branch_defs, sim.battle, sim.turn, sim.battle_random);
                    } else if (runtime::present_country_elimination(sim)) {
                        continue;
                    } else if (computer_turn(sim.position, sim.turn.current_country)) {
                        (void)runtime::advance_computer_play(sim, branch_defs, AiPolicy::enhanced);
                    } else {
                        const auto act = advise(sim, branch_defs, sim_ignored, &sim_adv, AiPolicy::enhanced, &sim_order);
                        apply(sim, branch_defs, act);
                        if (act.kind == "end") sim_ignored.clear();
                    }
                }

                const AgencySnapshot fin = measure_agency(sim.position);
                const int cities_delta = fin.cities - base.cities;
                const int strength_delta = fin.strength - base.strength;
                const double fin_econ = fin.econ + 120.0 * static_cast<double>(fin.city_levels - base.city_levels) +
                                        180.0 * static_cast<double>(fin.reform_levels - base.reform_levels);
                const double econ_delta = fin_econ - base.econ;
                // Symmetric set difference count for front_shift
                int front_sym_diff = 0;
                for (int t : base.front_tiles) if (!fin.front_tiles.contains(t)) ++front_sym_diff;
                for (int t : fin.front_tiles) if (!base.front_tiles.contains(t)) ++front_sym_diff;
                int newly_captured = 0;
                for (int c : fin.owned_cities) if (!base.owned_cities.contains(c)) ++newly_captured;
                const int ally_cities_delta = fin.ally_cities - base.ally_cities;
                const int aid_delta = fin.aid_given - base.aid_given;
                const int foe_str_lost = base.foe_strength - fin.foe_strength;

                const double axis_territory = 100.0 * static_cast<double>(cities_delta) + 25.0 * static_cast<double>(newly_captured);
                const double axis_force = static_cast<double>(strength_delta);
                const double axis_economy = econ_delta;
                const double axis_coalition = 100.0 * static_cast<double>(ally_cities_delta) +
                                              static_cast<double>(aid_delta) + 0.1 * static_cast<double>(foe_str_lost);

                out << decision_id << '\t' << target_country << '\t' << start_round << '\t' << horizon << '\t'
                    << br.option << '\t' << cities_delta << '\t' << front_sym_diff << '\t'
                    << strength_delta << '\t' << econ_delta << '\t'
                    << join_int_set(fin.owned_cities) << '\t' << join_int_set(fin.front_tiles) << '\t'
                    << fin.cities << '\t' << fin.strength << '\t' << fin_econ << '\t'
                    << axis_territory << '\t' << axis_force << '\t' << axis_economy << '\t' << axis_coalition << '\n';
            }
            return 0;
        }
        if (mode == "harvest-combat-outcomes") {
            require(argc >= 9 && argc <= 11,
                    "harvest-combat-outcomes ASSETS SCENARIO SEAT SEED ROUNDS HORIZON OUTPUT-TSV "
                    "[--explore-rate=0.15] [--from-recording=DIR]");
            const std::string scenario = argv[3];
            const int seat = read_decimal<int>(argv[4], "Invalid harvest seat");
            const auto seed = read_decimal<std::uint32_t>(argv[5], "Invalid harvest seed");
            const int max_rounds = read_decimal<int>(argv[6], "Invalid harvest rounds");
            const int horizon = read_decimal<int>(argv[7], "Invalid harvest horizon");
            const fs::path out_path(argv[8]);
            double explore_rate = 0.15;
            if (argc >= 10) {
                constexpr std::string_view flag = "--explore-rate=";
                std::string_view arg(argv[9]);
                require(arg.starts_with(flag), "Expected --explore-rate=<float>");
                explore_rate = read_decimal<double>(arg.substr(flag.size()), "Invalid explore rate");
            }
            std::optional<fs::path> recording;
            if (argc == 11) {
                constexpr std::string_view flag = "--from-recording=";
                std::string_view arg(argv[10]);
                require(arg.starts_with(flag) && arg.size() > flag.size() && explore_rate == 0.0,
                        "Recorded harvest requires --explore-rate=0 and an existing directory");
                recording.emplace(arg.substr(flag.size()));
            }
            require(max_rounds >= 1 && max_rounds <= 120 && horizon >= 1 && horizon <= 12 &&
                        explore_rate >= 0.0 && explore_rate <= 1.0,
                    "Invalid harvest-combat-outcomes parameters");

            auto region_group_for_sector = [](const CombatSnapshot& pos, const BattleRulesContext& btl, int sector) -> const char* {
                if (btl.command_centers.size() == 19) {
                    switch (sector) {
                    case 6: case 7: case 12: return "europe_west";
                    case 0: case 8: return "europe_east";
                    case 5: case 13: case 14: case 18: return "levant_mena";
                    case 1: case 4: case 10: case 11: case 15: case 16: case 17: return "asia_india";
                    case 2: case 3: case 9: return "americas";
                    default: break;
                    }
                }
                if (sector >= 0 && static_cast<std::size_t>(sector) < btl.command_centers.size()) {
                    const int center = btl.command_centers[static_cast<std::size_t>(sector)];
                    const double nx = static_cast<double>(center % pos.grid.width) / std::max(1, pos.grid.width);
                    const double ny = static_cast<double>(center / pos.grid.width) / std::max(1, pos.grid.height);
                    if (nx < 0.34) return "americas";
                    if (nx < 0.52) return "europe_west";
                    if (nx < 0.64) return ny < 0.35 ? "europe_east" : "levant_mena";
                    return "asia_india";
                }
                return "europe_west";
            };

            struct PendingEpisode {
                int round = 0;
                int resolve_round = 0;
                int country = -1;
                std::string region_group{};
                int is_counterfactual = 0;
                std::string action_type{};
                int initial_sector_cities = 0;
                SubFrontFeatureSample sample{};
            };

            auto count_sector_cities = [](const CombatSnapshot& pos, int cid, int sector) {
                int cnt = 0;
                const auto it = pos.countries.find(cid);
                if (it == pos.countries.end()) return 0;
                for (int t : it->second.territory_order) {
                    const auto& cell = pos.tiles[static_cast<std::size_t>(t)];
                    if (cell.country == cid && cell.construction && cell.construction->type != 4 &&
                        site_sector(pos, t) == sector) {
                        ++cnt;
                    }
                }
                return cnt;
            };

            auto harvest_splitmix = [](std::uint64_t x) -> std::uint64_t {
                x += 0x9e3779b97f4a7c15ULL;
                x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
                x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
                return x ^ (x >> 31);
            };

            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            auto pending_path = out_path;
            require(!fs::exists(out_path), "Harvest already exists");
            pending_path += ".partial";
            require(!fs::exists(pending_path), "Previous partial harvest still present");
            std::ofstream out(pending_path);
            require(bool(out), "Cannot open harvest-combat-outcomes output");
            out << "scenario\tseed\tround\thorizon\tcountry\tregion_group\tsector\tsubfront_idx\tis_counterfactual"
                << "\taction_type\town_str_t0\tenemy_str_t0\ttarget_tile\tkey_city_tile";
            for (int f = 0; f < static_cast<int>(kCombatFeatureCount); ++f) {
                out << "\tf" << (f < 10 ? "0" : "") << f;
            }
            out << "\tfriendly_attrition_frac\tenemy_attrition_frac\tsiege_capture_binary\tfront_hold_binary"
                << "\twithdrawal_survival_frac\tnet_city_delta\tlanch_p_cap\tlanch_p_hold\tlanch_own_loss\tlanch_foe_loss"
                << "\tprimary_subfront\tobserved_until\tterminal\n";

            int total_rows_written = 0;
            auto resolve_and_write = [&](const CombatSnapshot& end_pos, const std::vector<PendingEpisode>& batch,
                                         int observed_until, bool terminal) {
                if (batch.empty()) return;
                std::unordered_map<std::uint64_t, int> live_hp;
                live_hp.reserve(1024);
                for (int tid = 0; tid < end_pos.grid.tile_count(); ++tid) {
                    const auto& cell = end_pos.tiles[static_cast<std::size_t>(tid)];
                    if (cell.unit && cell.unit->identity != 0) {
                        live_hp[cell.unit->identity] = cell.unit->strength;
                    }
                }
                out << std::fixed << std::setprecision(6);
                for (const auto& ep : batch) {
                    require(observed_until >= ep.round && observed_until <= ep.resolve_round &&
                                (terminal || observed_until == ep.resolve_round),
                            "Incomplete or late harvest episode");
                    const auto& sm = ep.sample;
                    std::int64_t init_own = 0;
                    std::int64_t end_own = 0;
                    for (const auto& [uid, hp0] : sm.own_units) {
                        init_own += hp0;
                        if (const auto it = live_hp.find(uid); it != live_hp.end()) {
                            end_own += std::min(hp0, it->second);
                        }
                    }
                    const double own_attr =
                        init_own > 0 ? std::clamp(static_cast<double>(init_own - end_own) / static_cast<double>(init_own), 0.0, 1.0)
                                     : -1.0;

                    std::int64_t init_foe = 0;
                    std::int64_t end_foe = 0;
                    for (const auto& [uid, hp0] : sm.enemy_units) {
                        init_foe += hp0;
                        if (const auto it = live_hp.find(uid); it != live_hp.end()) {
                            end_foe += std::min(hp0, it->second);
                        }
                    }
                    const double foe_attr =
                        init_foe > 0 ? std::clamp(static_cast<double>(init_foe - end_foe) / static_cast<double>(init_foe), 0.0, 1.0)
                                     : -1.0;

                    int siege_cap = -1;
                    if (sm.target_tile >= 0 && sm.target_tile < end_pos.grid.tile_count() &&
                        sm.target_was_hostile_city && sm.initial_target_owner >= 0) {
                        const auto& tc = end_pos.tiles[static_cast<std::size_t>(sm.target_tile)];
                        // Require genuine capture (ownership transfer away from the initial hostile holder)
                        // rather than a diplomatic alliance flip leaving the original holder unchanged.
                        const bool captured_from_hostile =
                            tc.country.has_value() && *tc.country != sm.initial_target_owner &&
                            (*tc.country == ep.country || countries_allied(end_pos, ep.country, *tc.country));
                        siege_cap = captured_from_hostile ? 1 : 0;
                    }

                    int front_hold = -1;
                    if (sm.key_city_tile >= 0 && sm.key_city_tile < end_pos.grid.tile_count() &&
                        sm.enemy_strength > 0) {
                        const auto& kc = end_pos.tiles[static_cast<std::size_t>(sm.key_city_tile)];
                        const bool still_held =
                            kc.country.has_value() &&
                            (*kc.country == ep.country || countries_allied(end_pos, ep.country, *kc.country));
                        front_hold = still_held ? 1 : 0;
                    }

                    double wdr_surv = -1.0;
                    if (init_own > 0 &&
                        (ep.action_type == "withdraw" || ep.action_type == "regroup" ||
                         ep.action_type == "restore_supply" ||
                         (ep.action_type == "defend" && sm.own_strength < sm.enemy_strength))) {
                        wdr_surv = std::clamp(static_cast<double>(end_own) / static_cast<double>(init_own), 0.0, 1.0);
                    }

                    const int end_cities = count_sector_cities(end_pos, ep.country, sm.sector);
                    const int net_city_delta = end_cities - ep.initial_sector_cities;

                    out << scenario << '\t' << seed << '\t' << ep.round << '\t' << horizon << '\t' << ep.country << '\t'
                        << ep.region_group << '\t' << sm.sector << '\t' << sm.subfront_index << '\t'
                        << ep.is_counterfactual << '\t' << ep.action_type << '\t' << sm.own_strength << '\t'
                        << sm.enemy_strength << '\t' << sm.target_tile << '\t' << sm.key_city_tile;
                    for (std::size_t f = 0; f < kCombatFeatureCount; ++f) {
                        out << '\t' << sm.features.x[f];
                    }
                    out << '\t' << own_attr << '\t' << foe_attr << '\t' << siege_cap << '\t' << front_hold << '\t'
                        << wdr_surv << '\t' << net_city_delta << '\t' << sm.lanch_p_cap << '\t' << sm.lanch_p_hold << '\t'
                        << sm.lanch_own_loss << '\t' << sm.lanch_foe_loss << '\t' << sm.primary_subfront << '\t'
                        << observed_until << '\t' << static_cast<int>(terminal) << '\n';
                    ++total_rows_written;
                }
            };

            std::vector<PendingEpisode> pending;
            std::set<std::pair<int, int>> sampled_turns;
            const int end_round = max_rounds + horizon;
            const auto observe_natural = [&](const runtime::GameState& game) {
                if (game.battle.player_won) {
                    resolve_and_write(game.position, pending, game.battle.round, true);
                    pending.clear();
                    return;
                }
                // Resolve all natural pending episodes whose horizon has arrived.
                if (!pending.empty()) {
                    std::vector<PendingEpisode> due;
                    std::vector<PendingEpisode> keep;
                    keep.reserve(pending.size());
                    for (auto& ep : pending) {
                        if (game.battle.round >= ep.resolve_round) due.push_back(std::move(ep));
                        else keep.push_back(std::move(ep));
                    }
                    pending = std::move(keep);
                    if (!due.empty()) resolve_and_write(game.position, due, game.battle.round, false);
                }

                const int cur = game.turn.current_country;
                if (game.battle.round <= max_rounds && computer_turn(game.position, cur) &&
                    game.position.countries.at(cur).ai_controlled &&
                    sampled_turns.insert({game.battle.round, cur}).second) {
                    const auto samples = extract_theater_combat_samples(
                        game.position, catalog.definitions, game.battle, cur);
                    for (const auto& sm : samples) {
                        PendingEpisode ep{};
                        ep.round = game.battle.round;
                        ep.resolve_round = game.battle.round + horizon;
                        ep.country = cur;
                        ep.region_group = region_group_for_sector(game.position, game.battle, sm.sector);
                        ep.is_counterfactual = 0;
                        ep.action_type = (sm.mission == FrontMission::regroup) ? "withdraw" : mission_name(sm.mission);
                        ep.initial_sector_cities = count_sector_cities(game.position, cur, sm.sector);
                        ep.sample = sm;
                        pending.push_back(std::move(ep));
                    }
                }
            };
            if (recording) {
                const HarvestPrefix window{scenario, seat, seed, end_round, observe_natural};
                replay_observation(assets, catalog, *recording, 0, {}, &window);
                require(pending.empty(), "Unresolved observations after recorded prefix");
            } else {
                auto game = start_duel(assets, catalog, scenario, seat, seed, BattleRuleset::steady, false);
                PlatformRandom adv_rng(seed);
                FrontOrder adv_order;
                std::set<int> adv_ignored;
                int last_cf_check_round = 0;
                for (int step = 0; !game.battle.player_won && game.battle.round <= end_round && step < 4000000; ++step) {
                    if (game.turn.prompt != TurnPrompt::none) {
                        acknowledge_turn_prompt(game.position, catalog.definitions, game.battle, game.turn,
                                                game.battle_random);
                        continue;
                    }
                    if (runtime::present_country_elimination(game)) continue;

                    // Shared counterfactual mission fork (at start of selected rounds) to de-confound advance/defend/withdraw!
                    if (explore_rate > 0.0 && game.battle.round >= 2 && game.battle.round <= max_rounds &&
                        game.battle.round != last_cf_check_round) {
                        last_cf_check_round = game.battle.round;
                        const std::uint64_t h = harvest_splitmix((static_cast<std::uint64_t>(seed) << 32) ^
                                                                 static_cast<std::uint64_t>(game.battle.round * 2654435761ULL));
                        const double u = static_cast<double>(h & 0xFFFFFULL) / static_cast<double>(0x100000ULL);
                        if (u < explore_rate) {
                            auto cf_game = game;
                            const int cf_start = cf_game.battle.round;
                            std::vector<PendingEpisode> cf_eps;
                            std::map<int, std::map<int, TheaterDirective>> sticky_dirs;
                            for (const auto& [cid, nat] : cf_game.position.countries) {
                                if (!nat.ai_controlled || nat.territory_order.empty()) continue;
                                const std::uint64_t hc = harvest_splitmix(h ^ static_cast<std::uint64_t>(cid * 97 + 13));
                                const int pick = static_cast<int>(hc % 4);
                                // 50% withdraw/regroup, 25% defend, 25% advance for balanced de-confounded coverage.
                                const FrontMission cf_miss =
                                    (pick < 2) ? FrontMission::regroup
                                               : (pick == 2 ? FrontMission::defend : FrontMission::advance);
                                const auto samples = extract_theater_combat_samples(
                                    cf_game.position, catalog.definitions, cf_game.battle, cid, cf_miss, -1);
                                if (samples.empty()) continue;
                                auto& cf_nat = cf_game.position.countries.at(cid);
                                for (const auto& sm : samples) {
                                    const auto assigned = harvest::intervention(sm, cf_miss, cf_start);
                                    if (!assigned) continue;
                                    const auto& d = *assigned;
                                    cf_nat.theater_directives[sm.sector] = d;
                                    sticky_dirs[cid][sm.sector] = d;
                                    cf_nat.front.mission = d.mission;
                                    cf_nat.front.target = d.target;
                                    cf_nat.front.sector = d.target >= 0 ? sm.sector : -1;
                                    cf_nat.front.reviewed_round = cf_start;

                                    PendingEpisode ep{};
                                    ep.round = cf_start;
                                    ep.resolve_round = cf_start + horizon;
                                    ep.country = cid;
                                    ep.region_group = region_group_for_sector(cf_game.position, cf_game.battle, sm.sector);
                                    ep.is_counterfactual = 1;
                                    ep.action_type = (d.mission == FrontMission::regroup) ? "withdraw" : mission_name(d.mission);
                                    ep.initial_sector_cities = count_sector_cities(cf_game.position, cid, sm.sector);
                                    ep.sample = sm;
                                    cf_eps.push_back(std::move(ep));
                                }
                            }
                            if (!cf_eps.empty()) {
                                PlatformRandom cf_adv(seed ^ 0x5A5Au);
                                FrontOrder cf_order;
                                std::set<int> cf_ignored;
                                for (int cs = 0; !cf_game.battle.player_won && cf_game.battle.round < cf_start + horizon && cs < 600000;
                                     ++cs) {
                                    if (cf_game.turn.prompt != TurnPrompt::none) {
                                        acknowledge_turn_prompt(cf_game.position, catalog.definitions, cf_game.battle,
                                                                cf_game.turn, cf_game.battle_random);
                                        continue;
                                    }
                                    if (runtime::present_country_elimination(cf_game)) continue;
                                    const int ccur = cf_game.turn.current_country;
                                    // Keep counterfactual mission active for the first 2 rounds so units genuinely commit!
                                    if (cf_game.battle.round <= cf_start + 1 && sticky_dirs.contains(ccur) &&
                                        cf_game.position.countries.contains(ccur)) {
                                        auto& cn = cf_game.position.countries.at(ccur);
                                        for (auto& [sec_k, sdir] : sticky_dirs.at(ccur)) {
                                            sdir.reviewed_round = cf_game.battle.round;
                                            cn.theater_directives[sec_k] = sdir;
                                        }
                                        cn.front.reviewed_round = cf_game.battle.round;
                                    }
                                    if (computer_turn(cf_game.position, ccur)) {
                                        (void)runtime::advance_computer_play(cf_game, catalog.definitions, AiPolicy::enhanced);
                                    } else {
                                        const auto act = advise(cf_game, catalog.definitions, cf_ignored, &cf_adv,
                                                                AiPolicy::enhanced, &cf_order);
                                        apply(cf_game, catalog.definitions, act);
                                        if (act.kind == "end") cf_ignored.clear();
                                    }
                                }
                                resolve_and_write(cf_game.position, cf_eps, cf_game.battle.round,
                                                  cf_game.battle.player_won.has_value());
                            }
                        }
                    }

                    observe_natural(game);
                    const int cur = game.turn.current_country;
                    if (computer_turn(game.position, cur)) {
                        (void)runtime::advance_computer_play(game, catalog.definitions, AiPolicy::enhanced);
                    } else {
                        const auto act = advise(game, catalog.definitions, adv_ignored, &adv_rng, AiPolicy::enhanced, &adv_order);
                        apply(game, catalog.definitions, act);
                        if (act.kind == "end") adv_ignored.clear();
                    }
                }
                if (!pending.empty()) {
                    resolve_and_write(game.position, pending, game.battle.round, game.battle.player_won.has_value());
                }
            }
            out.close();
            require(bool(out), "Incomplete harvest output");
            fs::rename(pending_path, out_path);
            std::cout << "harvest-combat-outcomes seed=" << seed << " rounds=" << max_rounds << " horizon=" << horizon
                      << " rows=" << total_rows_written << " out=" << out_path.string() << '\n';
            return 0;
        }
        if (mode == "fog-audit-world") {
            require(argc == 6, "fog-audit-world ASSETS SAVED-GAME COUNTRY OUTPUT-TSV");
            auto base_game = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                           catalog.definitions)
                                 .state;
            const int country = std::stoi(argv[4]);
            require(base_game.position.city_industry && base_game.position.countries.contains(country),
                    "Expected theater mode save and valid country");
            const auto visible = compute_theater_visibility(base_game.position, catalog.definitions, country);

            // Count hidden enemy units & ensure remembered-but-invisible contacts exist for P2a/P2b stress testing.
            int hidden_enemy_units = 0;
            int hidden_open_units = 0;
            std::vector<int> hidden_unit_tiles;
            for (int tid = 0; tid < base_game.position.grid.tile_count(); ++tid) {
                if (visible[static_cast<std::size_t>(tid)] > 0) continue;
                const auto& cell = base_game.position.tiles[static_cast<std::size_t>(tid)];
                if (!cell.unit || !cell.force_country()) continue;
                if (!countries_hostile(base_game.position, country, *cell.force_country())) continue;
                ++hidden_enemy_units;
                if (!cell.construction) ++hidden_open_units;
                hidden_unit_tiles.push_back(tid);
            }
            int invis_contacts = 0;
            for (const auto& [cid, tc] : base_game.position.countries.at(country).observed_contacts) {
                (void)cid;
                if (tc.last_tile >= 0 && tc.last_tile < base_game.position.grid.tile_count() &&
                    visible[static_cast<std::size_t>(tc.last_tile)] == 0 &&
                    countries_hostile(base_game.position, country, tc.owner)) {
                    ++invis_contacts;
                }
            }
            if (invis_contacts == 0) {
                // Seed up to 2 unseen enemy units into observed_contacts on BOTH base and perturbed so P2a/P2b always run.
                for (int tid : hidden_unit_tiles) {
                    if (invis_contacts >= 2) break;
                    const auto& cell = base_game.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.unit || !cell.force_country() || cell.unit->identity == 0) continue;
                    const auto& army = catalog.definitions.armies.at(cell.unit->definition_index);
                    TheaterContact tc{};
                    tc.owner = *cell.force_country();
                    tc.last_tile = tid;
                    tc.strength = cell.unit->strength;
                    tc.seen_round = std::max(1, base_game.battle.round - 1);
                    tc.category = static_cast<std::int8_t>(army.category);
                    tc.movement = static_cast<std::int8_t>(std::clamp(army.movement, 0, 127));
                    tc.transported = cell.unit->transported;
                    base_game.position.countries.at(country).observed_contacts[cell.unit->identity] = tc;
                    ++invis_contacts;
                }
            }

            std::set<int> contact_tiles;
            for (const auto& [cid, tc] : base_game.position.countries.at(country).observed_contacts) {
                (void)cid;
                if (tc.last_tile >= 0 && tc.last_tile < base_game.position.grid.tile_count() &&
                    visible[static_cast<std::size_t>(tc.last_tile)] == 0 &&
                    countries_hostile(base_game.position, country, tc.owner)) {
                    contact_tiles.insert(tc.last_tile);
                }
            }

            // Build all 4 adversarial counterfactuals leaving `visible` and `observed_contacts` 100% identical:
            auto p1 = base_game;  // Hidden non-contact units (incl. guest_tiles) mutated
            auto p2a = base_game; // Remembered-but-invisible contact tiles live-mutated
            auto p2b = base_game; // Remembered-but-invisible contact tiles live-erased
            auto p3 = base_game;  // Phantom 300-HP corridor & zero-sight-adjacent blockers injected

            const int alt_land_def = catalog.definitions.armies.size() > 1 ? 1 : 0;
            for (int tid : hidden_unit_tiles) {
                const bool is_contact = contact_tiles.contains(tid);
                auto mutate_unit = [&](runtime::GameState& g) {
                    auto& cell = g.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.unit) return;
                    cell.unit->strength = 1;
                    if (cell.terrain_id != 1 &&
                        catalog.definitions.armies.at(cell.unit->definition_index).category != ArmyCategory::navy) {
                        cell.unit->definition_index = static_cast<std::size_t>(alt_land_def);
                    }
                    cell.unit->transported = !cell.unit->transported;
                    cell.unit->objective = cell.unit->objective ? 0 : 1;
                    if (cell.unit->commander) cell.unit->commander.reset();
                    else cell.unit->commander = CommanderSnapshot{1, {3, 3, 3, 3, 3, 3, 3}, 1, {0, 0}, false, 0};
                };
                if (!is_contact) {
                    mutate_unit(p1);
                } else {
                    mutate_unit(p2a);
                    auto& c2b = p2b.position.tiles[static_cast<std::size_t>(tid)];
                    c2b.unit.reset();
                    if (c2b.guest_country) set_guest_country(p2b.position, tid, std::nullopt);
                }
            }

            int injected_units = 0;
            int enemy_country = -1;
            for (const auto& [oid, nat] : base_game.position.countries) {
                (void)nat;
                if (oid != country && countries_hostile(base_game.position, country, oid)) {
                    enemy_country = oid;
                    break;
                }
            }
            if (enemy_country >= 0) {
                std::size_t navy_def = 0;
                for (std::size_t i = 0; i < catalog.definitions.armies.size(); ++i) {
                    if (catalog.definitions.armies[i].category == ArmyCategory::navy) {
                        navy_def = i;
                        break;
                    }
                }
                for (int tid = 0; tid < p3.position.grid.tile_count() && injected_units < 16; ++tid) {
                    if (visible[static_cast<std::size_t>(tid)] > 0) continue;
                    auto& cell = p3.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.active || cell.unit || cell.fire > 0) continue;
                    const bool is_sea = (cell.terrain_id == 1);
                    if (!is_sea && cell.country != enemy_country) continue;
                    CombatUnitSnapshot phantom{};
                    phantom.definition_index = is_sea ? navy_def : 0;
                    phantom.strength = 300;
                    phantom.maximum_strength = 300;
                    phantom.movement = is_sea ? 10 : 8;
                    phantom.identity = allocate_unit_identity(p3.position);
                    phantom.command_sector = site_sector(p3.position, tid);
                    cell.unit = phantom;
                    if (!cell.country) {
                        cell.country = enemy_country;
                        p3.position.countries.at(enemy_country).territory_order.push_back(tid);
                    } else if (*cell.country != enemy_country) {
                        set_guest_country(p3.position, tid, enemy_country);
                    }
                    ++injected_units;
                }
            }

            auto check_all_layers = [&](const char* label, const runtime::GameState& alt) {
                const auto vis_b = compute_theater_visibility(base_game.position, catalog.definitions, country);
                const auto vis_a = compute_theater_visibility(alt.position, catalog.definitions, country);
                require(vis_b == vis_a, (std::string("Visibility changed under ") + label).c_str());

                // Layer 1a: National Diplomacy
                auto d_base = base_game;
                auto d_alt = alt;
                auto rng_b = d_base.strategy_random;
                auto rng_a = d_alt.strategy_random;
                evaluate_theater_diplomacy(d_base.position, catalog.definitions, d_base.battle, country, &rng_b, nullptr);
                evaluate_theater_diplomacy(d_alt.position, catalog.definitions, d_alt.battle, country, &rng_a, nullptr);
                require(d_base.position.diplomacy == d_alt.position.diplomacy &&
                            d_base.position.diplomatic_events == d_alt.position.diplomatic_events,
                        (std::string("National diplomacy leaked unobserved enemy info under ") + label).c_str());

                // Layer 1b: Belief State & National Joint Tree
                const auto bel_b = build_theater_belief_state(base_game.position, catalog.definitions, base_game.battle,
                                                              country, vis_b);
                const auto bel_a =
                    build_theater_belief_state(alt.position, catalog.definitions, alt.battle, country, vis_a);
                require(bel_b.info_set_hash == bel_a.info_set_hash &&
                            bel_b.vanished_contacts == bel_a.vanished_contacts &&
                            bel_b.sector_beliefs == bel_a.sector_beliefs &&
                            bel_b.tile_beliefs == bel_a.tile_beliefs &&
                            bel_b.hot_recon_blocks == bel_a.hot_recon_blocks,
                        (std::string("TheaterBeliefState leaked unobserved enemy info under ") + label).c_str());

                const auto jt_base =
                    evaluate_theater_joint_tree(base_game.position, catalog.definitions, base_game.battle, country);
                const auto jt_alt =
                    evaluate_theater_joint_tree(alt.position, catalog.definitions, alt.battle, country);
                require(jt_base.summaries == jt_alt.summaries && jt_base.candidates == jt_alt.candidates &&
                            jt_base.chosen_candidate_id == jt_alt.chosen_candidate_id &&
                            jt_base.contacts == jt_alt.contacts,
                        (std::string("National joint tree leaked unobserved enemy info under ") + label).c_str());

                // Layer 2: Theater Operational Front, Recruitment, Production, Repair, Fieldworks, Hotspots
                auto f_base = base_game;
                auto f_alt = alt;
                review_front(f_base.position, catalog.definitions, f_base.battle, country, vis_b, &bel_b);
                review_front(f_alt.position, catalog.definitions, f_alt.battle, country, vis_a, &bel_a);
                require(f_base.position.countries.at(country).front == f_alt.position.countries.at(country).front,
                        (std::string("Theater review_front leaked unobserved enemy info under ") + label).c_str());
                if (f_base.position.player_sector >= 0) {
                    const auto ps_b = plan_player_sector_front(base_game.position, catalog.definitions,
                                                               base_game.battle, country, vis_b, &bel_b);
                    const auto ps_a =
                        plan_player_sector_front(alt.position, catalog.definitions, alt.battle, country, vis_a, &bel_a);
                    require(ps_b == ps_a,
                            (std::string("Theater plan_player_sector_front leaked unobserved enemy info under ") + label)
                                .c_str());
                }
                const auto rec_b = front_recruitment(f_base.position, catalog.definitions, country,
                                                     f_base.position.countries.at(country).front, vis_b, &bel_b);
                const auto rec_a = front_recruitment(f_alt.position, catalog.definitions, country,
                                                     f_alt.position.countries.at(country).front, vis_a, &bel_a);
                require(rec_b == rec_a,
                        (std::string("Theater front_recruitment leaked unobserved enemy info under ") + label).c_str());

                const auto avail_b = ai_production_availability(f_base.position, catalog.definitions, country);
                const auto avail_a = ai_production_availability(f_alt.position, catalog.definitions, country);
                for (auto cat : {AiProductionCategory::land, AiProductionCategory::navy, AiProductionCategory::fortress,
                                 AiProductionCategory::installation, AiProductionCategory::upgrade,
                                 AiProductionCategory::transport}) {
                    auto pr_b = base_game.platform_random;
                    auto pr_a = alt.platform_random;
                    require(plan_ai_production_category(f_base.position, catalog.definitions, country, f_base.bounds,
                                                        avail_b, cat, pr_b, vis_b) ==
                                plan_ai_production_category(f_alt.position, catalog.definitions, country, f_alt.bounds,
                                                            avail_a, cat, pr_a, vis_a),
                            (std::string("plan_ai_production_category leaked under ") + label).c_str());
                }
                require(plan_ai_repair(f_base.position, catalog.definitions, country, f_base.bounds, vis_b) ==
                            plan_ai_repair(f_alt.position, catalog.definitions, country, f_alt.bounds, vis_a),
                        (std::string("plan_ai_repair leaked under ") + label).c_str());
                require(plan_ai_fieldworks(f_base.position, catalog.definitions, country, f_base.bounds,
                                           f_base.battle.round, vis_b) ==
                            plan_ai_fieldworks(f_alt.position, catalog.definitions, country, f_alt.bounds,
                                               f_alt.battle.round, vis_a),
                        (std::string("plan_ai_fieldworks leaked under ") + label).c_str());
                require(compute_tactical_hotspots(f_base.position, catalog.definitions, country, vis_b) ==
                            compute_tactical_hotspots(f_alt.position, catalog.definitions, country, vis_a),
                        (std::string("compute_tactical_hotspots leaked under ") + label).c_str());

                // Layer 3: Tactical & Strategic Unit Action
                auto u_rng_b = base_game.platform_random;
                auto u_rng_a = alt.platform_random;
                const auto act_b = plan_ai_action(f_base.position, catalog.definitions, f_base.battle, country,
                                                  f_base.bounds, u_rng_b, AiPolicy::enhanced);
                const auto act_a = plan_ai_action(f_alt.position, catalog.definitions, f_alt.battle, country,
                                                  f_alt.bounds, u_rng_a, AiPolicy::enhanced);
                require(act_b == act_a,
                        (std::string("Unit plan_ai_action leaked unobserved enemy info under ") + label).c_str());
                if (const auto req = first_ai_unit(f_base.position, country)) {
                    const auto eng_b = plan_ai_engagement(f_base.position, catalog.definitions, country, f_base.bounds,
                                                          *req, &f_base.position.countries.at(country).front, vis_b,
                                                          &bel_b);
                    const auto eng_a = plan_ai_engagement(f_alt.position, catalog.definitions, country, f_alt.bounds,
                                                          *req, &f_alt.position.countries.at(country).front, vis_a,
                                                          &bel_a);
                    require(eng_b == eng_a,
                            (std::string("plan_ai_engagement leaked under ") + label).c_str());
                    auto sr_b = base_game.platform_random;
                    auto sr_a = alt.platform_random;
                    const auto sc_b = query_ai_strategic_candidates(f_base.position, catalog.definitions, country,
                                                                    req->source, f_base.bounds,
                                                                    ai_strategy_context(catalog.definitions, avail_b),
                                                                    sr_b, vis_b, &bel_b);
                    const auto sc_a = query_ai_strategic_candidates(f_alt.position, catalog.definitions, country,
                                                                    req->source, f_alt.bounds,
                                                                    ai_strategy_context(catalog.definitions, avail_a),
                                                                    sr_a, vis_a, &bel_a);
                    require(sc_b == sc_a,
                            (std::string("query_ai_strategic_candidates leaked under ") + label).c_str());
                }
            };

            check_all_layers("P1_hidden_noncontact_mutate", p1);
            check_all_layers("P2a_remembered_contact_mutate", p2a);
            check_all_layers("P2b_remembered_contact_vanish", p2b);
            check_all_layers("P3_corridor_blocker_inject", p3);

            const fs::path out_path(argv[5]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open fog-audit-world output");
            out << "country\tround\thidden_enemy_units\thidden_open_units\tremembered_invis_contacts\tinjected_phantom_units"
                << "\tdiplomacy_invariant\tjoint_tree_invariant\ttheater_front_invariant\tunit_action_invariant\n"
                << country << '\t' << base_game.battle.round << '\t' << hidden_enemy_units << '\t'
                << hidden_open_units << '\t' << invis_contacts << '\t' << injected_units
                << "\tPASS\tPASS\tPASS\tPASS\n";
            return 0;
        }
        if (mode == "fog-turn-audit") {
            const char* other_save = nullptr;
            std::string trial;
            for (int n = 6; n < argc; n += 2) {
                require(n + 1 < argc, "Missing fog-turn-audit option value");
                const std::string_view option(argv[n]);
                if (option == "--compare" && !other_save) other_save = argv[n+1];
                else if (option == "--trial" && trial.empty()) trial = argv[n+1];
                else throw std::invalid_argument("Invalid or duplicate fog-turn-audit option");
            }
            require(argc >= 6, "fog-turn-audit ASSETS SAVE COUNTRY OUTPUT [--compare SAVE] [--trial SPEC]");
            tools::apply_balance_trial(catalog.definitions, trial);
            const bool compare_mode = other_save != nullptr;
            const int country = std::stoi(argv[4]);
            const fs::path out_path(argv[5]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open fog-turn-audit output");
            out << "country\tround\tperturbation\tperturbed_tiles\tticks_before_reveal\tsettled_matched\tdivergences\tstatic_pass\tstatus";
            static std::array<int,4> exposure{};
            static int audited_seat = -1;
            audited_seat = country;
            const bool audit_operators = CandidateDecision::built || !trial.empty();
            if (audit_operators) {
                out << "\teffective_mask\tg_fields\tu_considered\tu_forecasts\tu_seeds";
                operator_counter = [](int seat, std::string_view name, std::int64_t) {
                    if (seat != audited_seat) return;
                    if (name == "g_field") ++exposure[0];
                    if (name == "u_considered" || name == "u_no_slot") ++exposure[1];
                    if (name == "u_forecast") ++exposure[2];
                    if (name == "u_seed") ++exposure[3];
                };
            }
            struct ResetCounter { ~ResetCounter() { operator_counter = nullptr; } };
            [[maybe_unused]] const ResetCounter reset_counter;
            out << '\n';
            const auto end_row = [&] {
                if (audit_operators) {
                    out << '\t' << catalog.definitions.ai_ablation.operator_trial.effective(country);
                    for (int v : exposure) out << '\t' << v;
                }
                out << '\n';
            };

            auto run_lockstep_audit = [&](const char* label, runtime::GameState a, runtime::GameState b,
                                          const std::set<int>& perturbed_tiles) {
                exposure.fill(0);
                const CandidateDecision scope(country, candidate_theater_policy(a.position, a.battle, AiPolicy::enhanced));
                // Static parity check first (if both have identical visibility):
                const auto vis_a0 = compute_theater_visibility(a.position, catalog.definitions, country);
                const auto vis_b0 = compute_theater_visibility(b.position, catalog.definitions, country);
                require(vis_a0 == vis_b0, (std::string("Initial visibility mismatch in ") + label).c_str());
                const auto jt_a = evaluate_theater_joint_tree(a.position, catalog.definitions, a.battle, country);
                const auto jt_b = evaluate_theater_joint_tree(b.position, catalog.definitions, b.battle, country);
                const bool static_ok =
                    (jt_a.summaries == jt_b.summaries && jt_a.candidates == jt_b.candidates &&
                     jt_a.chosen_candidate_id == jt_b.chosen_candidate_id && jt_a.contacts == jt_b.contacts);

                int ticks = 0;
                int matched = 0;
                int divergences = static_ok ? 0 : 1;
                const int start_round = a.battle.round;
                for (int step = 0; step < 600 && a.turn.current_country == country && b.turn.current_country == country &&
                                   a.battle.round == start_round && b.battle.round == start_round;
                     ++step) {
                    const auto va = compute_theater_visibility(a.position, catalog.definitions, country);
                    bool revealed = false;
                    for (int pt : perturbed_tiles) {
                        if (pt >= 0 && static_cast<std::size_t>(pt) < va.size() &&
                            va[static_cast<std::size_t>(pt)] > 0) {
                            revealed = true;
                            break;
                        }
                    }
                    if (revealed) break;
                    if (a.turn.prompt != TurnPrompt::none || b.turn.prompt != TurnPrompt::none) {
                        if (a.turn.prompt != b.turn.prompt) {
                            ++divergences;
                            break;
                        }
                        acknowledge_turn_prompt(a.position, catalog.definitions, a.battle, a.turn, a.battle_random);
                        acknowledge_turn_prompt(b.position, catalog.definitions, b.battle, b.turn, b.battle_random);
                        continue;
                    }
                    const auto ra = runtime::advance_computer_play(a, catalog.definitions, AiPolicy::enhanced);
                    const auto rb = runtime::advance_computer_play(b, catalog.definitions, AiPolicy::enhanced);
                    ++ticks;
                    const bool same_plan = (ra.status == rb.status && ra.plan == rb.plan);
                    const bool same_cmd =
                        (ra.action.has_value() == rb.action.has_value()) &&
                        (!ra.action.has_value() || ra.action->command == rb.action->command);
                    if (same_plan && same_cmd) {
                        if (ra.action.has_value() || ra.status == AiTickStatus::waited ||
                            ra.status == AiTickStatus::country_advanced) {
                            ++matched;
                        }
                    } else {
                        ++divergences;
                        std::cerr << "[fog-turn-audit] DIVERGENCE in " << label << " tick=" << ticks
                                  << " status_a=" << static_cast<int>(ra.status)
                                  << " status_b=" << static_cast<int>(rb.status);
                        if (ra.plan) {
                            std::cerr << " plan_a=(" << static_cast<int>(ra.plan->kind) << "," << ra.plan->source
                                      << "->" << ra.plan->intermediate << "->" << ra.plan->destination
                                      << ",card=" << ra.plan->card << ")";
                        }
                        if (rb.plan) {
                            std::cerr << " plan_b=(" << static_cast<int>(rb.plan->kind) << "," << rb.plan->source
                                      << "->" << rb.plan->intermediate << "->" << rb.plan->destination
                                      << ",card=" << rb.plan->card << ")";
                        }
                        std::cerr << '\n';
                        break;
                    }
                    if (ra.status == AiTickStatus::country_advanced || ra.status == AiTickStatus::inactive) break;
                }
                out << country << '\t' << start_round << '\t' << label << '\t' << perturbed_tiles.size() << '\t'
                    << ticks << '\t' << matched << '\t' << divergences << '\t' << (static_ok ? 1 : 0) << '\t'
                    << (divergences == 0 ? "PASS" : "FAIL");
                end_row();
                return divergences;
            };

            if (compare_mode) {
                auto sa = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                        catalog.definitions)
                              .state;
                auto sb = persistence::decode_game_save(tools::read_file(other_save), text(assets / "content-id.txt"),
                                                        catalog.definitions)
                              .state;
                require(sa.position.city_industry && sa.position.countries.contains(country) &&
                            sb.position.countries.contains(country),
                        "Expected theater saves with valid country");
                const auto vis = compute_theater_visibility(sa.position, catalog.definitions, country);
                std::set<int> diff_tiles;
                for (int tid = 0; tid < sa.position.grid.tile_count(); ++tid) {
                    if (sa.position.tiles[static_cast<std::size_t>(tid)] !=
                        sb.position.tiles[static_cast<std::size_t>(tid)]) {
                        require(vis[static_cast<std::size_t>(tid)] == 0,
                                "Compare saves differ on a directly visible tile!");
                        diff_tiles.insert(tid);
                    }
                }
                const int divs = run_lockstep_audit("compare_saves", std::move(sa), std::move(sb), diff_tiles);
                require(divs == 0, "fog-turn-audit --compare detected fog divergence!");
                return 0;
            }

            auto base = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                      catalog.definitions)
                            .state;
            require(base.position.city_industry && base.position.countries.contains(country),
                    "Expected theater mode save and valid country");
            // Advance save to target country's active turn if needed.
            PlatformRandom adv_rng(1805u);
            FrontOrder adv_order;
            std::set<int> adv_ignored;
            for (int pre = 0;
                 !base.battle.player_won &&
                 (base.turn.current_country != country || base.turn.prompt != TurnPrompt::none);
                 ++pre) {
                require(pre < 200000, "Could not advance save to target country turn");
                if (base.turn.prompt != TurnPrompt::none) {
                    acknowledge_turn_prompt(base.position, catalog.definitions, base.battle, base.turn,
                                            base.battle_random);
                } else if (runtime::present_country_elimination(base)) {
                    continue;
                } else if (computer_turn(base.position, base.turn.current_country)) {
                    (void)runtime::advance_computer_play(base, catalog.definitions, AiPolicy::enhanced);
                } else {
                    const auto act = advise(base, catalog.definitions, adv_ignored, &adv_rng, AiPolicy::enhanced, &adv_order);
                    apply(base, catalog.definitions, act);
                    if (act.kind == "end") adv_ignored.clear();
                }
            }
            if (!computer_turn(base.position, country)) {
                base.position.countries.at(country).ai_controlled = true;
            }

            const auto vis = compute_theater_visibility(base.position, catalog.definitions, country);
            std::vector<int> hidden_unit_tiles;
            for (int tid = 0; tid < base.position.grid.tile_count(); ++tid) {
                if (vis[static_cast<std::size_t>(tid)] > 0) continue;
                const auto& cell = base.position.tiles[static_cast<std::size_t>(tid)];
                if (cell.unit && cell.force_country() &&
                    countries_hostile(base.position, country, *cell.force_country())) {
                    hidden_unit_tiles.push_back(tid);
                }
            }
            // Ensure at least 2 unseen enemy units are in observed_contacts on base so P2a & P2b always test contacts.
            int invis_contacts = 0;
            for (const auto& [cid, tc] : base.position.countries.at(country).observed_contacts) {
                (void)cid;
                if (tc.last_tile >= 0 && tc.last_tile < base.position.grid.tile_count() &&
                    vis[static_cast<std::size_t>(tc.last_tile)] == 0 &&
                    countries_hostile(base.position, country, tc.owner)) {
                    ++invis_contacts;
                }
            }
            if (invis_contacts == 0) {
                for (int tid : hidden_unit_tiles) {
                    if (invis_contacts >= 2) break;
                    const auto& cell = base.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.unit || !cell.force_country() || cell.unit->identity == 0) continue;
                    const auto& army = catalog.definitions.armies.at(cell.unit->definition_index);
                    TheaterContact tc{};
                    tc.owner = *cell.force_country();
                    tc.last_tile = tid;
                    tc.strength = cell.unit->strength;
                    tc.seen_round = std::max(1, base.battle.round - 1);
                    tc.category = static_cast<std::int8_t>(army.category);
                    tc.movement = static_cast<std::int8_t>(std::clamp(army.movement, 0, 127));
                    tc.transported = cell.unit->transported;
                    base.position.countries.at(country).observed_contacts[cell.unit->identity] = tc;
                    ++invis_contacts;
                }
            }
            std::set<int> contact_tiles;
            for (const auto& [cid, tc] : base.position.countries.at(country).observed_contacts) {
                (void)cid;
                if (tc.last_tile >= 0 && tc.last_tile < base.position.grid.tile_count() &&
                    vis[static_cast<std::size_t>(tc.last_tile)] == 0 &&
                    countries_hostile(base.position, country, tc.owner)) {
                    contact_tiles.insert(tc.last_tile);
                }
            }

            auto p1 = base, p2a = base, p2b = base, p3 = base;
            std::set<int> p1_tiles, p2a_tiles, p2b_tiles, p3_tiles;
            const int alt_land_def = catalog.definitions.armies.size() > 1 ? 1 : 0;
            for (int tid : hidden_unit_tiles) {
                const bool is_contact = contact_tiles.contains(tid);
                auto mutate_u = [&](runtime::GameState& g) {
                    auto& cell = g.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.unit) return;
                    cell.unit->strength = 1;
                    if (cell.terrain_id != 1 &&
                        catalog.definitions.armies.at(cell.unit->definition_index).category != ArmyCategory::navy) {
                        cell.unit->definition_index = static_cast<std::size_t>(alt_land_def);
                    }
                    cell.unit->transported = !cell.unit->transported;
                };
                if (!is_contact) {
                    mutate_u(p1);
                    p1_tiles.insert(tid);
                } else {
                    mutate_u(p2a);
                    p2a_tiles.insert(tid);
                    auto& c2b = p2b.position.tiles[static_cast<std::size_t>(tid)];
                    c2b.unit.reset();
                    if (c2b.guest_country) set_guest_country(p2b.position, tid, std::nullopt);
                    p2b_tiles.insert(tid);
                }
            }
            int enemy_country = -1;
            for (const auto& [oid, nat] : base.position.countries) {
                (void)nat;
                if (oid != country && countries_hostile(base.position, country, oid)) {
                    enemy_country = oid;
                    break;
                }
            }
            if (enemy_country >= 0) {
                std::size_t navy_def = 0;
                for (std::size_t i = 0; i < catalog.definitions.armies.size(); ++i) {
                    if (catalog.definitions.armies[i].category == ArmyCategory::navy) {
                        navy_def = i;
                        break;
                    }
                }
                for (int tid = 0; tid < p3.position.grid.tile_count() && p3_tiles.size() < 24; ++tid) {
                    if (vis[static_cast<std::size_t>(tid)] > 0) continue;
                    auto& cell = p3.position.tiles[static_cast<std::size_t>(tid)];
                    if (!cell.active || cell.unit || cell.fire > 0) continue;
                    const bool is_sea = (cell.terrain_id == 1);
                    if (!is_sea && cell.country != enemy_country) continue;
                    CombatUnitSnapshot phantom{};
                    phantom.definition_index = is_sea ? navy_def : 0;
                    phantom.strength = 300;
                    phantom.maximum_strength = 300;
                    phantom.movement = is_sea ? 10 : 8;
                    phantom.identity = allocate_unit_identity(p3.position);
                    phantom.command_sector = site_sector(p3.position, tid);
                    cell.unit = phantom;
                    if (!cell.country) {
                        cell.country = enemy_country;
                        p3.position.countries.at(enemy_country).territory_order.push_back(tid);
                    } else if (*cell.country != enemy_country) {
                        set_guest_country(p3.position, tid, enemy_country);
                    }
                    p3_tiles.insert(tid);
                }
            }

            int total_divs = 0;
            total_divs += run_lockstep_audit("P1_hidden_noncontact_mutate", base, p1, p1_tiles);
            total_divs += run_lockstep_audit("P2a_remembered_contact_mutate", base, p2a, p2a_tiles);
            total_divs += run_lockstep_audit("P2b_remembered_contact_vanish", base, p2b, p2b_tiles);
            total_divs += run_lockstep_audit("P3_corridor_blocker_inject", base, p3, p3_tiles);

            // Positive control: mutate a DIRECTLY VISIBLE enemy unit (or inject one adjacent to own unit) and prove
            // the engine IS sensitive to visible enemy state!
            auto pos = base;
            int visible_mutated = 0;
            for (int tid = 0; tid < pos.position.grid.tile_count(); ++tid) {
                if (vis[static_cast<std::size_t>(tid)] == 0) continue;
                auto& cell = pos.position.tiles[static_cast<std::size_t>(tid)];
                if (cell.unit && cell.force_country() &&
                    countries_hostile(pos.position, country, *cell.force_country())) {
                    cell.unit->strength = (cell.unit->strength > 50 ? 1 : 999);
                    ++visible_mutated;
                }
            }
            if (visible_mutated == 0 && enemy_country >= 0) {
                for (int own_t : formation_tiles(pos.position, country)) {
                    for (int nb : pos.position.grid.neighbors(own_t)) {
                        if (nb < 0 || !pos.position.tiles[static_cast<std::size_t>(nb)].active ||
                            pos.position.tiles[static_cast<std::size_t>(nb)].unit ||
                            pos.position.tiles[static_cast<std::size_t>(nb)].terrain_id == 1) {
                            continue;
                        }
                        CombatUnitSnapshot foe{};
                        foe.definition_index = 0;
                        foe.strength = 30;
                        foe.maximum_strength = 180;
                        foe.movement = 8;
                        foe.identity = allocate_unit_identity(pos.position);
                        foe.command_sector = site_sector(pos.position, nb);
                        pos.position.tiles[static_cast<std::size_t>(nb)].unit = foe;
                        if (!pos.position.tiles[static_cast<std::size_t>(nb)].country) {
                            pos.position.tiles[static_cast<std::size_t>(nb)].country = enemy_country;
                            pos.position.countries.at(enemy_country).territory_order.push_back(nb);
                        } else if (*pos.position.tiles[static_cast<std::size_t>(nb)].country != enemy_country) {
                            set_guest_country(pos.position, nb, enemy_country);
                        }
                        ++visible_mutated;
                        break;
                    }
                    if (visible_mutated > 0) break;
                }
            }
            exposure.fill(0);
            const auto bel_base =
                build_theater_belief_state(base.position, catalog.definitions, base.battle, country, vis);
            const auto bel_pos =
                build_theater_belief_state(pos.position, catalog.definitions, pos.battle, country, vis);
            const auto jt_base = evaluate_theater_joint_tree(base.position, catalog.definitions, base.battle, country);
            const auto jt_pos = evaluate_theater_joint_tree(pos.position, catalog.definitions, pos.battle, country);
            auto pr_b = base.platform_random, pr_p = pos.platform_random;
            const auto act_b = plan_ai_action(base.position, catalog.definitions, base.battle, country, base.bounds,
                                              pr_b, AiPolicy::enhanced);
            const auto act_p = plan_ai_action(pos.position, catalog.definitions, pos.battle, country, pos.bounds,
                                              pr_p, AiPolicy::enhanced);
            const bool positive_detected =
                (bel_base.info_set_hash != bel_pos.info_set_hash || jt_base.contacts != jt_pos.contacts ||
                 jt_base.summaries != jt_pos.summaries || jt_base.candidates != jt_pos.candidates || act_b != act_p);
            out << country << '\t' << base.battle.round << "\tPOSITIVE_CONTROL_visible_mutate\t" << visible_mutated
                << "\t1\t0\t" << (positive_detected ? 1 : 0) << '\t' << (positive_detected ? 1 : 0) << '\t'
                << (positive_detected ? "PASS" : "FAIL");
            end_row();
            require(total_divs == 0, "fog-turn-audit detected hidden-information divergence!");
            require(positive_detected, "fog-turn-audit positive control failed to detect visible enemy mutation!");
            return 0;
        }
        if (mode == "belief-eval-world") {
            require(argc == 4 || argc == 5, "belief-eval-world ASSETS OUTPUT-TSV [ROUNDS]");
            const int max_rounds = argc == 5 ? std::stoi(argv[4]) : 20;
            require(max_rounds >= 2 && max_rounds <= 60, "belief-eval-world rounds must be in [2, 60]");
            auto game = start_duel(assets, catalog, content::theater_conquest_file, 0, 1805u, BattleRuleset::steady, false);
            std::set<int> major_powers;
            for (const auto& [cid, nat] : game.position.countries) {
                (void)nat;
                if (cid != 0 && major_powers.size() < 6) major_powers.insert(cid);
            }
            PlatformRandom adv_rng(1805u);
            FrontOrder adv_order;
            std::set<int> adv_ignored;
            auto r7_defs = catalog.definitions;
            r7_defs.ai_ablation.disable_dbn_belief = true;

            double r7_brier_sum = 0.0;
            double diff_noneg_brier_sum = 0.0;
            double dbn_brier_sum = 0.0;
            int contact_samples = 0;

            double r7_l1_sum = 0.0;
            double dbn_l1_sum = 0.0;
            double r7_sq_sum = 0.0;
            double dbn_sq_sum = 0.0;
            int sector_threat_samples = 0;
            double total_hidden_l1 = 0;
            int total_hidden_sectors = 0;

            int posture_correct = 0;
            double posture_brier_sum = 0.0;
            int posture_samples = 0;

            const fs::path out_path(argv[3]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open belief-eval-world output");
            out << "round\tcountry\tcontacts_eval\tr7_brier\tdiff_noneg_brier\tdbn_brier"
                << "\tr7_sector_l1\tdbn_sector_l1\tposture_acc\tposture_brier\n";

            int last_eval_round = -1;
            int last_eval_country = -1;
            for (int step = 0; !game.battle.player_won && game.battle.round <= max_rounds && step < 1500000; ++step) {
                if (game.turn.prompt != TurnPrompt::none) {
                    acknowledge_turn_prompt(game.position, catalog.definitions, game.battle, game.turn,
                                            game.battle_random);
                    continue;
                }
                if (runtime::present_country_elimination(game)) continue;
                const int cur = game.turn.current_country;
                if (game.battle.round >= 2 && major_powers.contains(cur) &&
                    (game.battle.round != last_eval_round || cur != last_eval_country)) {
                    last_eval_round = game.battle.round;
                    last_eval_country = cur;
                    const auto vis = compute_theater_visibility(game.position, catalog.definitions, cur);
                    const auto dbn =
                        build_theater_belief_state(game.position, catalog.definitions, game.battle, cur, vis);
                    const auto r7 = build_theater_belief_state(game.position, r7_defs, game.battle, cur, vis);

                    // Index true live unit positions by identity
                    std::map<std::uint64_t, std::pair<int, int>> live_units;
                    for (int tid = 0; tid < game.position.grid.tile_count(); ++tid) {
                        const auto& cell = game.position.tiles[static_cast<std::size_t>(tid)];
                        if (cell.unit && cell.unit->identity != 0) {
                            live_units[cell.unit->identity] = {tid, cell.unit->strength};
                        }
                    }

                    // Build map of DBN vanished contacts by identity
                    std::map<std::uint64_t, const PropagatedContact*> dbn_by_id;
                    for (const auto& vc : dbn.vanished_contacts) dbn_by_id[vc.identity] = &vc;

                    // Evaluate every pre-turn vanished contact (from nation.observed_contacts, age in [1, 4], not re-seen)
                    const auto& nat = game.position.countries.at(cur);
                    double c_r7_bs = 0.0, c_nn_bs = 0.0, c_dbn_bs = 0.0;
                    int c_cnt = 0;
                    std::map<int, int> true_hidden_by_sector;
                    for (const auto& [uid, tc] : nat.observed_contacts) {
                        const int age = game.battle.round - tc.seen_round;
                        if (age < 1 || age > 4 || !countries_hostile(game.position, cur, tc.owner)) continue;
                        if (tc.last_tile < 0 || tc.last_tile >= game.position.grid.tile_count()) continue;
                        // Skip contacts currently directly re-observed
                        const auto live_it = live_units.find(uid);
                        if (live_it != live_units.end() &&
                            vis[static_cast<std::size_t>(live_it->second.first)] > 0) {
                            continue;
                        }
                        const int true_tile = (live_it != live_units.end()) ? live_it->second.first : -1;
                        if (true_tile >= 0) {
                            const int tsec = site_sector(game.position, true_tile);
                            true_hidden_by_sector[tsec] += live_it->second.second;
                        }

                        // (a) R7 linear-decay point mass at last_tile (0 if visible[last_tile] > 0)
                        const double p_r7 =
                            (vis[static_cast<std::size_t>(tc.last_tile)] == 0) ? (1.0 / (1.0 + age)) : 0.0;
                        const double p_r7_abs = std::max(0.0, 1.0 - p_r7);
                        double bs_r7 = 0.0;
                        if (true_tile >= 0) {
                            const double hit = (true_tile == tc.last_tile) ? 1.0 : 0.0;
                            bs_r7 = (p_r7 - hit) * (p_r7 - hit) + (hit == 0.0 ? 1.0 : 0.0) + p_r7_abs * p_r7_abs;
                        } else {
                            bs_r7 = p_r7 * p_r7 + (p_r7_abs - 1.0) * (p_r7_abs - 1.0);
                        }

                        // (b) Unconditioned diffusion (without negative-observation conditioning)
                        double bs_nn = 0.0;
                        {
                            const auto zero_vis = std::vector<std::uint8_t>(game.position.tiles.size(), 0);
                            auto tmp_board = game.position;
                            tmp_board.countries.at(cur).observed_contacts.clear();
                            tmp_board.countries.at(cur).observed_contacts[uid] = tc;
                            const auto nn = build_theater_belief_state(tmp_board, catalog.definitions, game.battle, cur,
                                                                       zero_vis);
                            double sum_sq = 0.0;
                            double p_true = 0.0;
                            double p_sum = 0.0;
                            if (!nn.vanished_contacts.empty()) {
                                for (const auto& cm : nn.vanished_contacts[0].distribution) {
                                    const double p = static_cast<double>(cm.prob_permille) / 1000.0;
                                    sum_sq += p * p;
                                    p_sum += p;
                                    if (cm.tile == true_tile) p_true = p;
                                }
                            }
                            const double p_abs = std::max(0.0, 1.0 - p_sum);
                            if (true_tile >= 0) {
                                bs_nn = sum_sq - 2.0 * p_true + 1.0 + p_abs * p_abs;
                            } else {
                                bs_nn = sum_sq + (p_abs - 1.0) * (p_abs - 1.0);
                            }
                        }

                        // (c) Full DBN with negative-observation Bayes conditioning + posture bias
                        double bs_dbn = 0.0;
                        {
                            double sum_sq = 0.0;
                            double p_true = 0.0;
                            double p_sum = 0.0;
                            if (const auto dit = dbn_by_id.find(uid); dit != dbn_by_id.end()) {
                                for (const auto& cm : dit->second->distribution) {
                                    const double p = static_cast<double>(cm.prob_permille) / 1000.0;
                                    sum_sq += p * p;
                                    p_sum += p;
                                    if (cm.tile == true_tile) p_true = p;
                                }
                            }
                            const double p_abs = std::max(0.0, 1.0 - p_sum);
                            if (true_tile >= 0) {
                                bs_dbn = sum_sq - 2.0 * p_true + 1.0 + p_abs * p_abs;
                            } else {
                                bs_dbn = sum_sq + (p_abs - 1.0) * (p_abs - 1.0);
                            }
                        }

                        c_r7_bs += bs_r7;
                        c_nn_bs += bs_nn;
                        c_dbn_bs += bs_dbn;
                        ++c_cnt;
                    }

                    double s_r7_l1 = 0.0, s_dbn_l1 = 0.0;
                    int s_cnt = 0;
                    int p_ok = 0, p_cnt = 0;
                    double p_bs = 0.0;
                    const int n_sec = static_cast<int>(game.battle.command_centers.size());
                    // Gather own key cities & true enemy units per sector for ground-truth posture label
                    std::vector<int> own_cities_sec(static_cast<std::size_t>(n_sec), -1);
                    for (int t : nat.territory_order) {
                        const auto& c = game.position.tiles[static_cast<std::size_t>(t)];
                        if (c.construction && c.construction->type != 4) {
                            const int s = site_sector(game.position, t);
                            if (s >= 0 && s < n_sec && own_cities_sec[static_cast<std::size_t>(s)] < 0) {
                                own_cities_sec[static_cast<std::size_t>(s)] = t;
                            }
                        }
                    }
                    std::vector<int> all_hidden(n_sec, 0);
                    std::vector<int> true_foe_total(static_cast<std::size_t>(n_sec), 0);
                    std::vector<int> true_foe_fwd(static_cast<std::size_t>(n_sec), 0);
                    std::vector<int> true_foe_ent(static_cast<std::size_t>(n_sec), 0);
                    std::vector<int> true_foe_amph(static_cast<std::size_t>(n_sec), 0);
                    for (int tid = 0; tid < game.position.grid.tile_count(); ++tid) {
                        const auto& c = game.position.tiles[static_cast<std::size_t>(tid)];
                        if (!c.unit || !c.force_country() ||
                            !countries_hostile(game.position, cur, *c.force_country())) {
                            continue;
                        }
                        const int s = site_sector(game.position, tid);
                        if (s < 0 || s >= n_sec) continue;
                        const auto cat = catalog.definitions.armies.at(c.unit->definition_index).category;
                        true_foe_total[static_cast<std::size_t>(s)] += c.unit->strength;
                        if (!vis[tid]) all_hidden[s] += c.unit->strength;
                        if (c.unit->transported || cat == ArmyCategory::navy ||
                            (c.construction && c.construction->type == 3)) {
                            true_foe_amph[static_cast<std::size_t>(s)] += c.unit->strength;
                        }
                        if (cat == ArmyCategory::fort || c.installation.has_value() ||
                            (c.construction && c.construction->type == 0)) {
                            true_foe_ent[static_cast<std::size_t>(s)] += c.unit->strength;
                        }
                        if (own_cities_sec[static_cast<std::size_t>(s)] >= 0 &&
                            game.position.grid.distance(tid, own_cities_sec[static_cast<std::size_t>(s)]) <= 4) {
                            true_foe_fwd[static_cast<std::size_t>(s)] += c.unit->strength;
                        }
                    }

                    for (int s = 0; s < n_sec; ++s) {
                        const int true_hid = true_hidden_by_sector.contains(s) ? true_hidden_by_sector.at(s) : 0;
                        const int est_r7 =
                            static_cast<std::size_t>(s) < r7.sector_beliefs.size()
                                ? r7.sector_beliefs[static_cast<std::size_t>(s)].expected_hidden_strength
                                : 0;
                        const int est_dbn =
                            static_cast<std::size_t>(s) < dbn.sector_beliefs.size()
                                ? dbn.sector_beliefs[s].expected_hidden_strength - dbn.sector_beliefs[s].untracked_mobile_strength
                                : 0;
                        // Wave 1 ground truth above contains only previously observed identities.
                        // Score the full mobile-force estimate independently against all out-of-sight units.
                        const int total_estimate = dbn.sector_beliefs[s].expected_hidden_strength + dbn.sector_beliefs[s].unobserved_site_strength;
                        if (all_hidden[s] || total_estimate) {
                            total_hidden_l1 += std::abs(all_hidden[s] - total_estimate);
                            ++total_hidden_sectors;
                        }
                        if (true_hid > 0 || est_r7 > 0 || est_dbn > 0) {
                            const double e_r7 = std::abs(est_r7 - true_hid);
                            const double e_dbn = std::abs(est_dbn - true_hid);
                            s_r7_l1 += e_r7;
                            s_dbn_l1 += e_dbn;
                            r7_sq_sum += e_r7 * e_r7;
                            dbn_sq_sum += e_dbn * e_dbn;
                            ++s_cnt;
                        }

                        if (static_cast<std::size_t>(s) < dbn.sector_beliefs.size() &&
                            own_cities_sec[static_cast<std::size_t>(s)] >= 0) {
                            const int tot = true_foe_total[static_cast<std::size_t>(s)];
                            EnemyPosture gt = EnemyPosture::dormant;
                            if (tot > 0) {
                                if (true_foe_amph[static_cast<std::size_t>(s)] * 2 >= tot) {
                                    gt = EnemyPosture::amphibious_staging;
                                } else if (true_foe_fwd[static_cast<std::size_t>(s)] * 2 >= tot) {
                                    gt = EnemyPosture::massing_offense;
                                } else if (true_foe_ent[static_cast<std::size_t>(s)] * 2 >= tot) {
                                    gt = EnemyPosture::defensive_consolidation;
                                } else {
                                    gt = EnemyPosture::massing_offense;
                                }
                            }
                            const auto& pb = dbn.sector_beliefs[static_cast<std::size_t>(s)].posture;
                            if (pb.map_posture == gt) ++p_ok;
                            for (int k = 0; k < 5; ++k) {
                                const double pk = static_cast<double>(pb.prob_permille[static_cast<std::size_t>(k)]) / 1000.0;
                                const double yk = (k == static_cast<int>(gt)) ? 1.0 : 0.0;
                                p_bs += (pk - yk) * (pk - yk);
                            }
                            ++p_cnt;
                        }
                    }

                    if (c_cnt > 0 || s_cnt > 0) {
                        r7_brier_sum += c_r7_bs;
                        diff_noneg_brier_sum += c_nn_bs;
                        dbn_brier_sum += c_dbn_bs;
                        contact_samples += c_cnt;
                        r7_l1_sum += s_r7_l1;
                        dbn_l1_sum += s_dbn_l1;
                        sector_threat_samples += s_cnt;
                        posture_correct += p_ok;
                        posture_brier_sum += p_bs;
                        posture_samples += p_cnt;
                        out << game.battle.round << '\t' << cur << '\t' << c_cnt << '\t' << std::fixed
                            << std::setprecision(4) << (c_cnt ? c_r7_bs / c_cnt : 0.0) << '\t'
                            << (c_cnt ? c_nn_bs / c_cnt : 0.0) << '\t' << (c_cnt ? c_dbn_bs / c_cnt : 0.0) << '\t'
                            << (s_cnt ? s_r7_l1 / s_cnt : 0.0) << '\t' << (s_cnt ? s_dbn_l1 / s_cnt : 0.0) << '\t'
                            << (p_cnt ? static_cast<double>(p_ok) / p_cnt : 0.0) << '\t'
                            << (p_cnt ? p_bs / p_cnt : 0.0) << '\n';
                    }
                }
                if (computer_turn(game.position, cur)) {
                    (void)runtime::advance_computer_play(game, catalog.definitions, AiPolicy::enhanced);
                } else {
                    const auto act = advise(game, catalog.definitions, adv_ignored, &adv_rng, AiPolicy::enhanced, &adv_order);
                    apply(game, catalog.definitions, act);
                    if (act.kind == "end") adv_ignored.clear();
                }
            }

            const double r7_bs_avg = contact_samples ? r7_brier_sum / contact_samples : 0.0;
            const double nn_bs_avg = contact_samples ? diff_noneg_brier_sum / contact_samples : 0.0;
            const double dbn_bs_avg = contact_samples ? dbn_brier_sum / contact_samples : 0.0;
            const double r7_l1_avg = sector_threat_samples ? r7_l1_sum / sector_threat_samples : 0.0;
            const double dbn_l1_avg = sector_threat_samples ? dbn_l1_sum / sector_threat_samples : 0.0;
            const double r7_rmse = sector_threat_samples ? std::sqrt(r7_sq_sum / sector_threat_samples) : 0.0;
            const double dbn_rmse = sector_threat_samples ? std::sqrt(dbn_sq_sum / sector_threat_samples) : 0.0;
            const double post_acc = posture_samples ? static_cast<double>(posture_correct) / posture_samples : 0.0;
            const double post_bs = posture_samples ? posture_brier_sum / posture_samples : 0.0;

            out << "SUMMARY\t-1\t" << contact_samples << '\t' << std::fixed << std::setprecision(4) << r7_bs_avg
                << '\t' << nn_bs_avg << '\t' << dbn_bs_avg << '\t' << r7_l1_avg << '\t' << dbn_l1_avg << '\t'
                << post_acc << '\t' << post_bs << '\n';
            std::cout << "belief-eval-world (" << max_rounds << " rounds): contacts=" << contact_samples
                      << " Brier(R7=" << r7_bs_avg << ", DiffNoNeg=" << nn_bs_avg << ", DBN=" << dbn_bs_avg
                      << ") SectorL1(R7=" << r7_l1_avg << ", DBN=" << dbn_l1_avg << ") RMSE(R7=" << r7_rmse
                      << ", DBN=" << dbn_rmse << ") AllHiddenL1=" << total_hidden_l1 / std::max(1, total_hidden_sectors) << " PostureAcc=" << post_acc << " PostureBrier=" << post_bs << '\n';
            return 0;
        }
        if (mode == "symmetry-audit") {
            require(argc == 5, "symmetry-audit ASSETS SAVED-GAME OUTPUT-TSV");
            auto base = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                      catalog.definitions)
                            .state;
            require(base.position.city_industry, "symmetry-audit requires a city_industry theater save");

            // Inject non-zero defense_bonus on every country so any hidden AI defense-bonus cheat is immediately caught.
            for (auto& [cid, nat] : base.position.countries) {
                (void)cid;
                nat.defense_bonus = 0.25f;
            }
            int tiles_checked = 0;
            int defense_asym = 0;
            int post_hit_asym = 0;
            int attack_val_asym = 0;
            int cand_asym = 0;

            auto human_all = base.position;
            auto ai_all = base.position;
            for (auto& [cid, nat] : human_all.countries) {
                (void)cid;
                nat.ai_controlled = false;
            }
            for (auto& [cid, nat] : ai_all.countries) {
                (void)cid;
                nat.ai_controlled = true;
            }

            for (int tid = 0; tid < base.position.grid.tile_count(); ++tid) {
                const auto& cell = base.position.tiles[static_cast<std::size_t>(tid)];
                if (!cell.active || !cell.unit || !cell.force_country()) continue;
                ++tiles_checked;
                const float dr_h =
                    tile_defense_reduction(human_all, catalog.definitions, tid, ArmyCategory::infantry, false);
                const float dr_a =
                    tile_defense_reduction(ai_all, catalog.definitions, tid, ArmyCategory::infantry, false);
                if (std::fabs(dr_h - dr_a) > 1e-6f) ++defense_asym;

                for (int nb : base.position.grid.neighbors(tid)) {
                    if (nb < 0) continue;
                    const auto& ncell = base.position.tiles[static_cast<std::size_t>(nb)];
                    if (!ncell.unit || !ncell.force_country()) continue;
                    if (!countries_hostile(base.position, *ncell.force_country(), *cell.force_country())) continue;
                    const float ph_h = target_defense_reduction_after_hit(human_all, catalog.definitions, nb, tid,
                                                                          ArmyCategory::infantry, 30);
                    const float ph_a = target_defense_reduction_after_hit(ai_all, catalog.definitions, nb, tid,
                                                                          ArmyCategory::infantry, 30);
                    if (std::fabs(ph_h - ph_a) > 1e-6f) ++post_hit_asym;
                    const int av_h = ai_attack_value(human_all, catalog.definitions, nb, tid);
                    const int av_a = ai_attack_value(ai_all, catalog.definitions, nb, tid);
                    if (av_h != av_a) ++attack_val_asym;
                    const auto vis_n = compute_theater_visibility(human_all, catalog.definitions, *ncell.force_country());
                    const auto c_h = query_ai_candidates(human_all, catalog.definitions, *ncell.force_country(), nb,
                                                         base.bounds, AiCategory::tactical_move, true, vis_n);
                    const auto c_a = query_ai_candidates(ai_all, catalog.definitions, *ncell.force_country(), nb,
                                                         base.bounds, AiCategory::tactical_move, true, vis_n);
                    if (c_h != c_a) ++cand_asym;
                    break;
                }
            }

            const int total_asym = defense_asym + post_hit_asym + attack_val_asym + cand_asym;
            const bool audit_ok = (tiles_checked > 0 && total_asym == 0);
            const fs::path out_path(argv[4]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open symmetry-audit output");
            out << "tiles_checked\tdefense_asymmetry\tpost_hit_asymmetry\tattack_value_asymmetry\tcandidate_asymmetry\tstatus\n"
                << tiles_checked << '\t' << defense_asym << '\t' << post_hit_asym << '\t' << attack_val_asym << '\t'
                << cand_asym << '\t' << (audit_ok ? "PASS" : "FAIL") << '\n';
            std::cout << "symmetry-audit: tiles=" << tiles_checked << " defense_asym=" << defense_asym
                      << " post_hit_asym=" << post_hit_asym << " attack_val_asym=" << attack_val_asym
                      << " cand_asym=" << cand_asym << " -> " << (audit_ok ? "PASS" : "FAIL") << '\n';
            require(tiles_checked > 0, "symmetry-audit checked zero eligible tiles!");
            require(total_asym == 0, "symmetry-audit detected AI rule asymmetry under city_industry!");
            return 0;
        }
        if (mode == "compare-world-saves") {
            const bool camera_copy=argc==6 && std::string_view(argv[5])=="--camera-copy";
            const bool same_checkpoint = argc == 6 && std::string_view(argv[5]) == "--same-checkpoint";
            require(argc == 5 || camera_copy || same_checkpoint,"compare-world-saves assets before.ew4save after.ew4save [--camera-copy|--same-checkpoint]");
            const auto pack = text(assets/"content-id.txt");
            const auto before = persistence::decode_game_save(tools::read_file(argv[3]),pack,catalog.definitions);
            const auto after = persistence::decode_game_save(tools::read_file(argv[4]),pack,catalog.definitions);
            if (camera_copy) {
                require(after.generation==before.generation && after.viewport &&
                        after.viewport->scale==(before.viewport ? before.viewport->scale : 1),
                        "Camera copy lost its generation, viewport or zoom");
            } else if (same_checkpoint) {
                require(after.generation == before.generation && before.viewport == after.viewport,
                        "Replay checkpoints have different generations or cameras");
            } else require(after.generation > before.generation,"Expected a newly written resume generation");
            require(before.state == after.state,"World state, pending command or random stream changed on resume");
            std::cout << "Restored board, resources, theater orders, command queue and battle, platform and strategy random states match\n";
            return 0;
        }
        if (mode == "compare-world-command") {
            require(argc==8,"compare-world-command assets before.ew4save after.ew4save move|attack|reform|card source target-or-choice");
            const std::string action=argv[5];
            require(action=="move" || action=="attack" || action=="reform" || action=="card","Expected a settled player move, attack, reform or card purchase");
            const auto pack=text(assets/"content-id.txt");
            auto before=persistence::decode_game_save(tools::read_file(argv[3]),pack,catalog.definitions);
            const auto after=persistence::decode_game_save(tools::read_file(argv[4]),pack,catalog.definitions);
            require(after.generation>before.generation,"The command did not produce a committed generation");
            const int source=std::stoi(argv[6]), selection=std::stoi(argv[7]);
            if (action=="reform" || action=="card") apply(before.state,catalog.definitions,{action,source,source,selection});
            else apply(before.state,catalog.definitions,{action,source,selection});
            require(before.state==after.state,"Displayed command differs from its headless settlement");
            std::cout<<"Displayed "<<action<<" and headless command match, including complete state and battle, platform and strategy RNG streams\n";
            return 0;
        }
        if (mode == "stage0b-save-rng") {
            require(argc == 4,"stage0b-save-rng assets save");
            const auto saved = persistence::decode_game_save(tools::read_file(argv[3]),text(assets/"content-id.txt"),catalog.definitions);
            const auto row = tools::random_states(saved.state, PlatformRandom{});
            std::cout << row.substr(0,row.rfind('\t')) << '\n';
            return 0;
        }
        if (mode == "stage0b-replay") {
            require(argc >= 5,"stage0b-replay assets paired-recording new-directory [--cutoff step] [--stage0b-trace-dir dir] [--stop-after step] [--checkpoints] [--resume-from checkpoint]");
            const fs::path input_dir(argv[3]);
            tools::Stage0bOptions options;
            for (int i = 5; i < argc; ++i) {
                const std::string_view arg(argv[i]);
                if (arg == "--checkpoints") { options.checkpoints = true; continue; }
                require(i + 1 < argc,"Missing replay option value");
                const char* value = argv[++i];
                if (arg == "--stage0b-trace-dir") options.trace = value;
                else if (arg == "--resume-from") options.resume = value;
                else if (arg == "--cutoff" || arg == "--stop-after") {
                    const int n = read_decimal<int>(value,"Invalid replay step");
                    require(n > 0,"Expected positive replay step");
                    (arg == "--cutoff" ? options.cutoff : options.stop) = n;
                } else throw std::invalid_argument("Unknown stage0b option");
            }
            std::ifstream meta(input_dir/"experiment.tsv");
            std::string header,row,extra;
            require(std::getline(meta,header) && std::getline(meta,row) && !std::getline(meta,extra),"Invalid paired metadata");
            const std::vector<std::string> fields{"scenario","seat","seed","player_policy","enemy_policy","domination","steady","observation_rounds","content","tuning"};
            if (row.ends_with('\r')) row.pop_back();
            options.experiment = row;
            const auto cols = split_tsv_row(row);
            require(split_tsv_row(header) == fields && cols.size() == fields.size(),"Expected frozen paired experiment schema");
            const auto seed = read_decimal<std::uint32_t>(cols[2],"Invalid campaign seed");
            const int seat = read_decimal<int>(cols[1],"Invalid paired seat");
            const int rounds = read_decimal<int>(cols[7],"Invalid paired rounds");
            const auto changes = tools::apply_balance_trial(catalog.definitions,cols[9]);
            const auto save = options.resume.empty() ? input_dir/"initial.ew4save" : options.resume/"game.ew4save";
            auto saved = persistence::decode_game_save(tools::read_file(save),text(assets/"content-id.txt"),catalog.definitions);
            require((saved.format_version == 28 || saved.format_version == persistence::current_game_format) &&
                    saved.state.content_id == cols[8] &&
                    saved.state.position.countries.contains(seat) && !saved.state.position.countries.at(seat).ai_controlled &&
                    cols[0] == world_map_of(saved.state) && cols[5] == "1" && cols[6] == "1" && rounds > 0,
                    "Stage0b recording identity differs");
            play_duel(std::move(saved.state),catalog,cols[0],seed,seed,read_policy(cols[3]),read_policy(cols[4]),
                      argv[4],rounds,cols[9],changes,&options);
            return 0;
        }
        if (mode == "replay-observation") {
            require(argc == 4 || (argc == 7 && std::string_view(argv[4]) == "--before-step" && *argv[6]),
                    "replay-observation assets experiment-directory [--before-step step new-directory]");
            int before_step = 0;
            if (argc == 7) {
                std::size_t parsed = 0;
                before_step = std::stoi(argv[5],&parsed);
                require(parsed == std::string_view(argv[5]).size(),"Invalid checkpoint step");
            }
            replay_observation(assets,catalog,argv[3],before_step,argc == 7 ? argv[6] : "");
            return 0;
        }
        if (mode == "resume-world") {
            require(argc == 9 || argc == 10,
                    "resume-world assets save advisor-seed player-policy enemy-policy additional-rounds new-directory [trial]");
            const fs::path save_path(argv[3]);
            auto game = persistence::decode_game_save(tools::read_file(save_path),text(assets/"content-id.txt"),catalog.definitions).state;
            const auto advisor_seed = read_decimal<std::uint32_t>(argv[4], "Invalid uint32 advisor seed");
            const int rounds = read_decimal<int>(argv[7], "Invalid additional round count");
            require(!game.battle.command_centers.empty() && !game.battle.player_won &&
                    rounds > 0 && rounds <= game.battle.round_limit,"Expected a live world save, uint32 advisor seed and a valid round count");
            const std::string tuning = argc == 10 ? argv[9] : "standard";
            const auto changes = tools::apply_balance_trial(catalog.definitions, tuning);
            const char* resumed_scenario = world_map_of(game);
            const auto campaign_seed = recover_initial_campaign_seed(game);
            const int last_round = std::min(game.battle.round_limit,game.battle.round + rounds - 1);
            play_duel(std::move(game),catalog,resumed_scenario,campaign_seed,advisor_seed,
                      read_policy(argv[5]),read_policy(argv[6]),argv[8],last_round,tuning,changes);
            return 0;
        }
        if (mode == "observe") {
            require(argc == 12 || argc == 13, "observe assets scenario country seed player-policy enemy-policy rules objectives|domination rounds new-directory [parameter=percent]");
            const std::string victory = argv[9];
            require(victory == "objectives" || victory == "domination", "Unknown victory mode");
            const auto seed = read_decimal<std::uint32_t>(argv[5], "Invalid uint32 seed");
            const int limit = read_decimal<int>(argv[10], "Invalid round count");
            require(limit >= 1, "Expected positive round count");
            const std::string tuning = argc == 13 ? argv[12] : "standard";
            const auto changes = tools::apply_balance_trial(catalog.definitions,tuning);
            duel(assets,catalog,argv[3],read_decimal<int>(argv[4], "Invalid country"),seed,read_policy(argv[6]),
                 read_policy(argv[7]),read_ruleset(argv[8]),victory=="domination",argv[11],limit,tuning,changes);
            return 0;
        }
        if (mode == "duel") {
            require(argc >= 8 && argc <= 10, "Expected scenario, country, seed, both AI policies, optional classic/steady rules and optional domination");
            const auto edition = argc >= 9 ? read_ruleset(argv[8]) : BattleRuleset::steady;
            const bool world_domination = argc == 10;
            if (world_domination) require(std::string_view(argv[9]) == "domination", "Use domination for full-world conquest");
            const auto seed = std::stoull(argv[5]);
            require(seed <= UINT32_MAX, "Duel seed must fit uint32");
            duel(assets, catalog, argv[3], std::stoi(argv[4]), static_cast<std::uint32_t>(seed),
                 read_policy(argv[6]), read_policy(argv[7]), edition, world_domination);
            return 0;
        }
        const bool verify = mode == "verify-prefix" || mode == "verify-resumed";
        const auto open_career = [&](const char* path) {
            auto saved = persistence::decode_career_save(tools::read_file(path), text(assets / "content-id.txt"),
                text(assets / "profile-content-id.txt"), catalog.definitions);
            if (saved.state.battle && (mode == "replay" || verify)) {
                auto& source = *saved.state.battle;
                const int rules_argument = verify ? 6 : 7;
                if (argc > rules_argument)
                    source.position.ruleset = offline_battle_rules(source.battle.game_mode, read_ruleset(argv[rules_argument]));
                else if (saved.format_version < 15)
                    source.position.ruleset = BattleRuleset::classic; // Existing historical traces predate changed rules.
            }
            return std::move(saved.state);
        };
        auto career = open_career(argv[3]);
        require(career.battle.has_value(), "Current battle required");
        auto &game = *career.battle;
        const auto &defs = catalog.definitions;
        std::istringstream campaign_input(text(assets / "campaigns.txt"));
        const auto campaigns = runtime::read_campaign_catalog(campaign_input, text(assets / "campaign-content-id.txt"));
        std::istringstream conquest_input(text(assets / "conquests.txt"));
        const auto conquests = runtime::read_conquest_catalog(conquest_input, text(assets / "conquest-content-id.txt"));
        const auto settle = [&] {
            runtime::settle_campaign_battle(career, campaigns);
            runtime::settle_conquest_battle(career, conquests);
        };
        if (!game.item_shops || std::any_of(game.position.countries.begin(), game.position.countries.end(),
                        [](const auto &entry) { return !entry.second.initial_commanders; })) {
            // Match Android's existing old-save preparation using the frozen
            // scenario identity. Never infer the initial roster from survivors.
            const auto suffix = career.battle_slot.find(".btl");
            require(suffix != std::string::npos && career.battle_slot.find_first_of("/\\") == std::string::npos,
                    "Old career lacks a verifiable initial scenario");
            const auto initial = reference::read_battle_data(
                tools::read_file(assets/career.battle_slot.substr(0, suffix+4)), reference::PayloadKind::scenario);
            const auto world = reference::read_world_map(
                tools::read_file(assets / reference::classic_world_map_filename(initial.header.map_id())));
            runtime::restore_initial_battle_content(game, initial, world, catalog);
        }
        std::set<int> ignored;
        if (mode == "start" && argc == 8) {
            // A planning-only copy of the normal Android new-game transaction.
            // Production unlock checks and career transfer remain authoritative.
            const std::string name = argv[4];
            const fs::path output = argv[7];
            require(!fs::exists(output), "New-game planning output must be new");
            const bool campaign = campaigns.scenarios.contains(name);
            require(campaign || conquests.scenarios.contains(name), "Normal catalog scenario required");
            const auto seed = std::stoull(argv[6]);
            require(seed <= UINT32_MAX, "Seed must fit uint32");
            const auto battle = reference::read_battle_data(tools::read_file(assets / name),
                                                            reference::PayloadKind::scenario);
            const auto world = reference::read_world_map(
                tools::read_file(assets / reference::classic_world_map_filename(battle.header.map_id())));
            const runtime::CampaignTechnologyLevels *technology = nullptr;
            if (campaign && career.technology)
                technology = &career.technology->levels.at(campaigns.scenarios.at(name).line);
            auto next = runtime::new_game(battle, world, catalog, career.content_id, campaign ? 1 : 2,
                                          std::stoi(argv[5]), static_cast<std::uint32_t>(seed), technology);
            settle();
            const auto slot = name + "-host-plan-" + std::to_string(seed);
            if (campaign) runtime::start_campaign_battle(career, std::move(next), slot, campaigns, name);
            else runtime::start_conquest_battle(career, std::move(next), slot, conquests, name);
            runtime::prepare_battle_entry_random(*career.battle);
            runtime::select_battle_music(*career.battle);
            const auto bytes = persistence::encode_career_save(career, 1, defs);
            std::ofstream file(output, std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            require(bool(file), "Cannot write new-game planning copy");
            std::cout << "Host-only normal start: " << name << "; not an Android menu or playthrough result\n";
            return 0;
        }
        if (mode == "replay" && argc >= 6 && argc <= 8) {
            // Reconstruct the actions actually accepted by the UI. The result
            // stays on the host and must never replace the installed career.
            // Historical transcripts predate the selectable tactics setting.
            const auto policy = argc >= 7 ? read_policy(argv[6]) : AiPolicy::classic;
            const fs::path output = argv[5];
            require(!fs::exists(output), "Replay output must be new");
            std::ifstream actions(argv[4]);
            require(bool(actions), "Cannot read action trace");
            std::string line;
            require(bool(std::getline(actions, line)), "Action trace needs a header");
            const auto finish_computers = [&] {
                for (int tick = 0; !game.battle.player_won && game.turn.prompt == TurnPrompt::none; ++tick) {
                    require(tick < 10000, "Replay AI did not reach a player or prompt");
                    if (runtime::present_country_elimination(game) ||
                        !computer_turn(game.position, game.turn.current_country)) break;
                    computer_step(game, defs, policy);
                }
            };
            int count = 0;
            while (std::getline(actions, line)) {
                if (line.empty()) continue;
                finish_computers();
                std::istringstream row(line);
                int step = 0, round = 0, country = -1;
                Advice action;
                require(bool(row >> step >> round >> country >> action.kind), "Malformed trace row");
                require(game.battle.round == round && game.turn.current_country == country,
                        "Trace round or country differs from replay");
                if (action.kind == "elimination") {
                    require(game.turn.prompt == TurnPrompt::country_eliminated,
                            "Trace country elimination was not produced by the current state");
                } else if (action.kind == "ack") {
                    require(game.turn.prompt != TurnPrompt::none, "Trace acknowledges no prompt");
                    acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
                } else {
                    require(!game.battle.player_won && game.turn.prompt == TurnPrompt::none &&
                            !computer_turn(game.position, country),
                            "Trace action requires an active human turn");
                    require(bool(row >> action.source >> action.target >> action.card >> action.offer),
                            "Trace action lacks arguments");
                    apply(game, defs, action);
                }
                ++count;
            }
            finish_computers();
            settle();
            const auto bytes = persistence::encode_career_save(career, 1, defs);
            std::ofstream file(output, std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            require(bool(file), "Cannot write replay checkpoint");
            std::cout << "Host-only replay: " << count << " actions, round " << game.battle.round << '\n';
            return 0;
        }
        if (verify && argc >= 5 && argc <= 7) {
            const auto policy = argc >= 6 ? read_policy(argv[5]) : AiPolicy::classic;
            const auto actual = open_career(argv[4]);
            require(actual.battle.has_value(), "Continuation requires a saved battle");
            if (mode == "verify-prefix")
                advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random,
                                    &game.strategy_random);
            else {
                // Match cold initialization and nativeResume for older careers:
                // academy initialization also consumes the shared random stream.
                runtime::initialize_campaign_progress(career, campaigns);
                std::istringstream items(text(assets / "items.txt"));
                runtime::initialize_item_inventory(career,
                    runtime::read_item_catalog(items, text(assets / "item-content-id.txt")));
                runtime::initialize_conquest_progress(career, conquests);
                std::istringstream academy(text(assets / "academy.txt"));
                runtime::initialize_academy(career,
                    runtime::read_academy_catalog(academy, text(assets / "academy-content-id.txt")));
                std::istringstream technology(text(assets / "technology.txt"));
                runtime::initialize_campaign_technology(career,
                    runtime::read_campaign_technology(technology, text(assets / "technology-content-id.txt")));
                runtime::synchronize_campaign_technology(career, campaigns);
                settle();
                runtime::prepare_battle_entry_random(game);
                runtime::restore_battle_entry_units(game, defs);
                runtime::select_battle_music(game);
            }
            for (int tick = 0; tick <= 10000; ++tick) {
                settle();
                if (career == actual) {
                    std::cout << "Complete career matches " << mode << " after " << tick << " AI ticks\n";
                    return 0;
                }
                if (game.battle.player_won || game.turn.prompt != TurnPrompt::none ||
                    !computer_turn(game.position, game.turn.current_country)) break;
                computer_step(game, defs, policy);
            }
            auto expected_profile = career;
            auto actual_profile = actual;
            expected_profile.battle.reset();
            actual_profile.battle.reset();
            std::cerr << "Continuation mismatch: profile=" << (expected_profile == actual_profile)
                      << " campaign=" << (career.campaign == actual.campaign)
                      << " inventory=" << (career.inventory == actual.inventory)
                      << " conquest=" << (career.conquest == actual.conquest)
                      << " academy=" << (career.academy == actual.academy)
                      << " technology=" << (career.technology == actual.technology)
                      << " position=" << (game.position == actual.battle->position)
                      << " battle=" << (game.battle == actual.battle->battle)
                      << " turn=" << (game.turn == actual.battle->turn)
                      << " headquarters=" << (game.headquarters == actual.battle->headquarters)
                      << " ai=" << (game.ai == actual.battle->ai)
                      << " battle_rng=" << (game.battle_random.state() == actual.battle->battle_random.state())
                      << " platform_rng=" << (game.platform_random.state() == actual.battle->platform_random.state())
                      << " strategy_rng=" << (game.strategy_random.state() == actual.battle->strategy_random.state()) << '\n';
            throw std::runtime_error("Career is not the expected AI continuation");
        }
        if (mode == "inspect") {
            std::cout << "country\tname\tgroup\tai\tterritory\tunits\tstrength\twarning\n";
            for (const auto &[id, country] : game.position.countries) {
                int units = 0, strength = 0;
                for (int tile : country.territory_order)
                    if (const auto &unit = game.position.tiles.at(tile).unit) {
                        ++units;
                        strength += unit->strength;
                    }
                std::cout << id << '\t' << country.name << '\t' << country.relationship_group << '\t'
                          << country.ai_controlled << '\t' << country.territory_order.size() << '\t'
                          << units << '\t' << strength << '\t' << country.capture_warning_issued << '\n';
            }
            return 0;
        }
        if (mode == "advise") {
            require(!game.battle.player_won && game.turn.prompt == TurnPrompt::none &&
                    !computer_turn(game.position, game.turn.current_country),
                    "Advice requires an active human turn without a prompt");
            for (int i = 4; i < argc; ++i) ignored.insert(std::stoi(argv[i]));
            const auto advice = advise(game, defs, ignored);
            print_advice(advice, ignored);
            return 0;
        }
        require(mode == "forecast" && (argc == 6 || ((argc == 7 || argc == 8) && std::string(argv[6]) == "lean")),
                "Invalid forecast arguments; optional lean [advisor-seed|passive] varies only human command advice");
        const bool every_round_checkpoint = argc == 6;
        const bool passive_player = argc == 8 && std::string(argv[7]) == "passive";
        std::optional<PlatformRandom> advisor_random;
        std::optional<std::uint32_t> advisor_seed;
        if (argc == 8 && !passive_player) {
            const auto seed = std::stoull(argv[7]);
            require(seed <= UINT32_MAX, "Advisor seed must fit uint32");
            advisor_seed = static_cast<std::uint32_t>(seed);
            advisor_random.emplace(*advisor_seed);
        }
        const fs::path output = argv[4];
        require(!fs::exists(output), "Forecast output must be new");
        const int max_round = std::stoi(argv[5]);
        fs::create_directories(output);
        if (advisor_seed || passive_player) {
            std::ofstream policy(output / "advice-policy.txt");
            if (passive_player) policy << "Human commands: end turn without orders";
            else policy << "Human-command advisor seed " << *advisor_seed;
            policy << "; actual game and enemy random streams unchanged\n";
            require(bool(policy), "Cannot record human advice policy");
        }
        std::ofstream trace(output / "actions.tsv");
        trace << "step\tround\tcountry\tkind\tsource\ttarget\tcard\toffer\n";
        std::uint64_t generation = 0;
        int previous_round = -1;
        int previous_player_round = -1;
        const auto save = [&](std::string name) {
            const auto bytes = persistence::encode_career_save(career, ++generation, defs);
            require(persistence::decode_career_save(bytes, career.content_id, career.profile_content_id,
                                                   defs).state == career, "Forecast save roundtrip differs");
            std::ofstream file(output / (name + ".ew4save"), std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            require(bool(file), "Cannot write forecast checkpoint");
        };
        if (!every_round_checkpoint) save("initial");
        for (int step = 0; step < 1000000; ++step) {
            if (game.battle.round != previous_round) {
                previous_round = game.battle.round;
                if (every_round_checkpoint) save("round-" + std::to_string(previous_round));
                std::cout << "Forecast round " << previous_round << " step " << step << std::endl;
            }
            if (game.battle.player_won || game.battle.round > max_round) break;
            if (game.turn.prompt == TurnPrompt::round_notice &&
                !computer_turn(game.position, game.turn.current_country) &&
                previous_player_round != game.battle.round) {
                previous_player_round = game.battle.round;
                if (every_round_checkpoint) save("player-round-" + std::to_string(previous_player_round));
            }
            if (game.turn.prompt != TurnPrompt::none) {
                trace << step << '\t' << game.battle.round << '\t' << game.turn.current_country << "\tack\n";
                acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
            } else if (runtime::present_country_elimination(game)) {
                trace << step << '\t' << game.battle.round << '\t' << game.turn.current_country << "\telimination\n";
            } else if (!computer_turn(game.position, game.turn.current_country)) {
                const auto advice = passive_player ? Advice{} :
                    advise(game, defs, ignored, advisor_random ? &*advisor_random : nullptr);
                trace << step << '\t' << game.battle.round << '\t' << game.turn.current_country << '\t'
                      << advice.kind << '\t' << advice.source << '\t' << advice.target << '\t'
                      << advice.card << '\t' << advice.offer << '\n';
                apply(game, defs, advice);
                if (advice.kind == "end") ignored.clear();
            } else {
                computer_step(game, defs);
            }
        }
        settle();
        save("final");
        std::cout << "Forecast only: round " << game.battle.round << " result "
                  << (game.battle.player_won ? (*game.battle.player_won ? "won" : "lost") : "unfinished")
                  << "; not Android playthrough evidence\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
