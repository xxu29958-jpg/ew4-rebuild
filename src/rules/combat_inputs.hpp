#pragma once
#include "rules/ai_candidate.hpp"
#include "rules/ordnance.hpp"
#include "rules/reform.hpp"

#include "rules/damage.hpp"
#include "rules/hex_grid.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ew4::rules {

enum class ArmyCategory : std::int32_t { infantry, cavalry, artillery, navy, fort };
using DefensePenalties = std::array<std::int32_t, 3>;

struct ArmyDefinition {
    std::int32_t type;
    ArmyCategory category;
    std::int32_t grade;
    std::int32_t minimum_attack;
    std::int32_t maximum_attack;
    std::int32_t weapon;
    std::int32_t minimum_range;
    std::int32_t maximum_range;
    std::int32_t base_strength = 0;
    std::int32_t movement = 0;
    std::int32_t consumption = 0;
};

struct CommanderProfile {
    std::int32_t rank;
    std::int32_t nobility_rank;
    std::int32_t training;
    std::array<std::int32_t, 7> abilities;
    std::array<std::int32_t, 2> items;
};

struct CommanderDefinition { std::array<std::int32_t, 4> skills; };
struct DialogueDefinition {
    std::int32_t commander;
    std::int32_t text_id;
    bool left;
};
struct ItemDefinition {
    std::int32_t function;
    std::int32_t value;
    std::int32_t target_category; // -1 = all. Only applicable consumers filter it.
};
struct ResourceAmounts {
    std::int32_t money = 0;
    std::int32_t industry = 0;
    std::int32_t food = 0;
    bool operator==(const ResourceAmounts&) const = default;
};

enum class CardKind : std::int32_t { recruit, fortress, installation, special };
struct CardDefinition {
    CardKind kind;
    int army_type;
    int grade;
    int money;
    int industry;
    int build_rounds;
};
struct RecruitDefinition {
    int army_type;
    int grade;
    bool operator==(const RecruitDefinition&) const = default;
};
struct ArmyProfile { std::size_t definition_index; };

enum class OpeningDoctrine : std::uint8_t {
    balanced = 0,
    continental_push = 1,
    defensive_depth = 2,
    maritime_flank = 3,
    coalition_support = 4
};

struct DoctrineWeightProfile {
    std::int32_t offense_tempo = 100;
    std::int32_t depth_defense = 100;
    std::int32_t siege_concentration = 100;
    std::int32_t amphibious_projection = 100;
    std::int32_t coalition_aid_priority = 100;
    std::int32_t economic_development = 100;
    std::int32_t reserve_retention = 100;
    std::int32_t flank_maneuver = 100;
    bool operator==(const DoctrineWeightProfile&) const = default;
};

struct SeatStyleOverride {
    DoctrineWeightProfile weights{};
    std::optional<OpeningDoctrine> forced_doctrine{};
    bool lock_profile = true;
    bool operator==(const SeatStyleOverride&) const = default;
};

