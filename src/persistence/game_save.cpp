#include "persistence/game_save.hpp"
#include "rules/ai_surge_execution.hpp"
#include "rules/field_supply.hpp"
#include "persistence/save_limits.hpp"
#include "persistence/save_validation.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <set>
#include <type_traits>

namespace ew4::persistence {
namespace {
using namespace rules;
constexpr std::array<std::byte, 8> magic{std::byte{'E'}, std::byte{'W'}, std::byte{'4'}, std::byte{'C'},
                                         std::byte{'P'}, std::byte{'P'}, std::byte{'S'}, std::byte{0}};
constexpr std::uint32_t format_version = current_game_format;
constexpr std::array<std::byte, 8> career_magic{std::byte{'E'}, std::byte{'W'}, std::byte{'4'}, std::byte{'C'},
                                                std::byte{'P'}, std::byte{'P'}, std::byte{'C'}, std::byte{0}};

[[noreturn]] void corrupt(const char *message) { throw SaveError(SaveErrorKind::corrupt, message); }

// The schema below is shared by reader and writer, but equality validation in
// tests compares the restored model fields directly, not just encoded bytes.
template <class Archive, class T> void fields(Archive &archive, T &value);
class Writer {
  public:
    std::vector<std::byte> bytes;
    std::uint32_t version = format_version;
    template <class... T> void operator()(const T &...values) { (write(values), ...); }

  private:
    template <class T>
        requires std::is_integral_v<T>
    void write(T value) {
        if constexpr (std::is_same_v<T, bool>)
            bytes.push_back(value ? std::byte{1} : std::byte{0});
        else {
            using U = std::make_unsigned_t<T>;
            const auto word = static_cast<U>(value);
            for (std::size_t i = 0; i < sizeof(T); ++i)
                bytes.push_back(static_cast<std::byte>((word >> (i * 8)) & 255));
        }
    }
    void write(float value) { write(std::bit_cast<std::uint32_t>(value)); }
    template <class T>
        requires std::is_enum_v<T>
    void write(T value) {
        write(static_cast<std::int32_t>(value));
    }
    void write(const std::string &value) {
        if (value.size() > 4096)
            throw SaveError(SaveErrorKind::invalid_state, "Save string too long");
        write(static_cast<std::uint32_t>(value.size()));
        for (const auto c : value)
            write(c);
    }
    template <class T> void write(const std::optional<T> &value) {
        write(value.has_value());
        if (value)
            write(*value);
    }
    template <class T, std::size_t N> void write(const std::array<T, N> &values) {
        for (const auto &value : values)
            write(value);
    }
    template <class T> void write(const std::vector<T> &values) {
        if (values.size() > maximum_elements)
            throw SaveError(SaveErrorKind::invalid_state, "Save collection too large");
        write(static_cast<std::uint32_t>(values.size()));
        for (const auto &value : values)
            write(value);
    }
    template <class K, class V> void write(const std::map<K, V> &values) {
        write(static_cast<std::uint32_t>(values.size()));
        for (const auto &[key, value] : values) {
            write(key);
            write(value);
        }
    }
    template <class T>
        requires(!std::is_arithmetic_v<T> && !std::is_enum_v<T>)
    void write(const T &value) {
        fields(*this, value);
    }
};

class Reader {
  public:
    explicit Reader(std::span<const std::byte> bytes, std::uint32_t schema = format_version)
        : version(schema), bytes_(bytes) {}
    std::uint32_t version;
    std::uint32_t career_version = 5;
    std::int32_t legacy_stars = 0;
    template <class... T> void operator()(T &...values) { (read(values), ...); }
    bool ended() const { return offset_ == bytes_.size(); }

