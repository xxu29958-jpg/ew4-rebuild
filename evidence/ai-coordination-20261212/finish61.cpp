// Reconstruct the last pre-handoff checkpoint from the selected V29 seats.
// No new campaigns. Only the requested prefix is executed and logged.
#include "rules/decision_observer.hpp"
#include <chrono>
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_execution.hpp"
#include "rules/theater_joint_tree.hpp"
#include <type_traits>
#include "rules/ai_plan.hpp"
#include "rules/card_action.hpp"
#include "rules/city_simulation.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/trade.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
std::string read_text(const fs::path& file) {
    const auto data = tools::read_file(file);
    return {reinterpret_cast<const char*>(data.data()),data.size()};
}
std::string streams(const runtime::GameState& w) {
    std::ostringstream out;
    out<<w.battle_random.state()<<'\t'<<w.strategy_random.state()<<'\t'<<w.platform_random.state().rear;
    for (auto word : w.platform_random.state().words) out<<','<<word;
    return out.str();
}
bool success(const AiCommandResult& result) {
    return std::visit([](const auto& x){
        using T=std::decay_t<decltype(x)>;
        if constexpr(std::is_same_v<T, MovementResult>) return x.status==MovementStatus::applied;
        else if constexpr(std::is_same_v<T, AttackResult>) return x.status==AttackStatus::applied;
        else if constexpr(std::is_same_v<T, SupplyResult>) return x.accepted;
        else return x.purchased;
    },result.action);
}
std::string plan(const std::optional<AiPlan>& p) {
    if(!p)return "-";
    return std::to_string(int(p->kind))+","+std::to_string(p->source)+","+std::to_string(p->intermediate)+","+
           std::to_string(p->destination)+","+std::to_string(p->card);
}
using World = runtime::GameState;
using Clock = std::chrono::steady_clock;
struct Witness final : DecisionObserver {
    int seat = -1, calls = 0, nonempty = 0, seeds = 0, reviews = 0;
    std::int64_t seed = -1;
    std::uint64_t visibility = 0;
    void front_candidate(const CombatSnapshot&, int, const FrontOrder&, const TheaterBeliefState*,
        std::span<const std::uint8_t>, FrontMission, int, int, int, int, int, bool) override {}
    void national_review(const JointDecisionTrace&, const CombatSnapshot&) override { ++reviews; }
    void relief_moves(std::span<const int>) override {}
    void routine_bypass() override {}
    void oep_candidate(int, int, bool, bool) override {}
    void before_action(const CombatSnapshot&, int, std::string_view, int, int) override {}
    void after_action(const CombatSnapshot&, bool, const AttackResult*) override {}
    void operator_event(int country, std::string_view what, std::int64_t value) override {
        if (what != "local_plan_seed") return;
        require(country == seat && (!seeds || value == seed), "different decision seeds");
        seed = value;
        ++seeds;
    }
    void opportunity(const CombatSnapshot&, const CombatDefinitions&, int country,
                     const PlanObservation& obs, const std::optional<AiPlan>& p) override {
        require(seat == country && (!calls || visibility == obs.vis_key), "different perspectives");
        visibility = obs.vis_key;
        ++calls;
        nonempty += int(p.has_value());
    }
};