struct OperatorTrial {
    int seat = -1;
    unsigned mask = 0;
    bool zero_wavefront_weight = false;
    // Deterministic execution fixture may select the admitted diversity member at the normal extraction point.
    bool select_admitted_seed = false;
    bool min_canonical_root_visits = false;
    bool surge_expand_targets = false;
    bool staged_budget_alloc = false;
    bool staged_sig_diversity = false; // opt-in: prioritize distinct directive signatures in Stage-1 before reserve-split duplicates (default off)
    bool coord_handoff_contract = false;
    bool coord_handoff_oep_relief = false;
    int coord_handoff_psec_scsa_mode = 0; // 0 = off (default), 1 = unguarded <=2 SCSA, 2 = reserve-guarded <=2 SCSA
    int coord_handoff_psec_defend_hold_mode = 0; // 0 = off (default), 1 = unsettled/vacant hold, 2 = occupied mobile-commandable defender hold only
    bool coord_eligibility_reserves_only = false;
    bool coord_handoff_reserve_eligibility = false; // opt-in: align reserve eligibility/feasibility/dispatch via unit_can_execute_directive (default off)
    bool coord_handoff_ally_reachability = false; // opt-in: require operational reachability to subfront anchor or objective for allied support (default off)
    // Staged allocator only. 1 reserves stable screening capacity, 2 also tests the optional close-score seat.
    int staged_screen_mode = 0;
    bool reconsider_expired_aid = false;
    bool coord_handoff_stationary_reserve_guard = false;
    bool omit_plan_unit_ids = false;
    bool recover_rejected_slots = false;
    bool filter_full_recipient = false;
    bool retain_static_foes = false;
    bool static_foes(int country) const noexcept { return country == seat && retain_static_foes; }
    // An explicit zero reproduces the old search on this seat. An unrelated
    // trial must leave the enhanced decision's ordinary comparison policy alone.
    std::optional<int> oep_reuse_mode{};
    std::optional<int> oep_reuse(int country) const noexcept {
        return country == seat ? oep_reuse_mode : std::nullopt;
    }
    bool coord_handoff_stale_objective_ownership_guard = false;
    bool coord_stale_objective_ownership_guard(int country) const noexcept {
        return CandidateDecision::active(country) ||
               (coord_handoff_stale_objective_ownership_guard && (seat < 0 || country == seat));
    }
    bool repair_funding = false;
    bool request_repair_funds(int country) const noexcept { return country == seat && repair_funding; }
    bool correct_counter_skills = false;
    bool counter_skills(int country) const noexcept { return CandidateDecision::active(country) || (country == seat && correct_counter_skills); }
    bool check_followup_attack = false;
    bool followup_check(int country) const noexcept { return CandidateDecision::active(country) || (country == seat && check_followup_attack); }
    bool ignore_relocated_contacts = false;
    bool review_owned_formations = false;
    bool contact_once(int country) const noexcept { return country == seat && ignore_relocated_contacts; }
    bool own_forces(int country) const noexcept { return country == seat && review_owned_formations; }
    bool reset_changed_objective = false;
    bool fieldworks_check_payer = false;
    bool local_recruitment = false;
    bool local_orders(int country) const noexcept { return country == seat && local_recruitment; }
    bool fresh_objective(int country) const noexcept { return country == seat && reset_changed_objective; }
    bool field_payer(int country) const noexcept { return country == seat && fieldworks_check_payer; }
    // Reaction C bits: 1 arriving donor, 2 primary objective, 4 balance transfers,
    // 8 skip an empty counter-push, 16 debit assigned reserves from their
    // original subfront, 32 bound friendly counter-reinforcements by that line.
    int reinforcement_mode = 0;
    bool reclaim_radius_probes = false;
    bool reserve_probes(int country) const noexcept { return country == seat && reclaim_radius_probes; }
    int reinforcement(int country) const noexcept {
        // A unit already on the objective still defends it. It cannot arrive a second time.
        constexpr int enhanced = 1 | 2 | 4 | 8 | 16 | 32;
        return (country == seat ? reinforcement_mode : 0) | (CandidateDecision::active(country) ? enhanced : 0);
    }
    bool legal_slots(int country) const noexcept { return country == seat && recover_rejected_slots; }
    bool aid_capacity(int country) const noexcept { return country == seat && filter_full_recipient; }
    bool plan_without_unit_ids(int country) const noexcept { return CandidateDecision::active(country) || (country == seat && omit_plan_unit_ids); }
    bool coord_stationary_reserve_guard(int country) const noexcept {
        return CandidateDecision::active(country) || (country == seat && coord_handoff_stationary_reserve_guard);
    }
    bool reconsider_aid(int country) const noexcept { return country == seat && reconsider_expired_aid; }
    int screen_mode(int country) const noexcept { return country == seat ? staged_screen_mode : 0; }
    // An explicit 00 is an ablation. A seat used only for an unrelated
    // experiment must not suppress either operator in an enhanced decision.
    bool override_operators = false;
    unsigned effective(int country) const noexcept {
        if (country == seat && (override_operators || mask)) return mask;
        return CandidateDecision::active(country) ? 3U : 0U;
    }
    bool use_wavefront(int country) const noexcept {
        return wavefront(country) && !(country == seat && zero_wavefront_weight);
    }
    bool select_fixture_seed(int country) const noexcept {
        return country == seat && select_admitted_seed && surge(country);
    }
    bool wavefront(int country) const noexcept { return (effective(country) & 2U) != 0; }
    bool surge(int country) const noexcept { return (effective(country) & 1U) != 0; }
    bool min_root_visits(int country) const noexcept { return country == seat && min_canonical_root_visits; }
    bool surge_expand(int country) const noexcept { return country == seat && surge(country) && surge_expand_targets; }
    bool staged_alloc(int country) const noexcept { return country == seat && staged_budget_alloc; }
    bool staged_sig_div(int country) const noexcept { return country == seat && staged_sig_diversity; }
    bool coord_handoff(int country) const noexcept { return country == seat && coord_handoff_contract; }
    bool coord_pre_oep_non_emerg_relief(int country) const noexcept {
        return coord_handoff(country) && !coord_handoff_oep_relief;
    }
    bool coord_oep_relief(int country) const noexcept {
        return coord_handoff(country) && coord_handoff_oep_relief;
    }
    int coord_psec_scsa_mode(int country) const noexcept {
        return (country == seat) ? coord_handoff_psec_scsa_mode : 0;
    }
    bool coord_psec_scsa(int country) const noexcept {
        return coord_psec_scsa_mode(country) > 0;
    }
    bool coord_psec_scsa_guarded(int country) const noexcept {
        return coord_psec_scsa_mode(country) >= 2;
    }
    int coord_psec_defend_hold_mode(int country) const noexcept {
        return (country == seat) ? coord_handoff_psec_defend_hold_mode : 0;
    }
    bool coord_psec_defend_hold(int country) const noexcept {
        return coord_psec_defend_hold_mode(country) > 0;
    }
    bool reserve_scope_only(int country) const noexcept {
        return CandidateDecision::active(country) || (coord_reserve_eligibility(country) && coord_eligibility_reserves_only);
    }
    bool coord_reserve_eligibility(int country) const noexcept {
        return CandidateDecision::active(country) || (country == seat && coord_handoff_reserve_eligibility);
    }
    // Development trial only. No production client opts in.
    bool step_aside_recruitment = false;
    bool can_step_aside(int country) const noexcept {
        return step_aside_recruitment && country == seat && CandidateDecision::active(country);
    }
    bool coord_ally_reachability(int country) const noexcept {
        return country == seat && coord_handoff_ally_reachability;
    }
};

