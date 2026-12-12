#pragma once
#include "rules/attack_targets.hpp"
#include "rules/headquarters.hpp"
#include "rules/tile_damage.hpp"
#include "rules/unit_progression.hpp"

namespace ew4::rules {
struct AttackCommand {
    std::int32_t active_country;
    std::int32_t source;
    std::int32_t target;
    bool instant = false;
    bool steady = false;
};
enum class AttackStatus { applied, inactive_tile, no_unit, wrong_country, illegal_target, headquarters_commander_required };
struct AttackDamageStep {
    std::int32_t tile;
    std::int32_t damage;
    TileDamageResult result;
    // Committed participant history, including a unit removed during this hit.
    std::uint64_t unit_identity = 0;
    std::uint16_t battles_fought = 0;
    std::uint16_t cities_captured = 0;
};
struct AttackUpgrade {
    std::int32_t tile;
    VeteranUpgrade upgrade;
};
enum class AttackAwardKind { refresh, medal };
struct AttackAward {
    AttackAwardKind kind;
    std::int32_t country;
    std::int32_t tile;
};
struct AttackResult {
    AttackStatus status;
    DamageResult main_damage{};
    std::optional<std::int32_t> side_tile{};
    std::int32_t side_damage = 0;
    std::vector<AttackDamageStep> damage_steps{};
    std::vector<AttackUpgrade> upgrades{};
    std::vector<AttackAward> awards{};
    std::optional<std::int32_t> diplomacy_notice{};
    std::optional<CommanderQuoteRequest> diplomacy_quote{};
};
int rocket_splash_tile(const HexGrid& grid, int source, int target);
int rocket_splash_damage(int damage);
// Command validation, preparation and settlement in one atomic transition.
// HQ progression and return to reserve use the same owned state. Unregistered
// HQ references are rejected atomically rather than discarding commander data.
AttackResult execute_attack(CombatSnapshot& position, const CombatDefinitions& definitions,
                            const AttackCommand& command, BattleRulesContext& battle,
                            HeadquartersState& headquarters, BattleRandom& random, PlatformRandom& platform);
}