void checkpoint(const World& w, const CombatDefinitions& d, const fs::path& path) {
    const auto b = persistence::encode_game_save(w, 1, d);
    require(persistence::decode_game_save(b, w.content_id, d).state == w, "checkpoint loses state");
    require(!fs::exists(path), "checkpoint exists");
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    require(bool(file.flush()), "checkpoint write");
}
std::string details(const BattleTurnAdvance& turn) {
    std::ostringstream out;
    out << turn.round_advanced << ':' << turn.events.dialogue.value_or(-1);
    for (auto id : turn.events.consumed_events) out << ',' << id;
    if (turn.country_start) {
        const auto& start = *turn.country_start;
        out << ':' << start.income.money << ',' << start.income.industry << ',' << start.income.food
            << ',' << start.food_consumed;
        for (const auto& t : start.territory_changes)
            out << ";t" << t.tile << ',' << t.before.value_or(-1) << ',' << t.after.value_or(-1);
        for (const auto& [id, u] : start.refreshed_units)
            out << ";u" << id << ',' << u.cooldown_expired << ',' << u.scheduled_behavior_applied;
    }
    return out.str();
}
void sample(World& w, const CombatDefinitions& d, const std::string& name, int steps,
            const fs::path& out, std::ostream& log, std::ostream& ends, bool capture, bool instant) {
    const int seat = w.turn.current_country;
    const int round = w.battle.round;
    for (int i = capture ? 1 : steps; i <= steps; ++i) {
        require(!w.battle.player_won && !w.ai.submitted && computer_turn(w.position, seat) &&
                w.turn.current_country == seat && w.turn.prompt == TurnPrompt::none &&
                w.battle.round == round, "premature turn change");
        const bool last = i == steps;
        if (capture && last) checkpoint(w, d, out / "pre" / (name + ".ew4save"));
        const bool follow = w.ai.followup.has_value();
        const bool delegated = w.position.delegated_turn;
        const auto pre = streams(w);
        JointDecisionTrace trace;
        Witness obs;
        obs.seat = seat;
        decision_observer = last ? &obs : nullptr;
        const auto begin = Clock::now();
        const auto tick = advance_ai_tick(w.position, d, w.battle, w.turn, w.headquarters, w.ai, w.bounds,
            w.battle_random, w.platform_random, instant, AiPolicy::enhanced, &w.strategy_random, &trace);
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - begin).count();
        decision_observer = nullptr;
        require(trace.nodes_evaluated <= 96, "review budget");
        const auto cmd = w.ai.submitted;
        const auto same = streams(w) == pre;
        int ok = -1;
        if (cmd) ok = success(settle_ai_command(w.position, d, w.battle, w.turn, w.headquarters, w.ai,
            w.battle_random, w.platform_random, AiPolicy::enhanced));
        const auto& c = w.position.countries.at(seat);
        log << name << '\t' << seat << '\t' << c.name << '\t' << i << '\t' << trace.nodes_evaluated
            << '\t' << int(tick.status) << '\t' << plan(tick.plan) << '\t' << (cmd ? int(cmd->kind) : -1)
            << '\t' << (cmd ? cmd->source : -1) << '\t' << (cmd ? cmd->target : -1)
            << '\t' << (cmd ? cmd->card : -1) << '\t' << ok << '\t' << same << '\t' << c.resources.money
            << '\t' << c.resources.industry << '\t' << c.resources.food << '\t' << streams(w) << '\n';
        if (!last) continue;
        require(tick.status == AiTickStatus::country_advanced && tick.turn && !cmd && !tick.action &&
                !tick.plan && !obs.nonempty && !obs.reviews && !trace.nodes_evaluated, "not reviewed handoff");
        ends << name << '\t' << seat << '\t' << c.name << '\t' << i << '\t' << round << '\t' << delegated
             << '\t' << follow << '\t' << obs.calls << '\t' << obs.seeds << '\t' << obs.seed
             << '\t' << obs.visibility << '\t' << elapsed << '\t' << tick.continue_ai
             << '\t' << w.turn.current_country << '\t' << w.battle.round << '\t' << int(w.turn.prompt)
             << '\t' << details(*tick.turn) << '\n';
        checkpoint(w, d, out / "post" / (name + ".ew4save"));
    }
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 5, "assets case_list new_output capture|normal|instant");
    const fs::path assets = argv[1], out = argv[3];
    std::ifstream files(argv[2]);
    const std::string mode = argv[4];
    require(files && (mode == "capture" || mode == "normal" || mode == "instant"), "arguments");
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(assets / "content-id.txt");
    require(fs::create_directory(out) && fs::create_directory(out / "post"), "existing output");
    if (mode == "capture") require(fs::create_directory(out / "pre"), "pre directory");
    std::ofstream log(out / "actions.tsv"), ends(out / "handoff.tsv");
    log << "sample\tseat\tcountry\tstep\tnodes\tstatus\tplan\tcmd\tsrc\tdst\tcard\tok\tno_draw"
           "\tmoney\tindustry\tfood\tbattle\tstrategy\tplatform\n";
    ends << "sample\tseat\tcountry\tsteps\tround\tdelegated\tfollowup\tcalls\tseeds\tseed\tvis\tus"
            "\tcontinue\tnext\tround_after\tprompt\tevents\n";
    std::string name, path;
    int steps = 0;
    while (files >> name >> steps) {
        require(bool(std::getline(files >> std::ws, path)) && steps > 0 && steps <= 512 &&
                fs::path(name).filename() == name, "case list");
        std::cerr << name << '\n';
        const auto bytes = tools::read_file(path);
        auto save = persistence::decode_game_save(bytes, id, d);
        require(save.format_version == 29 && persistence::encode_game_save(
            save.state, save.generation, d, save.viewport) == bytes, "invalid archive");
        sample(save.state, d, name, steps, out, log, ends, mode == "capture", mode == "instant");
    }
    require(files.eof() && log.flush() && ends.flush(), "I/O error");
    return 0;
} catch (const std::exception& e) {
    decision_observer = nullptr;
    std::cerr << e.what() << '\n';
    return 1;
}