struct AiResearchAblation {
    OperatorTrial operator_trial{};
    int only_country = -1; // -1 applies globally; >= 0 restricts ablation strictly to one seat (asymmetric ceteris paribus).
    bool disable_breach_sequencing = false;
    bool disable_combined_screen = false;
    bool disable_joint_tree = false;
    bool disable_stall_rotation = false;
    bool legacy_joint_eval = false;
    bool disable_dbn_belief = false;
    bool disable_ismcts_ensemble = false;
    bool disable_active_recon = false;
    bool use_lanchester_uncalibrated = false;
    bool disable_scsa_subfronts = false;
    bool disable_oep_tactics = false;
    bool disable_flexible_horizon = false;
    bool disable_asymmetric_abstraction = false;
    bool joint_ply1_only = false;
    std::map<int, SeatStyleOverride> seat_style_overrides{};
    std::map<OpeningDoctrine, DoctrineWeightProfile> doctrine_preset_overrides{};

    bool applies_to(int country) const { return only_country < 0 || only_country == country; }
    bool breach_disabled(int country) const { return disable_breach_sequencing && applies_to(country); }
    bool combined_disabled(int country) const { return disable_combined_screen && applies_to(country); }
    bool joint_tree_disabled(int country) const { return disable_joint_tree && applies_to(country); }
    bool stall_rot_disabled(int country) const { return disable_stall_rotation && applies_to(country); }
    bool legacy_eval(int country) const { return legacy_joint_eval && applies_to(country); }
    bool dbn_disabled(int country) const { return disable_dbn_belief && applies_to(country); }
    bool ismcts_disabled(int country) const { return disable_ismcts_ensemble && applies_to(country); }
    bool active_recon_disabled(int country) const { return disable_active_recon && applies_to(country); }
    bool lanchester_uncalibrated(int country) const { return use_lanchester_uncalibrated && applies_to(country); }
    bool scsa_subfronts_disabled(int country) const { return disable_scsa_subfronts && applies_to(country); }
    bool oep_tactics_disabled(int country) const { return disable_oep_tactics && applies_to(country); }
    bool flexible_horizon_disabled(int country) const { return disable_flexible_horizon && applies_to(country); }
    bool asymmetric_abstraction_disabled(int country) const { return disable_asymmetric_abstraction && applies_to(country); }
    bool ply1_only(int country) const { return joint_ply1_only && applies_to(country); }
};

