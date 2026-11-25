#include "content/combat_catalog.hpp"
#include "content/scenario_map.hpp"
#include "file_bytes.hpp"
#include "duel_record.hpp"
#include "joint_execution_record.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_plan.hpp"
#include "rules/ai_strategy.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/battle_turn.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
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
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>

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
              AiPolicy policy = AiPolicy::enhanced, FrontOrder* prior_order = nullptr) {
    auto planning = state;
    // Optional variation belongs only to the human command search. The actual
    // battle, combat random stream and enemy planner retain their saved state.
    if (advisor_random) planning.platform_random = *advisor_random;
    const auto finish = [&](Advice answer) {
        if (advisor_random) *advisor_random = planning.platform_random;
        return answer;
    };
    const int country = planning.turn.current_country;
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
                                        plan->intermediate).purchased)
                plan = plan_ai_unit(planning.position, defs, country, planning.bounds,
                                    planning.platform_random, policy == AiPolicy::enhanced && !planning.battle.command_centers.empty());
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
void apply(runtime::GameState &game, const CombatDefinitions &defs, const Advice &advice) {
    if (game.position.player_sector >= 0)
        require(!computer_turn(game.position, game.turn.current_country) && !game.ai.submitted &&
                !game.battle.player_won && game.turn.prompt == TurnPrompt::none,
                "Player command outside the commander's turn");
    if (advice.kind == "move") {
        const auto result = execute_movement(game.position, defs, game.turn.current_country,
            advice.source, advice.target, game.battle, game.battle_random, game.platform_random, false, &game.headquarters);
        require(result.status == MovementStatus::applied, "Forecast move rejected");
        runtime::present_action_dialogue(game, defs, result);
    } else if (advice.kind == "attack") {
        const auto result = execute_attack(game.position, defs,
            {game.turn.current_country, advice.source, advice.target, false}, game.battle,
            game.headquarters, game.battle_random, game.platform_random);
        require(result.status == AttackStatus::applied, "Forecast attack rejected");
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

void play_duel(runtime::GameState game, const content::CombatCatalog& catalog, const std::string& scenario,
               std::uint32_t advisor_seed, AiPolicy human_policy, AiPolicy opposition, const fs::path& directory,
               int limit, const std::string& tuning, const std::string& changes) {
    const auto human = std::find_if(game.position.countries.begin(), game.position.countries.end(),
        [](const auto& entry) { return !entry.second.ai_controlled; });
    require(human != game.position.countries.end(), "Duel needs one playable country");
    const int friendly_group = human->second.relationship_group;
    PlatformRandom advisor(advisor_seed);
    FrontOrder advisor_order;
    std::set<int> ignored;
    std::optional<tools::DuelRecord> record;
    if (!directory.empty()) {
        record.emplace(directory, scenario, human->first, advisor_seed,
                       human_policy == AiPolicy::local ? "local" : human_policy == AiPolicy::enhanced ? "enhanced" : "classic",
                       opposition == AiPolicy::local ? "local" : opposition == AiPolicy::enhanced ? "enhanced" : "classic",
                       content::world_scenario(scenario) && game.battle.victory_mode != 0,
                       game.position.ruleset == BattleRuleset::steady, limit, game.content_id, tuning, changes);
        record->checkpoint(game,catalog.definitions,"initial.ew4save");
        record->snapshot(game,catalog.definitions);
    }
    int steps = 0, round_start_step = 0, observed_round = game.battle.round;
    try {
    while (!game.battle.player_won && (!record || game.battle.round <= limit)) {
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
            const auto tick = runtime::advance_computer_play(game, catalog.definitions,
                current.relationship_group == friendly_group ? human_policy : opposition);
            if (record) {
                record->timed(planning,start);
                if (tick.action) {
                    const auto& c = tick.action->command;
                    if (c.kind == AiCommandKind::move || c.kind == AiCommandKind::attack || c.kind == AiCommandKind::steady_attack)
                        record->observe_cities(game,steps);
                    record->command(steps,game.battle.round,c.country,std::to_string(static_cast<int>(c.kind)),
                                    c.source,c.target,c.card,c.offer);
                }
            }
        } else {
            const auto action = advise(game, catalog.definitions, ignored, &advisor, human_policy, &advisor_order);
            if (record) record->command(steps,game.battle.round,game.turn.current_country,action.kind,
                                        action.source,action.target,action.card,action.offer);
            apply(game, catalog.definitions, action);
            if (record && (action.kind == "move" || action.kind == "attack")) record->observe_cities(game,steps);
            if (action.kind == "end") ignored.clear();
        }
        if (record) record->observe_recruitment(acting_country,next_identity,game.position.next_unit_identity);
    }
    } catch (const std::exception& error) {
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
        record->country_boundary(game.battle.round,-1,steps);
        record->finish_round(observed_round);
        record->snapshot(game,catalog.definitions,&advisor_order);
        record->checkpoint(game,catalog.definitions,"final.ew4save");
        record->complete(steps);
    }
    std::cout << "{\"player_won\":" << (game.battle.player_won ? (*game.battle.player_won ? "true" : "false") : "null")
              << ",\"round\":" << game.battle.round << ",\"steps\":" << steps << "}\n";
}
void duel(const fs::path& assets, const content::CombatCatalog& catalog, const std::string& scenario,
          int human_country, std::uint32_t seed, AiPolicy human_policy, AiPolicy opposition, BattleRuleset ruleset,
          bool world_domination, const fs::path& directory = {}, int limit = 0,
          const std::string& tuning = "standard", const std::string& changes = {}) {
    auto game = start_duel(assets,catalog,scenario,human_country,seed,ruleset,world_domination);
    play_duel(std::move(game),catalog,scenario,seed,human_policy,opposition,directory,limit,tuning,changes);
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

// Replay committed human commands from the initial save. The enemy planner must
// independently reproduce each command and all saved random states.
void replay_observation(const fs::path& assets, content::CombatCatalog& catalog, const fs::path& folder,
                        int before_step, const fs::path& output) {
    const auto pack = text(assets/"content-id.txt");
    auto& defs = catalog.definitions;
    std::ifstream meta(folder/"experiment.tsv"), actions(folder/"commands.tsv");
    std::string header, scenario, home, away;
    unsigned seed;
    int seat;
    require(bool(std::getline(meta,header)) && bool(meta>>scenario>>seat>>seed>>home>>away),"Invalid experiment");
    const auto home_policy = read_policy(home), away_policy = read_policy(away);
    int domination,steady,limit;
    std::string content,tuning = "standard";
    require(bool(meta >> domination >> steady >> limit >> content) && content==pack,"Experiment content differs");
    if (header.ends_with("\ttuning")) require(bool(meta >> tuning),"Missing experiment parameter");
    const auto changes = tools::apply_balance_trial(defs,tuning);
    if (!changes.empty() || fs::exists(folder/"catalog-changes.tsv"))
        require(changes==text(folder/"catalog-changes.tsv"),"Source or candidate catalog values differ");
    auto game = persistence::decode_game_save(tools::read_file(folder/"initial.ew4save"),pack,defs).state;
    const auto expected = persistence::decode_game_save(tools::read_file(folder/"final.ew4save"),pack,defs).state;
    const int side = game.position.countries.at(seat).relationship_group;
    require(bool(std::getline(actions,header)), "Missing command log");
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
    for (int i=1; i<=total; ++i) {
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
            require(recorded,"Missing player command");
            apply(game,defs,command);
        }
        if (recorded) has = next();
    }
    require(!has && game==expected,"Replayed authoritative state or random streams differ");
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
    bool first = true;
    for (const auto& d : dirs) {
        for (const auto rid : d.assigned_reserves) {
            if (!first) reserve_pos << ';';
            first = false;
            int found_tile = -1;
            int strength = 0;
            for (const int t : nation.territory_order) {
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
        if (mode == "joint-trace") {
            require(argc >= 6 && argc <= 8,
                    "joint-trace ASSETS SAVED-GAME COUNTRY OUTPUT-TSV [MAX-CANDIDATES [NODE-BUDGET]]");
            const auto saved = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                             catalog.definitions);
            const int target_country = std::stoi(argv[4]);
            JointSearchConfig cfg{};
            if (argc >= 7) cfg.max_candidates = std::stoi(argv[6]);
            if (argc >= 8) cfg.max_node_budget = std::stoi(argv[7]);
            const auto eval = evaluate_theater_joint_tree(saved.state.position, catalog.definitions, saved.state.battle,
                                                          target_country, cfg);
            const fs::path out_path(argv[5]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open joint-trace output");
            write_joint_header(out);
            write_joint_trace_rows(out, saved.state.position, eval, "snapshot_eval");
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
                << "\tchosen_legacy\tchosen_calibrated\treal_cities_delta\treal_key_delta\treal_own_str_delta"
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
                const int ply1_score = cand.base_score - cand.switch_penalty;
                auto sim = fork_state;
                auto& nat = sim.position.countries.at(target_country);
                nat.observed_contacts = cal_eval.contacts;
                nat.theater_directives.clear();
                const TheaterDirective* lead = nullptr;
                for (const auto& d : cand.directives) {
                    auto copy = d;
                    copy.reviewed_round = start_round;
                    copy.committed_round = start_round;
                    auto [it, ok] = nat.theater_directives.emplace(copy.sector, std::move(copy));
                    (void)ok;
                    if (!lead || it->second.priority > lead->priority) lead = &it->second;
                }
                if (lead) {
                    nat.front.mission = lead->mission;
                    nat.front.target = lead->target;
                    nat.front.sector = lead->target < 0 ? -1 : lead->sector;
                    nat.front.issued_round = start_round;
                    nat.front.reviewed_round = start_round;
                    nat.front.expedition_ship = 0;
                    nat.front.expedition_transport = 0;
                    nat.front.reserve_city = -1;
                    nat.front.reserve_unit = 0;
                }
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
                    << (leg_eval.chosen_candidate_id == cand.id ? 1 : 0) << '\t'
                    << (cal_eval.chosen_candidate_id == cand.id ? 1 : 0) << '\t'
                    << cd << '\t' << kd << '\t' << osd << '\t' << fsl << '\t' << iso1 << '\t' << utility << '\n';
            }
            return 0;
        }
        if (mode == "fog-audit-world") {
            require(argc == 6, "fog-audit-world ASSETS SAVED-GAME COUNTRY OUTPUT-TSV");
            const auto base_game = persistence::decode_game_save(tools::read_file(argv[3]), text(assets / "content-id.txt"),
                                                                 catalog.definitions)
                                       .state;
            const int country = std::stoi(argv[4]);
            require(base_game.position.city_industry && base_game.position.countries.contains(country),
                    "Expected theater mode save and valid country");
            const auto visible = compute_theater_visibility(base_game.position, catalog.definitions, country);
            int hidden_enemy_units = 0;
            int hidden_open_units = 0;
            for (const auto& [oid, other] : base_game.position.countries) {
                (void)other;
                if (oid == country || !countries_hostile(base_game.position, country, oid)) continue;
                for (int tid : territory_and_posts(base_game.position, oid)) {
                    const auto& cell = base_game.position.tiles[tid];
                    if (!cell.unit || cell.force_country() != oid) continue;
                    if (!is_enemy_unit_known_at(base_game.position, country, visible, tid)) {
                        ++hidden_enemy_units;
                        if (!cell.construction) ++hidden_open_units;
                    }
                }
            }

            // Build 3 counterfactual hidden-world states that leave visible tiles & observed_contacts 100% identical:
            // P1: Rescale all unobserved enemy unit strengths to 1 HP.
            auto p1 = base_game;
            // P2: Erase all unobserved open-field enemy units (!construction).
            auto p2 = base_game;
            // P3: Inject unobserved 300-HP phantom enemy units on empty unobserved enemy tiles.
            auto p3 = base_game;
            int injected_units = 0;
            for (auto& [oid, other] : p1.position.countries) {
                (void)other;
                if (oid == country || !countries_hostile(p1.position, country, oid)) continue;
                for (int tid : p1.position.countries.at(oid).territory_order) {
                    if (is_enemy_unit_known_at(base_game.position, country, visible, tid)) continue;
                    if (p1.position.tiles[tid].unit && p1.position.tiles[tid].force_country() == oid) {
                        p1.position.tiles[tid].unit->strength = 1;
                    }
                    if (!p2.position.tiles[tid].construction && p2.position.tiles[tid].unit &&
                        p2.position.tiles[tid].force_country() == oid) {
                        p2.position.tiles[tid].unit.reset();
                    }
                    if (injected_units < 8 && !p3.position.tiles[tid].unit && p3.position.tiles[tid].active &&
                        p3.position.tiles[tid].fire == 0 && p3.position.tiles[tid].terrain_id == 0) {
                        CombatUnitSnapshot phantom{};
                        phantom.definition_index = 0;
                        phantom.strength = 300;
                        phantom.maximum_strength = 300;
                        phantom.movement = 8;
                        phantom.identity = allocate_unit_identity(p3.position);
                        phantom.command_sector = site_sector(p3.position, tid);
                        p3.position.tiles[tid].unit = phantom;
                        ++injected_units;
                    }
                }
            }

            auto check_all_layers = [&](const char* label, const runtime::GameState& alt) {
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

                // Layer 1b: National Joint Tree
                const auto jt_base =
                    evaluate_theater_joint_tree(base_game.position, catalog.definitions, base_game.battle, country);
                const auto jt_alt =
                    evaluate_theater_joint_tree(alt.position, catalog.definitions, alt.battle, country);
                require(jt_base.summaries == jt_alt.summaries && jt_base.candidates == jt_alt.candidates &&
                            jt_base.chosen_candidate_id == jt_alt.chosen_candidate_id &&
                            jt_base.contacts == jt_alt.contacts,
                        (std::string("National joint tree leaked unobserved enemy info under ") + label).c_str());

                // Layer 2: Theater Operational Front & Recruitment
                auto f_base = base_game;
                auto f_alt = alt;
                review_front(f_base.position, catalog.definitions, f_base.battle, country);
                review_front(f_alt.position, catalog.definitions, f_alt.battle, country);
                require(f_base.position.countries.at(country).front == f_alt.position.countries.at(country).front,
                        (std::string("Theater review_front leaked unobserved enemy info under ") + label).c_str());
                if (f_base.position.player_sector >= 0) {
                    const auto ps_b = plan_player_sector_front(base_game.position, catalog.definitions, base_game.battle, country);
                    const auto ps_a = plan_player_sector_front(alt.position, catalog.definitions, alt.battle, country);
                    require(ps_b == ps_a,
                            (std::string("Theater plan_player_sector_front leaked unobserved enemy info under ") + label).c_str());
                }
                const auto rec_b = front_recruitment(f_base.position, catalog.definitions, country,
                                                     f_base.position.countries.at(country).front);
                const auto rec_a = front_recruitment(f_alt.position, catalog.definitions, country,
                                                     f_alt.position.countries.at(country).front);
                require(rec_b == rec_a,
                        (std::string("Theater front_recruitment leaked unobserved enemy info under ") + label).c_str());

                // Layer 3: Tactical & Strategic Unit Action
                auto u_rng_b = base_game.platform_random;
                auto u_rng_a = alt.platform_random;
                const auto act_b = plan_ai_action(f_base.position, catalog.definitions, f_base.battle, country,
                                                  f_base.bounds, u_rng_b, AiPolicy::enhanced);
                const auto act_a = plan_ai_action(f_alt.position, catalog.definitions, f_alt.battle, country,
                                                  f_alt.bounds, u_rng_a, AiPolicy::enhanced);
                require(act_b == act_a,
                        (std::string("Unit plan_ai_action leaked unobserved enemy info under ") + label).c_str());
            };

            check_all_layers("P1_rescale_strength_to_1", p1);
            check_all_layers("P2_erase_unobserved_open_armies", p2);
            check_all_layers("P3_inject_phantom_300hp_armies", p3);

            const fs::path out_path(argv[5]);
            if (out_path.has_parent_path()) fs::create_directories(out_path.parent_path());
            std::ofstream out(out_path);
            require(bool(out), "Cannot open fog-audit-world output");
            out << "country\tround\thidden_enemy_units\thidden_open_units\tinjected_phantom_units"
                << "\tdiplomacy_invariant\tjoint_tree_invariant\ttheater_front_invariant\tunit_action_invariant\n"
                << country << '\t' << base_game.battle.round << '\t' << hidden_enemy_units << '\t'
                << hidden_open_units << '\t' << injected_units << "\tPASS\tPASS\tPASS\tPASS\n";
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
            require(argc == 9,"resume-world assets save advisor-seed player-policy enemy-policy additional-rounds new-directory");
            auto game = persistence::decode_game_save(tools::read_file(argv[3]),text(assets/"content-id.txt"),catalog.definitions).state;
            const auto seed = std::stoull(argv[4]);
            const int rounds = std::stoi(argv[7]);
            require(!game.battle.command_centers.empty() && !game.battle.player_won && seed <= UINT32_MAX &&
                    rounds > 0 && rounds <= game.battle.round_limit,"Expected a live world save, uint32 advisor seed and a valid round count");
            const int last_round = std::min(game.battle.round_limit,game.battle.round + rounds - 1);
            play_duel(std::move(game),catalog,content::world_conquest_file,static_cast<std::uint32_t>(seed),
                      read_policy(argv[5]),read_policy(argv[6]),argv[8],last_round,"standard",{});
            return 0;
        }
        if (mode == "observe") {
            require(argc == 12 || argc == 13, "observe assets scenario country seed player-policy enemy-policy rules objectives|domination rounds new-directory [parameter=percent]");
            const std::string victory = argv[9];
            require(victory == "objectives" || victory == "domination", "Unknown victory mode");
            const auto seed = std::stoull(argv[5]);
            const int limit = std::stoi(argv[10]);
            require(seed <= UINT32_MAX && limit >= 1, "Expected uint32 seed and positive round count");
            const std::string tuning = argc == 13 ? argv[12] : "standard";
            const auto changes = tools::apply_balance_trial(catalog.definitions,tuning);
            duel(assets,catalog,argv[3],std::stoi(argv[4]),static_cast<std::uint32_t>(seed),read_policy(argv[6]),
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
