#pragma once

#include "rules/decision_observer.hpp"
#include "rules/ai_execution.hpp"
#include "rules/theater_joint_tree.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ew4::tools {
class Stage0bTrace final : public rules::DecisionObserver {
public:
    explicit Stage0bTrace(const std::filesystem::path&);
    ~Stage0bTrace() override;
    void step(int number, int round, int seat, const rules::AiExecutionState&);
    void finish_choice(bool committed, std::string_view disposition);
    void ai_tick(const rules::AiTickResult&, const rules::AiExecutionState&);
    void national_review(const rules::JointDecisionTrace&, const rules::CombatSnapshot&) override;
    void front_candidate(const rules::CombatSnapshot&, int, const rules::FrontOrder&,
                         const rules::TheaterBeliefState*, std::span<const std::uint8_t>, rules::FrontMission,
                         int, int, int, int, int, bool) override;
    void relief_moves(std::span<const int> tiles) override { relief_moves_.assign(tiles.begin(),tiles.end()); }
    void operator_event(int country, std::string_view event, std::int64_t value) override;
    void routine_bypass() override { bypassed_ = true; }
    void oep_candidate(int, int, bool, bool) override;
    void opportunity(const rules::CombatSnapshot&, const rules::CombatDefinitions&, int,
                     const rules::PlanObservation&, const std::optional<rules::AiPlan>&) override;
    void before_action(const rules::CombatSnapshot&, int, std::string_view, int, int) override;
    void after_action(const rules::CombatSnapshot&, bool, const rules::AttackResult*) override;
private:
    struct Key { int step = 0, ordinal = -1; };
    struct Tile {
        std::uint64_t id = 0;
        int hp = -1, morale = -1, city = -1, level = -1, inst = -1, durability = -1, owner = -1;
        explicit Tile(const rules::CombatTileSnapshot&);
        Tile() = default;
    };
    int contacts(int, const std::map<std::uint64_t, rules::TheaterContact>&);
    std::ofstream operators_;
    std::ofstream choices_, actions_, settlements_, intel_, reviews_, fronts_;
    int step_ = 0, round_ = 0, seat_ = -1, ordinal_ = 0, from_ = -1, to_ = -1;
    int next_contacts_ = 0;
    std::map<int, int> contact_ids_;
    std::map<int, std::map<std::uint64_t, rules::TheaterContact>> contact_sets_;
    Key origin_, submitted_, followup_;
    Tile actor_, target_;
    bool pending_choice_ = false, bypassed_ = false;
    std::string portfolio_;
    std::vector<int> relief_moves_;
};
} // namespace ew4::tools
