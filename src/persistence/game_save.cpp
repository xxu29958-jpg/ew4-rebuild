#include "persistence/game_save.hpp"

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
constexpr std::uint32_t maximum_elements = 1000000;

[[noreturn]] void corrupt(const char *message) { throw SaveError(SaveErrorKind::corrupt, message); }
void require(bool condition, const char *message) {
    if (!condition)
        throw SaveError(SaveErrorKind::invalid_state, message);
}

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
    else if constexpr (std::is_same_v<V, CommanderSnapshot>) {
        a(s.definition_id, s.abilities, s.active_skill_count, s.items, s.rank, s.nobility_rank,
          s.headquarters_owned, s.training);
        if (a.version >= 2)
            a(s.rank_experience, s.nobility_experience);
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
    } else if constexpr (std::is_same_v<V, ResourceAmounts>)
        a(s.money, s.industry, s.food);
    else if constexpr (std::is_same_v<V, CombatCountrySnapshot>) {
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
    }
    else if constexpr (std::is_same_v<V, ConstructionSnapshot>)
        a(s.type, s.level, s.capital_id, s.used, s.facility);
    else if constexpr (std::is_same_v<V, CombatTileSnapshot>)
        a(s.active, s.terrain_id, s.vegetation, s.country, s.construction, s.installation, s.unit, s.movement_cost,
          s.fire, s.river_edges, s.sea_blocked_edges, s.bridge_edges, s.objective, s.capture_event);
    else if constexpr (std::is_same_v<V, CombatSnapshot>)
        a(s.grid.width, s.grid.height, s.tiles, s.countries, s.next_unit_identity);
    else if constexpr (std::is_same_v<V, TriggerEventSnapshot>)
        a(s.id, s.trigger_kind, s.effect, s.condition_word, s.dialogue_id, s.target_tile, s.country_name,
          s.consumed);
    else if constexpr (std::is_same_v<V, TavernOffer>)
        a(s.commander, s.money, s.industry, s.medals, s.available_round);
    else if constexpr (std::is_same_v<V, TavernSnapshot>)
        a(s.tile, s.offers, s.count);
    else if constexpr (std::is_same_v<V, BattleRulesContext>)
        a(s.game_mode, s.round, s.round_limit, s.victory_mode, s.player_won, s.events, s.collected_medals,
          s.taverns);
    else if constexpr (std::is_same_v<V, BattleTurnCursor>) {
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
        a(s.content_id, s.position, s.battle, s.turn, s.headquarters, s.ai, s.bounds, random, platform.words,
          platform.rear);
        if (a.version >= 6) a(s.item_shops);
        else if constexpr (!std::is_const_v<T>) s.item_shops.reset();
        if constexpr (!std::is_const_v<T>) {
            s.battle_random.restore_state(random);
            s.platform_random.restore(platform);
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
bool command_kind(AiCommandKind kind) {
    return kind == AiCommandKind::move || kind == AiCommandKind::attack || kind == AiCommandKind::card ||
           kind == AiCommandKind::commander;
}
} // namespace

void validate_game_state(const runtime::GameState &s, const CombatDefinitions &definitions) {
    try {
        validate_commander_ownership(s.position, s.headquarters);
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::invalid_state, error.what());
    }
    require(!s.content_id.empty() && s.content_id.size() <= 4096, "Save requires a content manifest identity");
    const auto check_commander = [&](const CommanderSnapshot &c) {
        require(definitions.commanders.contains(c.definition_id), "Saved commander definition missing");
        require(c.rank >= 0 && c.rank <= 14 && c.nobility_rank >= 0 && c.nobility_rank <= 9 &&
                    c.active_skill_count >= 0 && c.active_skill_count <= 4,
                "Invalid saved commander progression");
    };
    for (const auto &[id, c] : s.headquarters.reserve_commanders) {
        (void)id;
        check_commander(c);
    }
    const auto &p = s.position;
    require(p.grid.width > 0 && p.grid.height > 0 &&
                static_cast<std::int64_t>(p.grid.width) * p.grid.height <= maximum_elements,
            "Save grid dimensions exceed supported limits");
    validate_territory_order(p);
    require(!p.countries.empty() && p.countries.size() <= 256, "Invalid saved country count");
    int ordinal = 0;
    for (const auto &[id, country] : p.countries) {
        require(id == ordinal++, "Saved countries must retain record order");
        require(std::isfinite(country.defense_bonus) && std::isfinite(country.income_multiplier),
                "Non-finite country value");
        require(!country.headquarters_deployment_capacity || *country.headquarters_deployment_capacity <= 6,
                "Saved headquarters deployment capacity exceeds original maximum");
        if (country.headquarters_deployments) {
            const auto& deployed = *country.headquarters_deployments;
            require(deployed.size() <= CombatCountrySnapshot::headquarters_deployment_limit,
                    "Saved headquarters deployment list exceeds battle limit");
            std::set<int> unique_commanders;
            for (int commander : deployed)
                require(definitions.commanders.contains(commander) && unique_commanders.insert(commander).second,
                        "Missing or duplicate commander in saved headquarters deployment list");
        }
    }
    std::set<std::uint64_t> identities;
    for (const auto &tile : p.tiles)
        if (tile.unit) {
            const auto &unit = *tile.unit;
            require(unit.identity != 0 && identities.insert(unit.identity).second,
                    "Missing or duplicate saved unit identity");
            require(p.next_unit_identity == 0 || unit.identity < p.next_unit_identity,
                    "Saved unit allocator would reuse an identity");
            require(unit.definition_index < definitions.armies.size(),
                    "Saved unit references missing army content");
            require(unit.strength >= 0 && unit.maximum_strength > 0 &&
                        unit.strength <= unit.maximum_strength && unit.veteran_level >= 0 &&
                        unit.veteran_level <= 5,
                    "Invalid saved unit strength or veteran level");
            if (unit.commander)
                check_commander(*unit.commander);
        }
    require(s.battle.game_mode == 1 || s.battle.game_mode == 2 || s.battle.game_mode == 4,
            "Independent saves currently support offline modes only");
    require(p.countries.contains(s.turn.current_country), "Saved active country missing");
    require(s.turn.prompt == TurnPrompt::none || s.turn.prompt == TurnPrompt::round_notice ||
                s.turn.prompt == TurnPrompt::dialogue || s.turn.prompt == TurnPrompt::country_eliminated ||
                s.turn.prompt == TurnPrompt::commander_quote,
            "Unknown saved turn prompt");
    require((s.turn.prompt == TurnPrompt::dialogue) == s.turn.dialogue.has_value(),
            "Saved dialogue prompt is inconsistent");
    require((s.turn.prompt == TurnPrompt::commander_quote) == s.turn.quote.has_value(),
            "Saved commander quote prompt is inconsistent");
    if (s.turn.quote) {
        const auto &quote = *s.turn.quote;
        require(quote_variant_count(quote.kind) > 0 &&
                    p.countries.contains(quote.country) && definitions.commanders.contains(quote.commander) &&
                    quote.variant >= 1 && quote.variant <= quote_variant_count(quote.kind) && !s.ai.submitted,
                "Invalid saved commander quote");
    }
    require((s.turn.prompt == TurnPrompt::country_eliminated) == s.turn.eliminated_country.has_value(),
            "Saved country elimination prompt is inconsistent");
    if (s.turn.eliminated_country) {
        const auto country = p.countries.find(*s.turn.eliminated_country);
        require(country != p.countries.end() && country->second.elimination_reported &&
                    country->second.territory_order.empty() && country->second.relationship_group != 4 &&
                    !s.battle.player_won && !s.ai.submitted,
                "Saved elimination does not describe a reported, idle country");
    }
    require(s.bounds.left >= 0 && s.bounds.top >= 0 && s.bounds.right <= p.grid.width &&
                s.bounds.bottom <= p.grid.height && s.bounds.left < s.bounds.right &&
                s.bounds.top < s.bounds.bottom,
            "Saved AI bounds outside map");
    for (const auto &tavern : s.battle.taverns) {
        require(tavern.count >= 0 && tavern.count <= 5, "Invalid saved tavern offer count");
        p.grid.require_tile(tavern.tile);
    }
    if (s.item_shops) {
        std::set<int> locations;
        for (const auto &shop : *s.item_shops) {
            p.grid.require_tile(shop.tile);
            require(p.tiles.at(shop.tile).active && locations.insert(shop.tile).second,
                    "Invalid or duplicate saved battle shop location");
            for (const auto &offer : shop.offers)
                require((offer.item == -1 && offer.quantity == 0) ||
                            (definitions.items.contains(offer.item) && offer.quantity >= 0 && offer.quantity <= 1),
                        "Invalid saved battle shop offer");
        }
    }
    if (s.ai.submitted) {
        const auto &command = *s.ai.submitted;
        require(command_kind(command.kind) && !command.instant && command.country == s.turn.current_country,
                "Invalid saved submitted AI command");
        p.grid.require_tile(command.source);
        p.grid.require_tile(command.target);
    }
    if (s.ai.followup)
        require(s.ai.followup->kind == AiCommandKind::attack || s.ai.followup->kind == AiCommandKind::card,
                "Invalid saved AI continuation kind");
}