  private:
    std::span<const std::byte> bytes_;
    std::size_t offset_ = 0;
    template <class T>
        requires std::is_integral_v<T>
    void read(T &value) {
        if (sizeof(T) > bytes_.size() - offset_)
            corrupt("Truncated save field");
        if constexpr (std::is_same_v<T, bool>) {
            const auto byte = std::to_integer<unsigned>(bytes_[offset_++]);
            if (byte > 1)
                corrupt("Invalid save boolean");
            value = byte != 0;
        } else {
            using U = std::make_unsigned_t<T>;
            U word = 0;
            for (std::size_t i = 0; i < sizeof(T); ++i)
                word |= static_cast<U>(std::to_integer<std::uint64_t>(bytes_[offset_++]) << (i * 8));
            if constexpr (std::is_signed_v<T>)
                value = std::bit_cast<T>(word);
            else
                value = word;
        }
    }
    void read(float &value) {
        std::uint32_t bits;
        read(bits);
        value = std::bit_cast<float>(bits);
    }
    template <class T>
        requires std::is_enum_v<T>
    void read(T &value) {
        std::int32_t code;
        read(code);
        value = static_cast<T>(code);
    }
    void read(std::string &value) {
        std::uint32_t count;
        read(count);
        if (count > 4096 || count > bytes_.size() - offset_)
            corrupt("Invalid save string length");
        value.resize(count);
        for (auto &c : value)
            read(c);
    }
    template <class T> void read(std::optional<T> &value) {
        bool present;
        read(present);
        if (present) {
            value.emplace();
            read(*value);
        } else
            value.reset();
    }
    template <class T, std::size_t N> void read(std::array<T, N> &values) {
        for (auto &value : values)
            read(value);
    }
    std::uint32_t count() {
        std::uint32_t result;
        read(result);
        if (result > maximum_elements || result > bytes_.size() - offset_)
            corrupt("Invalid save collection length");
        return result;
    }
    template <class T> void read(std::vector<T> &values) {
        const auto size = count();
        // Grow only after each element is decoded. A forged count cannot
        // allocate a million large objects from a tiny input.
        for (std::uint32_t i = 0; i < size; ++i) {
            T value{};
            read(value);
            values.push_back(std::move(value));
        }
    }
    template <class K, class V> void read(std::map<K, V> &values) {
        const auto size = count();
        for (std::uint32_t i = 0; i < size; ++i) {
            K key{};
            V value{};
            read(key);
            read(value);
            if (!values.emplace(key, std::move(value)).second)
                corrupt("Duplicate save map key");
        }
    }
    template <class T>
        requires(!std::is_arithmetic_v<T> && !std::is_enum_v<T>)
    void read(T &value) {
        fields(*this, value);
    }
};

template <class Archive, class T> void fields(Archive &a, T &s) {
    using V = std::remove_cv_t<T>;
    if constexpr (std::is_same_v<V, BattleViewport>)
        a(s.x, s.y, s.scale);
    else if constexpr (std::is_same_v<V, CommanderTraits>)
        a(s.risk_appetite, s.concentration_bias, s.reserve_threshold, s.retreat_threshold, s.style_tag);
    else if constexpr (std::is_same_v<V, CommanderSnapshot>) {
        a(s.definition_id, s.abilities, s.active_skill_count, s.items, s.rank, s.nobility_rank,
          s.headquarters_owned, s.training);
        if (a.version >= 2)
            a(s.rank_experience, s.nobility_experience);
        if (a.version >= 21)
            a(s.traits);
        else if constexpr (std::is_same_v<Archive, Reader>)
            s.traits.reset();
    } else if constexpr (std::is_same_v<V, CombatUnitSnapshot>) {
        // Explicit uint64 wire index is independent of host pointer width.
        std::uint64_t definition = s.definition_index;
        a(definition);
        if constexpr (!std::is_const_v<T>) {
            if (definition > std::numeric_limits<std::size_t>::max())
                corrupt("Army index overflows this platform");
            s.definition_index = static_cast<std::size_t>(definition);
        }
        a(s.strength, s.maximum_strength, s.morale, s.veteran_level, s.fort_cooldown, s.commander, s.movement,
          s.attack_blocked, s.damage_experience, s.base_morale, s.morale_duration, s.morale_situation, s.fire,
          s.transported, s.recovery_requested, s.behavior, s.pending_behavior, s.behavior_round, s.objective,
          s.death_event, s.facing_positive, s.attack_available_cached, s.identity);
        if (a.version >= 10) {
            bool retired_counter = false, retired_attack = false;
            a(retired_counter, retired_attack);
        }
        if (a.version >= 12) a(s.equipment);
        if (a.version >= 18) a(s.command_sector);
        if (a.version >= 19) a(s.turns_isolated, s.supply_cost, s.industrial_replacements);
        if (a.version >= 26) a(s.battles_fought, s.cities_captured);
    } else if constexpr (std::is_same_v<V, ResourceAmounts>)
        a(s.money, s.industry, s.food);
    else if constexpr (std::is_same_v<V, TheaterContact>) {
        a(s.owner, s.last_tile, s.strength, s.seen_round);
        if (a.version >= 26) a(s.category, s.movement, s.transported, s.prev_tile, s.prev_strength, s.prev_seen_round);
        if (a.version >= 28) {
            a(s.min_range, s.max_range);
        } else if (a.version == 27) {
            std::int8_t lo = 0, hi = 0;
            a(lo, hi);
            if constexpr (std::is_same_v<Archive, Reader>) {
                if (lo == 0 && hi == 0) {
                    s.min_range = -1;
                    s.max_range = -1;
                } else if (lo >= 0 && hi > 0 && lo <= hi && hi <= 16) {
                    s.min_range = lo;
                    s.max_range = hi;
                } else {
                    // Reject legacy v27 bytes outside original [0..16] domain via save validation.
                    s.min_range = -2;
                    s.max_range = -2;
                }
            }
        } else if constexpr (std::is_same_v<Archive, Reader>) {
            s.min_range = -1;
            s.max_range = -1;
        }
    }
    else if constexpr (std::is_same_v<V, TheaterDirective>) {
        a(s.sector, s.mission, s.target, s.priority, s.budget_floor, s.committed_round, s.reviewed_round,
          s.assigned_reserves);
        if (a.version >= 24) a(s.reserve_departures, s.lead_commander_id);
    } else if constexpr (std::is_same_v<V, CombatCountrySnapshot>) {
        a(s.relationship_group, s.ai_controlled, s.defense_bonus, s.morale_pressure, s.territory_order,
          s.survival_mode, s.local_player, s.capture_warning_issued, s.name, s.kills_by_type,
          s.last_command_instant, s.resources, s.income_multiplier, s.income_technology, s.card_cooldowns,
          s.turn_started, s.turn_flag78, s.elimination_reported, s.army_country_name, s.army_technology,
          s.transport_technology);
        if (a.version >= 5) a(s.initial_commanders);
        else if constexpr (std::is_same_v<Archive, Reader>) s.initial_commanders.reset();
        if (a.version >= 7) a(s.headquarters_deployments);
        else if constexpr (std::is_same_v<Archive, Reader>) s.headquarters_deployments.reset();
        if (a.version >= 8) a(s.headquarters_deployment_capacity);
        else if constexpr (std::is_same_v<Archive, Reader>) s.headquarters_deployment_capacity.reset();
        if (a.version >= 10) a(s.last_food_paid);
        if (a.version >= 13) a(s.reforms);
        if (a.version >= 11) a(s.front.mission,s.front.target,s.front.sector,s.front.issued_round,s.front.reviewed_round,s.front.approach,s.front.stalled);
        if (a.version >= 15) a(s.front.reserve_city,s.front.reserve_unit);
        if (a.version >= 16) a(s.front.expedition_transport,s.front.expedition_ship);
        if (a.version >= 19) a(s.sector_budgets, s.support_sector, s.support_grant);
        if (a.version >= 20) a(s.theater_directives);
        if (a.version >= 23) a(s.observed_contacts);
        if (a.version >= 21) a(s.opening_doctrine, s.doctrine_committed_round, s.strategic_bias_sector);
        if (a.version >= 26) a(s.sector_posture_prior);
    }
    else if constexpr (std::is_same_v<V, DiplomaticPairKey>)
        a(s.a, s.b);
    else if constexpr (std::is_same_v<V, DiplomaticRelation>)
        a(s.status, s.since_round, s.expires_round, s.trust, s.aid_commitment, s.aid_donor, s.aid_recipient,
          s.aid_until_round);
    else if constexpr (std::is_same_v<V, DiplomaticEvent>)
        a(s.round, s.actor_a, s.actor_b, s.old_status, s.new_status, s.aid_transferred, s.reason);
    else if constexpr (std::is_same_v<V, MeritEntry>) {
        a(s.round, s.country, s.commander_id, s.unit_identity, s.kind, s.target_tile, s.merit_points, s.fact_key);
        if (a.version >= 26) a(s.sector, s.opponent_country, s.causal_parent_index);
    }
    else if constexpr (std::is_same_v<V, NationalHonorAward>) {
        a(s.award_id, s.title, s.provenance, s.source_note, s.round_awarded, s.country, s.commander_id,
          s.fact_summary);
        if (a.version >= 26) a(s.source_merit_indices);
    }
    else if constexpr (std::is_same_v<V, Arsenal>) a(s.stock,s.production,s.ready_round);
    else if constexpr (std::is_same_v<V, Consignment>) {
        a(s.country,s.tile,s.destination,s.recipient,s.item);
        if (a.version >= 14) a(s.last_route,s.waiting_for_route);
    }
    else if constexpr (std::is_same_v<V, ConstructionSnapshot>) {
        a(s.type, s.level, s.capital_id, s.used, s.facility);
        if (a.version >= 25) a(s.population, s.prosperity, s.durability);
    }
    else if constexpr (std::is_same_v<V, CombatTileSnapshot>) {
        a(s.active, s.terrain_id, s.vegetation, s.country, s.construction, s.installation, s.unit, s.movement_cost,
          s.fire, s.river_edges, s.sea_blocked_edges, s.bridge_edges, s.objective, s.capture_event);
        if (a.version >= 19) a(s.industry_disrupted);
        if (a.version >= 24) a(s.guest_country);
        if (a.version >= 25) a(s.installation_durability, s.battlefield_scars);
        // A v19-v28 writer could only store costs above the land limit at sea.
        // Preserve that constraint on legacy input. In v29 a landing carries
        // explicit settlement evidence. All previously legal tile bytes match.
        if (s.unit && s.unit->supply_cost > theater_land_supply_limit) {
            if (s.terrain_id == 1) {
                if constexpr (std::is_same_v<Archive, Reader>) s.unit->extended_sea_supply = true;
            } else if (a.version >= 29) {
                a(s.unit->extended_sea_supply);
            }
        }
    }
    else if constexpr (std::is_same_v<V, CombatSnapshot>) {
        a(s.grid.width, s.grid.height, s.tiles, s.countries, s.next_unit_identity);
        if constexpr (std::is_same_v<Archive, Reader>) {
            for (int tile = 0; tile < static_cast<int>(s.tiles.size()); ++tile)
                if (s.tiles[tile].guest_country) s.guest_tiles.insert(tile);
        }
        if (a.version >= 10) a(s.ruleset);
        if (a.version >= 12) a(s.depots,s.consignments);
        if (a.version >= 18) a(s.player_sector, s.geographic_sectors, s.delegated_turn);
        if (a.version >= 19) a(s.city_industry);
        if (a.version >= 21) a(s.diplomacy, s.diplomatic_events, s.merit_ledger, s.national_honors);
        if (a.version >= 25) a(s.dynamic_battlefield);
    }
    else if constexpr (std::is_same_v<V, TriggerEventSnapshot>)
        a(s.id, s.trigger_kind, s.effect, s.condition_word, s.dialogue_id, s.target_tile, s.country_name,
          s.consumed);
    else if constexpr (std::is_same_v<V, TavernOffer>)
        a(s.commander, s.money, s.industry, s.medals, s.available_round);
    else if constexpr (std::is_same_v<V, TavernSnapshot>)
        a(s.tile, s.offers, s.count);
    else if constexpr (std::is_same_v<V, HegemonyObjectiveState>)
        a(s.goal_version, s.required_tiles, s.hold_rounds_required, s.hold_rounds_current, s.last_checked_round,
          s.required_allies_or_controlled, s.achieved, s.achieved_round, s.continuing_after_victory,
          s.reward_settled);
    else if constexpr (std::is_same_v<V, BattleRulesContext>) {
        a(s.game_mode, s.round, s.round_limit, s.victory_mode, s.player_won, s.events, s.collected_medals,
          s.taverns);
        if (a.version >= 11) a(s.command_centers);
        if (a.version >= 22) a(s.entry_mode, s.hegemony);
    } else if constexpr (std::is_same_v<V, BattleTurnCursor>) {
        a(s.current_country, s.prompt, s.dialogue);
        if (a.version >= 3)
            a(s.eliminated_country);
        if (a.version >= 4)
            a(s.quote);
    }
    else if constexpr (std::is_same_v<V, CommanderQuoteRequest>)
        a(s.kind, s.country, s.commander, s.variant);
    else if constexpr (std::is_same_v<V, HeadquartersState>) {
        a(s.medals, s.refresh_progress);
        if (a.version >= 2)
            a(s.commander_roster, s.reserve_commanders);
    } else if constexpr (std::is_same_v<V, AiCommand>)
        a(s.kind, s.country, s.card, s.source, s.target, s.offer, s.instant);
    else if constexpr (std::is_same_v<V, AiFollowup>)
        a(s.kind, s.card, s.source, s.target, s.expected_unit);
    else if constexpr (std::is_same_v<V, AiExecutionState>)
        a(s.submitted, s.followup);
    else if constexpr (std::is_same_v<V, AiSearchBounds>)
        a(s.left, s.top, s.right, s.bottom);
    else if constexpr (std::is_same_v<V, runtime::GameState>) {
        auto random = s.battle_random.state();
        auto platform = s.platform_random.state();
        auto strategy = s.strategy_random.state();
        a(s.content_id, s.position, s.battle, s.turn, s.headquarters, s.ai, s.bounds, random);
        if (a.version >= 21) a(strategy);
        a(platform.words, platform.rear);
        if (a.version >= 6) a(s.item_shops);
        else if constexpr (!std::is_const_v<T>) s.item_shops.reset();
        if constexpr (!std::is_const_v<T>) {
            if (a.version < 10) s.position.ruleset = offline_battle_rules(s.battle.game_mode);
            if (a.version >= 28 && s.ai.submitted)
                s.ai.submitted->entry_guard = restored_entry_guard(s.position, s.battle.round, *s.ai.submitted);
            s.battle_random.restore_state(random);
            s.platform_random.restore(platform);
            if (a.version >= 21) s.strategy_random.restore_state(strategy);
            else s.strategy_random.seed(1);
        }
    } else if constexpr (std::is_same_v<V, runtime::CampaignMissionProgress>)
        a(s.unlocked, s.hidden, s.best_stars);
    else if constexpr (std::is_same_v<V, runtime::CampaignProgress>) {
        a(s.content_id, s.lines);
        if constexpr (std::is_const_v<T>)
            a(s.completion_claimed);
        else {
            if (a.career_version == 2)
                a(a.legacy_stars);
            if (a.career_version >= 10)
                a(s.completion_claimed);
        }
    } else if constexpr (std::is_same_v<V, runtime::CampaignCompletionReward>)
        a(s.medals, s.badges, s.refreshes);
    else if constexpr (std::is_same_v<V, runtime::CampaignResult>) {
        a(s.round, s.stars, s.previous_best, s.awarded_medals);
        if constexpr (std::is_const_v<T>)
            a(s.completion);
        else if (a.career_version >= 10)
            a(s.completion);
    } else if constexpr (std::is_same_v<V, runtime::InventorySlot>)
        a(s.item, s.quantity);
    else if constexpr (std::is_same_v<V, runtime::BattleItemShop>)
        a(s.tile, s.offers);
    else if constexpr (std::is_same_v<V, runtime::ItemInventory>)
        a(s.content_id, s.slots, s.shop, s.shop_day, s.idle_random.words, s.idle_random.rear);
    else if constexpr (std::is_same_v<V, runtime::ConquestProgress>)
        a(s.content_id, s.best_scores, s.completed_countries, s.princess_unlocked, s.princess_claimed);
    else if constexpr (std::is_same_v<V, runtime::ConquestResult>)
        a(s.round, s.source_continent, s.normal_score, s.asia_score, s.selected_continent, s.unlocked_princess);
    else if constexpr (std::is_same_v<V, runtime::AcademyOffer>)
        a(s.commander, s.medals, s.badges);
    else if constexpr (std::is_same_v<V, runtime::AcademyState>)
        a(s.content_id, s.groups);
    else if constexpr (std::is_same_v<V, runtime::CampaignTechnologyState>)
        a(s.content_id, s.levels);
    else if constexpr (std::is_same_v<V, runtime::CareerState>)
        a(s.content_id, s.profile_content_id, s.badges, s.unlocked_commander_slots, s.idle_headquarters, s.battle,
          s.battle_slot, s.campaign, s.active_campaign_file, s.campaign_result, s.inventory, s.conquest,
          s.active_conquest_file, s.conquest_result, s.academy, s.technology);
    else
        static_assert(sizeof(V) == 0, "Unregistered independent save field type");
}

// IEEE CRC-32 detects torn/corrupt files, not adversarial authenticity.
std::uint32_t checksum(std::span<const std::byte> bytes) {
    std::uint32_t crc = 0xffffffffu;
    for (auto byte : bytes) {
        crc ^= std::to_integer<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// The v28+ wire layout reconstructs the guard from the active assignment.
// Refuse an ambiguous hand-built queue before writing. Older reads retain
// their original schema, including versions predating this assignment.
void check_pending_move(const runtime::GameState& state) {
    const auto& cmd = state.ai.submitted;
    if (cmd && !cmd->entry_guard)
        require_save_state(!restored_entry_guard(state.position, state.battle.round, *cmd),
                           "Ordinary movement still has a conflicting second-echelon assignment");
}
} // namespace

std::vector<std::byte> encode_game_save(const runtime::GameState &state, std::uint64_t generation,
                                        const CombatDefinitions &definitions,
                                        const std::optional<BattleViewport> &viewport) {
    validate_game_state(state, definitions);
    check_pending_move(state);
    validate_viewport(viewport);
    require_save_state(generation > 0, "Save generation must be positive");
    Writer w;
    w.bytes.insert(w.bytes.end(), magic.begin(), magic.end());
    w(format_version, generation, state.content_id, state.position, state.battle, state.turn, state.headquarters,
      state.ai, state.bounds, state.battle_random.state(), state.strategy_random.state(),
      state.platform_random.state().words, state.platform_random.state().rear, state.item_shops, viewport);
    w(checksum(w.bytes));
    require_save_state(w.bytes.size() <= maximum_save_bytes, "Save exceeds size limit");
    return std::move(w.bytes);
}

SavedGame decode_game_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                           const CombatDefinitions &definitions) {
    if (bytes.size() < 24 || bytes.size() > maximum_save_bytes ||
        !std::equal(magic.begin(), magic.end(), bytes.begin()))
        corrupt("Not a complete independent EW4 save");
    std::uint32_t version;
    Reader header(bytes.subspan(8, 4));
    header(version);
    // The private concurrent-theaters experiment owns battle 17 and career 22.
    if (version < 1 || version == 17 || version > format_version)
        throw SaveError(SaveErrorKind::incompatible, "Unsupported independent save version");
    std::uint32_t expected_crc;
    Reader trailer(bytes.last(4));
    trailer(expected_crc);
    if (checksum(bytes.first(bytes.size() - 4)) != expected_crc)
        corrupt("Independent save checksum mismatch");
    Reader r(bytes.subspan(12, bytes.size() - 16), version);
    SavedGame saved{};
    saved.format_version = version;
    auto &state = saved.state;
    r(saved.generation, state.content_id);
    if (state.content_id != expected_content_id)
        throw SaveError(SaveErrorKind::incompatible, "Save content manifest does not match loaded content");
    std::uint64_t battle_random;
    PlatformRandom::State platform;
    r(state.position, state.battle, state.turn, state.headquarters, state.ai, state.bounds, battle_random);
    if (version >= 21) {
        std::uint64_t strategy_state = 0;
        r(strategy_state);
        state.strategy_random.restore_state(strategy_state);
    } else {
        state.strategy_random.seed(1);
    }
    r(platform.words, platform.rear);
    if (version < 10) state.position.ruleset = offline_battle_rules(state.battle.game_mode);
    if (version >= 6) r(state.item_shops);
    else state.item_shops.reset();
    if (version >= 9) r(saved.viewport);
    if (!r.ended())
        corrupt("Trailing independent save bytes");
    if (!saved.generation)
        corrupt("Invalid save generation");
    try {
        if (version >= 28 && state.ai.submitted)
            state.ai.submitted->entry_guard = restored_entry_guard(state.position, state.battle.round, *state.ai.submitted);
        state.battle_random.restore_state(battle_random);
        state.platform_random.restore(platform);
        validate_game_state(state, definitions);
        validate_viewport(saved.viewport);
        reconcile_guest_eliminations(state.position, state.turn);
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::corrupt, std::string("Invalid saved state: ") + error.what());
    }
    return saved;
}
std::vector<std::byte> encode_career_save(const runtime::CareerState &state, std::uint64_t generation,
                                          const CombatDefinitions &definitions,
                                          const std::optional<BattleViewport> &viewport) {
    validate_career_state(state, definitions);
    if (state.battle) check_pending_move(*state.battle);
    validate_viewport(viewport);
    require_save_state(!viewport || state.battle.has_value(), "Viewport requires a saved career battle");
    require_save_state(generation > 0, "Career generation must be positive");
    Writer w;
    w.bytes.insert(w.bytes.end(), career_magic.begin(), career_magic.end());
    w(current_career_format, generation, state, viewport);
    w(checksum(w.bytes));
    require_save_state(w.bytes.size() <= maximum_save_bytes, "Career save exceeds size limit");
    return std::move(w.bytes);
}
SavedCareer decode_career_save(std::span<const std::byte> bytes, std::string_view expected_content_id,
                               std::string_view expected_profile_content_id,
                               const CombatDefinitions &definitions) {
    if (bytes.size() < 24 || bytes.size() > maximum_save_bytes ||
        !std::equal(career_magic.begin(), career_magic.end(), bytes.begin()))
        corrupt("Not a complete independent career save");
    std::uint32_t version;
    Reader header(bytes.subspan(8, 4));
    header(version);
    if (version < 1 || version == 22 || version > current_career_format)
        throw SaveError(SaveErrorKind::incompatible, "Unsupported independent career version");
    std::uint32_t expected_crc;
    Reader trailer(bytes.last(4));
    trailer(expected_crc);
    if (checksum(bytes.first(bytes.size() - 4)) != expected_crc)
        corrupt("Career save checksum mismatch");
    // Career versions contain their corresponding battle schema. Older data
    // keeps explicit missing values for initial roster, shop stock and HQ use.
    std::uint32_t battle_schema = 2;
    if (version >= 34)
        battle_schema = 29;
    else if (version >= 33)
        battle_schema = 28;
    else if (version >= 32)
        battle_schema = 27;
    else if (version >= 31)
        battle_schema = 26;
    else if (version >= 30)
        battle_schema = 25;
    else if (version >= 29)
        battle_schema = 24;
    else if (version >= 28)
        battle_schema = 23;
    else if (version >= 27)
        battle_schema = 22;
    else if (version >= 26)
        battle_schema = 21;
    else if (version >= 25)
        battle_schema = 20;
    else if (version >= 24)
        battle_schema = 19;
    else if (version >= 23)
        battle_schema = 18;
    else if (version >= 21)
        battle_schema = 16;
    else if (version >= 20)
        battle_schema = 15;
    else if (version >= 19)
        battle_schema = 14;
    else if (version >= 18)
        battle_schema = 13;
    else if (version >= 17)
        battle_schema = 12;
    else if (version >= 16)
        battle_schema = 11;
    else if (version >= 15)
        battle_schema = 10;
    else if (version >= 13)
        battle_schema = 8;
    else if (version >= 12)
        battle_schema = 7;
    else if (version >= 11)
        battle_schema = 6;
    else if (version >= 9)
        battle_schema = 5;
    else if (version >= 8)
        battle_schema = 4;
    else if (version >= 7)
        battle_schema = 3;
    Reader r(bytes.subspan(12, bytes.size() - 16), battle_schema);
    r.career_version = version;
    SavedCareer saved{};
    saved.format_version = version;
    r(saved.generation, saved.state.content_id, saved.state.profile_content_id);
    if (saved.state.content_id != expected_content_id ||
        saved.state.profile_content_id != expected_profile_content_id)
        throw SaveError(SaveErrorKind::incompatible, "Career content does not match loaded battle/profile data");
    try {
        r(saved.state.badges, saved.state.unlocked_commander_slots, saved.state.idle_headquarters,
          saved.state.battle, saved.state.battle_slot);
        if (version >= 2)
            r(saved.state.campaign, saved.state.active_campaign_file, saved.state.campaign_result);
        if (version >= 3)
            r(saved.state.inventory);
        else
            saved.state.inventory.slots[0].quantity = r.legacy_stars;
        if (version >= 4)
            r(saved.state.conquest, saved.state.active_conquest_file, saved.state.conquest_result);
        if (version >= 5)
            r(saved.state.academy);
        if (version >= 6)
            r(saved.state.technology);
        if (version >= 14)
            r(saved.viewport);
        if (!r.ended() || !saved.generation)
            corrupt("Invalid career save framing");
        validate_career_state(saved.state, definitions);
        validate_viewport(saved.viewport);
        if (saved.state.battle)
            reconcile_guest_eliminations(saved.state.battle->position, saved.state.battle->turn);
        require_save_state(!saved.viewport || saved.state.battle.has_value(), "Viewport requires a saved career battle");
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::corrupt, std::string("Invalid saved career: ") + error.what());
    }
    return saved;
}
} // namespace ew4::persistence
