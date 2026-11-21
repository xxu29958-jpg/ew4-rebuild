#pragma once

#include "global/global_types.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ew4::global {

struct CombatExchangeSummary {
    bool executed = false;
    std::int32_t attacker_loss = 0;
    std::int32_t defender_loss = 0;
    bool defender_eliminated = false;
    bool attacker_eliminated = false;
    bool tile_captured = false;
    bool surrounded_capture_triggered = false;
    std::int32_t captured_items_count = 0;
    std::int32_t recovered_wounded = 0;
    std::int32_t attacker_tile = -1;
    std::int32_t target_tile = -1;
    std::int32_t primary_army_type = 0;
    std::int32_t counter_loss = 0;
    bool assault_triggered = false;
    bool morale_dropped = false;
    bool hub_captured = false;
};

struct ExchangeModifiers {
    std::int32_t attack_pct = 100;
    std::int32_t defense_reduction_pct = 0;
    std::int32_t counter_pct = 100;
    bool defender_fortified = false;
    std::int32_t commander_ability_bonus = 0;
};

class GlobalWorld {
public:
    static std::unique_ptr<GlobalWorld> load_ewg3_bytes(std::span<const std::uint8_t> bytes);
    static std::unique_ptr<GlobalWorld> load_ewg3_file(const std::filesystem::path &path);

    // Core grid & projection queries
    [[nodiscard]] const ew4::rules::HexGrid &grid() const noexcept { return grid_; }
    [[nodiscard]] std::int32_t width() const noexcept { return grid_.width; }
    [[nodiscard]] std::int32_t height() const noexcept { return grid_.height; }
    [[nodiscard]] std::int32_t tile_count() const noexcept { return grid_.width * grid_.height; }
    [[nodiscard]] float u_to_lon(float u) const noexcept;
    [[nodiscard]] float v_to_lat(float v) const noexcept;

    // Accessors
    [[nodiscard]] std::int32_t year() const noexcept { return year_; }
    [[nodiscard]] std::int32_t quarter() const noexcept { return quarter_; }
    [[nodiscard]] std::int32_t round() const noexcept { return round_; }
    [[nodiscard]] std::int32_t player_country() const noexcept { return player_country_; }
    [[nodiscard]] std::int32_t selected_tile() const noexcept { return selected_tile_; }
    [[nodiscard]] std::int32_t selected_corps_id() const noexcept { return selected_corps_id_; }
    [[nodiscard]] const ew4::rules::BattleRandom &random() const noexcept { return random_; }
    [[nodiscard]] ew4::rules::BattleRandom &random_mut() noexcept { return random_; }

    [[nodiscard]] const std::vector<GlobalCountry> &countries() const noexcept { return countries_; }
    [[nodiscard]] std::vector<GlobalCountry> &countries_mut() noexcept { return countries_; }
    [[nodiscard]] const std::vector<GlobalProvince> &provinces() const noexcept { return provinces_; }
    [[nodiscard]] std::vector<GlobalProvince> &provinces_mut() noexcept { return provinces_; }
    [[nodiscard]] const std::vector<GlobalHub> &hubs() const noexcept { return hubs_; }
    [[nodiscard]] std::vector<GlobalHub> &hubs_mut() noexcept { return hubs_; }
    [[nodiscard]] const std::vector<GlobalStrait> &straits() const noexcept { return straits_; }
    [[nodiscard]] const std::vector<GlobalSeaLane> &sea_lanes() const noexcept { return sea_lanes_; }
    [[nodiscard]] const std::vector<GlobalCorps> &corps() const noexcept { return corps_; }
    [[nodiscard]] std::vector<GlobalCorps> &corps_mut() noexcept { return corps_; }
    [[nodiscard]] const std::vector<GlobalTile> &tiles() const noexcept { return tiles_; }
    [[nodiscard]] std::vector<GlobalTile> &tiles_mut() noexcept { return tiles_; }
    [[nodiscard]] const std::vector<GlobalWar> &wars() const noexcept { return wars_; }
    [[nodiscard]] std::vector<GlobalWar> &wars_mut() noexcept { return wars_; }
    [[nodiscard]] const std::vector<GlobalTreaty> &treaties() const noexcept { return treaties_; }
    [[nodiscard]] std::vector<GlobalTreaty> &treaties_mut() noexcept { return treaties_; }
    [[nodiscard]] const std::vector<OverseasDeployment> &overseas_orders() const noexcept { return overseas_orders_; }
    [[nodiscard]] const std::vector<CommanderState> &commanders() const noexcept { return commanders_; }
    [[nodiscard]] std::vector<CommanderState> &commanders_mut() noexcept { return commanders_; }
    [[nodiscard]] const std::vector<RecruitmentOrder> &recruitment_orders() const noexcept { return recruitment_orders_; }
    [[nodiscard]] const std::vector<OrdnanceOrder> &ordnance_orders() const noexcept { return ordnance_orders_; }
    [[nodiscard]] const std::vector<TransportCorridor> &corridors() const noexcept { return corridors_; }
    [[nodiscard]] std::vector<TransportCorridor> &corridors_mut() noexcept { return corridors_; }
    [[nodiscard]] const std::vector<ProtectorateContract> &protectorates() const noexcept { return protectorates_; }
    [[nodiscard]] const EndgameProgress &endgame_progress() const noexcept { return endgame_; }
    [[nodiscard]] const std::vector<std::uint8_t> &player_visibility() const noexcept { return player_visibility_; }
    [[nodiscard]] const std::map<std::pair<std::int32_t, std::int32_t>, RelationState> &relations() const noexcept {
        return relations_;
    }

