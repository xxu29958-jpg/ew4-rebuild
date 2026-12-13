// Offline comparison of saved pre-decision states. Use one fresh working
// directory per build. No original data, live save writes or RNG resets.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/ai_front.hpp"
#include "rules/theater_joint_tree.hpp"
#include "runtime/battle_messages.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
std::string read_text(const fs::path &p) {
    const auto b = tools::read_file(p);
    return std::string(reinterpret_cast<const char *>(b.data()), b.size());
}
std::string plan(const JointCandidate &c) {
    std::ostringstream out;
    for (const auto &d : c.directives) {
        out << d.sector << ',' << int(d.mission) << ',' << d.target << ',' << d.priority << ','
            << d.budget_floor.money << ',' << d.budget_floor.industry << ',' << d.budget_floor.food << ','
            << d.committed_round << ',' << d.reviewed_round << ',' << d.lead_commander_id << ':';
        for (auto id : d.assigned_reserves)
            out << id << ',';
        out << ':';
        for (auto [id, tile] : d.reserve_departures)
            out << id << '@' << tile << ',';
        out << '|';
    }
    if (c.surge) {
        const auto &u = *c.surge;
        out << 'U' << u.country << ',' << u.round << ',' << u.sector << ',' << u.target << ',' << u.approach
            << ',' << u.defender << ',' << u.vanguard << ',' << u.reserve << ',' << u.prep;
    }
    return out.str();
}
std::string orders(const CombatSnapshot &p, const CombatDefinitions &d, int seat) {
    std::ostringstream o;
    for (int tile : p.countries.at(seat).territory_order) {
        auto &u = p.tiles.at(tile).unit;
        if (!u)
            continue;
        auto q = directive_front_order(p, d, seat, *u);
        o << u->identity << '=';
        if (q)
            o << q->sector << '/' << int(q->mission) << '/' << q->target;
        o << ',';
    }
    return o.str();
}
std::string location(const CombatSnapshot &p, int tile) {
    if (tile < 0 || tile >= p.grid.tile_count())
        return "-";
    auto &t = p.tiles[tile];
    std::ostringstream o;
    if (t.unit)
        o << t.unit->identity << ':' << t.unit->strength;
    else
        o << '-';
    return o.str();
}
std::string command(const AiCommand &c) {
    std::ostringstream o;
    o << int(c.kind) << ',' << c.country << ',' << c.source << ',' << c.target << ',' << c.card << ',' << c.offer
      << ',' << bool(c.entry_guard);
    return o.str();
}
bool applied(const AiCommandResult &r) {
    if (auto p = std::get_if<MovementResult>(&r.action))
        return p->status == MovementStatus::applied;
    if (auto p = std::get_if<AttackResult>(&r.action))
        return p->status == AttackStatus::applied;
    if (auto p = std::get_if<CardPurchaseResult>(&r.action))
        return p->purchased;
    if (auto p = std::get_if<CommanderPurchaseResult>(&r.action))
        return p->purchased;
    return std::get<SupplyResult>(r.action).accepted;
}
std::string account(const CombatSnapshot &p, const AiCommand &cmd) {
    std::ostringstream o;
    auto r = p.countries.at(cmd.country).resources;
    o << location(p, cmd.source) << '/' << location(p, cmd.target) << '/' << r.money << ',' << r.industry << ','
      << r.food;
    return o.str();
}
void window(runtime::GameState g, const CombatDefinitions &d, int limit, std::ostream &out,
            const std::string &key) {
    for (int k = 0; k < limit && !g.battle.player_won && g.turn.prompt == TurnPrompt::none &&
                    computer_turn(g.position, g.turn.current_country);
         ++k) {
        if (runtime::present_country_elimination(g))
            break;
        auto pre = g.ai.submitted;
        auto before = pre ? account(g.position, *pre) : "-";
        int seat = g.turn.current_country;
        const auto result = runtime::advance_computer_play(g, d, AiPolicy::enhanced);
        out << key << '\t' << k << '\t' << seat << '\t' << int(result.status) << '\t';
        if (g.ai.submitted)
            out << command(*g.ai.submitted);
        if (result.action) {
            auto &c = result.action->command;
            if (!pre || *pre != c)
                throw std::runtime_error("queue drift");
            out << command(c) << '\t' << applied(*result.action) << '\t' << before << '\t'
                << account(g.position, c);
        }
        out << '\n';
    }
}
} // namespace
int main(int argc, char **argv) try {
    if (argc != 4 || (std::string(argv[3]) != "full" && std::string(argv[3]) != "follow"))
        return 1;
    const fs::path assets = argv[1];
    std::istringstream cat_in(read_text(assets / "combat-catalog.txt"));
    auto d = content::read_combat_catalog(cat_in).definitions;
    const auto id = read_text(assets / "content-id.txt");
    std::ifstream in(argv[2]);
    if (!in)
        return 2;
    std::string line;
    for (const auto *output : {"roots.tsv", "decisions.tsv", "commands.tsv"})
        if (fs::exists(output))
            throw std::runtime_error("use an empty output directory");
    std::ofstream roots("roots.tsv"), trace("decisions.tsv"), cmd("commands.tsv");
    const bool follow = std::string(argv[3]) == "follow";
    trace << "key\tarm\tseat\tinfo\tmode\tprefix\tvalid\twidened\tsurge\twon\tnodes\ts1\ts2\ts3\tfinalists\tdraws"
             "\tus\ttickus\tbest\tchoice\torders\tstatus\tcommand\tsettled\taccount\trng\n";
    roots << "key\tarm\trow\ttype\tlegal\tbase\tvisits\tdepth\tstage\tnodes\tscore\twinner\treason\tplan\n";
    while (std::getline(in, line)) {
        if (line.empty())
            continue;
        fs::path file(line);
        auto g = persistence::decode_game_save(tools::read_file(file), id, d).state;
        auto copy = g;
        const int seat = g.turn.current_country;
        std::string key = file.stem().string();
        if (!computer_turn(g.position, seat) || g.ai.submitted || g.battle.player_won)
            throw std::runtime_error("not pre-action");
        if (follow) {
            window(g, d, 32, cmd, key);
            continue;
        }
        std::vector<JointCandidatePool> pools;
        std::vector<JointDecisionTrace> decisions;
        for (int arm : {10, 11}) {
            auto &op = d.ai_ablation.operator_trial;
            op = {};
            if (arm == 10) {
                op.seat = seat;
                op.override_operators = true;
                op.mask = 2U;
            }
            using clock = std::chrono::steady_clock;
            auto sim = g;
            JointDecisionTrace t;
            auto start = clock::now();
            auto tick = runtime::advance_computer_play(sim, d, AiPolicy::enhanced, &t);
            auto tickus = std::chrono::duration<double, std::micro>(clock::now() - start).count();
            CandidateDecision active(seat, true);
            std::vector<double> times;
            for (int pass = 0; pass < 3; ++pass) {
                start = clock::now();
                auto ref = evaluate_theater_joint_tree(g.position, d, g.battle, seat);
                times.push_back(std::chrono::duration<double, std::micro>(clock::now() - start).count());
                if (ref != t)
                    throw std::runtime_error("live mismatch " + key);
            }
            std::sort(times.begin(), times.end());
            if (!t.chosen() || t.nodes_evaluated > 96 || t.surge_considered != (arm == 11))
                throw std::runtime_error("scope " + key);
            int spent = 0, valid = 0, widened = 0, prefix = 0;
            for (auto &c : t.candidates) {
                spent += c.nodes_evaluated;
                if (!c.from_widening)
                    ++prefix;
                if (c.feasible && !c.surge) {
                    ++valid;
                    widened += c.from_widening;
                }
                if (!c.feasible && c.nodes_evaluated)
                    throw std::runtime_error("diagnostic spent");
                const auto reason = !c.feasible                      ? c.infeasibility_reason
                                    : &c == t.chosen()               ? "chosen"
                                    : c.allocator_stage_reached == 0 ? "unscreened"
                                    : c.allocator_stage_reached == 1 ? "screen"
                                    : c.allocator_stage_reached == 2 && t.adjudication_panel_horizon == 4
                                        ? "contender"
                                        : "ranked";
                roots << key << '\t' << arm << '\t' << c.id << '\t'
                      << (c.surge           ? 'U'
                          : c.from_widening ? 'W'
                                            : 'P')
                      << '\t' << c.feasible << '\t' << c.base_score << '\t' << c.root_visits << '\t'
                      << c.search_horizon << '\t' << c.allocator_stage_reached << '\t' << c.nodes_evaluated
                      << '\t' << c.total_score << '\t' << (&c == t.chosen()) << '\t' << reason << '\t' << plan(c)
                      << '\n';
            }
            if (spent != t.nodes_evaluated)
                throw std::runtime_error("node billing");
            auto task = orders(sim.position, d, seat);
            auto pending = sim.ai.submitted;
            std::string outcome = "-";
            int settled = -1;
            if (pending) {
                auto before = account(sim.position, *pending);
                auto step = runtime::advance_computer_play(sim, d, AiPolicy::enhanced);
                if (!step.action || step.action->command != *pending)
                    throw std::runtime_error("settlement");
                settled = applied(*step.action);
                outcome = before + ">" + account(sim.position, *pending);
            }
            trace << key << '\t' << arm << '\t' << seat << '\t' << t.info_set_hash << '\t' << t.adjudication_mode
                  << '\t' << t.ordinary_shortlist_count << '\t' << valid << '\t' << widened << '\t'
                  << t.surge_admitted << '\t' << bool(t.chosen()->surge) << '\t' << spent << '\t'
                  << t.screen_nodes_spent << '\t' << t.contender_nodes_spent << '\t' << t.final_nodes_spent
                  << '\t' << t.adjudication_finalists << '\t' << t.adjudication_panel_draws << '\t' << times[1]
                  << '\t' << tickus << '\t' << t.chosen()->label << '\t' << plan(*t.chosen()) << '\t' << task
                  << '\t' << int(tick.status) << '\t' << (pending ? command(*pending) : "-") << '\t' << settled
                  << '\t' << outcome << '\t' << (g.battle_random.state() == sim.battle_random.state())
                  << (g.platform_random.state() == sim.platform_random.state())
                  << (g.strategy_random.state() == sim.strategy_random.state()) << std::endl;
            pools.push_back({t.candidates, static_cast<size_t>(prefix)});
            decisions.push_back(std::move(t));
        }
        CandidateDecision on(seat, true);
        const auto batch = evaluate_theater_joint_batch(g.position, d, g.battle, seat, true, std::move(pools));
        if (!batch.generated || *batch.generated != decisions[1] || g != copy)
            throw std::runtime_error("context " + key);
        for (size_t i = 0; i < 2; ++i) {
            const auto &a = batch.supplied[i];
            const auto &b = decisions[i];
            if (!a.chosen() || a.nodes_evaluated != b.nodes_evaluated ||
                a.adjudication_mode != b.adjudication_mode || a.chosen_candidate_id != b.chosen_candidate_id ||
                a.candidates.size() != b.candidates.size())
                throw std::runtime_error("batch " + key);
            for (size_t j = 0; j < a.candidates.size(); ++j) {
                auto &x = a.candidates[j];
                auto &y = b.candidates[j];
                if (x.directives != y.directives || x.surge != y.surge || x.feasible != y.feasible ||
                    x.total_score != y.total_score || x.nodes_evaluated != y.nodes_evaluated ||
                    x.root_visits != y.root_visits)
                    throw std::runtime_error("supplied " + key + " " + std::to_string(j) + " " +
                                             x.infeasibility_reason + "/" + y.infeasibility_reason);
            }
        }
    }
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 4;
}
