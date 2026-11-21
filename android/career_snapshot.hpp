#pragma once
#include "runtime/career_state.hpp"
#include <string_view>

namespace ew4::android_ui {
using LookupLabel = std::string (*)(const std::string&);
std::string conquest_json(const std::optional<runtime::CareerState>& career,
                          const runtime::ConquestCatalog& conquests,
                          bool legacy_battle,
                          LookupLabel label);
std::string headquarters_json(const std::optional<runtime::CareerState>& career,
                              bool legacy_battle,
                              int selected,
                              std::uint64_t career_generation,
                              const rules::CombatDefinitions& definitions,
                              const runtime::AcademyCatalog& academy,
                              const runtime::ItemCatalog& items,
                              const runtime::CampaignCatalog& campaigns,
                              const runtime::CampaignTechnologyCatalog& technology);
std::string campaigns_json(const std::optional<runtime::CareerState>& career,
                           const runtime::CampaignCatalog& campaigns,
                           LookupLabel label);
std::string battle_shop_json(const std::optional<runtime::CareerState>& career,
                             bool legacy_battle,
                             int selected,
                             const runtime::ItemCatalog& items);
} // namespace ew4::android_ui
