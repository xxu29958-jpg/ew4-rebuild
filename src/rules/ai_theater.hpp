#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
enum class CampaignStyle { field, maritime, strongholds, provisioning };
CampaignStyle campaign_style(const CombatCountrySnapshot& nation);
bool theater_target_live(const CombatSnapshot& board,int country,const TheaterOperation& op);
void detail_theater_forces(const CombatSnapshot& board,const CombatDefinitions& defs,int country,
                          int round,const FrontOrder& previous,FrontOrder& national,
                          const std::vector<TheaterOperation>& candidates);
}