    [[nodiscard]] const GlobalCorps *find_corps(std::int32_t corps_id) const noexcept;
    [[nodiscard]] GlobalCorps *find_corps_mut(std::int32_t corps_id) noexcept;
    [[nodiscard]] const GlobalHub *find_hub_at_tile(std::int32_t tile_id) const noexcept;
    [[nodiscard]] GlobalHub *find_hub_at_tile_mut(std::int32_t tile_id) noexcept;
    [[nodiscard]] const CommanderState *find_commander(std::int32_t commander_id) const noexcept;
    [[nodiscard]] CommanderState *find_commander_mut(std::int32_t commander_id) noexcept;

    // Selection & Player Commands
    void set_player_country(std::int32_t country_id);
    ActionResult select_tile(std::int32_t tile_id);

    // Corps & Combat (single authoritative path using ew4::rules::calculate_damage)
    [[nodiscard]] bool is_tile_passable_for_corps(const GlobalCorps &corps_ref, std::int32_t tile_id) const noexcept;
    [[nodiscard]] std::vector<std::int32_t> find_shortest_path(std::int32_t corps_id, std::int32_t dst_tile) const;
    ActionResult create_corps(std::int32_t country_id, std::int32_t hub_tile_id, const std::vector<std::int32_t> &army_types,
                              bool is_navy, std::string name_zh);
    ActionResult queue_overseas_deployment(std::int32_t country_id, std::int32_t hub_id, std::int32_t army_type);
    ActionResult order_corps_march(std::int32_t corps_id, std::int32_t target_tile, std::uint32_t roe_flags);
    ActionResult move_corps_step(std::int32_t corps_id, std::int32_t next_tile);
    ActionResult execute_corps_turn(std::int32_t corps_id);
    CombatExchangeSummary resolve_corps_attack(std::int32_t corps_id, std::int32_t target_tile);

    // Shared deterministic exchange helper used identically by manual & auto combat
    [[nodiscard]] static std::pair<std::int32_t, std::int32_t> simulate_unit_exchange(
        const CorpsUnit &attacker, const CorpsUnit &defender, std::int32_t defender_terrain,
        bool attacker_has_commander, bool defender_in_fort, bool counter_allowed, ew4::rules::BattleRandom &rng);
    [[nodiscard]] static std::pair<std::int32_t, std::int32_t> simulate_unit_exchange_v05(
        const CorpsUnit &attacker, const CorpsUnit &defender, std::int32_t defender_terrain,
        bool attacker_has_commander, bool defender_in_fort, bool counter_allowed,
        const ExchangeModifiers &mods, ew4::rules::BattleRandom &rng);