// Content data only. IDs are retained; missing referenced definitions fail
// visibly instead of silently turning an unparsed effect into zero.
struct CombatDefinitions {
    std::vector<ArmyDefinition> armies;
    using ArmySet = std::map<std::pair<std::int32_t, std::int32_t>, ArmyProfile>;
    std::map<std::string, ArmySet, std::less<>> army_sets;
    std::map<std::string, std::string, std::less<>> army_aliases;
    std::map<std::int32_t, CommanderDefinition> commanders;
    std::map<std::int32_t, CommanderProfile> commander_profiles;
    std::map<std::int32_t, ItemDefinition> items;
    std::map<std::int32_t, std::int32_t> terrain_type_by_id;
    std::map<std::int32_t, DefensePenalties> terrain_penalties;
    std::map<std::int32_t, std::int32_t> terrain_movement;
    std::map<std::int32_t, std::vector<std::int32_t>> construction_avoid;
    std::map<std::int32_t, std::vector<std::int32_t>> construction_supply;
    std::map<std::int32_t, DefensePenalties> installation_penalties;
    std::map<std::int32_t, std::vector<ResourceAmounts>> construction_income;
    std::map<std::int32_t, std::int32_t> capital_tax;
    std::map<std::int32_t, DialogueDefinition> dialogues;
    std::map<int, CardDefinition> cards;
    // Runtime construction level 1 uses element 0, as for supply/income.
    std::map<int, std::vector<std::vector<RecruitDefinition>>> construction_recruits;
    // Explicit original maximum; the city has seven data rows but a cap of six.
    std::map<int, int> construction_maximum_level;
    // Host-only algorithmic ablation controls (always false in normal play and Android builds).
    AiResearchAblation ai_ablation{};
};

struct CombatCountrySnapshot;
const ArmyProfile* find_army(const CombatDefinitions& definitions, std::string_view country,
                            int type, int grade);
DoctrineWeightProfile default_doctrine_profile(OpeningDoctrine doctrine);
DoctrineWeightProfile resolve_doctrine_profile(const CombatDefinitions& defs,
                                               const CombatCountrySnapshot& nation,
                                               int country_id);

struct CommanderTraits {
    std::int8_t risk_appetite = 0;      // -2 cautious .. +2 bold
    std::int8_t concentration_bias = 0; // -2 broad-front .. +2 Schwerpunkt
    std::int8_t reserve_threshold = 0;  // -2 early commitment .. +2 late reserve hold
    std::int8_t retreat_threshold = 0;  // -2 stubborn hold .. +2 early preservation
    std::string style_tag{};
    bool operator==(const CommanderTraits&) const = default;
};

struct CommanderSnapshot {
    bool operator==(const CommanderSnapshot&) const = default;
    std::int32_t definition_id;
    std::array<std::int32_t, 7> abilities;
    std::int32_t active_skill_count;
    std::array<std::int32_t, 2> items;
    std::int32_t rank = 0;
    std::int32_t nobility_rank = 0;
    bool headquarters_owned = false; // Original general +0x4c; scenario generals are false.
    std::int32_t training = 0; // Original general +0x3c; purchased veteran training cap.
    std::int32_t rank_experience = 0; // Original general +0x18.
    std::int32_t nobility_experience = 0; // Original general +0x1c.
    std::optional<CommanderTraits> traits{};
};

