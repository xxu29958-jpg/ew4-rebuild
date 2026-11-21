#pragma once

#include "rules/commander_progression.hpp"
#include "runtime/academy.hpp"
#include "runtime/campaign_progress.hpp"
#include "runtime/campaign_technology.hpp"
#include "runtime/conquest_progress.hpp"
#include "runtime/game_state.hpp"
#include "runtime/item_inventory.hpp"
#include <istream>

namespace ew4::runtime {
// The profile and its current battle commit together. When a battle is active,
// its headquarters owns the bank/reserve; idle_headquarters must be empty.
struct CareerState {
    std::string content_id;
    std::string profile_content_id;
    std::int32_t badges = 1;
    std::int32_t unlocked_commander_slots = 4;
    rules::HeadquartersState idle_headquarters{};
    std::optional<GameState> battle;
    std::string battle_slot;
    std::optional<CampaignProgress> campaign;
    std::string active_campaign_file;
    std::optional<CampaignResult> campaign_result;
    ItemInventory inventory;
    std::optional<ConquestProgress> conquest;
    std::string active_conquest_file;
    std::optional<ConquestResult> conquest_result;
    std::optional<AcademyState> academy;
    std::optional<CampaignTechnologyState> technology;
    bool operator==(const CareerState &) const = default;
};

struct RecruitmentCatalog {
    std::map<int, int> medal_prices;
};
RecruitmentCatalog read_recruitment_catalog(std::istream &input);
CareerState new_career(std::string content_id, std::string profile_content_id);
rules::HeadquartersState &headquarters(CareerState &career);
const rules::HeadquartersState &headquarters(const CareerState &career);
// False means no charge and no mutation. Availability is supplied by the
// academy/catalog consumer; only explicitly priced recruitable records load.
bool recruit_commander(CareerState &career, const rules::CombatDefinitions &definitions,
                       const RecruitmentCatalog &catalog, int id);
// Collects surviving deployed HQ commanders before changing scenario. Battle
// archives are separate historical sessions and cannot roll this profile back.
void start_career_battle(CareerState &career, GameState next, std::string slot);
// A normal save slot owns its battlefield, never the shared headquarters or
// progression. Reattach the currently owned commanders before battle entry.
CareerState restore_career_battle(const CareerState &current, const CareerState &saved);
bool can_deploy_commander(const CareerState &career, int tile, int id);
bool deploy_commander(CareerState &career, const rules::CombatDefinitions &definitions, int tile, int id);
struct CommanderTarget {
    rules::CommanderSnapshot *commander = nullptr;
    rules::CombatUnitSnapshot *unit = nullptr;
};
// Reserve or the current human country's deployed commander, with no pending
// prompt/submitted AI command. One authoritative commander object is returned.
CommanderTarget editable_commander(CareerState &career, int id);
struct CommanderView {
    const rules::CommanderSnapshot *commander = nullptr;
    const rules::CombatUnitSnapshot *unit = nullptr;
};
CommanderView editable_commander(const CareerState &career, int id);
bool promote_commander(CareerState &career, int id, rules::CommanderPromotion promotion);
// The original exposes regroup outside SceneGame. Suspended deployed units
// use the resulting HQ commander or lose the consumed commander immediately.
// Their saved strength/movement is converted once when entering the battle.
std::optional<rules::CommanderSnapshot>
preview_regroup(const CareerState &career, const rules::CombatDefinitions &definitions, int recipient, int donor);
bool regroup_commander(CareerState &career, const rules::CombatDefinitions &definitions, int recipient, int donor);
} // namespace ew4::runtime