    // V0.5 Production Queues, Convoy Slots, Equipment & Tactical Logistics (Zero Teleport / Zero Instant Heal)
    ActionResult queue_recruitment(std::int32_t country_id, std::int32_t hub_id, std::int32_t army_type);
    ActionResult queue_ordnance(std::int32_t country_id, std::int32_t hub_id, bool is_consumable,
                                std::uint8_t item_id, std::int32_t quantity);
    ActionResult upgrade_arsenal(std::int32_t country_id, std::int32_t province_id);
    ActionResult assign_corridor_slot(std::int32_t country_id, std::int32_t corridor_id, std::int32_t slot_index,
                                      ConvoySlotTask task, std::int32_t target_hub_id,
                                      bool is_consumable, std::uint8_t item_id);
    ActionResult reinforce_corps_at_depot(std::int32_t corps_id, std::int32_t unit_index);
    ActionResult drill_corps(std::int32_t corps_id);
    ActionResult equip_ordnance(std::int32_t corps_id, OrdnanceId ordnance_id, std::size_t slot_index);
    ActionResult load_consumable(std::int32_t corps_id, ConsumableId item_id);
    ActionResult deploy_field_consumable(std::int32_t corps_id, std::int32_t target_tile);
    ActionResult transfer_regalia(std::int32_t from_commander_id, std::int32_t to_commander_id, RegaliaId regalia);
    ActionResult set_naval_mission(std::int32_t corps_id, NavalMission mission);
    ActionResult advance_reform(std::int32_t country_id, ReformTrack track);
    ActionResult play_card_action(std::int32_t corps_id, std::int32_t target_tile, std::int32_t ew4_card_id);
    [[nodiscard]] static std::int32_t commander_arm_bonus(std::int32_t commander_id, std::int32_t category) noexcept;
    [[nodiscard]] std::string round_date_zh() const {
        return std::to_string(year_) + "年 · 第" + std::to_string(round_) + "回合";
    }

    // Diplomacy, Wars & Atomic Peace (V0.5 Four-Pillar Peace + Bidirectional Protectorates + Endgame)
    [[nodiscard]] bool are_at_war(std::int32_t a, std::int32_t b) const noexcept;
    [[nodiscard]] bool are_allied(std::int32_t a, std::int32_t b) const noexcept;
    [[nodiscard]] bool has_truce(std::int32_t a, std::int32_t b) const noexcept;
    [[nodiscard]] bool has_military_access(std::int32_t mover, std::int32_t territory_owner) const noexcept;
    [[nodiscard]] RelationState relation_between(std::int32_t a, std::int32_t b) const noexcept;
    void adjust_relation(std::int32_t a, std::int32_t b, std::int32_t delta_affinity, std::int32_t delta_trust,
                         std::int32_t delta_war_memory);

    ActionResult declare_war(std::int32_t attacker_country, std::int32_t target_country);
    ActionResult sign_treaty(TreatyKind kind, std::int32_t country_a, std::int32_t country_b,
                             std::int32_t duration_rounds, std::int32_t gold_per_turn);
    ActionResult break_alliance(std::int32_t actor, std::int32_t partner);
    ActionResult set_protectorate_contract(std::int32_t treaty_id, std::int32_t tribute_pct,
                                           bool military_access, bool port_access, bool mutual_defense);
    [[nodiscard]] std::int32_t compute_bilateral_warscore(std::int32_t war_id, std::int32_t victor_side,
                                                          std::int32_t loser_side) const noexcept;
    [[nodiscard]] WarPillarBreakdown evaluate_war_pillars(std::int32_t war_id, std::int32_t proposer_country,
                                                            std::int32_t recipient_country) const;
    [[nodiscard]] PeaceOfferBreakdown evaluate_peace_offer(const PeaceOffer &offer) const;
    ActionResult apply_peace_treaty(const PeaceOffer &offer);

    // Province Governors, Fog-of-War, Supply / Blockades & Theater Advisor
    ActionResult set_province_governor(std::int32_t province_id, bool enabled, GovernorFocus focus);
    ActionResult set_country_governor_budget(std::int32_t country_id, std::int32_t budget_money,
                                             std::int32_t budget_industry);
    GovernorStepReport governor_step_province(std::int32_t province_id);
    void recompute_supply_and_blockades();
    void recompute_visibility();
    [[nodiscard]] bool is_tile_visible_to(std::int32_t country_id, std::int32_t tile_id) const noexcept;
    [[nodiscard]] TheaterAssessment assess_theater(std::int32_t country_id, std::int32_t province_id) const;
    void evaluate_endgame_status();

    // Round Advancement (Human delegation + AI + Economy + Diplomacy tick)
    ActionResult end_player_turn();

    // Immutable Lock-Free / Thread-Safe Render Snapshot
    void publish_snapshot();
    [[nodiscard]] std::shared_ptr<const GlobalRenderSnapshot> snapshot() const;