struct CombatUnitSnapshot {
    bool operator==(const CombatUnitSnapshot&) const = default;
    std::size_t definition_index;
    std::int32_t strength;
    std::int32_t maximum_strength;
    std::int32_t morale; // Effective value last published by a morale writer.
    std::int32_t veteran_level;
    std::int32_t fort_cooldown;
    std::optional<CommanderSnapshot> commander;
    std::int32_t movement = 0;
    // Original +0x5a / saved army byte 23. Set for spent/disabled attacks;
    // begin_unit_turn resets it; country/round scheduling remains separate.
    bool attack_blocked = false;
    // Unspent damage toward the next veteran level (+0x38, saved army +8).
    // The original awards computed damage, including overkill.
    std::int32_t damage_experience = 0;
    // Original +0x3c/+0x40/+0x48. Effective morale is intentionally cached:
    // setting an unchanged neighborhood does not refresh it in the original.
    std::int32_t base_morale = 0;
    std::int32_t morale_duration = 0;
    std::int32_t morale_situation = 0; // 0 none, 1 opposed enemies, 2 surrounded.
    std::int32_t fire = 0; // Unit +0x4c / saved army byte31; intensity, not a timer.
    bool transported = false; // Unit +0x59 / saved army byte22.
    bool recovery_requested = false; // Unit +0x5b / saved army byte24.
    // Preserved codes, not yet a complete AI behavior model. Original reset
    // publishes pending_behavior on exactly behavior_round, then clears it.
    std::int32_t behavior = 0; // +0x64 / saved byte20, unsigned.
    std::int32_t pending_behavior = 0; // +0x68 / saved byte30, unsigned.
    std::int32_t behavior_round = 0; // +0x6c / saved signed word28.
    std::int32_t objective = 0; // +0x54 / saved signed byte19; exactly 1 counts.
    std::int32_t death_event = -1; // Unit +0x70 / saved signed byte26; commanders only.
    bool facing_positive = true; // +0x50 sign / saved byte21.
    bool attack_available_cached = false; // +0x5c / saved byte25, not legality authority.
    // Runtime object identity, preserved by movement and snapshots. Zero means
    // an unassigned synthetic/import object; production creators allocate it.
    std::uint64_t identity = 0;
    OrdnanceId equipment = OrdnanceId::none;
    int command_sector = -1;
    int turns_isolated = 0;
    int supply_cost = -1; // Last support settlement, not a quote at the current position.
    int industrial_replacements = 0;
    // V3.4 schema v26 additive unit service records (0 for pre-v26 saves).
    std::uint16_t battles_fought = 0;
    std::uint16_t cities_captured = 0;
    // Successful settlement used the sea-only part of the range. Travels
    // with the formation until the next settlement, including across a landing.
    bool extended_sea_supply = false;
};

enum class FrontMission { advance, defend, regroup, restore_supply };
struct FrontOrder {
    bool operator==(const FrontOrder&) const = default;
    FrontMission mission = FrontMission::advance;
    int target = -1;
    int sector = -1;
    int issued_round = 0;
    int reviewed_round = 0;
    int approach = -1; // Best distance by a unit able to occupy the objective.
    int stalled = 0;
    int reserve_city = -1;
    std::uint64_t reserve_unit = 0;
    std::uint64_t expedition_transport = 0;
    std::uint64_t expedition_ship = 0;
};
struct TheaterContact {
    bool operator==(const TheaterContact&) const = default;
    int owner = -1;
    int last_tile = -1;
    int strength = 0;
    int seen_round = 0;
    // V3.4 schema v26 additive DBN reconnaissance metadata (safe defaults for pre-v26 saves).
    std::int8_t category = -1;
    std::int8_t movement = 0;
    bool transported = false;
    std::int32_t prev_tile = -1;
    std::int32_t prev_strength = 0;
    std::int32_t prev_seen_round = 0;
    // V3.4 schema v27/v28 additive observed attack range metadata (-1 = unknown/legacy save; >=0 exact catalog bounds).
    std::int32_t min_range = -1;
    std::int32_t max_range = -1;
};

struct TheaterDirective {
    bool operator==(const TheaterDirective&) const = default;
    int sector = -1;
    FrontMission mission = FrontMission::advance;
    int target = -1;
    int priority = 0;
    ResourceAmounts budget_floor{};
    int committed_round = 0;
    int reviewed_round = 0;
    std::vector<std::uint64_t> assigned_reserves{};
    // First actual departure under this mission, retained across reviews of the same assignment.
    std::map<std::uint64_t, int> reserve_departures{};
    int lead_commander_id = -1; // Officer appointed at the last review of this directive.
};

enum class DiplomaticStatus : std::uint8_t { war = 0, allied = 1, military_access = 2, neutral = 3, truce = 4 };
struct DiplomaticPairKey {
    std::int32_t a = -1;
    std::int32_t b = -1;
    auto operator<=>(const DiplomaticPairKey&) const = default;
};
struct DiplomaticRelation {
    DiplomaticStatus status = DiplomaticStatus::neutral;
    std::int32_t since_round = 1;
    std::int32_t expires_round = 0;
    std::int32_t trust = 0; // -100..+100
    ResourceAmounts aid_commitment{};
    std::int32_t aid_donor = -1;
    std::int32_t aid_recipient = -1;
    std::int32_t aid_until_round = 0;
    bool operator==(const DiplomaticRelation&) const = default;
};
struct DiplomaticEvent {
    std::int32_t round = 0;
    std::int32_t actor_a = -1;
    std::int32_t actor_b = -1;
    DiplomaticStatus old_status = DiplomaticStatus::neutral;
    DiplomaticStatus new_status = DiplomaticStatus::neutral;
    ResourceAmounts aid_transferred{};
    std::string reason{};
    bool operator==(const DiplomaticEvent&) const = default;
};