void validate_viewport(const std::optional<BattleViewport> &viewport) {
    if (!viewport) return;
    require(std::isfinite(viewport->x) && std::isfinite(viewport->y) &&
                std::isfinite(viewport->scale) && viewport->scale > 0,
            "Invalid saved battle viewport");
}
std::vector<std::byte> encode_game_save(const runtime::GameState &state, std::uint64_t generation,
                                        const CombatDefinitions &definitions,
                                        const std::optional<BattleViewport> &viewport) {
    validate_game_state(state, definitions);
    validate_viewport(viewport);
    require(generation > 0, "Save generation must be positive");
    Writer w;
    w.bytes.insert(w.bytes.end(), magic.begin(), magic.end());
    w(format_version, generation, state.content_id, state.position, state.battle, state.turn, state.headquarters,
      state.ai, state.bounds, state.battle_random.state(), state.platform_random.state().words,
      state.platform_random.state().rear, state.item_shops, viewport);
    w(checksum(w.bytes));
    require(w.bytes.size() <= maximum_save_bytes, "Save exceeds size limit");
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
    if (version < 1 || version > format_version)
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
    r(state.position, state.battle, state.turn, state.headquarters, state.ai, state.bounds, battle_random,
      platform.words, platform.rear);
    if (version >= 6) r(state.item_shops);
    else state.item_shops.reset();
    if (version >= 9) r(saved.viewport);
    if (!r.ended())
        corrupt("Trailing independent save bytes");
    if (!saved.generation)
        corrupt("Invalid save generation");
    try {
        state.battle_random.restore_state(battle_random);
        state.platform_random.restore(platform);
        validate_game_state(state, definitions);
        validate_viewport(saved.viewport);
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::corrupt, std::string("Invalid saved state: ") + error.what());
    }
    return saved;
}
void validate_career_state(const runtime::CareerState &s, const CombatDefinitions &definitions) {
    require(!s.content_id.empty() && !s.profile_content_id.empty(), "Career requires both content identities");
    require(s.badges >= 0 && s.unlocked_commander_slots >= 0 && s.unlocked_commander_slots <= 12,
            "Invalid career balance or commander slots");
    require(s.battle.has_value() == !s.battle_slot.empty(), "Career battle identity mismatch");
    try {
        runtime::validate_item_inventory(s, definitions);
        runtime::validate_academy(s, definitions);
        runtime::validate_campaign_technology(s);
    } catch (const std::exception &e) {
        throw SaveError(SaveErrorKind::invalid_state, e.what());
    }
    if (s.campaign) {
        require(!s.campaign->content_id.empty(), "Invalid campaign identity");
        for (const auto &line : s.campaign->lines)
            for (const auto &mission : line)
                require(mission.best_stars >= 0 && mission.best_stars <= 5, "Invalid campaign best stars");
    }
    require(s.active_campaign_file.empty() || (s.campaign && s.battle && s.battle->battle.game_mode == 1),
            "Tracked campaign requires progress and a campaign battle");
    if (s.campaign_result) {
        const auto &result = *s.campaign_result;
        require(!s.active_campaign_file.empty() && s.battle->battle.player_won &&
                    result.round == s.battle->battle.round && result.stars >= 0 && result.stars <= 5 &&
                    result.previous_best >= 0 && result.previous_best <= 5 && result.awarded_medals >= 0 &&
                    result.awarded_medals <= 50 && (result.stars > 0) == *s.battle->battle.player_won &&
                    (result.stars > 0 || result.awarded_medals == 0),
                "Invalid campaign settlement receipt");
        if (result.completion) {
            const auto &award = *result.completion;
            require(result.stars > 0 && (award.medals == 0 || award.medals == 50) &&
                        award.badges >= 0 && award.badges <= 1 && award.refreshes >= 0 && award.refreshes <= 1,
                    "Invalid campaign completion receipt");
        }
    }
    if (s.conquest) {
        require(!s.conquest->content_id.empty(), "Invalid conquest identity");
        for (int score : s.conquest->best_scores)
            require(score >= 0 && score <= 1000, "Invalid conquest best score");
        for (const auto &countries : s.conquest->completed_countries) {
            require(countries.size() <= 7 &&
                        std::set<std::string>(countries.begin(), countries.end()).size() == countries.size(),
                    "Invalid conquest country records");
            for (const auto &name : countries)
                require(!name.empty() && name.size() <= 7, "Invalid completed country");
        }
        for (int i = 0; i < 8; ++i)
            require(!s.conquest->princess_claimed[i] || s.conquest->princess_unlocked[i],
                    "Claimed locked princess");
    }
    require(s.active_conquest_file.empty() ||
                (s.conquest && s.battle && s.battle->battle.game_mode == 2 && s.active_campaign_file.empty()),
            "Tracked conquest requires progress and a conquest battle");
    if (s.conquest_result) {
        const auto &r = *s.conquest_result;
        require(!s.active_conquest_file.empty() && s.battle->battle.player_won &&
                    r.round == s.battle->battle.round && r.source_continent >= 0 && r.source_continent <= 1 &&
                    r.normal_score >= 0 && r.normal_score <= 1000 && r.asia_score >= 0 && r.asia_score <= 1000 &&
                    r.unlocked_princess >= -1 && r.unlocked_princess < 8 &&
                    (r.selected_continent == -1 || r.selected_continent == r.source_continent ||
                     r.selected_continent == 2) &&
                    (r.normal_score > 0) == *s.battle->battle.player_won &&
                    (!r.asia_score || (*s.battle->battle.player_won &&
                                       runtime::conquest_asia_available(r.round, r.source_continent))) &&
                    (r.selected_continent != -1 || (r.asia_score > 0 && r.unlocked_princess == -1)) &&
                    (r.selected_continent != 2 || r.asia_score > 0) &&
                    (r.unlocked_princess == -1 || s.conquest->princess_unlocked[r.unlocked_princess]),
                "Invalid conquest settlement receipt");
        if (r.selected_continent >= 0)
            require(s.conquest->best_scores[r.selected_continent] >=
                        (r.selected_continent == 2 ? r.asia_score : r.normal_score),
                    "Conquest receipt exceeds recorded best");
    }
    const auto &hq = s.battle ? s.battle->headquarters : s.idle_headquarters;
    require(hq.medals >= 0 && hq.commander_roster.size() <= static_cast<std::size_t>(s.unlocked_commander_slots),
            "Invalid career medals or roster capacity");
    if (s.battle) {
        require(s.idle_headquarters == HeadquartersState{}, "Career has two headquarters authorities");
        require(s.battle->content_id == s.content_id, "Career battle content mismatch");
        validate_game_state(*s.battle, definitions);
    } else {
        try {
            validate_commander_ownership({}, hq);
        } catch (const std::exception &error) {
            throw SaveError(SaveErrorKind::invalid_state, error.what());
        }
        for (const auto &[id, commander] : hq.reserve_commanders) {
            require(definitions.commanders.contains(id) && commander.rank >= 0 && commander.rank <= 14 &&
                        commander.nobility_rank >= 0 && commander.nobility_rank <= 9 &&
                        commander.active_skill_count >= 0 && commander.active_skill_count <= 4,
                    "Invalid career reserve commander");
        }
    }
}
std::vector<std::byte> encode_career_save(const runtime::CareerState &state, std::uint64_t generation,
                                          const CombatDefinitions &definitions,
                                          const std::optional<BattleViewport> &viewport) {
    validate_career_state(state, definitions);
    validate_viewport(viewport);
    require(!viewport || state.battle.has_value(), "Viewport requires a saved career battle");
    require(generation > 0, "Career generation must be positive");
    Writer w;
    w.bytes.insert(w.bytes.end(), career_magic.begin(), career_magic.end());
    w(current_career_format, generation, state, viewport);
    w(checksum(w.bytes));
    require(w.bytes.size() <= maximum_save_bytes, "Career save exceeds size limit");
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
    if (version < 1 || version > current_career_format)
        throw SaveError(SaveErrorKind::incompatible, "Unsupported independent career version");
    std::uint32_t expected_crc;
    Reader trailer(bytes.last(4));
    trailer(expected_crc);
    if (checksum(bytes.first(bytes.size() - 4)) != expected_crc)
        corrupt("Career save checksum mismatch");
    // Career versions contain their corresponding battle schema. Older data
    // keeps explicit missing values for initial roster, shop stock and HQ use.
    std::uint32_t battle_schema = 2;
    if (version >= 13)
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
        require(!saved.viewport || saved.state.battle.has_value(), "Viewport requires a saved career battle");
    } catch (const std::exception &error) {
        throw SaveError(SaveErrorKind::corrupt, std::string("Invalid saved career: ") + error.what());
    }
    return saved;
}
} // namespace ew4::persistence