    // Metadata for save/load & verification
    [[nodiscard]] const std::array<float, 256> &lon_lut() const noexcept { return lon_lut_; }
    [[nodiscard]] std::int32_t compute_sea_lane_interdiction_pct(std::int32_t owner_country,
                                                                   std::int32_t sea_lane_id) const noexcept;
    [[nodiscard]] const std::array<float, 128> &lat_lut() const noexcept { return lat_lut_; }

private:
    void execute_delegated_marches();
    void execute_province_governors();
    void execute_ai_front_orders();
    void settle_income_and_treaties();
    void advance_overseas_arrivals();
    void advance_recruitment_queue();
    void advance_ordnance_queue();
    void advance_transport_corridors();
    void deliver_regalia_couriers();
    void settle_province_recovery_and_tribute();
    void refresh_corps_and_attrition();
    void advance_war_exhaustion();

    static CorpsUnit make_unit_from_type(std::int32_t army_type);
    GlobalWorld() = default;
    void rebuild_indices();
    void seed_v05_defaults();
    [[nodiscard]] bool find_nearest_friendly_hub(const GlobalCorps &c, GlobalProvince *&out_prov, GlobalHub *&out_hub);
    [[nodiscard]] bool is_corps_at_supplied_hub(const GlobalCorps &c, GlobalProvince *&out_prov, GlobalHub *&out_hub);
    [[nodiscard]] bool is_corps_encircled(const GlobalCorps &c) const noexcept;
    [[nodiscard]] RegaliaId find_commander_regalia(std::int32_t commander_id, RegaliaId query) const noexcept;
    [[nodiscard]] bool has_adjacent_friendly_with_ordnance(const GlobalCorps &c, OrdnanceId oid) const noexcept;
    void apply_occupation_tile(std::int32_t tile_id, std::int32_t occupier_country);
    void update_selection_overlays();

    ew4::rules::HexGrid grid_{512, 256, true};
    ew4::rules::BattleRandom random_{180509};

    std::int32_t year_ = 1805;
    std::int32_t quarter_ = 3;
    std::int32_t round_ = 1;
    std::int32_t player_country_ = 0;
    std::int32_t active_country_ = 0;
    std::int32_t selected_tile_ = -1;
    std::int32_t selected_corps_id_ = 0;
    std::int32_t pending_prompt_kind_ = 0;
    std::string notice_;

    std::int32_t next_corps_id_ = 1;
    std::int32_t next_war_id_ = 1;
    std::int32_t next_treaty_id_ = 1;
    std::int32_t next_overseas_id_ = 1;
    std::int32_t next_order_id_ = 1;

    std::array<float, 256> lon_lut_{};
    std::array<float, 128> lat_lut_{};

    std::vector<GlobalCountry> countries_;
    std::vector<GlobalProvince> provinces_;
    std::vector<GlobalHub> hubs_;
    std::vector<GlobalStrait> straits_;
    std::vector<GlobalSeaLane> sea_lanes_;
    std::vector<GlobalCorps> corps_;
    std::vector<GlobalTile> tiles_;
    std::vector<GlobalWar> wars_;
    std::vector<GlobalTreaty> treaties_;
    std::vector<OverseasDeployment> overseas_orders_;
    std::vector<CommanderState> commanders_;
    std::vector<RecruitmentOrder> recruitment_orders_;
    std::vector<OrdnanceOrder> ordnance_orders_;
    std::vector<TransportCorridor> corridors_;
    std::vector<ProtectorateContract> protectorates_;
    EndgameProgress endgame_;
    std::vector<std::uint8_t> player_visibility_;
    std::map<std::pair<std::int32_t, std::int32_t>, RelationState> relations_;

    // Fast lookup tables rebuilt on load
    std::vector<std::int32_t> tile_to_hub_;
    std::vector<std::int32_t> reachable_tiles_;
    std::vector<std::int32_t> attackable_tiles_;
    std::vector<std::int32_t> active_march_path_;

    // Reusable scratch buffers for zero-alloc wraparound BFS/pathfinding
    mutable std::vector<std::uint32_t> scratch_stamp_;
    mutable std::vector<std::int32_t> scratch_parent_;
    mutable std::vector<std::int32_t> scratch_dist_;
    mutable std::vector<std::int32_t> scratch_queue_;
    mutable std::uint32_t scratch_epoch_ = 1;

    // Immutable published snapshot swap guarded by lightweight pointer mutex
    std::uint64_t snapshot_version_ = 0;
    mutable std::mutex snapshot_mutex_;
    std::shared_ptr<const GlobalRenderSnapshot> published_snapshot_;

    friend struct GlobalSaveCodec;
};

[[nodiscard]] std::uint32_t crc32_ieee(std::span<const std::uint8_t> data) noexcept;

} // namespace ew4::global