enum class MeritEventKind : std::uint8_t {
    objective_captured = 0,
    city_relieved = 1,
    allied_support = 2,
    force_preserved = 3,
    major_victory = 4
};
enum class HonorProvenance : std::uint8_t { historical = 0, game_original = 1 };
struct MeritEntry {
    std::int32_t round = 0;
    std::int32_t country = -1;
    std::int32_t commander_id = -1;
    std::uint64_t unit_identity = 0;
    MeritEventKind kind = MeritEventKind::objective_captured;
    std::int32_t target_tile = -1;
    std::int32_t merit_points = 0;
    std::string fact_key{};
    // V3.4 schema v26 additive causal attribution fields.
    std::int32_t sector = -1;
    std::int32_t opponent_country = -1;
    std::int32_t causal_parent_index = -1;
    bool operator==(const MeritEntry&) const = default;
};
struct NationalHonorAward {
    std::string award_id{};
    std::string title{};
    HonorProvenance provenance = HonorProvenance::game_original;
    std::string source_note{};
    std::int32_t round_awarded = 0;
    std::int32_t country = -1;
    std::int32_t commander_id = -1;
    std::string fact_summary{};
    // V3.4 schema v26 additive provenance links into merit_ledger.
    std::vector<std::int32_t> source_merit_indices{};
    bool operator==(const NationalHonorAward&) const = default;
};

