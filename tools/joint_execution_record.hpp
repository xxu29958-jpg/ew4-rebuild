#pragma once

#include "rules/ai_execution.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace ew4::tools {

// Both files join on the forecast ID. A different order or absence of an order
// remains visible; an adversary forecast never authorizes issuing their command.
class JointExecutionRecord {
  public:
    explicit JointExecutionRecord(const std::filesystem::path& output)
        : forecasts_(output / "joint-forecasts.tsv"), orders_(output / "joint-command-results.tsv") {
        forecasts_.exceptions(std::ios::failbit | std::ios::badbit);
        orders_.exceptions(std::ios::failbit | std::ios::badbit);
        forecasts_ << "id\tround\tcountry\tcandidate\tply\tkind\tunit\tobjective\teta\troute\n";
        orders_ << "id\tround\tunit\tcommand\tfrom\tto\tapplied\tactual_path\trelation\n";
    }

    void predicted(const rules::JointDecisionTrace& decision) {
        const auto* c = decision.chosen();
        if (!c) return;
        const auto append = [&](int ply, const std::string& kind, std::uint64_t unit, int goal,
                                int eta, const std::vector<int>& route) {
            if (unit == 0 || route.empty()) return;
            pending_.push_back({++sequence_, unit, decision.round + eta, goal, route});
            forecasts_ << sequence_ << '\t' << decision.round << '\t' << decision.country << '\t' << c->id
                       << '\t' << ply << '\t' << kind << '\t' << unit << '\t' << goal << '\t' << eta << '\t';
            write_path(forecasts_, route);
            forecasts_ << '\n';
        };
        const auto& foe = c->anticipated_counter;
        append(2, foe.kind, foe.actor_unit_id, foe.to_tile, foe.eta_rounds, foe.path);
        append(3, c->counteraction_kind, c->counter_unit_id, c->counter_to_tile, c->counter_eta_rounds, c->counter_path);
    }

    static std::uint64_t submitted_actor(const rules::CombatSnapshot& board, const rules::AiExecutionState& ai) {
        if (!ai.submitted || ai.submitted->source < 0) return 0;
        const auto& u = board.tiles.at(ai.submitted->source).unit;
        return u ? u->identity : 0;
    }

    void settled(int round, std::uint64_t unit, const rules::AiTickResult& tick, const rules::CombatSnapshot& board) {
        std::erase_if(pending_, [round](const Forecast& f) { return f.deadline < round; });
        int from = -1, to = -1;
        std::string kind;
        bool applied = false;
        std::vector<int> path;
        if (tick.action) {
            const auto& action = *tick.action;
            from = action.command.source;
            to = action.command.target;
            if (const auto* move = std::get_if<rules::MovementResult>(&action.action)) {
                kind = "move";
                applied = move->status == rules::MovementStatus::applied;
                path = move->path;
            } else if (const auto* attack = std::get_if<rules::AttackResult>(&action.action)) {
                kind = "attack";
                applied = attack->status == rules::AttackStatus::applied;
            } else return;
        } else if (tick.status == rules::AiTickStatus::waited && tick.plan && tick.plan->source >= 0) {
            from = to = tick.plan->source;
            const auto& actor = board.tiles.at(from).unit;
            if (!actor) return;
            unit = actor->identity;
            kind = "wait";
            applied = true;
        } else return;
        for (const auto& f : pending_) {
            if (f.unit != unit) continue;
            const auto start = std::find(f.route.begin(), f.route.end(), from);
            const bool on_route = kind == "move" && !path.empty() && start != f.route.end() &&
                std::distance(start, f.route.end()) >= static_cast<std::ptrdiff_t>(path.size()) &&
                std::equal(path.begin(), path.end(), start);
            const char* relation = !applied ? "rejected" : kind == "attack" && to == f.goal ? "attacked_objective" :
                kind == "wait" && from == f.route.back() ? "held_endpoint" : on_route ? "followed_route" : "other_order";
            orders_ << f.id << '\t' << round << '\t' << unit << '\t' << kind << '\t' << from << '\t' << to
                    << '\t' << applied << '\t';
            write_path(orders_, path);
            orders_ << '\t' << relation << '\n';
        }
    }

  private:
    struct Forecast {
        int id;
        std::uint64_t unit;
        int deadline;
        int goal;
        std::vector<int> route;
    };
    static void write_path(std::ostream& out, const std::vector<int>& path) {
        for (std::size_t i = 0; i < path.size(); ++i) {
            if (i) out << ',';
            out << path[i];
        }
    }
    int sequence_ = 0;
    std::vector<Forecast> pending_;
    std::ofstream forecasts_, orders_;
};
} // namespace ew4::tools
