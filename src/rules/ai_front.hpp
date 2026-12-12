#pragma once
#include "rules/ai_tactics.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/theater_belief.hpp"

namespace ew4::rules {
int nearest_sector(const HexGrid& grid, const std::vector<int>& centers, int tile);
void review_front(CombatSnapshot& board, const CombatDefinitions& definitions,
                  const BattleRulesContext& battle, int country,
                  std::span<const std::uint8_t> visible = {},
                  const TheaterBeliefState* belief = nullptr);
FrontOrder plan_player_sector_front(const CombatSnapshot& board, const CombatDefinitions& definitions,
                                    const BattleRulesContext& battle, int country,
                                    std::span<const std::uint8_t> visible = {},
                                    const TheaterBeliefState* belief = nullptr);
std::optional<AiPlan> front_development(const CombatSnapshot& board, const CombatDefinitions& defs,
                                        int country, const FrontOrder& order);
std::optional<AiPlan> front_provisions(const CombatSnapshot& board,const CombatDefinitions& defs,int country);
std::optional<AiPlan> front_equipment(const CombatSnapshot& board, const CombatDefinitions& definitions,
                                      int country,const FrontOrder& order);
std::optional<AiPlan> front_recruitment(const CombatSnapshot& board, const CombatDefinitions& definitions,
                                        int country, const FrontOrder& order,
                                        std::span<const std::uint8_t> visible = {},
                                        const TheaterBeliefState* belief = nullptr,
                                        int directive_round = -1);
std::optional<AiPlan> recover_field_army(const CombatSnapshot& board, const CombatDefinitions& definitions,
                                       const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                       std::span<const std::uint8_t> visible = {});
} // namespace ew4::rules