struct CombatCountrySnapshot {
    bool operator==(const CombatCountrySnapshot&) const = default;
    // Original country +0 / serialized country +16. Several distinct countries
    // can share this group; it must never be the key for authoritative state.
    std::int32_t relationship_group;
    bool ai_controlled;
    float defense_bonus;
    // Original country +0x2c, serialized +176. Food shortage severity 0..4.
    std::int32_t morale_pressure = 0;
    // Ordered index of tile.country, not a second ownership authority. Claims
    // erase from the old list and append to the new one. Order affects turns.
    std::vector<std::int32_t> territory_order{};
    std::int32_t survival_mode = 2; // +4 / country record +20: buildings/units/either.
    bool local_player = false; // Network participant local flag; not AI control.
    bool capture_warning_issued = false; // +0x79 / saved country byte427.
    std::string name{}; // Serialized country name, used by named trigger effects.
    std::array<std::int32_t,22> kills_by_type{}; // Runtime +0x178; cumulative consumer remains separate.
    bool last_command_instant = false; // Runtime +0x57; affects rewards as well as visuals.
    ResourceAmounts resources{}; // Decoded authoritative values, no XOR storage in the new runtime.
    float income_multiplier = 1.0f; // +0x24 / serialized float32 +56; money and industry only.
    ResourceAmounts income_technology{}; // Levels: money +0x22c, industry +0x230, food +0x228.
    std::array<std::int32_t,47> card_cooldowns{}; // +0x7c / serialized +236.
    bool turn_started = false; // +0x77 / serialized byte425.
    bool turn_flag78 = false; // Fortress already built this turn; serialized byte426, begin clears.
    bool elimination_reported = false; // +0x55 / saved byte424. Empty territory notification, not survival query.
    std::string army_country_name{}; // Original country +0x40 / serialized fixed string +40.
    std::array<std::int32_t,22> army_technology{}; // +0x1d0 / serialized +68: negative disables recruitment.
    std::int32_t transport_technology = 0; // +0x234 / serialized +168.
    // Original +0x138: first eight scenario commanders, stably sorted by
    // definition rank at new-game time. Death/movement never rebuild this cache.
    // nullopt identifies older independent saves that did not record it.
    using CommanderRoster = std::array<std::int32_t, 8>;
    std::optional<CommanderRoster> initial_commanders{CommanderRoster{-1,-1,-1,-1,-1,-1,-1,-1}};
    // Original +0x158: ordered HQ commanders used in this battle. Death keeps
    // an owned commander's entry; a new battle starts with a known empty list.
    // Older independent schemas have no history, represented by nullopt.
    static constexpr std::size_t headquarters_deployment_limit = 6;
    std::optional<std::vector<std::int32_t>> headquarters_deployments{std::in_place};
    // Original +0x174 / country record +172, capped at six by its reader.
    // This configured capacity is separate from the list of previously used IDs.
    std::optional<std::int32_t> headquarters_deployment_capacity{6};
    // Actual food debited (after income and limited by stock) on the last turn start.
    std::optional<int> last_food_paid{};
    FrontOrder front{};
    std::map<int, TheaterDirective> theater_directives{};
    std::map<std::uint64_t, TheaterContact> observed_contacts{};
    // Earmarked shares of the country's balance. Food upkeep is paid nationally.
    std::map<int,ResourceAmounts> sector_budgets{};
    int support_sector = -1;
    ResourceAmounts support_grant{};
    std::array<std::uint8_t, reform_tracks.size()> reforms{};
    OpeningDoctrine opening_doctrine = OpeningDoctrine::balanced;
    std::int32_t doctrine_committed_round = 0;
    std::int32_t strategic_bias_sector = -1;
    // V3.4 schema v26 additive DBN 5-state sector posture priors (permille summing to 1000).
    // On the enhanced candidate path these are from the last completed
    // activation, also in a mid-turn or pending-command save.
    std::map<std::int32_t, std::array<std::int16_t, 5>> sector_posture_prior{};
    int reform_level(ReformTrack track) const { return reforms.at(static_cast<std::size_t>(track)); }
};
struct ConstructionSnapshot {
    bool operator==(const ConstructionSnapshot&) const = default;
    std::int32_t type;
    std::int32_t level;
    std::int32_t capital_id = -1; // +0x18 / overlay signed byte8.
    bool used = false; // +0x1c / overlay byte15; begin clears.
    std::int32_t facility = 0; // +0x10 / overlay unsigned byte6; 3 enables tavern commands.
    // V2.5 authoritative dynamic city simulation state (isolated to dynamic_battlefield).
    std::int32_t population = 0;
    std::int32_t prosperity = 50;
    std::int32_t durability = 100;
};
struct CombatTileSnapshot {
    bool operator==(const CombatTileSnapshot&) const = default;
    bool active = false;
    std::int32_t terrain_id = 0;
    std::int32_t vegetation = 0;
    std::optional<std::int32_t> country;
    std::optional<ConstructionSnapshot> construction;
    std::optional<std::int32_t> installation;
    std::optional<CombatUnitSnapshot> unit;
    std::int32_t movement_cost = 0;
    std::int32_t fire = 0; // Tile +0x50 / eight-byte tile-state record +4.
    std::uint8_t river_edges = 0; // World cell byte8 / tile +0x24.
    std::uint8_t sea_blocked_edges = 0; // World cell byte9 / tile +0x25.
    // Three original bridge-mask banks; their aggregate is derived, not stored.
    std::array<std::uint8_t, 3> bridge_edges{}; // Overlay bytes12..14.
    std::int32_t objective = 0; // Overlay byte10; blocks incidental expansion.
    std::int32_t capture_event = -1; // Overlay signed byte11.
    bool industry_disrupted = false;
    std::optional<int> guest_country{};
    // V2.5 fortification durability (0..100) and scar bits (0:crater, 1:scorched, 2:fresh_muster).
    std::int32_t installation_durability = 100;
    std::uint8_t battlefield_scars = 0;
    std::optional<int> force_country() const { return guest_country ? guest_country : country; }
};

// Value representation of the authoritative position. Query functions receive
// a const view; unit progression changes the owned unit directly. There is no
// separate UI/AI/save copy. Attack and movement use this same owned state;
// complete country/round scheduling remains separate.
struct Arsenal {
    std::array<int,8> stock{};
    OrdnanceId production = OrdnanceId::none;
    int ready_round = 0;
    bool operator==(const Arsenal&) const = default;
};
struct Consignment {
    int country, tile, destination;
    std::uint64_t recipient;
    OrdnanceId item;
    // Remembers the convoy's last legal itinerary for reporting a cut. Travel always replans.
    std::vector<int> last_route{};
    bool waiting_for_route = false;
    bool operator==(const Consignment&) const = default;
};
struct CombatSnapshot {
    bool operator==(const CombatSnapshot&) const = default;
    HexGrid grid;
    std::vector<CombatTileSnapshot> tiles;
    std::map<std::int32_t, CombatCountrySnapshot> countries;
    std::uint64_t next_unit_identity = 1;
    std::map<int,Arsenal> depots{};
    std::vector<Consignment> consignments{};
    BattleRuleset ruleset = BattleRuleset::classic;
    int player_sector = -1;
    std::vector<std::uint8_t> geographic_sectors{};
    bool delegated_turn = false;
    bool city_industry = false;
    std::map<DiplomaticPairKey, DiplomaticRelation> diplomacy{};
    std::vector<DiplomaticEvent> diplomatic_events{};
    std::vector<MeritEntry> merit_ledger{};
    std::vector<NationalHonorAward> national_honors{};
    bool dynamic_battlefield = false; // Enabled in theater 1805 campaign; keeps classic scenarios untouched.
    std::set<int> guest_tiles{}; // Derived from tile.guest_country on load.
};

void set_guest_country(CombatSnapshot& board, int tile, std::optional<int> country);
template<class Visit>
void visit_guest_posts(const CombatSnapshot& board, int country, Visit visit) {
    for (int tile : board.guest_tiles)
        if (board.tiles[tile].guest_country == country) visit(tile);
}
std::vector<int> territory_and_posts(const CombatSnapshot& board, int country);
std::vector<int> formation_tiles(const CombatSnapshot& board, int country);
int site_sector(const CombatSnapshot& board, int tile);
ResourceAmounts sector_funds(const CombatSnapshot& board, int country, int sector);
void book_sector_transaction(CombatSnapshot& board, int country, int sector, ResourceAmounts before);
bool computer_turn(const CombatSnapshot& board, int country);
bool commands_sector(const CombatSnapshot& board, int country, int sector);
bool commands_unit(const CombatSnapshot& board, int country, int tile);
bool commands_site(const CombatSnapshot& board, int country, int tile);

std::uint64_t allocate_unit_identity(CombatSnapshot& position);

bool commander_has_skill(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                          std::int32_t skill);
bool commander_has_item_function(const CombatDefinitions& definitions, const CombatUnitSnapshot& unit,
                                 std::int32_t function);

// Zero-copy hypothetical single-unit relocation overlay for const combat/forecast queries.
struct TileRelocation {
    std::int32_t from = -1;
    std::int32_t to = -1;
    std::optional<std::int32_t> country{};
    bool claim_territory = false;
    bool active() const noexcept { return from >= 0 && to >= 0 && from != to; }
};

inline const CombatUnitSnapshot* relocated_unit_at(const CombatSnapshot& position, std::int32_t id,
                                                   const TileRelocation* reloc) noexcept {
    if (reloc && reloc->active()) {
        if (id == reloc->from) return nullptr;
        if (id == reloc->to) {
            const auto& u = position.tiles[static_cast<std::size_t>(reloc->from)].unit;
            return u ? &*u : nullptr;
        }
    }
    const auto& u = position.tiles[static_cast<std::size_t>(id)].unit;
    return u ? &*u : nullptr;
}

inline std::optional<int> relocated_force_country_at(const CombatSnapshot& position, std::int32_t id,
                                                     const TileRelocation* reloc) noexcept {
    if (reloc && reloc->active()) {
        if (id == reloc->from) return position.tiles[static_cast<std::size_t>(id)].country;
        if (id == reloc->to) {
            return reloc->country ? reloc->country
                                  : position.tiles[static_cast<std::size_t>(reloc->from)].force_country();
        }
    }
    return position.tiles[static_cast<std::size_t>(id)].force_country();
}

inline std::optional<int> relocated_tile_country_at(const CombatSnapshot& position, std::int32_t id,
                                                    const TileRelocation* reloc) noexcept {
    if (reloc && reloc->active() && id == reloc->to && reloc->claim_territory && reloc->country) {
        return reloc->country;
    }
    return position.tiles[static_cast<std::size_t>(id)].country;
}

float tile_defense_reduction(const CombatSnapshot& position, const CombatDefinitions& definitions,
                             std::int32_t target, ArmyCategory source_category,
                             bool ignore_construction, const TileRelocation* reloc = nullptr);
DamageUnitInput resolve_damage_unit(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                    std::int32_t tile, const TileRelocation* reloc = nullptr);
enum class CounterattackStatus { available, rocket_exchange, broken_morale, fort_cooling, out_of_range };
CounterattackStatus counterattack_status(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                        std::int32_t attacker, std::int32_t defender,
                                        const TileRelocation* reloc = nullptr);
DamageExchangeInput resolve_damage_exchange(const CombatSnapshot& position,
                                            const CombatDefinitions& definitions,
                                            std::int32_t attacker, std::int32_t defender,
                                            const TileRelocation* reloc = nullptr);
DamageResult calculate_combat(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t attacker, std::int32_t defender, BattleRandom& random);

} // namespace ew4::rules
